/** @file LuaEngine.cpp @brief Lua 5.5 运行时封装实现 */

#include <windows.h>

#include "LuaEngine.h"

#include <algorithm>
#include <io.h>
#include <iterator>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <DbgHelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <lua.hpp>
#include "ExceptionGuard.h"

#include "Encoding.h"
#include "Container.h"
#include "Channel.h"
#include "Global.h"
#include "Skill.h"
#include "Condition.h"
#include "LuaBind.h"
#include "LuaHook.h"
#include "LuaInstanceRegistry.h"

// 全局单例
CLuaEngine* CLuaEngine::instance()
{
    static CLuaEngine s_instance;
    return &s_instance;
}

CLuaEngine::CLuaEngine()
{
    m_state                = NULL;
    m_next_callout_id      = 1;
    m_active_script_ref    = LUA_NOREF;
    m_executing_callout_id = 0;
    m_last_miss_rescan     = 0;
}

CLuaEngine::~CLuaEngine() { shutdown(); }

static FileFingerprint get_file_fingerprint(const char* path)
{
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) return {0, 0};
    FileFingerprint fp;
    fp.mtime
        = (static_cast<long long>(fad.ftLastWriteTime.dwHighDateTime) << 32)
          | static_cast<long long>(fad.ftLastWriteTime.dwLowDateTime);
    fp.size = (static_cast<long long>(fad.nFileSizeHigh) << 32)
              | static_cast<long long>(fad.nFileSizeLow);
    return fp;
}

// 清空 require 的脚本模块缓存，使重载后的脚本 require 到全新加载的版本。
// 用于"全部重载"。require 的缓存读写走 registry["_LOADED"]（luaopen_package
// 初始把 package.loaded 与它指成同一张表）——只把 package.loaded 字段重绑
// 新表，require 会继续在旧表上命中启动时的缓存，「reload all 换掉共享模块」
// 就永远不生效。故两张引用一起换到同一张新表，保持身份一致。
//
// 新表只搬标准库条目：luaL_openlibs 经 luaL_requiref(setglobal=1) 注册的
// 模块在 _LOADED 与 _G 里是同一张表，脚本模块没有这个等价关系（其模块名
// 作为 _G 键不存在）。标准库不是脚本、不参与重载——丢了它们，reload all
// 之后 require("math") 既不在 package.preload、文件系统也无 math.lua 可寻，
// 必然失败。
static void clear_loaded_shared_scripts(lua_State* L)
{
    if (!L) return;
    lua_getfield(L, LUA_REGISTRYINDEX, "_LOADED");  // stack: old
    const bool has_old = lua_istable(L, -1);
    lua_newtable(L);  // 新缓存表；stack: old, new
    const int new_idx = lua_gettop(L);

    if (has_old) {
        const int old_idx = new_idx - 1;
        lua_getglobal(L, "_G");  // stack: old, new, _G
        const int glob_idx = lua_gettop(L);
        if (lua_istable(L, glob_idx)) {
            lua_pushnil(L);                  // stack: old, new, _G, k
            while (lua_next(L, old_idx)) {   // stack: old, new, _G, k, v
                lua_pushvalue(L, glob_idx);  // stack: ..., k, v, _G
                lua_pushvalue(L, -3);        // stack: ..., k, v, _G, k
                lua_rawget(L, -2);           // stack: ..., k, v, _G, _G[k]
                const int keep
                    = lua_rawequal(L, -1, -3);  // _G[k] 与 v 同一对象
                lua_pop(L, 2);                  // stack: ..., k, v
                if (keep) {
                    lua_pushvalue(L, -2);  // stack: ..., k, v, k
                    lua_pushvalue(L, -2);  // stack: ..., k, v, k, v
                    lua_rawset(L, new_idx);
                }
                lua_pop(L, 1);  // 留 key 给下一轮 lua_next；stack: ..., k
            }
        }
        lua_pop(L, 1);  // stack: old, new
    }

    lua_pushvalue(L, new_idx);
    lua_setfield(L, LUA_REGISTRYINDEX, "_LOADED");  // require 读这里
    lua_getglobal(L, "package");                    // stack: old, new, package
    if (lua_istable(L, -1)) {
        lua_pushvalue(L, new_idx);
        lua_setfield(L, -2, "loaded");  // 脚本读 package.loaded 这里
        lua_pop(L, 1);                  // stack: old, new
    }
    lua_pop(L, 2);  // stack: (empty)
}

// 读取文件全部字节：打不开返回 false（缺文件或被写方独占）；读出空内容
// （非原子写先清空、尚未落笔）返回 true 且 out 为空——两种失败在判变口径
// 下观测值不同（缺文件记 0、空内容记 5381），由调用方按各自观测态处理
static bool read_file_bytes(const char* path, std::string& out)
{
    FILE* fp = fopen(path, "rb");
    if (!fp) return false;

    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size <= 0) {
        fclose(fp);
        out.clear();
        return true;
    }

    out.resize(size);
    size_t read = fread(&out[0], 1, size, fp);
    fclose(fp);
    out.resize(read);
    return true;
}

// djb2 字节哈希：热重载判变的统一口径（缺文件 0、空内容 5381）
static unsigned long djb2_hash(const std::string& bytes)
{
    unsigned long hash = 5381;
    for (size_t i = 0; i < bytes.size(); ++i) {
        hash = ((hash << 5) + hash) + (unsigned char)bytes[i];  // djb2
    }
    return hash;
}

// 计算文件内容哈希（用于热重载检测，比 mtime 更可靠）
static unsigned long get_file_hash(const char* path)
{
    std::string bytes;
    if (!read_file_bytes(path, bytes)) return 0;
    return djb2_hash(bytes);
}

// 跳过 UTF-8 BOM（EF BB BF），否则 GBK 转换后会产生垃圾字符
static std::string utf8_source_to_gbk(const std::string& utf8_content)
{
    size_t offset = 0;
    if (utf8_content.size() >= 3 && (unsigned char)utf8_content[0] == 0xEF
        && (unsigned char)utf8_content[1] == 0xBB
        && (unsigned char)utf8_content[2] == 0xBF) {
        offset = 3;
    }
    return utf8_to_gbk(utf8_content.c_str() + offset);
}

// 读取文件内容并转为 GBK 编码。
// Lua 脚本源文件是 UTF-8，加载前转为 GBK 使 Lua 内部字符串与 C++ 一致，
// 从而消除每次 Lua↔C++ API 调用时的 Utf8ToGbk/GbkToUtf8 开销。
std::string load_file_as_gbk(const char* path)
{
    std::string bytes;
    if (!read_file_bytes(path, bytes) || bytes.empty()) return "";
    return utf8_source_to_gbk(bytes);
}

// 读取/编译失败后的写方收尾等待：非原子写（先清空再落笔）的开头窗口会被
// 心跳与按需加载撞上，等一个短周期让写方落笔，重试即可读到完整内容
static constexpr unsigned int SCRIPT_SOURCE_RETRY_DELAY_MS = 100;

// 脚本源一次「读取 + 编译」尝试的结果：读不出（文件缺席 / 读出空内容）与
// 编译不过（语法错）都可能只是写方落盘窗口的瞬态，调用方等待写方收尾后
// 重试一次。fp 是读取之前观测的文件状态、hash 是本次读到字节的哈希（与
// get_file_hash 同口径，含 BOM）：失败记录只允许用这对读取前的观测值——
// 读取之后文件再有任何变动，下个心跳按指纹必然检出并重新触发，观测态不会
// 把写方的收尾吸收掉（见 docs/design/lua-hot-reload.md §1）。
// Ok 时编译好的 chunk 留在 L 栈顶，其余状态栈保持干净。
enum class SourceAttemptStatus { Ok, ReadFailed, CompileFailed };

struct SourceAttempt {
    SourceAttemptStatus status = SourceAttemptStatus::ReadFailed;
    FileFingerprint fp         = {0, 0};
    unsigned long hash         = 0;
    std::string gbk;
    std::string compile_error;  // CompileFailed 时的编译错误原文
};

static SourceAttempt attempt_load_source(lua_State* L, const char* path)
{
    SourceAttempt attempt;
    attempt.fp = get_file_fingerprint(path);

    std::string bytes;
    if (!read_file_bytes(path, bytes)) return attempt;  // 打不开：hash 记 0
    attempt.hash = djb2_hash(bytes);
    if (bytes.empty()) return attempt;  // 读出空内容：同走读取失败
    attempt.gbk = utf8_source_to_gbk(bytes);

    // chunkname 用 @+文件路径而非复合 key：@ 是 Lua 的文件来源标记，错误
    // 信息与回溯按文件名格式化、全路径原样带出；与 gbk_file_loader 同口径
    const std::string chunkname = std::string("@") + path;
    if (luaL_loadbuffer(L, attempt.gbk.c_str(), attempt.gbk.size(),
                        chunkname.c_str())
        != LUA_OK) {
        const char* err       = lua_tostring(L, -1);
        attempt.compile_error = err ? err : "";
        lua_pop(L, 1);
        attempt.status = SourceAttemptStatus::CompileFailed;
        return attempt;
    }
    attempt.status = SourceAttemptStatus::Ok;
    return attempt;
}

// Lua require 系统的 GBK 文件加载器。
// 由 Lua 层的 searcher 回调，接收已解析的文件路径，读取并转为 GBK 后加载。
// 返回 1：成功时返回加载的 chunk（函数），失败时返回错误字符串。
int gbk_file_loader(lua_State* L)
{
    const char* filepath = luaL_checkstring(L, 1);
    std::string gbk      = load_file_as_gbk(filepath);
    if (gbk.empty()) {
        lua_pushfstring(L, "\tcannot open file '%s'", filepath);
        return 1;
    }
    // chunkname 带 @：Lua 将其视为文件来源，错误消息与回溯按文件名格式化，
    // 全路径原样带出；加载失败时错误消息留在栈顶，与 chunk 同形返回，由
    // searcher 上抛。
    const std::string chunkname = std::string("@") + filepath;
    luaL_loadbuffer(L, gbk.c_str(), gbk.size(), chunkname.c_str());
    return 1;  // 成功：栈顶 chunk（函数）；失败：栈顶错误字符串
}

//---------------------------------------------------------
// 共享模块依赖跟踪桥：由 init 安装的 require 包装与 GBK searcher 回调
// （Lua 侧 _reload_track），登记「谁 require 了谁」的边与模块文件基线，
// 供共享模块闭包重载反查依赖（见 docs/design/lua-hot-reload.md）。
//---------------------------------------------------------
int l_reload_track_begin(lua_State* L)
{
    g_LuaEngine->track_require_begin(luaL_checkstring(L, 1));
    return 0;
}

int l_reload_track_end(lua_State*)
{
    g_LuaEngine->track_require_end();
    return 0;
}

int l_reload_track_file(lua_State* L)
{
    g_LuaEngine->track_module_file(luaL_checkstring(L, 1),
                                   luaL_checkstring(L, 2));
    return 0;
}

bool CLuaEngine::init(const char* scriptRoot, const char* defaultScriptRoot)
{
    if (m_state) return true;  // 已初始化

    m_script_root         = scriptRoot ? scriptRoot : "lua";
    m_default_script_root = defaultScriptRoot ? defaultScriptRoot : "";

    // 创建 Lua 状态
    m_state = luaL_newstate();
    if (!m_state) {
        LOG_FATAL("Failed to new lua state.");
        return false;
    }

    // 打开标准库
    luaL_openlibs(m_state);

    // 配置 require 搜索路径，使共享模块可被 require 解析。
    // 追加脚本根目录（相对进程工作目录），支持 "npc.pub8.xxx"
    // 这种带子目录的模块名。
    // 用户目录优先（支持覆盖默认目录的模块）。
    {
        std::replace(m_script_root.begin(), m_script_root.end(), '\\', '/');
        std::string pkg = "package.path = package.path .. \";" + m_script_root
                          + "/?.lua;" + m_script_root + "/?/init.lua";
        if (!m_default_script_root.empty()) {
            std::replace(m_default_script_root.begin(),
                         m_default_script_root.end(), '\\', '/');
            pkg += ";" + m_default_script_root + "/?.lua;"
                   + m_default_script_root + "/?/init.lua";
        }
        pkg += "\"";  // 关闭 Lua 字符串引号
        if (luaL_dostring(m_state, pkg.c_str()) != LUA_OK) {
            LOG_ERROR("Failed to set package.path: %s",
                      lua_tostring(m_state, -1));
            lua_pop(m_state, 1);
        }
    }

    // 替换 Lua require 系统的默认文件加载器。
    // 默认加载器直接读取 UTF-8 文件，而我们的 C++ 内部使用 GBK 编码，
    // 因此需要在加载时将脚本内容从 UTF-8 转为 GBK，
    // 使 Lua 内部字符串与 C++ 一致，消除 API 边界的编码转换开销。
    // 通过 luaL_dostring 从 Lua 层面设置，避免 C API 操作 package.searchers
    // 的兼容性问题。
    static const char* gbkSearcherLua
        = "-- 自定义文件加载器：读取 .lua 文件并转为 GBK 后加载\n"
          "-- 用于替换默认的 package.searchers 文件加载器\n"
          "local _orig_searcher = package.searchers[2]\n"
          "package.searchers[2] = function(modname)\n"
          "    -- 将模块名转为路径：'.' → '/'\n"
          "    local modpath = modname:gsub('%.', '/')\n"
          "    -- 遍历 package.path 中的候选路径\n"
          "    for pattern in package.path:gmatch('[^;]+') do\n"
          "        local filepath = pattern:gsub('?', modpath)\n"
          "        local f = io.open(filepath, 'rb')\n"
          "        if f then\n"
          "            f:close()\n"
          "            -- 登记模块名 -> 文件（心跳判变基线，首见生效）\n"
          "            _reload_track.file(modname, filepath)\n"
          "            -- 文件存在，调用 C++ 侧的 GBK 加载器\n"
          "            local ok, err = pcall(_gbk_require_loader, filepath)\n"
          "            if ok and err then return err end\n"
          "        end\n"
          "    end\n"
          "    return '\\tno file ' .. modname\n"
          "end\n";
    // 注册 C 端的 GBK 文件加载函数（供 Lua searcher 回调）
    lua_bind_push_guarded(m_state, gbk_file_loader);
    lua_setglobal(m_state, "_gbk_require_loader");
    if (luaL_dostring(m_state, gbkSearcherLua) != LUA_OK) {
        LOG_ERROR("Failed to install GBK searcher: %s",
                  lua_tostring(m_state, -1));
        lua_pop(m_state, 1);
    }

    // 安装 require 依赖跟踪：包装全局 require，登记「加载者 → 模块」边，
    // 供共享模块闭包重载反查依赖（见 docs/design/lua-hot-reload.md）。
    // begin/leave 用 pcall 配对：require 抛错时弹栈照样发生，错误原文照常
    // 向上传播（level 0 重抛，不再补一层调用点位置）。
    {
        lua_newtable(m_state);  // _reload_track = { begin, leave, file }
        lua_bind_push_guarded(m_state, l_reload_track_begin);
        lua_setfield(m_state, -2, "begin");
        lua_bind_push_guarded(m_state, l_reload_track_end);
        lua_setfield(m_state, -2, "leave");
        lua_bind_push_guarded(m_state, l_reload_track_file);
        lua_setfield(m_state, -2, "file");
        lua_setglobal(m_state, "_reload_track");

        static const char* kRequireTrackLua
            = "local _orig = require\n"
              "local _t = _reload_track\n"
              "function require(name)\n"
              "    _t.begin(name)\n"
              "    local ok, res = pcall(_orig, name)\n"
              "    _t.leave()\n"
              "    if not ok then error(res, 0) end\n"
              "    return res\n"
              "end\n";
        if (luaL_dostring(m_state, kRequireTrackLua) != LUA_OK) {
            LOG_ERROR("Failed to install require tracker: %s",
                      lua_tostring(m_state, -1));
            lua_pop(m_state, 1);
        }
    }

    // 扫描脚本目录树，建立 文件名 -> 完整路径 映射
    scan_script_tree();

    // 加载所有房间脚本，建立 中文地名 -> 脚本名 映射
    load_room_index();

    return true;
}

void CLuaEngine::shutdown()
{
    if (m_state) {
        lua_close(m_state);
        m_state = NULL;
    }
    m_scripts.clear();
    m_script_default_flag.clear();
    // 依赖登记随状态一并作废：边与模块基线描述的是本 lua_State 里的装载
    // 关系，换状态后按旧边重载只会指向不存在的脚本
    m_load_ctx.clear();
    m_required_by.clear();
    m_node_kind.clear();
    m_module_files.clear();
}

std::string CLuaEngine::get_script_dir(LuaScriptType type)
{
    switch (type) {
        case LUA_SCRIPT_NPC:
            return "npc";
        case LUA_SCRIPT_ITEM:
            return "item";
        case LUA_SCRIPT_SKILL:
            return "skill";
        case LUA_SCRIPT_ROOM:
            return "room";
        case LUA_SCRIPT_CONDITION:
            return "condition";
        case LUA_SCRIPT_DATA:
            return "data";
        default:
            return "";
    }
}

// 文件是否存在（平铺回退按存在性在两根间择一；目录不算脚本文件）
static bool file_exists(const char* path)
{
    const DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES
           && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::string CLuaEngine::get_script_path(const char* name, LuaScriptType type)
{
    // 先查映射表（复合 key：type_dir/name，按类型隔离同名脚本）
    std::string compositeKey = get_script_dir(type) + "/" + name;
    std::map<std::string, std::string>::iterator it
        = m_script_map.find(compositeKey);
    if (it != m_script_map.end()) return it->second;

    // 平铺回退按存在性在两根里择一：扫描树平时只在启动时建立（手动 reload
    // 与失败驱动重扫另会重建），运行中新增的文件可能进不了映射表，只探
    // 用户根会让默认根的新文件永远解析不到。
    // 用户根在前维持「同名覆盖默认根」的优先级；两根都缺席时回用户根
    // 路径——报错与负缓存观测都落在用户根这条上。
    const std::string rel      = "/" + get_script_dir(type) + "/" + name;
    const std::string userPath = m_script_root + rel + ".lua";
    if (m_default_script_root.empty() || file_exists(userPath.c_str()))
        return userPath;
    const std::string defaultPath = m_default_script_root + rel + ".lua";
    return file_exists(defaultPath.c_str()) ? defaultPath : userPath;
}

// 脚本加载失败时打印调用来源（BACKTRACE 格式）：
// 1. Lua 调用栈（最准确：哪个脚本第几行哪个函数触发了加载）
// 2. C++ 栈帧符号（覆盖 C++ 直接调用 LoadScript 的场景）
// 仅异常路径调用，正常加载零开销。
void CLuaEngine::dump_caller_info(const char* what)
{
    // 回溯是错误的**上下文**而非错误本身：真正的错误已由各失败分支的
    // 锚点行（脚本名 + 原因）以 ERROR 上报，这里整体降为 INFO——否则
    // 一次语法错误会产出十几条泛化 ERROR（分隔线 / 栈帧前缀），白名单
    // 只能靠登记这类泛化签名来过闸，会把未来真异常一并遮蔽。
    LOG_INFO("=========================================================");
    LOG_INFO("========== BACKTRACE  context: [%s] ==========", what);
    LOG_INFO("=========================================================");

    // ---- 1. Lua 调用栈（从内向外，最多 8 层）----
    bool luaPrinted = false;
    if (m_state) {
        lua_Debug ar;
        for (int level = 1; level <= 8; level++) {
            if (!lua_getstack(m_state, level, &ar)) break;
            // 'l' 才填 currentline；'n' 取函数名；'f' 无人读，不压栈
            lua_getinfo(m_state, "Sln", &ar);
            if (!ar.short_src) break;
            luaPrinted = true;
            LOG_INFO("  [lua  #%d] %s:%d in %s()", level, ar.short_src,
                     ar.currentline,
                     (ar.name && ar.name[0]) ? ar.name : "<anonymous>");
        }
    }
    // Lua 栈为空 = 从纯 C++ 上下文（登录/restore/建 NPC）触发，明确提示
    if (!luaPrinted)
        LOG_INFO(
            "  [lua   --] <no lua stack frame, called from pure C++ "
            "context>");

    // ---- 2. C++ 栈帧符号（最多 8 帧）----
    void* frames[8];
    int n = (int)CaptureStackBackTrace(1, 8, frames, NULL);
    if (n <= 0) {
        LOG_INFO("  [cpp   --] CaptureStackBackTrace failed (err=%lu)",
                 GetLastError());
        LOG_INFO("=========================================================");
        return;
    }

    HANDLE hProc = GetCurrentProcess();
    // fInvadeProcess=TRUE：首次调用时加载进程中所有已加载模块（EXE + DLL）的
    // 符号，使 SymFromAddr 能解析任意模块中的地址。
    // 后续调用 SymRefreshModuleList 刷新（应对 DLL 动态加载场景）。
    static BOOL s_symInvaded = FALSE;
    if (!s_symInvaded) {
        SymInitialize(hProc, NULL, TRUE);
        s_symInvaded = TRUE;
    }
    else {
        SymRefreshModuleList(hProc);
    }
    // SYMBOL_INFO 的 Name 是柔性数组（Name[1]），名字缓冲区必须紧随结构
    // 体本体。直接对栈上的 SYMBOL_INFO 设 MaxNameLen=MAX_SYM_NAME(2000)，
    // SymFromAddr 解析成功时会把符号名写越界：Debug 溢进栈填充区侥幸不崩，
    // Release 优化后栈被破坏必崩（脚本加载失败打回溯即触发）。
    struct SymNameBuffer {
        SYMBOL_INFO info;
        char name[MAX_SYM_NAME + 1] = {};
    };
    for (int i = 0; i < n && i < 8; i++) {
        SymNameBuffer sb     = {};
        sb.info.MaxNameLen   = MAX_SYM_NAME;
        sb.info.SizeOfStruct = sizeof(SYMBOL_INFO);
        DWORD64 disp         = 0;
        if (!SymFromAddr(hProc, (DWORD64)frames[i], &disp, &sb.info)) {
            // 符号解析失败时仍输出原始地址（可配合 map 文件离线解析）
            LOG_INFO("  [cpp  #%d] <unresolved> addr=%p (err=%lu)", i + 1,
                     frames[i], GetLastError());
            continue;
        }
        char undec[512];
        if (!UnDecorateSymbolName(sb.info.Name, undec, sizeof(undec), 0))
            strncpy_s(undec, sizeof(undec), sb.info.Name, _TRUNCATE);
        // 只保留模块名+函数名的可读部分：去掉路径前缀
        const char* slash = strrchr(undec, '\\');
        LOG_INFO("  [cpp  #%d] %s", i + 1, slash ? slash + 1 : undec);
    }
    // 注意：不在这里调用 SymCleanup，因为 SymInitialize(TRUE) 加载的
    // 模块符号是全局共享的，Cleanup 会释放它们影响后续调用。
    LOG_INFO("=========================================================");
}

// 失败驱动重扫的节流窗口（毫秒）：窗口内的重复「找不到」沿用上次扫描
// 结果，扫描成本按窗口摊平。
static const unsigned long long MISS_RESCAN_WINDOW_MS = 1000;

// 失败驱动的节流重扫：只有 load_script / reload_script 判定「脚本找不到」
// 时才重扫扫描树——启动后新增（含子目录）的文件不进映射表，平铺回退只认
// 根一层，不重扫就永远解析不到。稳态没有「找不到」，零扫描开销。
void CLuaEngine::rescan_on_miss()
{
    unsigned long long now = GetTickCount64();
    if (m_last_miss_rescan != 0
        && now - m_last_miss_rescan < MISS_RESCAN_WINDOW_MS) {
        return;
    }
    m_last_miss_rescan = now;
    scan_script_tree();
}

// 递归扫描脚本目录树，建立 文件名 -> 完整路径 映射
// 扫描顺序：先默认目录 → 再用户目录（同名脚本用户覆盖默认）
void CLuaEngine::scan_script_tree()
{
    LOG_TRACE("Scan Script Tree started.");
    try {
        m_script_map.clear();
        // 来源标记与映射表同源重建：文件挪根/删除后残留的旧标记会把
        // 重新解析的路径判错来源
        m_script_default_flag.clear();

        // 1. 先扫描默认目录（服务器自带脚本）
        if (!m_default_script_root.empty()) {
            scan_dir((m_default_script_root + "/npc").c_str(), LUA_SCRIPT_NPC,
                     true);
            scan_dir((m_default_script_root + "/item").c_str(), LUA_SCRIPT_ITEM,
                     true);
            scan_dir((m_default_script_root + "/skill").c_str(),
                     LUA_SCRIPT_SKILL, true);
            scan_dir((m_default_script_root + "/room").c_str(), LUA_SCRIPT_ROOM,
                     true);
            scan_dir((m_default_script_root + "/condition").c_str(),
                     LUA_SCRIPT_CONDITION, true);
            scan_dir((m_default_script_root + "/data").c_str(), LUA_SCRIPT_DATA,
                     true);
            LOG_DEBUG("Default script tree scanned: %d scripts.",
                      (int)m_script_map.size());
        }

        // 2. 再扫描用户目录（同名脚本覆盖默认目录的条目）
        int beforeUser = (int)m_script_map.size();
        scan_dir((m_script_root + "/npc").c_str(), LUA_SCRIPT_NPC, false);
        scan_dir((m_script_root + "/item").c_str(), LUA_SCRIPT_ITEM, false);
        scan_dir((m_script_root + "/skill").c_str(), LUA_SCRIPT_SKILL, false);
        scan_dir((m_script_root + "/room").c_str(), LUA_SCRIPT_ROOM, false);
        scan_dir((m_script_root + "/condition").c_str(), LUA_SCRIPT_CONDITION,
                 false);
        scan_dir((m_script_root + "/data").c_str(), LUA_SCRIPT_DATA, false);
        int userNew = (int)m_script_map.size() - beforeUser;
        LOG_DEBUG(
            "User script tree scanned: %d new, %d total."
            " (user scripts override default scripts with same name)",
            userNew, (int)m_script_map.size());
    } catch (...) {
        log_current_exception("scan_script_tree");
    }

    LOG_TRACE("Scan Script Tree Finished!");
}

// 递归扫描子目录
// fromDefault: true 表示扫描的是默认目录，脚本标记为
// fromDefault（不参与热重载）
void CLuaEngine::scan_dir(const char* dir, LuaScriptType type, bool fromDefault)
{
    // 使用 Windows 文件查找
    std::string pattern = std::string(dir) + "/*";
    struct _finddata_t c_file;
    intptr_t hFile;

    if ((hFile = _findfirst(pattern.c_str(), &c_file)) == -1L) return;

    do {
        // 跳过 . 和 ..
        if (strcmp(c_file.name, ".") == 0 || strcmp(c_file.name, "..") == 0)
            continue;

        std::string fullPath = std::string(dir) + "/" + c_file.name;

        if (c_file.attrib & _A_SUBDIR) {
            // 子目录，递归扫描
            scan_dir(fullPath.c_str(), type, fromDefault);
        }
        else {
            // 文件，检查是否是 .lua
            std::string fname = c_file.name;
            if (fname.size() > 4 && fname.substr(fname.size() - 4) == ".lua") {
                // 去掉 .lua 后缀，用复合 key（type_dir/bareName）
                // 确保同名的 item/skill/room 脚本各自独立
                std::string bareName = fname.substr(0, fname.size() - 4);
                std::string compositeKey
                    = get_script_dir(type) + "/" + bareName;
                m_script_map[compositeKey] = fullPath;
                // 记录来源：默认目录的脚本标记为 fromDefault
                m_script_default_flag[compositeKey] = fromDefault;
            }
        }
    } while (_findnext(hFile, &c_file) == 0);

    _findclose(hFile);
}

// 加载所有房间脚本，建立 中文地名 -> 脚本名 映射。
// 遍历 m_scriptMap，对路径位于 room 目录下的脚本逐个 LoadScript，
// 读取返回表的 name 字段（UTF-8，即 create() 中 set_name 的地名），
// 转成 GBK 后作为 key 映射到脚本名（拼音文件名）。
void CLuaEngine::load_room_index()
{
    if (!m_state) return;

    m_room_name_map.clear();
    m_room_names.clear();
    m_room_prefix_map.clear();

    std::string roomDir    = get_script_dir(LUA_SCRIPT_ROOM);  // "room"
    std::string roomPrefix = roomDir + "/";                    // "room/"
    std::map<std::string, std::string>::iterator it;
    for (it = m_script_map.begin(); it != m_script_map.end(); ++it) {
        // 仅处理 room 目录下的脚本（复合 key 以 "room/" 开头）
        const std::string& compositeKey = it->first;
        if (compositeKey.compare(0, roomPrefix.size(), roomPrefix) != 0)
            continue;

        // 从复合 key 提取 bareName（"room/jy" → "jy"）
        const char* scriptName = compositeKey.c_str() + roomPrefix.size();
        int ref                = load_script(scriptName, LUA_SCRIPT_ROOM);
        if (ref == LUA_NOREF) continue;

        // 读取脚本返回表的 name 字段（中文地名，现在已是 GBK）
        lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
        lua_getfield(m_state, -1, "name");
        if (lua_isstring(m_state, -1)) {
            const char* roomName = lua_tostring(m_state, -1);
            if (roomName && roomName[0]) {
                m_room_name_map[roomName] = scriptName;
                m_room_names.push_back(roomName);
            }
        }

        // 读取 prefix 字段：动态实例房间的 base_name 前缀，
        // 命中前缀的未登记房间由工厂用本脚本实例化
        lua_getfield(m_state, -2, "prefix");
        if (lua_isstring(m_state, -1)) {
            const char* prefix = lua_tostring(m_state, -1);
            if (prefix && prefix[0]) {
                m_room_prefix_map[prefix] = scriptName;
            }
        }
        lua_pop(m_state, 1);  // 弹出 prefix
        lua_pop(m_state, 2);  // 弹出 name + table
    }

    LOG_DEBUG("LoadRoomIndex: loaded %d room scripts.",
              (int)m_room_names.size());
}

// 按索引获取房间名（GBK 编码，0-based）
const char* CLuaEngine::get_room_name_by_index(int index) const
{
    if (index < 0 || index >= (int)m_room_names.size()) return "";
    return m_room_names[index].c_str();
}

// 将房间的中文地名解析为脚本名（拼音文件名，即 m_scripts 的 key）。
// 若 name 已在 m_scriptMap 中（已是脚本名），原样返回；
// 否则查 m_roomNameMap 中文地名映射；找不到则原样返回。
const char* CLuaEngine::resolve_room_name(const char* name)
{
    if (!name || !name[0]) return name;

    // 已是脚本名（拼音文件名），检查 room 类型的复合 key 是否存在
    std::string compositeKey = get_script_dir(LUA_SCRIPT_ROOM) + "/" + name;
    if (m_script_map.find(compositeKey) != m_script_map.end()) return name;

    // 中文地名 -> 脚本名
    std::map<std::string, std::string>::iterator it
        = m_room_name_map.find(name);
    if (it != m_room_name_map.end()) return it->second.c_str();

    return name;
}

// 按 base_name 前缀解析共享脚本名：取最长命中前缀，未命中返回空串。
const char* CLuaEngine::resolve_room_prefix(const char* base_name)
{
    if (!base_name || !base_name[0]) return "";

    std::string name(base_name);
    std::map<std::string, std::string>::iterator best = m_room_prefix_map.end();
    for (std::map<std::string, std::string>::iterator it
         = m_room_prefix_map.begin();
         it != m_room_prefix_map.end(); ++it) {
        const std::string& prefix = it->first;
        if (prefix.size() <= name.size()
            && name.compare(0, prefix.size(), prefix) == 0
            && (best == m_room_prefix_map.end()
                || prefix.size() > best->first.size())) {
            best = it;
        }
    }
    if (best == m_room_prefix_map.end()) return "";
    return best->second.c_str();
}

// 读取脚本返回表中的布尔字段：字段存在且 lua_toboolean 为真时返回 true。
bool CLuaEngine::get_script_bool_field(const char* name, LuaScriptType type,
                                       const char* field)
{
    if (!m_state || !name || !field) return false;

    if (type == LUA_SCRIPT_ROOM) name = resolve_room_name(name);

    int ref = load_script(name, type);
    if (ref == LUA_NOREF) return false;

    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    lua_getfield(m_state, -1, field);
    bool value = lua_toboolean(m_state, -1) != 0;
    lua_pop(m_state, 2);
    return value;
}

// 获取脚本的任意字符串字段（fieldName），用于选择 C++ 基类
// def 为默认值
const char* CLuaEngine::get_script_field(const char* name, LuaScriptType type,
                                         const char* fieldName, const char* def)
{
    if (!m_state) return def;

    // 房间脚本：将中文地名归一化为脚本名
    if (type == LUA_SCRIPT_ROOM) name = resolve_room_name(name);

    // 加载脚本（若已加载则复用）
    int ref = load_script(name, type);
    if (ref == LUA_NOREF) return def;

    // 读取脚本 table 的 fieldName 字段
    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    lua_getfield(m_state, -1, fieldName);
    if (lua_isstring(m_state, -1)) {
        const char* t = lua_tostring(m_state, -1);
        lua_pop(m_state, 2);
        return t;
    }
    lua_pop(m_state, 2);
    return def;
}

// 读取脚本返回表中的字符串字段并拷贝到 out（字段缺席/非字符串返回 false）。
// 与 get_script_field 的区别：后者返回已弹出栈的 Lua 内部指针，会随后续
// Lua 分配而失效；需要立即取用/落库的场景必须用本接口。
bool CLuaEngine::get_script_str_field(const char* name, LuaScriptType type,
                                      const char* field, std::string& out)
{
    out.clear();
    if (!m_state || !name || !field) return false;

    if (type == LUA_SCRIPT_ROOM) name = resolve_room_name(name);

    int ref = load_script(name, type);
    if (ref == LUA_NOREF) return false;

    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    lua_getfield(m_state, -1, field);
    bool ok = false;
    if (lua_isstring(m_state, -1)) {
        out = lua_tostring(m_state, -1);
        ok  = !out.empty();
    }
    lua_pop(m_state, 2);
    return ok;
}

// 获取脚本的 type 字段（用于 Item/Room 选择基类）
// def 为默认值：type/base 取值词表由引擎定义（如 "equip"/"food"），
// 脚本按词表填写，C++ 按词表比对选择自身需要的基类
const char* CLuaEngine::get_script_type(const char* name, LuaScriptType type,
                                        const char* def)
{
    return get_script_field(name, type, "type", def);
}

// 来源判定：扫描标记优先——用户根同名脚本覆盖默认根时标记为非默认；
// 扫描树缺席（启动后新增、尚未重扫）时按解析出的路径落在哪个根
// 判定，平铺回退解析到的默认脚本同样受「不参与自动热重载、reload all
// 非 force 跳过」的生产基线保护。
bool CLuaEngine::is_default_sourced(const std::string& compositeKey,
                                    const std::string& path) const
{
    std::map<std::string, bool>::const_iterator it
        = m_script_default_flag.find(compositeKey);
    if (it != m_script_default_flag.end()) return it->second;
    if (m_default_script_root.empty()) return false;
    // 前缀后必须紧跟分隔符：防止 "lua-default2" 被判成 "lua-default"
    const std::string& root = m_default_script_root;
    if (path.size() <= root.size() || path.compare(0, root.size(), root) != 0)
        return false;
    const char sep = path[root.size()];
    return sep == '/' || sep == '\\';
}

int CLuaEngine::load_script(const char* name, LuaScriptType type)
{
    if (!m_state) return LUA_NOREF;

    // 房间脚本：将中文地名归一化为脚本名（拼音文件名）
    if (type == LUA_SCRIPT_ROOM) name = resolve_room_name(name);

    // 复合 key：按类型隔离同名脚本（如 item/hammer 与 skill/hammer）
    std::string compositeKey = get_script_dir(type) + "/" + name;

    std::string path = get_script_path(name, type);

    // 检查是否已加载（复合 key 确保不同类型各自独立缓存）
    std::map<std::string, LuaScript>::iterator it
        = m_scripts.find(compositeKey);
    if (it != m_scripts.end()) {
        // 命中快筛：指纹未变即内容未变（与 check_for_reload 同口径），
        // 直接回缓存不读盘——load_script 被 create_*/get_script_* 等热路径
        // 调用，稳态命中只做一次文件属性查询
        FileFingerprint fp = get_file_fingerprint(path.c_str());
        if (fp.mtime == it->second.mtime && fp.size == it->second.file_size) {
            if (it->second.ref != LUA_NOREF) return it->second.ref;
            if (fp.mtime != 0 || fp.size != 0) {
                // 负缓存命中且文件在：内容未变只回一行短错误（避免重复
                // BACKTRACE 刷屏）
                LOG_ERROR("[Lua] %s: %s", name, it->second.errorMsg.c_str());
                return LUA_NOREF;
            }
            // 负缓存且解析到的文件缺席：文件可能刚被放进子目录而扫描树
            // 尚未收录——失败驱动重扫后重解析，新路径不同才重试首载，
            // 否则照旧回负缓存短错误
            rescan_on_miss();
            std::string resolved = get_script_path(name, type);
            if (resolved == path) {
                LOG_ERROR("[Lua] %s: %s", name, it->second.errorMsg.c_str());
                return LUA_NOREF;
            }
            // 解析到新路径：落到下方统一首载，成功/失败都会覆写本条目
            path = resolved;
        }
        else {
            // 指纹变了才读盘算哈希确认：同内容改写不误重载，确认后刷新指纹
            unsigned long hash = get_file_hash(path.c_str());
            if (hash == it->second.contentHash) {
                it->second.mtime     = fp.mtime;
                it->second.file_size = fp.size;
                if (it->second.ref != LUA_NOREF) return it->second.ref;
                LOG_ERROR("[Lua] %s: %s", name, it->second.errorMsg.c_str());
                return LUA_NOREF;
            }
            // 内容已变化：已加载则热重载；负缓存条目（文件从无到有 / 被修复）
            // 抹掉条目重试首次加载
            if (it->second.ref != LUA_NOREF)
                return reload_script(it->first.c_str());
            m_scripts.erase(it);
        }
    }

    // 缓存未命中：此处才整文件读盘、编译
    SourceAttempt attempt = attempt_load_source(m_state, path.c_str());
    if (attempt.status == SourceAttemptStatus::ReadFailed) {
        // 找不到事件：扫描树可能没收录刚放进子目录的文件——失败驱动重扫
        // 后重解析，新路径读得到就按新路径继续本次首载（不循环，仍读不到
        // 才按原语义落负缓存）
        rescan_on_miss();
        std::string resolved = get_script_path(name, type);
        if (resolved != path) {
            path    = resolved;
            attempt = attempt_load_source(m_state, path.c_str());
        }
    }
    if (attempt.status != SourceAttemptStatus::Ok) {
        // 读不出或编译不过先当写方落盘窗口：等写方收尾重试一次，读到且
        // 编译过就按正常首载继续，仍失败才落负缓存（重试本身不报错）
        Sleep(SCRIPT_SOURCE_RETRY_DELAY_MS);
        attempt = attempt_load_source(m_state, path.c_str());
    }
    if (attempt.status == SourceAttemptStatus::ReadFailed) {
        // 诊断信息：名字是否在扫描树中、roots
        // 配置，便于定位是数据残留还是目录配置问题
        LOG_ERROR(
            "Lua loadfile failed: cannot read file '%s' "
            "(in_tree=%s, defaultRoot='%s', userRoot='%s')",
            path.c_str(), m_script_map.count(compositeKey) ? "YES" : "NO",
            m_default_script_root.empty() ? "(unset)"
                                          : m_default_script_root.c_str(),
            m_script_root.c_str());
        // 打印调用来源：哪个脚本哪一行 / 哪个 C++ 函数触发了这次加载
        dump_caller_info(name);
        LOG_ERROR("[Lua] %s: %s", name, "cannot read file");
        record_script_load_failure(compositeKey, path, type, attempt.fp,
                                   attempt.hash, "cannot read file");
        return LUA_NOREF;
    }
    if (attempt.status == SourceAttemptStatus::CompileFailed) {
        LOG_ERROR("Lua loadfile failed [%s]: %s", name,
                  attempt.compile_error.empty()
                      ? "unknown"
                      : attempt.compile_error.c_str());
        LOG_ERROR("[Lua] %s: %s", name,
                  attempt.compile_error.empty()
                      ? "unknown syntax error"
                      : attempt.compile_error.c_str());
        record_script_load_failure(
            compositeKey, path, type, attempt.fp, attempt.hash,
            attempt.compile_error.empty() ? "unknown syntax error"
                                          : attempt.compile_error.c_str());
        return LUA_NOREF;
    }

    // 执行脚本，得到返回的 table
    // 压入加载上下文：chunk 顶层的 require 归属本脚本（依赖登记）
    m_load_ctx.push_back(compositeKey);
    m_node_kind[compositeKey] = LoadNodeKind::Script;
    const int first_load_rc   = lua_pcall(m_state, 0, 1, 0);
    m_load_ctx.pop_back();
    if (first_load_rc != LUA_OK) {
        const char* err = lua_tostring(m_state, -1);
        LOG_ERROR("Lua pcall failed [%s]: %s", name, err ? err : "unknown");
        LOG_ERROR("[Lua] %s: %s", name, err ? err : "unknown runtime error");
        lua_pop(m_state, 1);
        record_script_load_failure(compositeKey, path, type, attempt.fp,
                                   attempt.hash,
                                   err ? err : "unknown runtime error");
        return LUA_NOREF;
    }

    if (!lua_istable(m_state, -1)) {
        LOG_ERROR("Lua script %s must return a table", name);
        LOG_ERROR("[Lua] %s: %s", name, "script must return a table");
        lua_pop(m_state, 1);
        record_script_load_failure(compositeKey, path, type, attempt.fp,
                                   attempt.hash, "script must return a table");
        return LUA_NOREF;
    }

    // 保存到 registry（复合 key 索引）
    int ref = luaL_ref(m_state, LUA_REGISTRYINDEX);

    LuaScript script;
    script.file        = path;
    script.type        = type;
    script.ref         = ref;
    script.contentHash = attempt.hash;
    script.mtime       = attempt.fp.mtime;
    script.file_size   = attempt.fp.size;
    script.loaded      = true;
    // 标记来源：默认目录的脚本不参与自动热重载
    script.fromDefault      = is_default_sourced(compositeKey, path);
    m_scripts[compositeKey] = script;

    return ref;
}

void CLuaEngine::record_script_load_failure(const std::string& compositeKey,
                                            const std::string& path,
                                            LuaScriptType type,
                                            const FileFingerprint& fp,
                                            unsigned long contentHash,
                                            const char* errorMsg)
{
    LuaScript script;
    script.file        = path;
    script.type        = type;
    script.ref         = LUA_NOREF;
    script.contentHash = contentHash;
    script.mtime       = fp.mtime;
    script.file_size   = fp.size;
    script.loaded      = false;
    script.hasError    = true;
    script.errorMsg    = errorMsg ? errorMsg : "load failed";
    script.errorTime   = time(NULL);
    // 标记来源：默认目录的脚本不参与自动热重载
    script.fromDefault      = is_default_sourced(compositeKey, path);
    m_scripts[compositeKey] = script;
}

// 失败尝试也落观测态：热重载观察者以 mtime+内容哈希判「文件变了才重试」。
// 沿用旧版本的观测值，已删除或持续损坏的文件会与旧值永久不等——每个心跳
// 重试一次，报错按心跳节拍刷屏。观测态取读取之前的观测值（attempt.fp /
// attempt.hash）：读取之后文件再有任何变动，下个心跳按指纹必然检出并重新
// 触发，观测态不会把写方的收尾吸收掉。旧 ref 仍按「失败保留旧版本」原地
// 保留。
static void record_observed_file_state(LuaScript& script,
                                       const FileFingerprint& fp,
                                       unsigned long hash)
{
    script.mtime       = fp.mtime;
    script.file_size   = fp.size;
    script.contentHash = hash;
}

int CLuaEngine::reload_script(const char* compositeKey, bool* reloaded)
{
    if (reloaded) *reloaded = false;

    // compositeKey 格式："type_dir/bareName"（如 "item/hammer"）
    std::map<std::string, LuaScript>::iterator it
        = m_scripts.find(compositeKey);
    if (it == m_scripts.end()) return LUA_NOREF;

    LuaScript& script = it->second;

    // 从复合 key 提取 bareName 用于日志（不含 type_dir/ 前缀）
    const char* slash    = strchr(compositeKey, '/');
    const char* bareName = slash ? slash + 1 : compositeKey;

    // 路径每次重载重新解析：负缓存条目存的是首载时的解析结果，启动后
    // 新增/挪动的文件必须经最新扫描树与两根平铺回退重新定位，否则重载
    // 永远读着首载时那条（可能已不存在的）路径；观测态随之落到新路径。
    script.file = get_script_path(bareName, script.type);

    // 先尝试加载新脚本（不释放旧引用，语法错误时保留旧版本）
    SourceAttempt attempt = attempt_load_source(m_state, script.file.c_str());
    if (attempt.status == SourceAttemptStatus::ReadFailed) {
        // 找不到事件：文件可能被挪进子目录而扫描树尚未收录——失败驱动重扫
        // 后重解析，读得到新路径就按新路径继续本次重载
        rescan_on_miss();
        std::string resolved = get_script_path(bareName, script.type);
        if (resolved != script.file) {
            script.file = resolved;
            attempt     = attempt_load_source(m_state, script.file.c_str());
        }
    }
    if (attempt.status != SourceAttemptStatus::Ok) {
        // 读不出或编译不过先当写方落盘窗口：等写方收尾重试一次，读到且
        // 编译过就按正常重载继续，仍失败才按原语义保留旧版本（重试不报错）
        Sleep(SCRIPT_SOURCE_RETRY_DELAY_MS);
        attempt = attempt_load_source(m_state, script.file.c_str());
    }
    if (attempt.status == SourceAttemptStatus::ReadFailed) {
        // 读不到文件：没有任何错误对象入栈，弹栈会破坏 Lua 栈
        script.hasError  = true;
        script.errorMsg  = "cannot read file";
        script.errorTime = time(NULL);
        LOG_ERROR(
            "Lua reload loadfile failed [%s] (keep old version, ref=%d, "
            "mtime=%lld, hash=%lu, in_tree=%s): cannot read file",
            bareName, (int)script.ref, script.mtime,
            (unsigned long)script.contentHash,
            m_script_map.count(compositeKey) ? "YES" : "NO");
        dump_caller_info(bareName);
        LOG_ERROR("[Lua] %s: %s", bareName, script.errorMsg.c_str());
        record_observed_file_state(script, attempt.fp, attempt.hash);
        return script.ref;  // 文件缺失，保留旧版本
    }
    if (attempt.status == SourceAttemptStatus::CompileFailed) {
        // 语法错误，记录错误状态，保留旧版本
        script.hasError = true;
        script.errorMsg = attempt.compile_error.empty() ? "unknown syntax error"
                                                        : attempt.compile_error;
        script.errorTime = time(NULL);
        // 诊断信息：保留版本引用、文件时间戳、hash、名字是否在扫描树中
        LOG_ERROR(
            "Lua reload loadfile failed [%s] (keep old version, ref=%d, "
            "mtime=%lld, hash=%lu, in_tree=%s): %s",
            bareName, (int)script.ref, script.mtime,
            (unsigned long)script.contentHash,
            m_script_map.count(compositeKey) ? "YES" : "NO",
            attempt.compile_error.empty() ? "unknown"
                                          : attempt.compile_error.c_str());
        // 打印调用来源：哪个脚本哪一行 / 哪个 C++ 函数触发了这次重载
        dump_caller_info(bareName);
        LOG_ERROR("[Lua] %s: %s", bareName, script.errorMsg.c_str());
        record_observed_file_state(script, attempt.fp, attempt.hash);
        return script.ref;  // 语法错误，保留旧版本
    }

    // 压入加载上下文：重跑 chunk 顶层的 require 归属本脚本（依赖登记）
    m_load_ctx.push_back(compositeKey);
    m_node_kind[compositeKey] = LoadNodeKind::Script;
    const int reload_rc       = lua_pcall(m_state, 0, 1, 0);
    m_load_ctx.pop_back();
    if (reload_rc != LUA_OK) {
        // 运行错误，记录错误状态，保留旧版本
        const char* err  = lua_tostring(m_state, -1);
        script.hasError  = true;
        script.errorMsg  = err ? err : "unknown runtime error";
        script.errorTime = time(NULL);
        LOG_ERROR("Lua reload pcall failed [%s] (keep old version): %s",
                  bareName, err ? err : "unknown");
        LOG_ERROR("[Lua] %s: %s", bareName, script.errorMsg.c_str());
        lua_pop(m_state, 1);
        record_observed_file_state(script, attempt.fp, attempt.hash);
        return script.ref;  // 运行错误，保留旧版本
    }

    if (!lua_istable(m_state, -1)) {
        // 返回类型错误，记录错误状态，保留旧版本
        script.hasError  = true;
        script.errorMsg  = "script must return a table";
        script.errorTime = time(NULL);
        LOG_ERROR("Lua script %s must return a table (keep old version)",
                  bareName);
        LOG_ERROR("[Lua] %s: %s", bareName, script.errorMsg.c_str());
        lua_pop(m_state, 1);
        record_observed_file_state(script, attempt.fp, attempt.hash);
        return script.ref;  // 返回类型错误，保留旧版本
    }

    // 新脚本加载成功，清除错误状态，释放旧引用，保存新引用
    if (script.ref != LUA_NOREF)
        luaL_unref(m_state, LUA_REGISTRYINDEX, script.ref);

    script.ref         = luaL_ref(m_state, LUA_REGISTRYINDEX);
    script.contentHash = attempt.hash;
    script.mtime       = attempt.fp.mtime;
    script.file_size   = attempt.fp.size;
    script.loaded      = true;
    script.hasError    = false;
    script.errorMsg.clear();
    // 来源随重载结果更新：负缓存条目首次装入的可能已是默认根文件
    script.fromDefault = is_default_sourced(compositeKey, script.file);
    if (reloaded) *reloaded = true;

    return script.ref;
}

//---------------------------------------------------------
// 共享模块依赖跟踪：require 包装（init 安装）与 chunk 执行上下文共同维护
// 「谁 require 了谁」的边表，闭包重载据此反查依赖。
// 机制与理由见 docs/design/lua-hot-reload.md
//---------------------------------------------------------
void CLuaEngine::track_require_begin(const char* modname)
{
    if (!modname || !modname[0]) return;
    // 记边：当前加载者 require 了本模块（空上下文 = 无归属执行，不记边）
    if (!m_load_ctx.empty()) m_required_by[modname].insert(m_load_ctx.back());
    // 切换到本模块上下文：模块 chunk 执行期间的嵌套 require 归属本模块
    m_load_ctx.push_back(modname);
    m_node_kind[modname] = LoadNodeKind::Module;
}

void CLuaEngine::track_require_end()
{
    if (!m_load_ctx.empty()) m_load_ctx.pop_back();
}

void CLuaEngine::track_module_file(const char* modname, const char* path)
{
    if (!modname || !modname[0] || !path || !path[0]) return;
    // 基线只记首见：文件的后续变化由心跳按基线判变，重登记会把基线冲到
    // 最新、让当次变化漏检
    if (m_module_files.count(modname)) return;

    ModuleFileState mod;
    mod.path           = path;
    FileFingerprint fp = get_file_fingerprint(path);
    mod.mtime          = fp.mtime;
    mod.size           = fp.size;
    mod.content_hash   = get_file_hash(path);
    // 默认根是随引擎发行的生产基线：模块与实例脚本同规则，不参与自动重载
    mod.from_default = !m_default_script_root.empty()
                       && mod.path.compare(0, m_default_script_root.size(),
                                           m_default_script_root)
                              == 0
                       && mod.path.size() > m_default_script_root.size()
                       && mod.path[m_default_script_root.size()] == '/';
    m_module_files[modname] = mod;
}

// 从 start 模块沿反向 require 边（谁需要它）BFS：模块节点收进清缓存集合，
// m_scripts 在册的实例脚本节点收进重跑集合。边表只增不减：过期边最多让
// 闭包多重跑一个消费方（无害），漏边才会让消费方停在旧版本。
void CLuaEngine::collect_module_closure(const std::string& start,
                                        std::set<std::string>& modules,
                                        std::set<std::string>& scripts)
{
    std::vector<std::string> queue;
    std::set<std::string> visited;
    queue.push_back(start);
    visited.insert(start);

    for (size_t head = 0; head < queue.size(); head++) {
        const std::string& id = queue[head];

        // 角色判定：require 名（点号）与复合键（斜杠）是两套命名，正常不相交
        std::map<std::string, LoadNodeKind>::iterator kind
            = m_node_kind.find(id);
        if (kind != m_node_kind.end() && kind->second == LoadNodeKind::Module)
            modules.insert(id);
        if (m_scripts.count(id)) scripts.insert(id);

        std::map<std::string, std::set<std::string>>::iterator rev
            = m_required_by.find(id);
        if (rev == m_required_by.end()) continue;
        for (std::set<std::string>::iterator it = rev->second.begin();
             it != rev->second.end(); ++it) {
            if (visited.insert(*it).second) queue.push_back(*it);
        }
    }
}

// 摘除模块的 require 缓存条目：require 读 registry["_LOADED"]，脚本读
// package.loaded（正常两引用同表，reload all 换表时也成对换）。两个读口
// 都置 nil——同表时第二口是空操作，真被拆开时缺一个就清不干净。
void CLuaEngine::clear_package_loaded(const std::set<std::string>& modules)
{
    if (!m_state || modules.empty()) return;

    lua_getfield(m_state, LUA_REGISTRYINDEX, "_LOADED");  // stack: reg
    const bool reg_is_table = lua_istable(m_state, -1);
    if (reg_is_table) {
        for (std::set<std::string>::const_iterator it = modules.begin();
             it != modules.end(); ++it) {
            lua_pushnil(m_state);
            lua_setfield(m_state, -2, it->c_str());
        }
    }

    lua_getglobal(m_state, "package");  // stack: reg, pkg
    if (lua_istable(m_state, -1)) {
        lua_getfield(m_state, -1, "loaded");  // stack: reg, pkg, loaded
        const bool same = reg_is_table && lua_istable(m_state, -1)
                          && lua_rawequal(m_state, -1, -3);
        if (lua_istable(m_state, -1) && !same) {
            for (std::set<std::string>::const_iterator it = modules.begin();
                 it != modules.end(); ++it) {
                lua_pushnil(m_state);
                lua_setfield(m_state, -2, it->c_str());
            }
        }
        lua_pop(m_state, 1);  // stack: reg, pkg
    }
    lua_pop(m_state, 1);  // stack: (empty)
}

// 按 bareName 重载（供 wizard reload 命令经 lua_reload_script
// 调用），两路合并：
//  1) 实例脚本：复合 key 格式 "type_dir/bareName"，遍历 m_scripts 匹配
//     bareName 部分（既有语义）；
//  2) 共享模块：require 名全名或末段命中 bareName 的依赖闭包——清闭包
//     模块缓存 + 重跑闭包实例脚本。
// 返回是否有条目重载成功：回执如实上报靠它，不以 ref 真值代替成败
// （失败保留的旧 ref ≥0 恒为真，会把失败谎报成成功）。
bool CLuaEngine::reload_script_by_name(const char* bareName, int* failed,
                                       std::vector<std::string>* reloadedKeys)
{
    if (failed) *failed = 0;
    if (!bareName || !bareName[0]) return false;

    // 重载前重扫：扫描树只在启动时建立，启动后新增（含子目录）的文件
    // 不重扫就进不了映射表，按名重载永远找不到它们
    scan_script_tree();

    // 1) 实例脚本匹配
    std::set<std::string> scripts;
    std::map<std::string, LuaScript>::iterator it;
    for (it = m_scripts.begin(); it != m_scripts.end(); ++it) {
        const char* key   = it->first.c_str();
        const char* slash = strchr(key, '/');
        const char* name  = slash ? slash + 1 : key;
        if (strcmp(name, bareName) == 0) scripts.insert(it->first);
    }

    // 2) 共享模块闭包匹配：require 名全名相等，或末段（点号之后）相等
    std::set<std::string> modules;
    for (std::map<std::string, std::set<std::string>>::iterator dep
         = m_required_by.begin();
         dep != m_required_by.end(); ++dep) {
        const std::string& modname = dep->first;
        if (modname != bareName) {
            const size_t dot = modname.rfind('.');
            if (dot == std::string::npos
                || modname.compare(dot + 1, std::string::npos, bareName) != 0)
                continue;
        }
        collect_module_closure(modname, modules, scripts);
    }

    if (scripts.empty()) return false;

    bool any_reloaded = false;
    for (std::set<std::string>::iterator s = scripts.begin();
         s != scripts.end(); ++s) {
        // 每个消费方重载前重清闭包缓存：require 失败可能在缓存里留下
        // 不完整占位条目，不清会让后续消费方 require 到残缺值而假成功
        clear_package_loaded(modules);
        bool ok = false;
        reload_script(s->c_str(), &ok);
        if (ok) {
            any_reloaded = true;
            if (reloadedKeys) reloadedKeys->push_back(*s);
        }
        else if (failed) {
            (*failed)++;
        }
    }

    // 手动重载同步模块观测基线（成败都同步，与实例脚本单发落观测态同一
    // 口径）：文件没再变就不再触发一次多余的自动闭包重载与重复播报
    for (std::set<std::string>::iterator m = modules.begin();
         m != modules.end(); ++m) {
        std::map<std::string, ModuleFileState>::iterator st
            = m_module_files.find(*m);
        if (st == m_module_files.end()) continue;
        FileFingerprint fp      = get_file_fingerprint(st->second.path.c_str());
        st->second.mtime        = fp.mtime;
        st->second.size         = fp.size;
        st->second.content_hash = get_file_hash(st->second.path.c_str());
    }
    return any_reloaded;
}

LuaScript* CLuaEngine::get_script(const char* name, LuaScriptType type)
{
    std::string compositeKey = get_script_dir(type) + "/" + name;
    std::map<std::string, LuaScript>::iterator it
        = m_scripts.find(compositeKey);
    if (it == m_scripts.end()) return NULL;
    return &it->second;
}

int CLuaEngine::reload_all_scripts(bool force)
{
    // 重载前重扫：平铺回退只覆盖两根根目录的新增，子目录的新增文件要
    // 进了映射表才谈得上被本轮重载发现
    scan_script_tree();

    // 全部重载前，清空 package.loaded 全部模块缓存，使重载后的脚本 require
    // 到全新版本。 仅在"全部重载"时清除，不影响单个 reload
    // 与自动热重载的原有机制。
    clear_loaded_shared_scripts(m_state);

    // 遍历所有已加载脚本并重载；默认目录脚本是生产基线，非 force 跳过
    int failed = 0;
    std::map<std::string, LuaScript>::iterator it;
    for (it = m_scripts.begin(); it != m_scripts.end(); ++it) {
        if (!force && it->second.fromDefault) continue;
        bool ok = false;
        reload_script(it->first.c_str(), &ok);
        // 失败条目不通知实例：旧 ref 原地保留，通知只会让实例拿旧版本
        // 白白重建一次（create 副作用重复执行）
        if (!ok) {
            failed++;
            continue;
        }
        // 从复合 key 提取 bareName 用于通知（实例注册表用 bareName 匹配）
        const char* compositeKey = it->first.c_str();
        const char* slash        = strchr(compositeKey, '/');
        const char* bareName     = slash ? slash + 1 : compositeKey;
        lua_npc_notify_reload(bareName);
        lua_item_notify_reload(bareName);
        lua_room_notify_reload(bareName);
    }

    // 房间脚本重载后可能改变中文地名，刷新索引
    load_room_index();
    return failed;
}

// 摘除脚本对应的状态缓存：技能与 condition 对象各自缓存着脚本引用，脚本
// 换新后必须一并摘除，下次使用按新脚本重建。手动 reload 与自动重载共用此
// 出口——两条路径语义必须一致（旧实现只有手动路径摘，自动重载后
// CSkill/CCondition 仍持旧引用，改 skill 脚本行为不生效）。
static void release_script_state_caches(const char* bareName)
{
    skill_release_one(bareName);
    extern MAP2CND g_condition_list;
    iterator_condition pc = g_condition_list.find(bareName);
    if (pc != g_condition_list.end()) {
        delete pc->second;
        g_condition_list.erase(pc);
    }
}

// 自动重载结果广播到 sys 频道（wiz_only：仅巫师可见）。
// 自动重载没有操作者，游戏内巫师是「重载发生没发生、成没成功」的唯一
// 知情渠道——只写服务端日志的话，改了脚本的人在游戏内分不清
// 「没重载」与「重载了没生效」。
static void broadcast_auto_reload(const char* text, const char* bareName)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "%s%s", text, bareName);
    g_channel.do_channel(&g_channel, 0, "sys", msg);
}

// 心跳的模块文件检查：与实例脚本同一判变口径（mtime+size 快筛 → 内容哈希
// 确认），变化即触发依赖闭包重载（清闭包模块缓存 + 重跑在册消费方）。
// 观测态先前进：失败也不重试、不按心跳节拍刷屏，文件再变化才重新触发。
int CLuaEngine::check_module_files(const std::set<std::string>& announced)
{
    if (!m_state) return 0;

    int reloaded = 0;
    for (std::map<std::string, ModuleFileState>::iterator it
         = m_module_files.begin();
         it != m_module_files.end(); ++it) {
        ModuleFileState& mod = it->second;
        if (mod.from_default) continue;  // 默认根是生产基线，不参与自动重载

        // 快速过滤：指纹没变则文件肯定没变（不读文件，开销极小）
        FileFingerprint fp = get_file_fingerprint(mod.path.c_str());
        if (fp.mtime == mod.mtime && fp.size == mod.size) continue;

        // 指纹变化，读内容算哈希确认（避免 mtime 精度导致的误判）
        unsigned long hash = get_file_hash(mod.path.c_str());
        if (hash == mod.content_hash) {
            mod.mtime = fp.mtime;
            mod.size  = fp.size;
            continue;
        }
        // 观测态先前进（失败沿用本次观测值，文件不再变化前不重试）
        mod.mtime        = fp.mtime;
        mod.size         = fp.size;
        mod.content_hash = hash;

        std::set<std::string> modules;
        std::set<std::string> scripts;
        collect_module_closure(it->first, modules, scripts);
        if (scripts.empty()) continue;  // 无在册消费方：无重载面，静默

        int failed = 0;
        std::vector<std::string> reloaded_keys;
        for (std::set<std::string>::iterator s = scripts.begin();
             s != scripts.end(); ++s) {
            // 每个消费方重载前重清闭包缓存：require 失败可能留下不完整
            // 占位条目，不清会让后续消费方 require 到残缺值而假成功
            clear_package_loaded(modules);
            bool ok = false;
            reload_script(s->c_str(), &ok);
            if (ok)
                reloaded_keys.push_back(*s);
            else
                failed++;
        }
        for (size_t i = 0; i < reloaded_keys.size(); i++) {
            const char* key   = reloaded_keys[i].c_str();
            const char* slash = strchr(key, '/');
            const char* bare  = slash ? slash + 1 : key;
            lua_npc_notify_reload(bare);
            lua_item_notify_reload(bare);
            lua_room_notify_reload(bare);
            release_script_state_caches(bare);
        }
        reloaded += (int)reloaded_keys.size();

        // 播报名取 require 名末段（与按名重载的匹配口径一致）
        std::string bare_mod = it->first;
        const size_t dot     = bare_mod.rfind('.');
        if (dot != std::string::npos) bare_mod = bare_mod.substr(dot + 1);
        // 双角色文件（同名实例脚本路径已播过）本轮不重复播报
        if (announced.count(bare_mod)) continue;
        if (failed > 0) {
            broadcast_auto_reload("Lua 脚本自动重载失败，保留旧版本：",
                                  bare_mod.c_str());
        }
        else {
            LOG_INFO("Lua auto-reload: %s", bare_mod.c_str());
            broadcast_auto_reload("Lua 脚本自动重载完成：", bare_mod.c_str());
        }
    }
    return reloaded;
}

// 检查所有已加载脚本是否有变化，自动重载（供心跳调用）
// 返回重载的脚本数量
// 优化：先用文件指纹快速过滤（不读文件），指纹变化才读内容算哈希确认
int CLuaEngine::check_for_reload()
{
    if (!m_state) return 0;

    int reloaded = 0;
    // 本轮已尝试重载的 bareName：双角色文件（同名实例脚本与共享模块）
    // 两路都会触发，模块路径仍做闭包重载，但播报归实例路径、只出一条
    std::set<std::string> announced;
    std::map<std::string, LuaScript>::iterator it;
    for (it = m_scripts.begin(); it != m_scripts.end(); ++it) {
        LuaScript& script = it->second;

        // 默认目录的脚本不参与自动热重载
        if (script.fromDefault) continue;

        // 快速过滤：指纹没变则文件肯定没变（不读文件，开销极小）
        FileFingerprint fp = get_file_fingerprint(script.file.c_str());
        if (fp.mtime == script.mtime && fp.size == script.file_size) continue;

        // 指纹变化，读内容算哈希确认（避免 mtime 精度导致的误判）
        unsigned long hash = get_file_hash(script.file.c_str());
        if (hash != script.contentHash) {
            // 从复合 key 提取 bareName 用于日志和广播
            const char* compositeKey = it->first.c_str();
            const char* slash        = strchr(compositeKey, '/');
            const char* bareName     = slash ? slash + 1 : compositeKey;
            announced.insert(bareName);

            // 失败沿错误状态转换只广播一次：失败尝试会落观测态（见
            // record_observed_file_state），文件不再变化就不重试；连续写坏
            // 时错误态未清，边沿仍只广播首条，sys 频道不刷噪音
            const bool was_error = script.hasError;
            bool ok              = false;
            reload_script(compositeKey, &ok);
            if (ok) {
                LOG_INFO("Lua auto-reload: %s", bareName);
                // 通知所有使用此脚本的已有实例刷新 m_scriptRef + 调 Lua
                // reload()
                lua_npc_notify_reload(bareName);
                lua_item_notify_reload(bareName);
                lua_room_notify_reload(bareName);
                release_script_state_caches(bareName);
                reloaded++;
                broadcast_auto_reload("Lua 脚本自动重载完成：", bareName);
            }
            else if (!was_error) {
                broadcast_auto_reload("Lua 脚本自动重载失败，保留旧版本：",
                                      bareName);
            }
        }
        else {
            // 指纹变了但内容没变（同内容改写/精度问题），刷新指纹避免重复检查
            script.mtime     = fp.mtime;
            script.file_size = fp.size;
        }
    }

    // 共享模块：文件变化触发依赖闭包重载（清模块缓存 + 重跑在册消费方）
    reloaded += check_module_files(announced);

    // 有脚本重载，房间脚本的中文地名可能变化，刷新索引
    if (reloaded > 0) load_room_index();

    return reloaded;
}

bool CLuaEngine::script_exists(const char* name, LuaScriptType type)
{
    // 房间脚本：将中文地名归一化为脚本名
    if (type == LUA_SCRIPT_ROOM) name = resolve_room_name(name);

    std::string path = get_script_path(name, type);
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return true;

    // 失败驱动重扫：扫描树平时只在启动时建立，运行中新增（含子目录）的
    // 文件进不了映射表、平铺回退只认根一层——不重扫就永远判否，以本函数
    // 为装载门的 create_npc 等会把新脚本挡成 fn- 空壳（Fail NPC）。
    // 与 load_script 的 miss 路径同口径：节流窗口内至多重扫一次。
    rescan_on_miss();
    path = get_script_path(name, type);
    return stat(path.c_str(), &st) == 0;
}

// 加载根脚本：按 用户根 → 默认根 解析相对路径。文件缺席与文件损坏
// 是两回事：前者是可选脚本的正常状态（静默 Missing），后者必须报错
// （Failed），且不回退到默认根掩盖用户脚本的问题。
RootScriptStatus CLuaEngine::load_root_script(const char* rel_path)
{
    if (!m_state || !rel_path || !rel_path[0]) return RootScriptStatus::Missing;

    const std::string roots[2] = {m_script_root, m_default_script_root};
    for (int i = 0; i < 2; i++) {
        if (roots[i].empty()) continue;

        std::string path = roots[i] + "/" + rel_path;
        std::replace(path.begin(), path.end(), '\\', '/');

        struct stat st;
        if (stat(path.c_str(), &st) != 0) continue;

        std::string gbk = load_file_as_gbk(path.c_str());
        if (gbk.empty()) {
            LOG_ERROR("[LuaScript] read %s failed", path.c_str());
            return RootScriptStatus::Failed;
        }
        const std::string chunkname = "@" + path;
        if (luaL_loadbuffer(m_state, gbk.c_str(), gbk.size(), chunkname.c_str())
            != LUA_OK) {
            const char* err = lua_tostring(m_state, -1);
            LOG_ERROR("[LuaScript] load %s failed: %s", path.c_str(),
                      err ? err : "unknown");
            lua_pop(m_state, 1);
            return RootScriptStatus::Failed;
        }
        if (lua_pcall(m_state, 0, 0, 0) != LUA_OK) {
            const char* err = lua_tostring(m_state, -1);
            LOG_ERROR("[LuaScript] run %s failed: %s", path.c_str(),
                      err ? err : "unknown");
            lua_pop(m_state, 1);
            return RootScriptStatus::Failed;
        }
        return RootScriptStatus::Loaded;
    }
    return RootScriptStatus::Missing;
}

int CLuaEngine::call_function(int scriptRef, const char* funcName, int args,
                              int results)
{
    if (!m_state || scriptRef == LUA_NOREF) return -1;

    // 记录当前执行脚本（供嵌套 call_out 回退）
    CLuaActiveRefGuard _guard(scriptRef);

    // 获取脚本 table
    lua_rawgeti(m_state, LUA_REGISTRYINDEX, scriptRef);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 1);
        return -1;
    }

    // 获取函数
    lua_getfield(m_state, -1, funcName);
    if (!lua_isfunction(m_state, -1)) {
        lua_pop(m_state, 2);
        return -1;
    }

    // 参数：table 在栈底，函数在其上，参数在函数之上
    // 栈布局: [table][func][arg1][arg2]...
    // 需要把 table 移到 func 之前作为 self
    lua_insert(m_state, -(args + 2));  // 把 func 移到 table 之前

    // 现在栈: [func][table][arg1][arg2]...
    // 调用 func(table, arg1, arg2, ...)
    if (lua_pcall(m_state, args + 1, results, 0) != LUA_OK) {
        LOG_ERROR("Lua call %s failed: %s", funcName,
                  lua_tostring(m_state, -1));
        lua_pop(m_state, 1);
        return -1;
    }

    return 0;
}

// 输出 callout 日志（通过 Logger.h 分级输出到 log/MM-DD.txt）
void CLuaEngine::log_callout(LogLevel level, const char* fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    log_message(level, "[Callout] %s", buf);
}

// 获取脚本错误状态
bool CLuaEngine::has_script_error(const char* name, LuaScriptType type)
{
    std::string compositeKey = get_script_dir(type) + "/" + name;
    std::map<std::string, LuaScript>::iterator it
        = m_scripts.find(compositeKey);
    if (it == m_scripts.end()) return false;
    return it->second.hasError;
}

// 获取脚本错误信息
const char* CLuaEngine::get_script_error(const char* name, LuaScriptType type)
{
    std::string compositeKey = get_script_dir(type) + "/" + name;
    std::map<std::string, LuaScript>::iterator it
        = m_scripts.find(compositeKey);
    if (it == m_scripts.end()) return "";
    return it->second.errorMsg.c_str();
}

// 获取有错误的脚本数量
int CLuaEngine::get_error_count()
{
    return static_cast<int>(
        std::count_if(m_scripts.begin(), m_scripts.end(),
                      [](const auto& entry) { return entry.second.hasError; }));
}

//---------------------------------------------------------
// 统一数据脚本接口实现（DATA 类型）
//---------------------------------------------------------

// 内部辅助：加载 DATA 类型脚本并获取其返回表的 registry 引用
// 成功返回 ref，失败返回 LUA_NOREF
int CLuaEngine::load_data_script_internal(const char* name)
{
    if (!m_state) return LUA_NOREF;

    int ref = load_script(name, LUA_SCRIPT_DATA);
    return ref;
}

// 通用：获取脚本返回表中指定字段的字符串数组
// 内部处理：LoadScript -> 读取 table -> 遍历数组 -> UTF-8 转 GBK
bool CLuaEngine::get_data_array(const char* name, const char* field,
                                std::vector<std::string>& out)
{
    out.clear();
    if (!m_state || !name || !name[0] || !field || !field[0]) return false;

    int ref = load_data_script_internal(name);
    if (ref == LUA_NOREF) {
        LOG_ERROR("GetDataArray: Failed to load data script '%s'", name);
        return false;
    }

    // 获取脚本 table
    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 1);
        LOG_ERROR("GetDataArray: Script '%s' did not return a table", name);
        return false;
    }

    // 获取指定字段
    lua_getfield(m_state, -1, field);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 2);
        LOG_ERROR(
            "GetDataArray: Field '%s' not found or not a table in script '%s'",
            field, name);
        return false;
    }

    // 遍历数组部分（1-based 索引）
    int count = 0;
    lua_pushnil(m_state);
    while (lua_next(m_state, -2)) {
        // key at -2, value at -1
        if (lua_isstring(m_state, -1)) {
            const char* utf8_str = lua_tostring(m_state, -1);
            if (utf8_str && utf8_str[0]) {
                // 脚本已转 GBK，字符串无需再转换
                out.push_back(utf8_str);
                count++;
            }
        }
        lua_pop(m_state, 1);  // pop value, keep key for next iteration
    }

    lua_pop(m_state, 2);  // pop field table and script table

    LOG_DEBUG("GetDataArray: Loaded %d strings from '%s.%s'", count, name,
              field);
    return true;
}

// 通用：获取脚本返回表中指定字段的键值映射
bool CLuaEngine::get_data_map(const char* name, const char* field,
                              std::map<std::string, int>& out)
{
    out.clear();
    if (!m_state || !name || !name[0] || !field || !field[0]) return false;

    int ref = load_data_script_internal(name);
    if (ref == LUA_NOREF) {
        LOG_ERROR("GetDataMap: Failed to load data script '%s'", name);
        return false;
    }

    // 获取脚本 table
    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 1);
        LOG_ERROR("GetDataMap: Script '%s' did not return a table", name);
        return false;
    }

    // 获取指定字段
    lua_getfield(m_state, -1, field);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 2);
        LOG_ERROR(
            "GetDataMap: Field '%s' not found or not a table in script '%s'",
            field, name);
        return false;
    }

    // 遍历所有键值对
    int count = 0;
    lua_pushnil(m_state);
    while (lua_next(m_state, -2)) {
        // key at -2, value at -1
        if (lua_isstring(m_state, -2) && lua_isnumber(m_state, -1)) {
            const char* utf8_key = lua_tostring(m_state, -2);
            int val              = (int)lua_tointeger(m_state, -1);
            if (utf8_key && utf8_key[0]) {
                // 脚本已转 GBK，字符串无需再转换
                out[utf8_key] = val;
                count++;
            }
        }
        lua_pop(m_state, 1);  // pop value, keep key for next iteration
    }

    lua_pop(m_state, 2);  // pop field table and script table

    LOG_DEBUG("GetDataMap: Loaded %d entries from '%s.%s'", count, name, field);
    return true;
}

// 专用：获取城市列表（内部调用 LoadDataScript("city_data") 解析
// cities/area_to_city）
bool CLuaEngine::get_city_list(std::vector<std::string>& out)
{
    // 优先尝试 cities 数组
    if (get_data_array("city_data", "cities", out)) {
        return true;
    }
    // 回退：尝试 area_to_city 映射的键
    std::map<std::string, int> areaMap;
    if (get_data_map("city_data", "area_to_city", areaMap)) {
        out.clear();
        std::transform(areaMap.begin(), areaMap.end(), std::back_inserter(out),
                       [](const auto& kv) { return kv.first; });
        return true;
    }
    LOG_ERROR("GetCityList: Failed to load city data from city_data.lua");
    return false;
}

// 通用：可选数据脚本的字符串数组读取。数据集可以不提供该脚本：
// 文件缺失 = 未配置该表，不算加载错误（不打 ERROR/BACKTRACE）；
// 文件存在但加载失败（语法错等）仍走 get_data_array 的错误路径。
bool CLuaEngine::get_optional_data_array(const char* name, const char* field,
                                         std::vector<std::string>& out)
{
    out.clear();
    if (!name || !name[0] || !field || !field[0]) return false;

    if (!script_exists(name, LUA_SCRIPT_DATA)) {
        LOG_INFO(
            "GetDataArray: optional data script '%s' not provided, "
            "treated as empty",
            name);
        return true;
    }
    return get_data_array(name, field, out);
}

// 专用：获取禁词列表（内部调用 LoadDataScript("chanbanword") 解析
// banned_words）。禁词表是可选配置：数据集不提供 chanbanword.lua 时
// 返回空词表，不作为加载错误。
bool CLuaEngine::get_ban_words(std::vector<std::string>& out)
{
    return get_optional_data_array("chanbanword", "banned_words", out);
}

// 专用：获取 emote 表情表（内部调用 LoadDataScript("emote")）
// 遍历 verb -> field -> 文案，填入 out[verb][field] = 文案
bool CLuaEngine::get_emote_map(
    std::map<std::string, std::map<std::string, std::string>>& out)
{
    out.clear();
    if (!m_state) return false;

    int ref = load_data_script_internal("emote");
    if (ref == LUA_NOREF) {
        LOG_ERROR("GetEmoteMap: Failed to load data script 'emote'");
        return false;
    }

    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 1);
        LOG_ERROR("GetEmoteMap: 'emote' did not return a table");
        return false;
    }

    int verbCount = 0;
    lua_pushnil(m_state);
    while (lua_next(m_state, -2)) {
        // key(verb) at -2, value(subtable) at -1
        if (lua_isstring(m_state, -2) && lua_istable(m_state, -1)) {
            const char* verb                        = lua_tostring(m_state, -2);
            std::map<std::string, std::string>& sub = out[verb];
            lua_pushnil(m_state);
            while (lua_next(m_state, -2)) {
                if (lua_isstring(m_state, -2) && lua_isstring(m_state, -1)) {
                    const char* field = lua_tostring(m_state, -2);
                    const char* text  = lua_tostring(m_state, -1);
                    sub[field]        = text;
                }
                lua_pop(m_state, 1);  // pop value, keep key
            }
            verbCount++;
        }
        lua_pop(m_state, 1);  // pop subtable, keep verb
    }
    lua_pop(m_state, 1);  // pop top table

    LOG_DEBUG("GetEmoteMap: loaded %d emotes from 'emote.lua'", verbCount);
    return true;
}

// 专用：获取扩展频道配置（channel_config.lua，可选数据脚本）
// 遍历 频道名 -> { field -> 值 }，填入 out。值统一收成字符串：Lua 数字经
// lua_tostring 归一，布尔收成 "1"/"0"；数值/布尔语义由调用方
// （ChatChannel）按字段白名单解释，本层只负责搬运。
bool CLuaEngine::get_channel_config(
    std::map<std::string, std::map<std::string, std::string>>& out)
{
    out.clear();
    if (!m_state) return false;

    // 可选配置：文件缺失 = 数据集未配置扩展频道（引擎默认不带本文件，
    // 扩展频道属数据集内容），不算加载错误
    if (!script_exists("channel_config", LUA_SCRIPT_DATA)) {
        LOG_INFO(
            "GetChannelConfig: optional data script 'channel_config' not "
            "provided, extension channels will not be registered");
        return true;
    }

    int ref = load_data_script_internal("channel_config");
    if (ref == LUA_NOREF) {
        LOG_ERROR(
            "GetChannelConfig: Failed to load data script 'channel_config'");
        return false;
    }

    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    if (!lua_istable(m_state, -1)) {
        lua_pop(m_state, 1);
        LOG_ERROR("GetChannelConfig: 'channel_config' did not return a table");
        return false;
    }

    int channelCount = 0;
    lua_pushnil(m_state);
    while (lua_next(m_state, -2)) {
        // key(channel) at -2, value(subtable) at -1
        if (lua_isstring(m_state, -2) && lua_istable(m_state, -1)) {
            const char* channel = lua_tostring(m_state, -2);
            std::map<std::string, std::string>& fields = out[channel];
            lua_pushnil(m_state);
            while (lua_next(m_state, -2)) {
                if (lua_isstring(m_state, -2)) {
                    const char* field = lua_tostring(m_state, -2);
                    if (lua_isboolean(m_state, -1))
                        fields[field] = lua_toboolean(m_state, -1) ? "1" : "0";
                    else if (lua_isstring(m_state, -1))
                        fields[field] = lua_tostring(m_state, -1);
                    // 其余类型（table/function）无标量语义，跳过
                }
                lua_pop(m_state, 1);  // pop value, keep key
            }
            channelCount++;
        }
        lua_pop(m_state, 1);  // pop subtable, keep channel
    }
    lua_pop(m_state, 1);  // pop top table

    LOG_DEBUG("GetChannelConfig: loaded %d channels from 'channel_config.lua'",
              channelCount);
    return true;
}

// 专用：获取公告列表（内部调用 LoadDataScript("bullet") 解析 bullet_lines）
bool CLuaEngine::get_bullet_lines(std::vector<std::string>& out)
{
    return get_data_array("bullet", "bullet_lines", out);
}

// 专用：查野兽攻击动作（beast_combat_action.lua，verb -> { action, damage }）
// 按 verb 单条取用：野兽每拍出招、动词白名单每个动词各查一次，都只要一条，
// 不必整表搬进调用方。动作表不可读时按未命中返回——加载失败的锚点错误由
// load_script 按脚本名上报，这里再报一条只是重复。
bool CLuaEngine::get_beast_combat_action(const char* verb, std::string& action,
                                         int& damage)
{
    action.clear();
    damage = 0;
    if (!m_state || !verb || !verb[0]) return false;

    int ref = load_data_script_internal("beast_combat_action");
    if (ref == LUA_NOREF) return false;

    lua_rawgeti(m_state, LUA_REGISTRYINDEX, ref);
    if (lua_istable(m_state, -1)) {
        lua_getfield(m_state, -1, verb);
        if (lua_istable(m_state, -1)) {
            lua_getfield(m_state, -1, "action");
            if (lua_isstring(m_state, -1)) action = lua_tostring(m_state, -1);
            lua_pop(m_state, 1);
            // action 是必填字段：缺文案的条目不构成一次出招
            if (!action.empty()) {
                lua_getfield(m_state, -1, "damage");
                if (lua_isnumber(m_state, -1))
                    damage = (int)lua_tointeger(m_state, -1);
                lua_pop(m_state, 1);
            }
        }
        lua_pop(m_state, 1);  // verb 条目（未命中时是 nil）
    }
    lua_pop(m_state, 1);  // 动作表
    return !action.empty();
}

// 手动按名重载（供 wizard reload 命令调用）：
// bareName 既可命中实例脚本（脚本文件名，不含 .lua，如 "hammer"——搜索
// 所有匹配的复合 key 如 "item/hammer"、"skill/hammer"），也可命中共享模块
// （require 名全名或末段，如 "zhangmen_base"——按依赖闭包清缓存 + 重跑
// 消费方，见 docs/design/lua-hot-reload.md）。
// 返回是否有条目重载成功——供回执如实上报；failed 回传失败条目数。
// 只在成功时通知实例与清理缓存：失败的条目旧版本原地不动，通知只会让
// 实例拿旧版本白白重建。
bool lua_reload_script(const char* name, int* failed)
{
    if (failed) *failed = 0;
    if (!name || !name[0]) return false;

    std::vector<std::string> reloaded_keys;
    bool ok = g_LuaEngine->reload_script_by_name(name, failed, &reloaded_keys);
    if (ok) {
        for (size_t i = 0; i < reloaded_keys.size(); i++) {
            const char* key   = reloaded_keys[i].c_str();
            const char* slash = strchr(key, '/');
            const char* bare  = slash ? slash + 1 : key;

            // 通知所有使用此脚本的已有实例刷新
            lua_npc_notify_reload(bare);
            lua_item_notify_reload(bare);
            lua_room_notify_reload(bare);

            // 状态缓存与自动重载共用同一摘除出口（技能/condition 持旧脚本引用
            // 会导致改了脚本行为不生效）；连带摘除继承技能防归属指针悬垂
            release_script_state_caches(bare);
        }

        // 单个 reload 也可能换掉房间脚本的中文地名：reload all 与自动重载
        // 成功后都会重建索引，手动单发同样要建——否则改了 name 后
        // load_room 仍按旧名解析（陈旧到下一次全量/自动重载）。
        g_LuaEngine->load_room_index();
    }
    return ok;
}

// 重载所有已加载脚本（供 reload all 命令调用）
// 返回重载失败的条目数（0 = 全部成功），供回执如实上报部分失败
// force 放开默认根保护（语义见 CLuaEngine::reload_all_scripts 签名注释）
int lua_reload_all(bool force)
{
    int failed = g_LuaEngine->reload_all_scripts(force);

    // 重载所有技能后，清空技能缓存，下次 load_skill 会重新创建
    extern MAP2SKILL g_skill_list;
    iterator_skill p;
    for (p = g_skill_list.begin(); p != g_skill_list.end(); p++)
        delete p->second;
    g_skill_list.clear();

    // 重载所有脚本后，清空 condition 缓存，下次 load_condition 会重新创建
    extern MAP2CND g_condition_list;
    iterator_condition pc;
    for (pc = g_condition_list.begin(); pc != g_condition_list.end(); pc++)
        delete pc->second;
    g_condition_list.clear();

    // command/*.lua 经 require 缓存于 package.loaded（已随全部重载清空），
    // 分发器另有一层已解析命令缓存，不同步丢弃则新脚本内容不生效
    lua_commands_flush(g_LuaEngine->get_state());
    return failed;
}

// 按名查脚本表里的函数（lua_getfield 走 __index 继承链，与执行期查法一致）
static bool script_table_has_func(lua_State* L, int scriptRef,
                                  const char* funcName)
{
    bool found = false;
    lua_rawgeti(L, LUA_REGISTRYINDEX, scriptRef);
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, funcName);
        found = lua_isfunction(L, -1);
        lua_pop(L, 1);  // 弹出函数字段
    }
    lua_pop(L, 1);  // 弹出脚本表
    return found;
}

// 注册一个 Lua 延迟回调（owner 是发起 call_out 的对象，回调归属它）
// 按名注册：先查 owner 自己的脚本表；查不到时回退到当前执行脚本——
// 回调函数属于发起 call_out 的脚本（效果/技能作者写的代码），对象只是效果
// 作用的目标，同一份效果代码因此对玩家与脚本 NPC 都能按名注册。
// 两处都没有才报错并拒绝注册（错误在离因最近处暴露）。
// 返回回调 ID（作为 call_out 的 param1 传递），-1 表示失败
int CLuaEngine::register_callout(CContainer* owner, int scriptRef,
                                 const char* funcName, int32_t userParam1,
                                 int32_t userParam2, bool env_bound,
                                 int32_t env_id)
{
    if (!m_state || !owner || scriptRef == LUA_NOREF || !funcName
        || !funcName[0])
        return -1;

    if (!script_table_has_func(m_state, scriptRef, funcName)) {
        const int active = get_active_script_ref();
        if (active == LUA_NOREF || active == scriptRef
            || !script_table_has_func(m_state, active, funcName)) {
            LOG_ERROR(
                "call_out: func '%s' not found in script (owner=%s id=%ld)",
                funcName, owner->name(1), owner->object_id());
            std::string ctx = std::string("call_out: ") + funcName;
            dump_caller_info(ctx.c_str());
            return -1;
        }
        scriptRef = active;
    }

    int32_t id = m_next_callout_id++;
    LuaCallout lc;
    lc.scriptRef   = scriptRef;
    lc.owner_id    = owner->object_id();
    lc.funcName    = funcName;
    lc.userParam1  = userParam1;
    lc.userParam2  = userParam2;
    lc.env_bound   = env_bound;
    lc.env_id      = env_id;
    m_callouts[id] = lc;
    return (int)id;
}

// 按函数值注册延迟回调：funcRef 的所有权移交注册表，由 erase_callout unref
// 返回回调 ID，-1 表示失败（失败时调用方负责 unref）
int CLuaEngine::register_callout_function(CContainer* owner, int scriptRef,
                                          int funcRef, int32_t userParam1,
                                          int32_t userParam2, bool env_bound,
                                          int32_t env_id)
{
    if (!m_state || !owner || scriptRef == LUA_NOREF || funcRef == LUA_NOREF)
        return -1;

    int32_t id = m_next_callout_id++;
    LuaCallout lc;
    lc.scriptRef   = scriptRef;
    lc.owner_id    = owner->object_id();
    lc.funcRef     = funcRef;
    lc.userParam1  = userParam1;
    lc.userParam2  = userParam2;
    lc.env_bound   = env_bound;
    lc.env_id      = env_id;
    m_callouts[id] = lc;
    return (int)id;
}

// 移除一个回调注册条目；函数值条目一并释放其 registry 引用
void CLuaEngine::erase_callout(int32_t calloutId)
{
    std::map<int32_t, LuaCallout>::iterator it = m_callouts.find(calloutId);
    if (it == m_callouts.end()) return;
    if (it->second.funcRef != LUA_NOREF) {
        luaL_unref(m_state, LUA_REGISTRYINDEX, it->second.funcRef);
    }
    m_callouts.erase(it);
}

// 执行一个 Lua 延迟回调（由 C++ 桥接函数调用）
// ob 是回调对象，calloutId 是回调 ID
void CLuaEngine::execute_callout(CContainer* ob, int32_t calloutId)
{
    if (!m_state || !ob) return;

    std::map<int32_t, LuaCallout>::iterator it = m_callouts.find(calloutId);
    if (it == m_callouts.end()) return;

    LuaCallout& lc = it->second;

    // 记录本次执行的 callout ID，防止 Lua 回调中 remove_call_out 删除自身
    CLuaCalloutExecGuard exec_guard(m_executing_callout_id, calloutId);

    log_callout(LOG_LVL_DEBUG, "Execute id=%ld ob=%s(%ld) func=%s", calloutId,
                ob->name(1), ob->object_id(), lc.funcName.c_str());

    // 回调执行期间记录当前脚本引用：回调函数内部若再对非 Lua 对象
    // （如玩家）调用 call_out，可回退到本脚本引用
    CLuaActiveRefGuard _guard(lc.scriptRef);

    // 取回调函数：函数值条目直接取 registry 引用；按名条目在脚本表里查
    if (lc.funcRef != LUA_NOREF) {
        lua_rawgeti(m_state, LUA_REGISTRYINDEX, lc.funcRef);
    }
    else {
        // 获取脚本 table
        lua_rawgeti(m_state, LUA_REGISTRYINDEX, lc.scriptRef);
        if (!lua_istable(m_state, -1)) {
            lua_pop(m_state, 1);
            log_callout(LOG_LVL_WARN,
                        "Execute id=%ld FAILED: script ref invalid", calloutId);
            erase_callout(calloutId);
            return;
        }

        // 获取函数
        lua_getfield(m_state, -1, lc.funcName.c_str());
        if (!lua_isfunction(m_state, -1)) {
            lua_pop(m_state, 2);
            log_callout(LOG_LVL_WARN,
                        "Execute id=%ld FAILED: func '%s' not found", calloutId,
                        lc.funcName.c_str());
            // 清理泄漏的注册条目（C++ 侧节点已被心跳移除，此处仅清理 Lua 侧）
            erase_callout(calloutId);
            return;
        }
        lua_remove(m_state, -2);  // 弹掉 table，栈顶留函数
    }

    if (!lua_isfunction(m_state, -1)) {
        lua_pop(m_state, 1);
        log_callout(LOG_LVL_WARN, "Execute id=%ld FAILED: not a function",
                    calloutId);
        erase_callout(calloutId);
        return;
    }

    // 压入参数：self(ob), userParam1, userParam2
    lua_bind_push_object(m_state, ob);
    lua_pushinteger(m_state, lc.userParam1);
    lua_pushinteger(m_state, lc.userParam2);

    // 栈: [func][self][param1][param2]
    if (lua_pcall(m_state, 3, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(m_state, -1);
        log_callout(LOG_LVL_ERROR, "Execute id=%ld LUA_ERROR: %s", calloutId,
                    err ? err : "(null)");
        lua_pop(m_state, 1);  //  弹出 error
    }

    // 回调执行后移除注册（一次性回调）
    // 按 key erase 而非迭代器 erase：
    //   Lua 回调中可能已调用 remove_call_out 将此条目删除（it 已失效），
    //   按 key erase 即使条目不存在也是安全的 no-op。
    erase_callout(calloutId);
    log_callout(LOG_LVL_DEBUG, "Done id=%ld", calloutId);
}

// 移除指定函数名的 call_out（用于 Lua 脚本的 remove_call_out）
// 返回移除的数量
int CLuaEngine::remove_callout_by_func_name(CContainer* ob,
                                            const char* funcName)
{
    if (!m_state || !ob || !funcName || !funcName[0]) return 0;

    const int32_t owner_id                     = ob->object_id();
    int removed                                = 0;
    std::map<int32_t, LuaCallout>::iterator it = m_callouts.begin();
    while (it != m_callouts.end()) {
        const LuaCallout& lc = it->second;
        // call_out 按对象挂载：只匹配发起者自己的、函数名一致的条目
        if (lc.owner_id == owner_id && lc.funcName == funcName) {
            // 正在执行的条目由 execute_callout 执行完自行按 key 清理，
            // 此处跳过，避免删除执行中的注册项
            if (it->first == m_executing_callout_id) {
                log_callout(
                    LOG_LVL_DEBUG,
                    "RemoveCallout skip id=%ld func=%s — currently executing",
                    it->first, funcName);
                ++it;
                continue;
            }

            // 同步移除 C++ 对象上挂起的桥接 call_out（按回调 ID 精确定位）
            ob->remove_call_out_by_id(it->first);

            log_callout(LOG_LVL_DEBUG,
                        "RemoveCallout id=%ld func=%s ob=%s(%ld)", it->first,
                        funcName, ob->name(1), ob->object_id());

            // 找到匹配的回调：先取 id 并推进迭代器，再按 id 删除
            // （erase_callout 内部 find/erase 会使 it 悬垂）
            int32_t matched_id = it->first;
            ++it;
            erase_callout(matched_id);
            removed++;
        }
        else {
            ++it;
        }
    }
    return removed;
}

// 作废绑定环境与当前环境不一致的 call_out_room 条目：C++ 心跳节点与注册表
// 条目一并清——条目持脚本表的 registry 引用，只摘节点不删条目即泄漏。
// 正在执行的条目由 execute_callout 执行完自行按 key 清理，此处跳过（执行完
// 后它的绑定环境与当前环境必然已一致与否都无关：回调一次性，跑完即消）。
void CLuaEngine::drop_env_callouts(CContainer* ob)
{
    if (!m_state || !ob) return;

    const int32_t owner_id = ob->object_id();
    const int32_t env_id
        = ob->environment() ? ob->environment()->object_id() : 0;

    auto it = m_callouts.begin();
    while (it != m_callouts.end()) {
        const LuaCallout& lc = it->second;
        if (lc.owner_id != owner_id || !lc.env_bound || lc.env_id == env_id) {
            ++it;
            continue;
        }
        if (it->first == m_executing_callout_id) {
            log_callout(LOG_LVL_DEBUG,
                        "DropCallout skip id=%ld ob=%s(%ld) — currently "
                        "executing",
                        it->first, ob->name(1), owner_id);
            ++it;
            continue;
        }

        // 先推进迭代器再删（erase_callout 内部 find/erase 会使 it 悬垂）
        const int32_t id = it->first;
        ++it;

        ob->remove_call_out_by_id(id);
        log_callout(LOG_LVL_DEBUG, "DropCallout(env) id=%ld ob=%s(%ld)", id,
                    ob->name(1), owner_id);
        erase_callout(id);
    }
}

//---------------------------------------------------------
// [LuaBind] auto-managed bindings
//---------------------------------------------------------
#include "LuaBindIncludes.h"  // NOLINT (needed for scattered binds)

// script_exists(name, type) -> boolean - 检查脚本文件是否存在
// type: 0=NPC, 1=ITEM, 2=SKILL, 3=ROOM, 4=CONDITION, 5=DATA
int l_script_exists(lua_State* L)
{
    const char* name = luaL_checkstring(L, 1);
    int type         = (int)luaL_optinteger(L, 2, LUA_SCRIPT_SKILL);
    lua_pushboolean(L, g_LuaEngine->script_exists(name, (LuaScriptType)type));
    return 1;
}

/**
 * @file LuaEngine.h
 * @brief Lua 5.5 运行时引擎，管理脚本加载、热重载与 call_out 回调。
 */

//---------------------------------------------------------

#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include "Logger.h"

struct lua_State;
class CContainer;

enum LuaScriptType {
    LUA_SCRIPT_NPC = 0,
    LUA_SCRIPT_ITEM,
    LUA_SCRIPT_SKILL,
    LUA_SCRIPT_ROOM,
    LUA_SCRIPT_CONDITION,
    LUA_SCRIPT_DATA,  // 通用数据配置脚本（city_data, chanbanword 等）
};

// 文件快筛指纹：最后写时间（FILETIME，100ns 粒度）+ 字节数，取自同一次
// 属性查询。秒级 st_mtime 会让「同一秒内的第二次编辑」与上次重载记录判相等、
// 被快筛当成没变跳过；连续写入也可能落在同一时钟刻度，单靠 mtime 同样会漏——
// 两者任一不同即放行到哈希确认。读取失败返回全 0（与任何真实指纹都不相等）。
struct FileFingerprint {
    long long mtime;
    long long size;
};

struct LuaScript {
    std::string file;           // 脚本文件路径
    LuaScriptType type;         // 脚本类型
    int ref;                    // 脚本 table 的 registry 引用
    unsigned long contentHash;  // 最近一次观测到的文件内容哈希，热重载的
                                // 判变基准（与文件当前哈希不等才重试）：
                                // 加载成功记装入内容的哈希，失败记本次
                                // 读到的状态，读不到记 0
    long long mtime;            // 最近一次观测到的文件最后写时间（FILETIME，
                                // 100ns 粒度，快速过滤用——秒级比较会漏掉
                                // 同秒内的二次编辑；读不到记 0）
    long long file_size;        // 最近一次观测到的文件字节数（与 mtime 同为
                                // 快筛指纹：连续写入可能落在同一时钟刻度，
                                // 大小不同仍可判变；读不到记 0）
    bool loaded;                // 是否已成功加载
    bool hasError;              // 是否有语法/加载错误
    bool fromDefault;           // 是否来自默认脚本目录（不参与热重载）
    std::string errorMsg;       // 最近一次错误信息
    time_t errorTime;           // 最近一次错误时间

    LuaScript()
        : type(LUA_SCRIPT_NPC),
          ref(LUA_NOREF),
          contentHash(0),
          mtime(0),
          file_size(0),
          loaded(false),
          hasError(false),
          fromDefault(false),
          errorTime(0)
    {
    }
};

// load_root_script 的执行结果：
//   Loaded  — 已在某个脚本根找到并执行完毕；
//   Missing — 所有脚本根都没有该文件（可选脚本的正常缺席）；
//   Failed  — 文件存在但读取/编译/执行失败（已记 ERROR 日志）。
enum class RootScriptStatus { Loaded, Missing, Failed };

/**
 * @brief Lua 运行时引擎，全局单例，管理脚本生命周期与执行环境。
 */
class CLuaEngine {
public:
    static CLuaEngine* instance();

    // 初始化 / 关闭
    // scriptRoot: 用户脚本根目录（优先级高，支持热重载）
    // defaultScriptRoot: 服务器自带默认脚本根目录（可选，不参与热重载）
    bool init(const char* scriptRoot, const char* defaultScriptRoot = NULL);
    void shutdown();

    // 加载脚本：返回脚本 table 的 registry 引用（LUA_NOREF 表示失败）
    // 若脚本已加载且文件已修改，则自动热重载
    int load_script(const char* name, LuaScriptType type);

    // 获取已加载脚本（按类型隔离：同名的 item/skill 脚本各自独立）
    LuaScript* get_script(const char* name, LuaScriptType type);

    // 检查脚本文件是否存在
    bool script_exists(const char* name, LuaScriptType type);

    //---------------------------------------------------------
    // 根脚本加载：直接定义全局函数/表的脚本（damage_msg.lua、
    // data/hooks.lua 这类不走按类型注册表的脚本）
    //---------------------------------------------------------

    // 按 用户脚本根 → 默认脚本根 顺序加载 rel_path（相对根目录，如
    // "damage_msg.lua"、"data/hooks.lua"）。
    // 未提供该文件 → Missing（静默，供可选脚本按需提示）；
    // 文件存在但读取/编译/执行失败 → Failed 并记 ERROR（不回退默认根，
    // 用户脚本坏了必须暴露，不能被默认脚本掩盖）。
    RootScriptStatus load_root_script(const char* rel_path);

    // 获取脚本的 type 字段（用于 Item/Room 选择基类）
    // def 为默认值；type/base 取值词表由引擎定义（如 "equip"/"food"），
    // 脚本按词表填写，C++ 按词表比对选择基类。
    const char* get_script_type(const char* name, LuaScriptType type,
                                const char* def = "item");

    // 获取脚本的任意字符串字段（fieldName），用于选择 C++ 基类。
    // def 为默认值。
    const char* get_script_field(const char* name, LuaScriptType type,
                                 const char* fieldName, const char* def);

    // 手动热重载单个脚本。返回 registry 引用：成功为新引用，失败为旧引用
    // （旧版本原地保留，调用方仍拿得到可用引用）。
    // reloaded 回传本次是否真的装入新版本——「拿得到可用引用」与「这次
    // 重载成功了」是两个问题，结果上报（日志/回执/广播）必须看后者：
    // 旧 ref ≥0 恒为真，拿返回值当真值会把失败谎报成成功。
    int reload_script(const char* compositeKey, bool* reloaded = nullptr);

    // 按 bareName 搜索并重载所有匹配条目（供 wizard reload 命令调用）。
    // 两路合并：m_scripts 中 bareName 匹配的实例脚本；bareName 命中的共享
    // 模块（require 名全名或末段匹配）的依赖闭包——清闭包内模块的
    // package.loaded 缓存并重跑闭包内的实例脚本（消费方在 chunk 顶层把
    // 模块表捕获成了局部量，机制与理由见 docs/design/lua-hot-reload.md）。
    // reloadedKeys 回传重载成功的复合键（调用方据此通知实例、摘状态缓存）；
    // failed 回传失败条目数（保留旧版本的部分）。返回是否有至少一条成功。
    bool reload_script_by_name(const char* bareName, int* failed = nullptr,
                               std::vector<std::string>* reloadedKeys
                               = nullptr);

    // 重载所有已加载脚本。返回重载失败的条目数（0 = 全部成功），
    // 供「reload all」回执如实上报部分失败。
    // force 放开默认根保护：默认目录脚本（fromDefault）是随引擎发行的
    // 生产基线，自动重载与普通 reload all 都跳过它；force 供调试默认根
    // 内容时显式越权，改完即整树换新、无需重启。
    int reload_all_scripts(bool force = false);

    // 检查所有已加载脚本与共享模块是否有变化，自动重载（供心跳调用）：
    // 实例脚本按指纹重载自身；共享模块变化触发依赖闭包重载（清缓存 +
    // 重跑消费方）。
    // 失败尝试会落观测态：已缺失/损坏的文件在再次变化前不重试、不刷屏
    // 返回重载的脚本数量
    int check_for_reload();

    //---------------------------------------------------------
    // 共享模块依赖跟踪（内部：require 跟踪桥调用，桥在 init 里随
    // require 包装与 GBK searcher 一同安装，见 docs/design/lua-hot-reload.md）
    //---------------------------------------------------------
    // 记边「当前加载者 require 了 modname」，并把加载上下文切换到本模块
    // （模块 chunk 执行期间的嵌套 require 归属本模块）
    void track_require_begin(const char* modname);
    // 弹出本模块的加载上下文（Lua 包装用 pcall 配对，require 抛错时也会走到）
    void track_require_end();
    // 登记模块名对应的文件与判变基线指纹（首见登记：文件后续变化交心跳，
    // 重登记会把基线冲到最新、让当次变化漏检）
    void track_module_file(const char* modname, const char* path);

    // 加载所有房间脚本并建立 中文地名 -> 脚本名 映射（供 load_room 匹配）
    // 需在 ScanScriptTree 之后调用；可重复调用以重建索引（热重载后刷新）
    void load_room_index();

    // 将房间的中文地名解析为脚本名（拼音文件名，即 m_scripts 的 key）。
    // 若 name 已是脚本名则原样返回；若是中文地名则查 m_roomNameMap 映射；
    // 找不到则原样返回。用于 ROOM 类型脚本的匹配归一化。
    const char* resolve_room_name(const char* name);

    // 按 base_name 前缀解析共享脚本名（动态实例房间机制）。
    // 命中返回脚本名，未命中返回空串。
    const char* resolve_room_prefix(const char* base_name);

    // 读取脚本返回表中的布尔字段（字段存在且为真值时返回 true）。
    bool get_script_bool_field(const char* name, LuaScriptType type,
                               const char* field);

    // 读取脚本返回表中的字符串字段并拷贝到 out（字段缺席或非字符串时
    // out 置空并返回 false）。get_script_field 返回的是已弹出栈的 Lua
    // 内部字符串指针，需要立即取用的场景用本接口。
    bool get_script_str_field(const char* name, LuaScriptType type,
                              const char* field, std::string& out);

    // 获取脚本错误状态（供查询）
    // 返回 true 表示脚本有错误
    bool has_script_error(const char* name, LuaScriptType type);
    // 获取脚本错误信息
    const char* get_script_error(const char* name, LuaScriptType type);
    // 获取有错误的脚本数量
    int get_error_count();

    // 执行脚本中的某个函数（如 create/do_talk 等）
    // 返回 0 表示成功，非 0 表示失败
    int call_function(int scriptRef, const char* funcName, int args,
                      int results);

    //---------------------------------------------------------
    // 统一数据脚本接口（DATA 类型）
    // 封装 Lua 栈操作、UTF-8 转换、热重载，对外仅暴露纯 C++ 接口
    //---------------------------------------------------------

    // 加载 DATA 类型脚本（内部复用 LoadScript 机制，支持热重载）
    // 返回 true 表示加载成功
    bool load_data_script(const char* name);

    // 通用：获取脚本返回表中指定字段的字符串数组
    // 内部处理：LoadScript -> 读取 table -> 遍历数组 -> UTF-8 转 GBK
    bool get_data_array(const char* name, const char* field,
                        std::vector<std::string>& out);

    // 通用：可选数据脚本的字符串数组读取。数据集可以不提供该脚本：
    // 文件缺失视为"未配置"，out 清空返回 true；文件存在但加载失败
    // 仍按 get_data_array 的错误路径返回 false。
    bool get_optional_data_array(const char* name, const char* field,
                                 std::vector<std::string>& out);

    // 通用：获取脚本返回表中指定字段的键值映射
    bool get_data_map(const char* name, const char* field,
                      std::map<std::string, int>& out);

    // 专用：获取城市列表（内部调用 LoadDataScript("city_data") 解析
    // cities/area_to_city）
    bool get_city_list(std::vector<std::string>& out);

    // 专用：获取禁词列表（内部调用 LoadDataScript("chanbanword") 解析
    // banned_words）。禁词表是可选配置：数据集不提供 chanbanword.lua
    // 时返回空词表（禁词过滤不生效），不算加载错误。
    bool get_ban_words(std::vector<std::string>& out);

    // 专用：获取 emote 表情表（内部调用 LoadDataScript("emote")）
    // 结构：verb -> { field -> 文案 }；调用方遍历后填充 CMapping
    bool get_emote_map(
        std::map<std::string, std::map<std::string, std::string>>& out);

    // 专用：获取扩展频道配置（内部调用 LoadDataScript("channel_config")）
    // 结构：频道名 -> { field -> 值 }。值恒为字符串（Lua 数字/布尔由本层
    // 归一为 "1"/"0" 形式），数值字段的整数化由调用方按字段白名单完成。
    // 可选配置：数据集未提供 channel_config.lua 时 out 清空返回 true，
    // 不算加载错误。
    bool get_channel_config(
        std::map<std::string, std::map<std::string, std::string>>& out);

    // 专用：获取公告列表（内部调用 LoadDataScript("bullet") 解析
    // bullet_lines）
    bool get_bullet_lines(std::vector<std::string>& out);

    // 专用：查野兽攻击动作（内部调用 LoadDataScript("beast_combat_action")
    // 解析）。结构：verb -> { action, damage }。verb 命中动作表时填
    // action/damage 并返回 true；verb 不在表内、动作表不可读时返回 false，
    // 调用方按缺省攻击处理。
    bool get_beast_combat_action(const char* verb, std::string& action,
                                 int& damage);

    // 内部：加载 DATA 类型脚本（供 GetDataArray/GetDataMap 调用）
    int load_data_script_internal(const char* name);

    // 获取 lua_State（供绑定层使用）
    lua_State* get_state() { return m_state; }

    // 脚本根目录（用户目录）
    const char* get_script_root() { return m_script_root.c_str(); }
    // 默认脚本根目录（服务器自带）
    const char* get_default_script_root()
    {
        return m_default_script_root.c_str();
    }

    //---------------------------------------------------------
    // Lua call_out 回调机制
    //---------------------------------------------------------

    // 注册一个 Lua 延迟回调（owner 是发起 call_out 的对象，回调归属它）
    // 按名注册：先查 owner 自己的脚本表；缺名时回退到当前执行脚本（回调函数
    // 属于发起 call_out 的脚本，对象只是效果作用的目标）；两处都没有才报错
    // 并拒绝注册。返回回调 ID（作为 call_out 的 param1 传递），-1 表示失败
    // env_bound（call_out_room 专用）：绑定登记时所在环境 env_id（0 = 登记时
    // 无环境），对象一换环境由 drop_env_callouts 作废该条目
    int register_callout(CContainer* owner, int scriptRef, const char* funcName,
                         int32_t userParam1 = 0, int32_t userParam2 = 0,
                         bool env_bound = false, int32_t env_id = 0);

    // 按函数值注册：funcRef 是 LUA_REGISTRYINDEX
    // 中的函数引用（所有权移交注册表， 条目释放时
    // unref）。用于模块定义的回调挂到对象上的场景（如 yewai_grid）
    int register_callout_function(CContainer* owner, int scriptRef, int funcRef,
                                  int32_t userParam1 = 0,
                                  int32_t userParam2 = 0,
                                  bool env_bound = false, int32_t env_id = 0);

    // 执行一个 Lua 延迟回调（由 C++ 桥接函数调用）
    // ob 是回调对象，calloutId 是回调 ID
    void execute_callout(CContainer* ob, int32_t calloutId);

    // 作废绑定环境与 ob 当前环境不一致的 call_out_room 条目（C++ 心跳节点与
    // 注册表条目一并清：条目持脚本表的 registry 引用，只摘节点即泄漏）。
    // 由 CContainer::move 在 m_environment 落定后调用——环境变化只有这一条
    // 纪律路径，作废必须发生在离开那一刻：到点才校验环境处理不了「时限内
    // 离开又回来」，那样计时会被一次往返接续上。
    void drop_env_callouts(CContainer* ob);

    // 当前正在执行的 Lua 脚本引用（供 call_out 在非 Lua 对象（如玩家）
    // 上注册回调时回退使用：取正在执行的脚本的 registry 引用）
    int get_active_script_ref() { return m_active_script_ref; }
    void set_active_script_ref(int ref) { m_active_script_ref = ref; }

    // 移除指定函数名的 call_out（用于 Lua 脚本的 remove_call_out）
    // 返回移除的数量
    int remove_callout_by_func_name(CContainer* ob, const char* funcName);

    friend class CLuaScriptPathTest;

private:
    CLuaEngine();
    ~CLuaEngine();

    lua_State* m_state;
    std::string m_script_root;
    std::string m_default_script_root;  // 服务器自带默认脚本目录
    // 已加载脚本缓存：复合 key ("type_dir/bareName") -> 脚本状态
    // 复合 key 格式同 m_scriptMap，确保同名的 item/skill 脚本各自独立
    std::map<std::string, LuaScript> m_scripts;

    // 当前正在执行的脚本引用（LUA_NOREF 表示没有正在执行的 Lua 脚本）
    int m_active_script_ref;

    // Lua 回调注册表：回调 ID -> (脚本引用, Lua函数名或函数引用, 用户参数)
    struct LuaCallout {
        int scriptRef    = LUA_NOREF;
        int32_t owner_id = 0;  // 发起 call_out 的对象（object_id），remove
                               // 只删发起者自己的条目
        std::string funcName;  // 按名回调的函数名；函数值回调时为空
        int funcRef
            = LUA_NOREF;  // 函数值回调的 registry 引用，条目释放时 unref
        int32_t userParam1 = 0;
        int32_t userParam2 = 0;
        bool env_bound     = false;  // call_out_room：绑定登记时所在环境
        int32_t env_id     = 0;      // 绑定的环境 object_id（0 = 登记时无环境）
    };
    std::map<int32_t, LuaCallout> m_callouts;
    int32_t m_next_callout_id;

    // 移除一个回调注册条目；函数值条目一并 unref 其 registry 引用
    void erase_callout(int32_t calloutId);

    // 当前正在执行的 callout ID（0 表示空闲），防止 Lua 回调中 remove_call_out
    // 删除自身导致迭代器失效
    int32_t m_executing_callout_id;

    // callout 日志（通过 Logger.h 分级输出到 log/MM-DD.txt）
    static void log_callout(LogLevel level, const char* fmt, ...);

    // 根据类型获取脚本子目录
    static std::string get_script_dir(LuaScriptType type);
    // 拼接完整路径
    std::string get_script_path(const char* name, LuaScriptType type);

    // 脚本加载失败时打印调用来源：Lua 调用栈（脚本+行号+函数）
    // 与 C++ 栈帧符号。仅异常路径调用。
    void dump_caller_info(const char* what);

    // 记录脚本加载失败（负缓存条目，ref=LUA_NOREF）：同一失败重复请求
    // 只回一行短错误；文件内容变化（含从无到有）后 load_script 重试首载。
    // fp + contentHash 必须是读取之前的观测值：读取之后文件再有任何变动，
    // 下个心跳按指纹必然检出并重新触发（见 docs/design/lua-hot-reload.md §1）
    void record_script_load_failure(const std::string& compositeKey,
                                    const std::string& path, LuaScriptType type,
                                    const FileFingerprint& fp,
                                    unsigned long contentHash,
                                    const char* errorMsg);

    // 扫描脚本目录树，建立 复合key("type_dir/name") -> 完整路径 映射
    void scan_script_tree();
    // 递归扫描子目录（fromDefault 标记是否来自默认目录）
    void scan_dir(const char* dir, LuaScriptType type,
                  bool fromDefault = false);
    // 失败驱动的节流重扫：判定「脚本找不到」时调用，把启动后新增（含
    // 子目录）的文件收进扫描树。稳态没有「找不到」即零扫描；节流窗口内
    // 至多重扫一次，一次操作里连续请求多个缺席脚本不放大成扫描风暴
    void rescan_on_miss();
    // 脚本来源判定（是否默认根 = 生产基线）：扫描标记缺席时——启动后
    // 新增、扫描树尚未收录——按解析出的路径落在哪个根判定
    bool is_default_sourced(const std::string& compositeKey,
                            const std::string& path) const;
    // 脚本文件映射：复合 key ("type_dir/bareName") -> 完整路径
    // 复合 key 格式：GetScriptDir(type) + "/" + 文件名（不含 .lua）
    // 例："item/hammer"、"skill/hammer"、"npc/pub1"
    std::map<std::string, std::string> m_script_map;
    // 脚本来源标记：复合 key -> 是否来自默认目录（不参与热重载）
    std::map<std::string, bool> m_script_default_flag;
    // 上次失败驱动重扫的时刻（GetTickCount64 毫秒，0 = 尚未发生过）
    unsigned long long m_last_miss_rescan;

    // —— 共享模块依赖登记（闭包重载的反查结构）——
    // 边表只增不减：过期边最多让闭包多重跑一个消费方（无害），漏边会让
    // 消费方停在旧版本（正确性事故），宁多勿漏。
    // 加载上下文栈：压入者 = 正在执行 chunk 的实例脚本复合键，或正在
    // require 装载的模块名；空栈 = 无归属执行（根脚本等不产生边）
    std::vector<std::string> m_load_ctx;
    // 被 require 节点（模块名） -> 需要它的加载者节点集合（复合键或模块名）
    std::map<std::string, std::set<std::string>> m_required_by;
    // 节点角色：闭包反查时区分「清 package.loaded」与「重跑脚本」。
    // require 名与复合键是两套命名（点号 / 斜杠），正常不相交
    enum class LoadNodeKind { Script, Module };
    std::map<std::string, LoadNodeKind> m_node_kind;
    // 模块名 -> 文件与判变基线（心跳判变用；require 首见登记）
    struct ModuleFileState {
        std::string path;
        long long mtime            = 0;
        long long size             = 0;
        unsigned long content_hash = 0;
        bool from_default          = false;
    };
    std::map<std::string, ModuleFileState> m_module_files;

    // 从 start 模块沿反向 require 边（谁需要它）BFS：模块节点收进清缓存
    // 集合，m_scripts 在册的实例脚本节点收进重跑集合（visited 防环）
    void collect_module_closure(const std::string& start,
                                std::set<std::string>& modules,
                                std::set<std::string>& scripts);
    // 摘除模块的 require 缓存条目：registry["_LOADED"] 与 package.loaded
    // 两个读口都置 nil（正常两引用同表，真被拆开时缺一个就清不干净）
    void clear_package_loaded(const std::set<std::string>& modules);
    // 心跳的模块文件检查：判变 → 闭包重载，观测态先前进（失败不重试）。
    // announced 收录本轮已播报的 bareName：双角色文件（同名实例脚本路径
    // 已播过）不重复播报。返回重载的脚本数
    int check_module_files(const std::set<std::string>& announced);

    // 房间脚本索引：中文地名 -> 脚本名（拼音文件名，m_scripts 的 key）
    // 由 LoadRoomIndex() 扫描 lua/room/ 下的脚本并读取其 name 字段构建
    std::map<std::string, std::string> m_room_name_map;

    // 动态实例房间前缀索引：base_name 前缀 -> 共享脚本名
    // 由 load_room_index() 读取房间脚本的 prefix 字段构建
    std::map<std::string, std::string> m_room_prefix_map;

    // 动态房间名称列表（GBK 编码），由 LoadRoomIndex() 从房间脚本 name 字段构建

    std::vector<std::string> m_room_names;

public:
    // 获取房间数量（动态，替代 MAX_ROOM_NUM）
    int get_room_count() const { return (int)m_room_names.size(); }

    // 按索引获取房间名（GBK 编码，0-based）
    // 索引越界返回空字符串
    const char* get_room_name_by_index(int index) const;
};

// 供 --check-lua 语法校验模式使用的文件加载函数
// 读取 UTF-8 文件并转为 GBK（跳过 BOM）
std::string load_file_as_gbk(const char* path);
// Lua require 系统的 GBK 文件加载器（供 searcher 回调）
int gbk_file_loader(lua_State* L);

// 手动按名重载入口（wizard reload 命令调用）：实例脚本 + 共享模块闭包，
// 机制见 docs/design/lua-hot-reload.md。
// 返回是否有至少一条重载成功——供回执如实上报，不以 ref 真值代替成败
// （失败保留的旧 ref ≥0 恒为真，会把失败谎报成成功）；
// failed 回传失败条目数（保留旧版本的部分）
bool lua_reload_script(const char* name, int* failed = nullptr);

// 全局访问宏
#define g_LuaEngine CLuaEngine::instance()

// RAII 助手：在调用 Lua 脚本函数期间，记录"当前正在执行的脚本"引用。
// 脚本内 self:call_out(...) 时，若 self 不是 Lua 对象（如玩家），
// l_call_out 可回退到此引用，保证回调注册成功。
class CLuaActiveRefGuard {
public:
    explicit CLuaActiveRefGuard(int scriptRef)
    {
        m_old = g_LuaEngine->get_active_script_ref();
        if (scriptRef != LUA_NOREF)
            g_LuaEngine->set_active_script_ref(scriptRef);
    }
    ~CLuaActiveRefGuard() { g_LuaEngine->set_active_script_ref(m_old); }

private:
    int m_old;
};

// RAII 助手：标记当前正在执行的 callout ID，防止 remove_call_out 重入删除。
// ExecuteCallout 进入时设置，退出时（包括异常路径）自动清除。
class CLuaCalloutExecGuard {
public:
    CLuaCalloutExecGuard(int32_t& target, int32_t id)
        : m_target(target), m_old(target)
    {
        target = id;
    }
    ~CLuaCalloutExecGuard() { m_target = m_old; }

private:
    int32_t& m_target;
    int32_t m_old;
};

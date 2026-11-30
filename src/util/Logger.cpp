/** @file Logger.cpp @brief 分级日志系统实现 输出格式： [INFO ] (2026-08-21
 * 14:30:15) 房间 dali 重置 [ERROR] (2026-08-21 14:30:16) 缓冲越界: 用户 12345
 * 日志文件：log/M-D.txt（按日分文件，设置 run id 后为 M-D-<runid>.txt） */

#include <windows.h>

#include "Logger.h"
#include "LogMonitor.h"
#include "Encoding.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 级别名称（6 字符宽度，对齐输出）
static const char* s_level_names[] = {
    "TRACE ",  // 0
    "DEBUG ",  // 1
    "INFO  ",  // 2
    "WARN  ",  // 3
    "ERROR ",  // 4
    "FATAL "   // 5
};

// 默认日志级别
static LogLevel s_current_level = LOG_LVL_TRACE;

// 默认日志目录
static std::string s_log_path = "log";

// 本次运行的日志标识（空表示不参与文件名）
static std::string s_run_id;

// ----------------------------------------------------------------
// 公开 API
// ----------------------------------------------------------------

void logger_set_level(LogLevel level)
{
    if (level < LOG_LVL_TRACE) level = LOG_LVL_TRACE;
    if (level > LOG_LVL_FATAL) level = LOG_LVL_FATAL;
    s_current_level = level;
}

LogLevel logger_get_level() { return s_current_level; }

void logger_set_path(const char* path)
{
    s_log_path = (path && path[0]) ? path : "log";
}

const std::string& logger_get_path() { return s_log_path; }

void logger_set_run_id(const char* id) { s_run_id = (id && id[0]) ? id : ""; }

const std::string& logger_get_run_id() { return s_run_id; }

// logger_new_run_id — 生成 "yyyyMMdd-HHmmss-<进程ID>" 形式的运行标识
std::string logger_new_run_id()
{
    time_t t             = time(NULL);
    const struct tm* now = localtime(&t);

    char buf[64];
    snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d-%lu",
             now->tm_year + 1900, now->tm_mon + 1, now->tm_mday, now->tm_hour,
             now->tm_min, now->tm_sec,
             static_cast<unsigned long>(GetCurrentProcessId()));
    return buf;
}

// logger_log_file_name — run id 非空时在日期后追加 "-<runid>"
std::string logger_log_file_name(int month, int day)
{
    std::string fname
        = s_log_path + '/' + std::to_string(month) + '-' + std::to_string(day);
    if (!s_run_id.empty()) fname += '-' + s_run_id;
    return fname + ".txt";
}

// logger_level_from_str — 将字符串转换为 LogLevel 枚举
// 支持大小写不敏感，无法识别时返回 LOG_LVL_TRACE
LogLevel logger_level_from_str(const char* str)
{
    if (!str || !str[0]) return LOG_LVL_TRACE;

    if (_stricmp(str, "trace") == 0) return LOG_LVL_TRACE;
    if (_stricmp(str, "debug") == 0) return LOG_LVL_DEBUG;
    if (_stricmp(str, "info") == 0) return LOG_LVL_INFO;
    if (_stricmp(str, "warn") == 0) return LOG_LVL_WARN;
    if (_stricmp(str, "error") == 0) return LOG_LVL_ERROR;
    if (_stricmp(str, "fatal") == 0) return LOG_LVL_FATAL;

    return LOG_LVL_TRACE;
}

// ----------------------------------------------------------------
// log_message — 核心日志函数
// ----------------------------------------------------------------
// 1. 先落 [LEVEL] 前缀与时间戳，再从偏移处追加格式化后的用户消息
// 2. 写入 <log_path>/M-D[-<runid>].txt
// ----------------------------------------------------------------

// 单条消息段的字符上限：与行缓冲一起定下换行与截断口径
constexpr size_t LOG_MSG_CAPACITY = 8191;

// 构造行首前缀 "[LEVEL] (YYYY-MM-DD HH:MM:SS) "，返回其字节数；
// 前缀放不进缓冲时返回 0，调用方据此放弃这一行
static int log_line_prefix(char* line, size_t cap, LogLevel level,
                           const struct tm* now)
{
    const char* level_name = (level >= 0 && level <= LOG_LVL_FATAL)
                                 ? s_level_names[level]
                                 : "???    ";
    int n = snprintf(line, cap, "[%s] (%04d-%02d-%02d %02d:%02d:%02d) ",
                     level_name, now->tm_year + 1900, now->tm_mon + 1,
                     now->tm_mday, now->tm_hour, now->tm_min, now->tm_sec);
    if (n <= 0 || static_cast<size_t>(n) >= cap) return 0;
    return n;
}

// 从 prefix_len 处追加格式化后的用户消息并补换行：消息段上限为换行与结尾
// NUL 留位，消息超长时按上限截断，换行仍落在缓冲内
static void log_append_message(char* line, size_t cap, int prefix_len,
                               _Printf_format_string_ const char* fmt,
                               va_list ap)
{
    size_t room = cap - static_cast<size_t>(prefix_len);
    if (room < 2) return;
    size_t msg_cap = room - 1;
    if (msg_cap > LOG_MSG_CAPACITY) msg_cap = LOG_MSG_CAPACITY;

    int msg_len = vsnprintf(line + prefix_len, msg_cap + 1, fmt, ap);
    if (msg_len < 0) msg_len = 0;

    size_t written = (static_cast<size_t>(msg_len) > msg_cap)
                         ? msg_cap
                         : static_cast<size_t>(msg_len);
    size_t end     = static_cast<size_t>(prefix_len) + written;
    if (end + 1 >= cap) return;  // 换行放不下：vsnprintf 已在缓冲尾留 NUL
    line[end]     = '\n';
    line[end + 1] = '\0';
}

void log_message(LogLevel level, _Printf_format_string_ const char* fmt, ...)
{
    // 级别过滤（INFO 及以下的宏直接调用此函数，需在此兜底）
    if (level < s_current_level) return;

    // ---- 1. 构造完整日志行 ----
    //  目标格式：[LEVEL ] (YYYY-MM-DD HH:MM:SS) <message>\n
    //  前缀与消息共用一个缓冲、依次写入，不为消息另开第二块缓冲
    char line[8384];

    // 获取当前时间
    time_t t             = time(NULL);
    const struct tm* now = localtime(&t);

    int prefix_len = log_line_prefix(line, sizeof(line), level, now);
    if (prefix_len <= 0) return;

    // ---- 2. 从偏移处追加用户消息 ----
    va_list ap;
    va_start(ap, fmt);
    log_append_message(line, sizeof(line), prefix_len, fmt, ap);
    va_end(ap);

    // ---- 3. 写入日志文件 ----
    // 文件名：<log_path>/M-D[-<runid>].txt
    // 确保日志目录存在，不存在则创建
    CreateDirectoryA(s_log_path.c_str(), NULL);

    std::string fname = logger_log_file_name(now->tm_mon + 1, now->tm_mday);

    // 将 GBK 日志内容转为 UTF-8 输出（纯 ASCII 行 GbkToUtf8 会原样返回）
    std::string utf8_line = gbk_to_utf8(line);
    const char* out_line  = !utf8_line.empty() ? utf8_line.c_str() : line;

    FILE* fp = fopen(fname.c_str(), "at");
    if (fp) {
        fputs(out_line, fp);
        fclose(fp);
    }

    // 同步交给日志监控（未启用时是一次布尔判断的空操作）：该行先写
    // 环形缓冲、达阈值再置触发标志，监控消费的是缓冲快照而非单行
    log_monitor_on_line(level, out_line);
}

//---------------------------------------------------------
// [LuaBind] 级别感知的日志绑定：log(level, fmt, ...)，
// level 取级别名（trace/debug/info/warn/error/fatal），
// fmt 及其后实参按 string.format 语义组合
//---------------------------------------------------------
#include "LuaBindIncludes.h"  // NOLINT (needed for scattered binds)

// 级别名 → 级别序号（与 LogLevel 枚举同序）；未登记的名字返回 -1
static int log_level_from_name(const char* name)
{
    static const char* kNames[]
        = {"trace", "debug", "info", "warn", "error", "fatal"};
    const int count = (int)(sizeof(kNames) / sizeof(kNames[0]));
    for (int i = 0; i < count; i++) {
        if (_stricmp(name, kNames[i]) == 0) return i;
    }
    return -1;
}

// log(level, fmt, ...) - 按级别写日志，无返回值；级别名/格式串缺席报错
int l_log(lua_State* L)
{
    const char* level_name = luaL_checkstring(L, 1);
    int level              = log_level_from_name(level_name);
    if (level < 0) return luaL_error(L, "unknown log level: %s", level_name);

    int n = lua_gettop(L);
    if (n > 2) {
        // string.format(fmt, ...)：走 pcall 而非 call——格式参数不匹配时
        // lua_call 会 longjmp 直接跳到外层 pcall，把中间的 C++ 帧一并跨过；
        // 格式化失败必须留在本层记错并正常返回，日志调用不打断脚本
        lua_getglobal(L, "string");
        lua_getfield(L, -1, "format");
        lua_pushvalue(L, 2);
        for (int i = 3; i <= n; i++) lua_pushvalue(L, i);
        if (lua_pcall(L, n - 1, 1, 0) != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            LOG_ERROR("log: string.format failed: %s", err ? err : "?");
            lua_pop(L, 2);  // 错误消息 + string 表
            return 0;
        }
        const char* fmt = lua_tostring(L, -1);
        log_message((LogLevel)level, "%s", fmt ? fmt : "");
        lua_pop(L, 2);
    }
    else {
        const char* fmt = luaL_checkstring(L, 2);
        log_message((LogLevel)level, "%s", fmt);
    }
    return 0;
}

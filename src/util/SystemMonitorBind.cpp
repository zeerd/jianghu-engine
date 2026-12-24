/**
 * @file SystemMonitorBind.cpp
 * @brief Lua 绑定 system_stats(span)：返回最近跨度的 30 个时间桶。
 */

#include "SystemMonitor.h"

#include "LuaBindIncludes.h"

#include <vector>

namespace {

void push_system_bucket(lua_State* L, const SystemBucket& bucket)
{
    lua_createtable(L, 0, 9);
    lua_pushinteger(L, static_cast<lua_Integer>(bucket.start_ts));
    lua_setfield(L, -2, "start_time");
    lua_pushnumber(L, bucket.cpu_percent);
    lua_setfield(L, -2, "cpu_pct");
    lua_pushnumber(L, bucket.mem_bytes);
    lua_setfield(L, -2, "mem_bytes");
    lua_pushnumber(L, bucket.private_bytes);
    lua_setfield(L, -2, "priv_bytes");
    lua_pushnumber(L, bucket.sent_bps);
    lua_setfield(L, -2, "sent_bps");
    lua_pushnumber(L, bucket.recv_bps);
    lua_setfield(L, -2, "recv_bps");
    lua_pushinteger(L, static_cast<lua_Integer>(bucket.sent_bytes));
    lua_setfield(L, -2, "sent_bytes");
    lua_pushinteger(L, static_cast<lua_Integer>(bucket.recv_bytes));
    lua_setfield(L, -2, "recv_bytes");
    lua_pushinteger(L, static_cast<lua_Integer>(bucket.n));
    lua_setfield(L, -2, "n");
}

}  // namespace

// system_stats(span) -> table：span 取 "1h" / "12h" / "24h"，
// 返回按时间从早到晚排列的 30 个桶，每桶字段见 docs/design/system-monitor.md
int l_system_stats(lua_State* L)
{
    const char* span       = luaL_checkstring(L, 1);
    const int64_t span_sec = parse_system_span(span);
    if (span_sec < 0) {
        return luaL_error(L, "system_stats: span must be 1h, 12h or 24h");
    }

    const std::vector<SystemBucket> buckets
        = system_monitor().query(static_cast<int>(span_sec));
    lua_createtable(L, static_cast<int>(buckets.size()), 0);
    for (size_t i = 0; i < buckets.size(); i++) {
        push_system_bucket(L, buckets[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

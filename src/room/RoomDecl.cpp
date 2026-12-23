/** @file RoomDecl.cpp @brief implementation of room script declaration keys. */

#include <lua.hpp>

#include <string>

#include "Global.h"
#include "LuaBind.h"
#include "Npc.h"
#include "Room.h"

namespace {

// 条目缺 name 时的缺省载体：只给 setup 的纯捏人条目复用 blank_npc 空白模板
constexpr const char* DEFAULT_NPC_NAME = "blank_npc";

// npc 条目的摆放参数（与 self:add_object("npc", …) 的 opts 表同键）
struct NpcOpt {
    int32_t bx = 0;
    int32_t by = 0;
    int32_t ex = 0;
    int32_t ey = 0;
    int dir    = 0;
    int active = 0;
    int ival   = 0;
};

// 记一条被跳过的畸形声明：日志定位到脚本、声明键与条目序号
void log_bad_decl(const char* script_name, const char* key, int seq,
                  const char* why)
{
    LOG_WARN("room decl [%s] %s #%d skipped: %s",
             script_name ? script_name : "", key, seq, why);
}

// 读表的整型字段（缺键/非数字取 0）；idx 为绝对索引
int table_int_field(lua_State* L, int idx, const char* key)
{
    int v = 0;
    lua_getfield(L, idx, key);
    if (lua_isnumber(L, -1)) v = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    return v;
}

// 读条目 name：缺席取缺省载体；返回非空串即畸形原因
const char* read_entry_name(lua_State* L, int entry, std::string& out)
{
    const char* why = nullptr;
    lua_getfield(L, entry, "name");
    if (lua_isnil(L, -1)) {
        out = DEFAULT_NPC_NAME;
    }
    else if (lua_type(L, -1) == LUA_TSTRING) {
        out.assign(lua_tostring(L, -1));
        if (out.empty()) why = "empty name";
    }
    else {
        why = "name not a string";
    }
    lua_pop(L, 1);
    return why;
}

// 读条目 opts 摆放表（缺表按全 0，非表视为畸形）
const char* read_entry_opts(lua_State* L, int entry, NpcOpt& out)
{
    const char* why = nullptr;
    lua_getfield(L, entry, "opts");
    if (lua_istable(L, -1)) {
        const int opts = lua_absindex(L, -1);
        out.bx         = table_int_field(L, opts, "x");
        out.by         = table_int_field(L, opts, "y");
        out.ex         = table_int_field(L, opts, "ex");
        out.ey         = table_int_field(L, opts, "ey");
        out.dir        = table_int_field(L, opts, "dir");
        out.active     = table_int_field(L, opts, "active");
        out.ival       = table_int_field(L, opts, "interval");
    }
    else if (!lua_isnil(L, -1)) {
        why = "opts not a table";
    }
    lua_pop(L, 1);
    return why;
}

// 读条目 setup 回调：缺席为无，非函数视为畸形
const char* read_entry_setup(lua_State* L, int entry, bool& has_setup)
{
    const char* why = nullptr;
    lua_getfield(L, entry, "setup");
    if (lua_isnil(L, -1)) {
        has_setup = false;
    }
    else if (lua_isfunction(L, -1)) {
        has_setup = true;
    }
    else {
        why = "setup not a function";
    }
    lua_pop(L, 1);
    return why;
}

// npc 条目：裸串直接加载；表条目 = name（缺省载体）+ opts 摆放 + setup
// 二次捏人。畸形条目跳过，其余条目照常。
void add_npc_entry(lua_State* L, CRoom* room, const char* script_name, int seq)
{
    // 栈顶: [entry]
    std::string name;
    NpcOpt opt;
    bool has_setup  = false;
    const char* why = nullptr;
    int entry       = 0;  // 表条目的绝对索引（裸串条目为 0）

    if (lua_type(L, -1) == LUA_TSTRING) {
        name.assign(lua_tostring(L, -1));
        if (name.empty()) why = "empty name";
    }
    else if (lua_istable(L, -1)) {
        entry = lua_absindex(L, -1);
        why   = read_entry_name(L, entry, name);
        if (!why) why = read_entry_opts(L, entry, opt);
        if (!why) why = read_entry_setup(L, entry, has_setup);
    }
    else {
        why = "entry not a string or table";
    }

    if (why) {
        log_bad_decl(script_name, "npcs", seq, why);
        return;
    }

    CNpc* npc = room->add_npc(name.c_str(), opt.bx, opt.by, opt.ex, opt.ey,
                              opt.dir, opt.active, opt.ival);
    if (!has_setup) return;

    // setup(self)：self 为刚建好的 NPC，二次捏人写它自己的属性
    lua_getfield(L, entry, "setup");
    lua_bind_push_object(L, npc);
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        LOG_ERROR("room decl [%s] npcs #%d setup failed: %s",
                  script_name ? script_name : "", seq, msg ? msg : "");
        lua_pop(L, 1);
    }
}

// door 条目 = self:add_object("door", 门id, 目标房[, 回程门[, 方向]])：
// 四元组后两参可缺省（缺省空串）。畸形条目跳过。
void add_door_entry(lua_State* L, CRoom* room, const char* script_name, int seq)
{
    // 栈顶: [entry]
    std::string part[4];
    const char* why = nullptr;

    if (!lua_istable(L, -1)) {
        why = "entry not a table";
    }
    else {
        const int n = (int)lua_rawlen(L, -1);
        if (n < 2 || n > 4) {
            why = "entry needs 2..4 strings";
        }
        for (int i = 0; i < n && !why; ++i) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_type(L, -1) == LUA_TSTRING)
                part[i].assign(lua_tostring(L, -1));
            else
                why = "field not a string";
            lua_pop(L, 1);
        }
        if (!why && part[0].empty()) why = "empty door id";
        if (!why && part[1].empty()) why = "empty next room";
    }

    if (why) {
        log_bad_decl(script_name, "doors", seq, why);
        return;
    }

    room->add_door(part[0].c_str(), part[1].c_str(), part[2].c_str(),
                   part[3].c_str());
}

// 取声明键列表入栈（栈: [table] -> [table][list]）：缺键返回 0 且不入栈，
// 非表记日志后返回 0 且不入栈，是表返回 1
int push_decl_list(lua_State* L, const char* script_name, const char* key)
{
    lua_getfield(L, -1, key);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return 0;
    }
    if (!lua_istable(L, -1)) {
        log_bad_decl(script_name, key, 0, "decl key not a list");
        lua_pop(L, 1);
        return 0;
    }
    return 1;
}

// 遍历已在栈上的声明列表（栈: [table][list]），逐条交给 entry 处理
void expand_decl_list(lua_State* L, CRoom* room, const char* script_name,
                      void (*entry)(lua_State*, CRoom*, const char*, int))
{
    const int n = (int)lua_rawlen(L, -1);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        entry(L, room, script_name, i);
        lua_pop(L, 1);
    }
}

// 遍历声明列表（栈: [table]），取键交 entry 处理；缺键或非表即返回
void consume_decl_list(lua_State* L, CRoom* room, const char* script_name,
                       const char* key,
                       void (*entry)(lua_State*, CRoom*, const char*, int))
{
    if (!push_decl_list(L, script_name, key)) return;
    expand_decl_list(L, room, script_name, entry);
    lua_pop(L, 1);
}

}  // namespace

void consume_room_decl(lua_State* L, CRoom* room, const char* script_name)
{
    if (!L || !room) return;

    const int top = lua_gettop(L);
    consume_decl_list(L, room, script_name, "npcs", add_npc_entry);
    consume_decl_list(L, room, script_name, "doors", add_door_entry);
    lua_settop(L, top);  // 契约：进出栈深不变
}

void rebuild_room_doors(lua_State* L, CRoom* room, const char* script_name)
{
    if (!L || !room) return;

    const int top = lua_gettop(L);
    // 声明即出口全集：先清后建；缺键/非表一律不动现有出口
    if (push_decl_list(L, script_name, "doors")) {
        room->remove_all_doors();
        expand_decl_list(L, room, script_name, add_door_entry);
        lua_pop(L, 1);
    }
    lua_settop(L, top);  // 契约：进出栈深不变
}

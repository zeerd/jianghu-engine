/** @file LuaBindGlue.cpp @brief cross-class Lua glue (call_out, base_*,
 * item-list iterator). These bind functions dispatch over many Lua template
 * classes, so they are not tied to one game module cpp. */

#include "LuaBindIncludes.h"
#include "IniParser.h"
#include "ServerConfig.h"
#include "../net/RegisterHall.h"
#include "LoginAuth.h"   // is_user / is_wizard（谓词的引擎侧实现）
#include "GameObject.h"  // is_living
#include "ItemMgr.h"     // g_item_mgr：item/fb 装载与物品查找
#include "NpcMgr.h"      // load_npc / find_npc
#include "RoomMgr.h"     // load_room
#include "SkillMgr.h"    // load_skill
#include "UserMgr.h"     // find_player

#include <new>     // ListIterState 的 placement new
#include <vector>  // ListIterState 的指针快照

// iter_items 迭代器状态 userdata 的元表名（挂 __gc 析构快照）
static const char kListIterMeta[] = "jianghu_item_list_iter";

// is(ob, KIND) -> boolean - 对象谓词合一：KIND 取 user/wizard/living/
// character；缺 KIND 或未登记的 KIND 报错，非对象一律返回 false。
// 恒返回布尔：Query 类接口吐的是整数 0/1，Lua 里 0 为真，不可互换。
int l_is(lua_State* L)
{
    const char* kind = luaL_checkstring(L, 2);
    if (strcmp(kind, "user") != 0 && strcmp(kind, "wizard") != 0
        && strcmp(kind, "living") != 0 && strcmp(kind, "character") != 0)
        return luaL_error(L, "unknown is kind: %s", kind);

    CMainObject* obj = NULL;
    if (lua_isuserdata(L, 1)) obj = get_object(L, 1);

    bool result = false;
    if (obj) {
        if (strcmp(kind, "user") == 0) {
            result = is_user(dynamic_cast<CContainer*>(obj)) != 0;
        }
        else if (strcmp(kind, "wizard") == 0) {
            CChar* ch = dynamic_cast<CChar*>(obj);
            result    = ch && is_wizard(ch);
        }
        else if (strcmp(kind, "living") == 0) {
            CContainer* c = dynamic_cast<CContainer*>(obj);
            result        = c && is_living(c) != 0;
        }
        else {
            CContainer* c = dynamic_cast<CContainer*>(obj);
            result        = c && c->is_character();
        }
    }
    lua_pushboolean(L, result);
    return 1;
}

// load(kind, name[, flag]) -> object|nil - 按类别装载资源，KIND 取
// room/item/npc/skill/fb；各类别各有一张独立的装载注册表（房间表、
// 物品原型表、NPC 原型表、技能表、副本表），这里只是分派口。
// fb 的第三参是副本标志，其余类别不读第三参；未登记 KIND 报错。
int l_load(lua_State* L)
{
    const char* kind = luaL_checkstring(L, 1);
    if (strcmp(kind, "room") != 0 && strcmp(kind, "item") != 0
        && strcmp(kind, "npc") != 0 && strcmp(kind, "skill") != 0
        && strcmp(kind, "fb") != 0)
        return luaL_error(L, "unknown load kind: %s", kind);

    const char* name = luaL_checkstring(L, 2);
    if (strcmp(kind, "room") == 0) {
        lua_bind_push_object(L, load_room(name));
    }
    else if (strcmp(kind, "item") == 0) {
        lua_bind_push_object(L, g_item_mgr->load_item(name));
    }
    else if (strcmp(kind, "npc") == 0) {
        lua_bind_push_object(L, load_npc(name));
    }
    else if (strcmp(kind, "skill") == 0) {
        lua_bind_push_object(L, load_skill(name));
    }
    else {
        int flag = (int)luaL_optinteger(L, 3, 0);
        lua_bind_push_object(L, g_item_mgr->load_fb(name, flag));
    }
    return 1;
}

// find(kind, id[, flag]) -> object|nil - 按 id 查找已装载对象，KIND 取
// object/npc/player/item（收数值 object_id，object 的 flag=1 只查
// NPC/玩家）与 online（收账号 id 字符串）。查找只走各注册表，不触发装载。
int l_find(lua_State* L)
{
    const char* kind = luaL_checkstring(L, 1);
    if (strcmp(kind, "online") == 0) {
        lua_bind_push_object(L, find_online(luaL_checkstring(L, 2)));
        return 1;
    }
    if (strcmp(kind, "object") != 0 && strcmp(kind, "npc") != 0
        && strcmp(kind, "player") != 0 && strcmp(kind, "item") != 0)
        return luaL_error(L, "unknown find kind: %s", kind);

    int32_t id = (int32_t)luaL_checkinteger(L, 2);
    if (strcmp(kind, "object") == 0) {
        int flag = (int)luaL_optinteger(L, 3, 0);
        lua_bind_push_object(L, find_object(id, flag));
    }
    else if (strcmp(kind, "npc") == 0) {
        lua_bind_push_object(L, find_npc(id));
    }
    else if (strcmp(kind, "player") == 0) {
        lua_bind_push_object(L, find_player(id));
    }
    else {
        lua_bind_push_object(L, g_item_mgr->find_item(id));
    }
    return 1;
}

// 迭代器内部状态结构

// enter_register_hall(me) - move the player into the register hall
// (same entry as guest login; see net/RegisterHall.cpp)
int l_enter_register_hall(lua_State* L)
{
    CChar* me = dynamic_cast<CChar*>(get_object(L, 1));
    if (!me) return 0;
    enter_register_hall(me);
    return 0;
}

typedef DTItemList::iterator ListIterType;

// 迭代器内部状态结构
//
// **必须存快照，不能持有活容器**：get_item_list() 返回的就是容器的活列表
// （ContainerItem.cpp:22 直接 return &m_item_list），而遍历体里最常见的动作
// ——fight_ob / receive_damage 让对象离场、DESTRUCT_OB 摘除节点——都会就地
// 改写它。持活迭代器时，被删节点会让 `pos == end()` 再也追不上，for-in 变成
// 死循环；容器若在遍历途中被整体销毁，pos 更会指向已释放内存。
// C++ 侧所有同类遍历一律先 copy_list 取副本（Container.h:20），Lua 这条
// 通路漏了同一道防护。症状见 tests 里摄心术（do_roar 遍历房间物件时
// fight_ob 触发改写）刷出上百万行私聊的那轮。
struct ListIterState {
    std::vector<CContainer*> items;  // 起遍历那一刻的指针快照
    size_t idx = 0;
};

// 闭包被 GC 时析构状态（placement new 出来的对象必须显式析构）
int l_iter_items_gc(lua_State* L)
{
    ListIterState* st = static_cast<ListIterState*>(lua_touserdata(L, 1));
    if (st) st->~ListIterState();
    return 0;
}

// 迭代器闭包：每次 for-in 循环调用一次
// 返回快照里的下一个对象，取完返回 nil

int l_iter_items_next(lua_State* L)

{
    // upvalue index 1 = ListIterState*

    ListIterState* st
        = static_cast<ListIterState*>(lua_touserdata(L, lua_upvalueindex(1)));

    if (!st || st->idx >= st->items.size()) {
        lua_pushnil(L);

        return 1;
    }

    CContainer* item = st->items[st->idx++];

    lua_bind_push_object(L, item);

    return 1;
}

// iter_items(list) -> next_func

// 接受 jianghu_item_list userdata，返回一个闭包作为 for-in 迭代器。
// 快照语义与 C++ 侧 copy_list 一致：遍历期间容器的增删不参与本轮。

int l_iter_items(lua_State* L)

{
    DTItemList** ud
        = static_cast<DTItemList**>(luaL_checkudata(L, 1, "jianghu_item_list"));

    if (!ud || !*ud) {
        // 列表为空，返回 nil（for-in 不执行循环体）

        return 0;
    }

    // 状态 userdata 挂 __gc：闭包被回收时顺带析构快照
    if (luaL_newmetatable(L, kListIterMeta)) {
        lua_pushcfunction(L, l_iter_items_gc);
        lua_setfield(L, -2, "__gc");
    }

    ListIterState* st = static_cast<ListIterState*>(
        lua_newuserdata(L, sizeof(ListIterState)));
    new (st) ListIterState();

    lua_insert(L, -2);        // 元表挪到状态之上
    lua_setmetatable(L, -2);  // 弹出元表，状态带上它

    st->items.assign((*ud)->begin(), (*ud)->end());

    // 返回闭包，捕获 st 作为唯一 upvalue（pushcclosure 会把 st 弹出）
    lua_pushcclosure(L, l_iter_items_next, 1);

    return 1;
}

static void lua_callout_bridge(CContainer* ob, int32_t param1, int32_t param2)

{
    if (!ob) {
        LOG_WARN("[Callout] Bridge: ob is NULL, id=%ld, skip", param1);

        return;
    }

    // param1 是回调 ID，param2 不使用（用户参数已存储在注册表中）

    g_LuaEngine->execute_callout(ob, param1);
}

// 从对象反查其 Lua 脚本引用（各类 Lua 对象）

static int resolve_script_ref(CMainObject* obj)

{
    if (!obj) return LUA_NOREF;

    // 技能

    CLuaSkill* skill = dynamic_cast<CLuaSkill*>(obj);

    if (skill) return skill->get_script_ref();

    // NPC（各基类模板实例）

    CLuaNpc* npc = dynamic_cast<CLuaNpc*>(obj);

    if (npc) return npc->get_script_ref();

    // 房间

    CLuaRoom* room = dynamic_cast<CLuaRoom*>(obj);

    if (room) return room->get_script_ref();

    CLuaFBRoom* fbrooom = dynamic_cast<CLuaFBRoom*>(obj);

    if (fbrooom) return fbrooom->get_script_ref();

    CLuaFB* fb = dynamic_cast<CLuaFB*>(obj);

    if (fb) return fb->get_script_ref();

    // 物品（各基类模板实例）

    CLuaItem* item = dynamic_cast<CLuaItem*>(obj);

    if (item) return item->get_script_ref();

    CLuaEquip* equip = dynamic_cast<CLuaEquip*>(obj);

    if (equip) return equip->get_script_ref();

    return LUA_NOREF;
}

// self:script_table() —— 还原对象自己的脚本表。
// 脚本运行时需要回到自己的表：基类模块按名派发子类覆盖项（food_base 的
// finish_eat 钩子），而 self 是引擎压入的 userdata，表字段在它上面取不到，
// 只能由引擎按 registry 引用还原。对象没有脚本时返回 nil。

int l_script_table(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);
    int ref          = obj ? resolve_script_ref(obj) : LUA_NOREF;
    if (ref == LUA_NOREF) {
        lua_pushnil(L);
        return 1;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    return 1;
}

// call_out 家族共用的注册实现。env_bound = true（call_out_room）时把登记时
// 所在环境绑进条目，对象一换环境回调即作废（CLuaEngine::drop_env_callouts）
static int call_out_impl(lua_State* L, bool env_bound)
{
    CMainObject* obj = get_object(L, 1);

    if (!obj) {
        lua_pushinteger(L, 0);
        return 1;
    }

    CContainer* c = dynamic_cast<CContainer*>(obj);

    if (!c) {
        lua_pushinteger(L, 0);
        return 1;
    }

    bool is_func_value   = lua_isfunction(L, 2);
    const char* funcName = is_func_value ? nullptr : luaL_checkstring(L, 2);

    time_t delay = (time_t)luaL_checkinteger(L, 3);

    int32_t param1 = (int32_t)luaL_optinteger(L, 4, 0);

    int32_t param2 = (int32_t)luaL_optinteger(L, 5, 0);

    // 获取脚本引用（从 self 反查）

    int scriptRef = resolve_script_ref(obj);

    if (scriptRef == LUA_NOREF) {
        // self 不是 Lua 对象（如玩家）：回退到当前正在执行的脚本

        scriptRef = g_LuaEngine->get_active_script_ref();
    }

    if (scriptRef == LUA_NOREF) {
        lua_pushinteger(L, 0);
        return 1;
    }

    // 绑定的环境：登记时所在容器（object_id，无环境记 0）
    const int32_t env_id = c->environment() ? c->environment()->object_id() : 0;

    int calloutId;

    if (is_func_value) {
        // 函数值：复制一份入 registry，所有权移交注册表
        lua_pushvalue(L, 2);
        int funcRef = luaL_ref(L, LUA_REGISTRYINDEX);
        calloutId   = g_LuaEngine->register_callout_function(
            c, scriptRef, funcRef, param1, param2, env_bound, env_id);
        if (calloutId < 0) {
            luaL_unref(L, LUA_REGISTRYINDEX, funcRef);
            lua_pushinteger(L, 0);
            return 1;
        }
    }
    else {
        // 注册回调（存储用户参数），归属发起 call_out 的对象

        calloutId = g_LuaEngine->register_callout(
            c, scriptRef, funcName, param1, param2, env_bound, env_id);

        if (calloutId < 0) {
            lua_pushinteger(L, 0);
            return 1;
        }
    }

    // 调用 call_out，pFunc 是桥接函数，param1 是回调 ID

    c->call_out(lua_callout_bridge, delay, calloutId, 0);

    lua_pushinteger(L, calloutId);

    return 1;
}

// self:call_out(func, delay, param1, param2)
// func 可以是函数名（先在 owner 自己的脚本表中按名查找、缺名时回退到当前
// 执行脚本，注册期校验存在性），也可以是函数值（模块定义的回调直接传函数，
// registry 引用由注册表持有）
// 返回回调 ID（成功）或 0（失败）
int l_call_out(lua_State* L) { return call_out_impl(L, false); }

// self:call_out_room(func, delay, param1, param2)
// 逗留房间的延迟回调：登记时把当前环境绑进条目，对象一离开（环境变化，走
// CContainer::move）即作废——C++ 心跳节点与 Lua 注册表条目一并清除。
// 用于「在房间逗留足够时间才触发」的事件：时间未到就离开，这次触发作废；
// 重新进入房间不会接续旧计时，要由进入方重新注册。
int l_call_out_room(lua_State* L) { return call_out_impl(L, true); }

// self:remove_call_out(funcName)

// 移除指定函数名的 call_out

int l_remove_call_out(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    CContainer* c = dynamic_cast<CContainer*>(obj);

    if (!c) return 0;

    const char* funcName = luaL_checkstring(L, 2);

    // 调用 LuaEngine 的移除方法

    int removed = g_LuaEngine->remove_callout_by_func_name(c, funcName);

    lua_pushinteger(L, removed);

    return 1;
}

// self:call_out_combat(funcName, delay, param1, param2)

// 战斗场景延迟回调（等价 C++ 的 ob->call_out_combat(pFunc, delay, p1, p2)）

// 回调签名：function(self, param1, param2)

int l_call_out_combat(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) {
        lua_pushinteger(L, 0);
        return 1;
    }

    CContainer* c = dynamic_cast<CContainer*>(obj);

    if (!c) {
        lua_pushinteger(L, 0);
        return 1;
    }

    const char* funcName = luaL_checkstring(L, 2);

    time_t delay = (time_t)luaL_checkinteger(L, 3);

    int32_t param1 = (int32_t)luaL_optinteger(L, 4, 0);

    int32_t param2 = (int32_t)luaL_optinteger(L, 5, 0);

    // delay=0 的哨兵只在「角色离开战斗房」时被触发（CFightRoom::do_leave_team
    // → evaluate_call_out_combat），心跳永不走表（CContainer::heart_beat 对
    // type=1 且 delay==0 直接跳过）。脱战注册会一直挂到下一次打完一架才触发，
    // 此后再不动手则永不触发——回调与它要解除的状态一起挂到对象销毁，
    // 故在注册入口拒绝：延迟语义是「等这场战斗结束」，前提是此刻已在战斗中。
    if (delay == 0 && c->query_temp("fight/is_fighting") == 0) {
        LOG_ERROR(
            "[Callout] call_out_combat delay=0 out of combat, "
            "ob=%s(%ld) reject",
            c->name(1), c->object_id());
        lua_pushinteger(L, 0);
        return 1;
    }

    int scriptRef = resolve_script_ref(obj);

    if (scriptRef == LUA_NOREF) {
        scriptRef = g_LuaEngine->get_active_script_ref();
    }

    if (scriptRef == LUA_NOREF) {
        lua_pushinteger(L, 0);
        return 1;
    }

    int calloutId

        = g_LuaEngine->register_callout(c, scriptRef, funcName, param1, param2);

    if (calloutId < 0) {
        lua_pushinteger(L, 0);
        return 1;
    }

    c->call_out_combat(lua_callout_bridge, delay, calloutId, 0);

    lua_pushinteger(L, calloutId);

    return 1;
}

// self:base_handle_action(comm, me, arg) - 调用基类 3 参 handle_action

// 注意：必须用 dynamic_cast + 非虚成员调用，避免 CContainer* 虚调用

// 回到 CLuaNpcT<T>::handle_action 造成 C↔Lua 无限递归（C stack overflow）

int l_base_handle_action(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    const char* comm = luaL_checkstring(L, 2);

    CMainObject* meObj = get_object(L, 3);

    CChar* me = meObj ? dynamic_cast<CChar*>(meObj) : NULL;

    if (!me) return 0;

    const char* arg = luaL_optstring(L, 4, "");

    // 与 l_base_do_talk 同构：按 CLuaNpcT 各具体类型逐一非虚调用基类
    // handle_action（银行/普通 NPC 的脚本里 base_handle_action 同样需要
    // 覆盖到）
    if (CLuaVendor* n = dynamic_cast<CLuaVendor*>(obj)) {
        lua_pushinteger(L, n->base_handle_action(const_cast<char*>(comm), me,
                                                 const_cast<char*>(arg)));
        return 1;
    }

    if (CLuaBankOwner* n = dynamic_cast<CLuaBankOwner*>(obj)) {
        lua_pushinteger(L, n->base_handle_action(const_cast<char*>(comm), me,
                                                 const_cast<char*>(arg)));
        return 1;
    }

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        lua_pushinteger(L, n->base_handle_action(const_cast<char*>(comm), me,
                                                 const_cast<char*>(arg)));
        return 1;
    }

    lua_pushinteger(L, 0);

    return 1;
}

// self:base_do_talk(me, ask) - 调用基类 do_talk

// 与 l_base_handle_action 同理：dynamic_cast 到每个 CLuaNpcT 具体类型后

// 非虚调用 base_do_talk，避免虚调用回到 CLuaNpcT<T>::do_talk 造成 C↔Lua 递归。

int l_base_do_talk(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    CChar* me = dynamic_cast<CChar*>(get_object(L, 2));

    const char* ask = luaL_optstring(L, 3, "");

    if (CLuaVendor* n = dynamic_cast<CLuaVendor*>(obj)) {
        lua_pushinteger(L, n->base_do_talk(me, const_cast<char*>(ask)));

        return 1;
    }

    if (CLuaBankOwner* n = dynamic_cast<CLuaBankOwner*>(obj)) {
        lua_pushinteger(L, n->base_do_talk(me, const_cast<char*>(ask)));

        return 1;
    }

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        lua_pushinteger(L, n->base_do_talk(me, const_cast<char*>(ask)));

        return 1;
    }

    lua_pushinteger(L, 0);

    return 1;
}

// self:base_query(attr) - 调用基类属性查询
// 与 l_base_do_talk 同理：dynamic_cast 到每个 CLuaNpcT 具体类型后
// 非虚调用 base_query，供脚本子类在其 query 尾部做基类回退。

int l_base_query(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    int attr = (int)luaL_checkinteger(L, 2);

    if (CLuaVendor* n = dynamic_cast<CLuaVendor*>(obj)) {
        lua_pushinteger(L, n->base_query(attr));

        return 1;
    }

    if (CLuaBankOwner* n = dynamic_cast<CLuaBankOwner*>(obj)) {
        lua_pushinteger(L, n->base_query(attr));

        return 1;
    }

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        lua_pushinteger(L, n->base_query(attr));

        return 1;
    }

    lua_pushinteger(L, 0);

    return 1;
}

// self:base_handle_action4(comm, me, arg, tar) - 调用基类 4 参 handle_action

// NPC（CLuaNpcT）与房间（CLuaRoomT）脚本接管 handle_action 后均可调用

int l_base_handle_action4(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    const char* comm = luaL_checkstring(L, 2);

    CMainObject* meObj = get_object(L, 3);

    CChar* me = meObj ? dynamic_cast<CChar*>(meObj) : NULL;

    if (!me) return 0;

    const char* arg = luaL_optstring(L, 4, "");

    const char* tar = luaL_optstring(L, 5, "");

    // 房间系（CRoom/CFBRoom 均有 4 参 handle_action）

    if (CLuaRoom* r = dynamic_cast<CLuaRoom*>(obj)) {
        lua_pushinteger(L, r->base_handle_action4(const_cast<char*>(comm), me,
                                                  const_cast<char*>(arg),
                                                  const_cast<char*>(tar)));

        return 1;
    }

    if (CLuaFBRoom* fr = dynamic_cast<CLuaFBRoom*>(obj)) {
        lua_pushinteger(L, fr->base_handle_action4(const_cast<char*>(comm), me,
                                                   const_cast<char*>(arg),
                                                   const_cast<char*>(tar)));

        return 1;
    }

    // 与 l_base_handle_action 同构：CLuaNpcT 各具体类型逐一非虚调用基类
    // 4 参 handle_action（商家/银行的脚本里 base_handle_action4 同样要覆盖到）
    if (CLuaVendor* n = dynamic_cast<CLuaVendor*>(obj)) {
        lua_pushinteger(L, n->base_handle_action4(const_cast<char*>(comm), me,
                                                  const_cast<char*>(arg),
                                                  const_cast<char*>(tar)));

        return 1;
    }

    if (CLuaBankOwner* n = dynamic_cast<CLuaBankOwner*>(obj)) {
        lua_pushinteger(L, n->base_handle_action4(const_cast<char*>(comm), me,
                                                  const_cast<char*>(arg),
                                                  const_cast<char*>(tar)));

        return 1;
    }

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        lua_pushinteger(L, n->base_handle_action4(const_cast<char*>(comm), me,
                                                  const_cast<char*>(arg),
                                                  const_cast<char*>(tar)));

        return 1;
    }

    lua_pushinteger(L, 0);

    return 1;
}

// self:base_init(me) - 调用基类 init()（自动战斗/仇恨/挑衅等逻辑）

// CLuaNpcT<T>::init 在有 Lua 脚本时不调 T::init(me)，需手动调用。

// 物品脚本（CLuaItemT）接管 init 后调用 self:base_init() 复用

// CItem::init（反复制检查/重量同步），物品 init 无 me 参数。

// 房间脚本（CLuaRoomT）接管 init 后同样调用 self:base_init(me) 复用基类 init。

int l_base_init(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    if (CLuaItem* it = dynamic_cast<CLuaItem*>(obj)) {
        it->base_init();

        return 0;
    }

    if (CLuaEquip* eq = dynamic_cast<CLuaEquip*>(obj)) {
        eq->base_init();

        return 0;
    }

    CMainObject* meObj = get_object(L, 2);

    CChar* me = meObj ? dynamic_cast<CChar*>(meObj) : NULL;

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        n->base_init(me);

        return 0;
    }

    // 房间系（CRoom/CFBRoom/CFB 均有 init(CChar*)）
    if (CLuaRoom* r = dynamic_cast<CLuaRoom*>(obj)) {
        r->base_init(me);

        return 0;
    }

    if (CLuaFBRoom* fr = dynamic_cast<CLuaFBRoom*>(obj)) {
        fr->base_init(me);

        return 0;
    }

    if (CLuaFB* fb = dynamic_cast<CLuaFB*>(obj)) {
        fb->base_init(me);

        return 0;
    }

    return 0;
}

// self:base_valid_leave(me, dir) - 调用基类 valid_leave（非虚限定调用防递归）

// 房间脚本（CLuaRoomT）接管 valid_leave 后需要基类放行/拦截判定时使用；

// 非房间对象无基类可调，返回 0。

int l_base_valid_leave(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) {
        lua_pushinteger(L, 0);

        return 1;
    }

    CMainObject* meObj = get_object(L, 2);

    CChar* me = meObj ? dynamic_cast<CChar*>(meObj) : NULL;

    const char* dir = luaL_optstring(L, 3, "");

    if (CLuaRoom* r = dynamic_cast<CLuaRoom*>(obj)) {
        lua_pushinteger(L, r->base_valid_leave(me, dir));

        return 1;
    }

    if (CLuaFBRoom* fr = dynamic_cast<CLuaFBRoom*>(obj)) {
        lua_pushinteger(L, fr->base_valid_leave(me, dir));

        return 1;
    }

    if (CLuaFB* fb = dynamic_cast<CLuaFB*>(obj)) {
        lua_pushinteger(L, fb->base_valid_leave(me, dir));

        return 1;
    }

    lua_pushinteger(L, 0);

    return 1;
}

// self:base_setup() - 调用基类 setup()（注册询问等逻辑）

// CLuaNpcT<T>::setup 在有 Lua 脚本时不调 T::setup()，需手动调用。

// 房间脚本（CLuaRoomT）接管 setup 后调用 self:base_setup() 复用

// C++ 基类 setup（map/area/city 等关键属性）。

int l_base_setup(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    if (CLuaRoom* r = dynamic_cast<CLuaRoom*>(obj)) {
        r->base_setup();

        return 0;
    }

    if (CLuaFBRoom* fr = dynamic_cast<CLuaFBRoom*>(obj)) {
        fr->base_setup();

        return 0;
    }

    if (CLuaFB* fb = dynamic_cast<CLuaFB*>(obj)) {
        fb->base_setup();

        return 0;
    }

    if (CLuaNpc* n = dynamic_cast<CLuaNpc*>(obj)) {
        n->base_setup();

        return 0;
    }

    if (CLuaVendor* ve = dynamic_cast<CLuaVendor*>(obj)) {
        ve->base_setup();

        return 0;
    }

    if (CLuaBankOwner* bk = dynamic_cast<CLuaBankOwner*>(obj)) {
        bk->base_setup();

        return 0;
    }

    return 0;
}

// self:base_reset() - 调用 C++ 基类 reset()（NPC 复位/物品清理/房产税金）

// CLuaRoomT<T>::reset 在脚本定义 reset 时不调 T::reset()，脚本需手动调用

int l_base_reset(lua_State* L)

{
    CMainObject* obj = get_object(L, 1);

    if (!obj) return 0;

    if (CLuaRoom* r = dynamic_cast<CLuaRoom*>(obj)) {
        r->base_reset();

        return 0;
    }

    if (CLuaFBRoom* fr = dynamic_cast<CLuaFBRoom*>(obj)) {
        fr->base_reset();

        return 0;
    }

    if (CLuaFB* fb = dynamic_cast<CLuaFB*>(obj)) {
        fb->base_reset();

        return 0;
    }

    return 0;
}

// ini_get(section, key, default) -> string - 读取 config.ini 配置值，
// 节与键由脚本自行选择。
// 配置文件是 UTF-8（GameInit 读同一批键时自行 utf8_to_gbk），而 Lua 字符串
// 空间是 GBK 且脚本侧没有第二道转码口，故文件值在此归一为 GBK；缺键时的
// 默认值由调用脚本以 GBK 传入，原样透传。
int l_ini_get(lua_State* L)
{
    const char* section = luaL_checkstring(L, 1);
    const char* key     = luaL_checkstring(L, 2);
    const char* def     = luaL_optstring(L, 3, "");
    const char* value   = ini_get(section, key, NULL);
    if (!value) {
        lua_pushstring(L, def);
        return 1;
    }
    lua_pushstring(L, utf8_to_gbk(value).c_str());
    return 1;
}

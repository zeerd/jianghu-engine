/** @file LuaBind.cpp @brief C++ 对象到 Lua 的绑定实现 */

#include <windows.h>

#include "LuaBind.h"
#include "LuaEngine.h"

#include <lua.hpp>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <sys/stat.h>

#include "Char.h"
#include "Global.h"
#include "IniParser.h"

#include "LuaBindTypes.h"
#include "LuaBindDecls.h"
#include "LuaBindEnums.h"
#include "LuaHook.h"
#include "ExceptionGuard.h"

// 把对象压入栈
void lua_bind_push_object(lua_State* L, CMainObject* obj)
{
    if (!obj) {
        lua_pushnil(L);
        return;
    }

    LuaObject* ud
        = static_cast<LuaObject*>(lua_newuserdata(L, sizeof(LuaObject)));
    ud->obj = obj;

    // 设置 metatable
    luaL_getmetatable(L, "jianghu_object");
    lua_setmetatable(L, -2);
}

// helper used by scattered binds (declared in LuaBindTypes.h)
CChar* lua_check_char(lua_State* L, int idx)
{
    if (!lua_isuserdata(L, idx)) return NULL;
    return dynamic_cast<CChar*>(get_object(L, idx));
}

static const luaL_Reg object_methods[]
    = {{"set", l_set},
       {"query", l_query},
       {"querystr", l_querystr},
       {"add", l_add},
       {"del", l_del},
       {"set_name", l_set_name},
       {"set_heart_beat", l_set_heart_beat},
       {"create", l_create},
       {"dbase_temp", l_dbase_temp},
       {"name", l_name},
       {"id", l_id},
       {"object_id", l_object_id},
       {"desc", l_desc},
       // CContainer
       {"say", l_say},
       {"set_weight", l_set_weight},
       {"move", l_move},
       {"environment", l_environment},
       {"query_fb_parent", l_query_fb_parent},
       {"present", l_present},
       {"update_me", l_update_me},
       {"remove_betrayer", l_remove_betrayer},
       // CChar
       {"query_skill", l_query_skill},
       {"set_skill", l_set_skill},
       {"set_beast_verbs", l_set_beast_verbs},
       {"delete_skill", l_delete_skill},
       {"is_fighting", l_is_fighting},
       {"apply_condition", l_apply_condition},
       {"query_condition", l_query_condition},
       {"add_balance", l_add_balance},
       {"attr", l_attr},
       // CChar 扩展
       {"receive_curing", l_receive_curing},
       {"receive_healing", l_receive_healing},
       {"receive_damage", l_receive_damage},
       {"base_attack", l_base_attack},
       {"receive_wound", l_receive_wound},
       {"receive_poison", l_receive_poison},
       {"remove_powerup", l_remove_powerup},
       {"start_powerup", l_start_powerup},
       {"lock_data", l_lockdata},
       {"load_from_server", l_load_from_server},
       {"start_busy", l_start_busy},
       {"is_busy", l_is_busy},
       {"reset_level", l_reset_level},
       {"unconcious", l_unconcious},
       {"die", l_die},
       {"kill_ob", l_kill_ob},
       {"set_killer", l_set_killer},
       {"fight_ob", l_fight_ob},
       {"is_killing", l_is_killing},
       {"query_weapon", l_query_weapon},
       {"query_left_weapon", l_query_left_weapon},
       {"inc_skill", l_inc_skill},
       {"clear", l_clear},
       {"clear_skill", l_clear_skill},
       {"command", l_command},
       {"get_item_list", l_get_item_list},
       {"improve_skill", l_improve_skill},
       {"query_team", l_query_team},
       {"select_member", l_select_member},
       {"skill_map", l_skill_map},
       {"skill_prepare", l_skill_prepare},
       {"dbase", l_dbase},
       {"script_table", l_script_table},
       {"send_state", l_send_state},
       {"can_equipped", l_can_equipped},
       {"enable_player", l_enable_player},
       {"disable_player", l_disable_player},
       {"flush_my_info", l_flush_my_info},
       {"remove_all_killer", l_remove_all_killer},
       {"unlocked", l_unlocked},
       {"locked", l_locked},
       {"call_out", l_call_out},
       {"remove_call_out", l_remove_call_out},
       {"call_out_combat", l_call_out_combat},
       {"call_out_room", l_call_out_room},
       // CNpc
       {"carry_object", l_carry_object},
       {"carry_good", l_carry_good},
       {"perform_action", l_perform_action},
       {"do_active", l_do_active},
       {"ready_pk", l_ready_pk},
       {"random_move", l_random_move},
       {"add_money", l_add_money},
       {"set_inquiry", l_set_inquiry},
       {"set_inquiry_func", l_set_inquiry_func},
       {"download", l_download},
       {"create_family", l_create_family},
       {"apprentice", l_apprentice},
       {"query_skills", l_query_skills},
       {"wield", l_wield},
       {"wear", l_wear},
       // CItem
       {"do_action_base", l_do_action_base},
       {"query_amount", l_query_amount},
       {"query_weight", l_query_weight},
       {"set_amount", l_set_amount},
       {"split", l_split},
       // CFightRoom
       {"can_join", l_can_join},
       {"join_team", l_join_team},
       {"leave_team", l_leave_team},
       {"end_fight", l_end_fight},
       {"flush_my_skill", l_flush_my_skill},
       {"skill_need_points", l_skill_need_points},
       {"learn_bonus", l_learn_bonus},
       {"set_leader", l_set_leader},
       {"setup", l_setup},
       {"base_init", l_base_init},
       {"base_setup", l_base_setup},
       {"base_reset", l_base_reset},
       {"base_handle_action", l_base_handle_action},
       {"base_handle_action4", l_base_handle_action4},
       {"base_valid_leave", l_base_valid_leave},
       {"base_do_talk", l_base_do_talk},
       {"base_query", l_base_query},
       {"save_to_local", l_save},
       {"load_from_local", l_load_from_local},
       {"remove_all_doors", l_remove_all_doors},
       {"remove_all_box", l_remove_all_box},
       {"remove", l_remove},
       {"reset", l_room_reset},
       {"begin_fight", l_begin_fight},
       {"set_single", l_set_single},
       {"begin_fb", l_begin_fb},
       {"move_in", l_move_in},
       // CSkill
       {"add_magic", l_add_magic},
       {"valid_force", l_valid_force},
       // CRoom / 地图
       {"present_door", l_present_door},
       {"room_exits", l_room_exits},

       {"init", l_init},
       {"load_fb_room", l_load_fb_room},
       // 容器放置（房间系 npc/door/item/box + 箱子 object）
       {"add_object", l_add_object},
       // CContainer
       {"send_menu", l_send_menu},
       {"add_menu_item", l_add_menu_item},
       {"purge", l_purge},
       {NULL, NULL}};

static const luaL_Reg global_funcs[]
    = {{"load", l_load},
       {"random_npc", l_random_npc},
       {"room_exits", l_room_exits},
       {"find", l_find},
       {"find_online_users", l_find_online_users},
       {"add_user", l_add_user},
       {"do_channel", l_do_channel},
       {"get_db_type", l_get_db_type},
       {"db_query", l_db_query},
       {"db_execute", l_db_execute},
       {"db_register_ddl", l_db_register_ddl},
       {"register_char", l_register_char},
       {"enter_register_hall", l_enter_register_hall},
       {"random_vendor", l_random_vendor},
       {"current_time", l_current_time},
       {"pay_money", l_pay_money},
       {"global_room_name", l_global_room_name},
       {"room_count", l_room_count},
       {"tell_object", l_tell_object},
       {"message", l_message},
       {"notify_fail", l_notify_fail},
       // 全局 random() 已废弃（0 基 [0, n-1]，与 math.random 的 [1, n] 相反），
       // 仅为存量数据集保留；新脚本与教材一律用 math.random
       {"random", l_random},
       {"respect", l_respect},
       {"get_ip", l_get_ip},
       {"is", l_is},
       {"combat_attack", l_combat_attack},
       {"get_team_list", l_get_team_list},
       {"get_first_throwing_weapon", l_get_first_throwing_weapon},
       {"throw_weapon", l_throw_weapon},
       {"destruct", l_destruct},
       {"make_corpse", l_make_corpse},
       {"log", l_log},
       {"xrandom", l_xrandom},
       {"combatd_query", l_combatd_query},
       {"killer_reward", l_killer_reward},
       {"get_fight_team_num", l_get_fight_team_num},
       {"get_fight_team_char", l_get_fight_team_char},
       {"query_recruit", l_query_recruit},
       {"update_recruit", l_update_recruit},
       {"do_emote", l_do_emote},
       {"do_bishi", l_do_bishi},
       {"revive", l_revive},
       {"setup_char", l_setup_char},
       {"iter_items", l_iter_items},
       {"paihangbang", l_paihangbang},
       {"script_exists", l_script_exists},
       {"ini_get", l_ini_get},
       {"system_stats", l_system_stats},
       {NULL, NULL}};

//---------------------------------------------------------
// 启动期前导脚本（prelude）
//---------------------------------------------------------
// <script_root|default_script_root>/data/prelude.lua：script_root 优先，
// 内容层可用同名脚本整体覆盖默认根。以 jianghu_object 元表为唯一入参执行
// （该元表 __index 指向自身，脚本内 `local index = ...` 即方法表），脚本
// 在全局环境定义的函数即全局 API。文件不存在试下一个根；文件在但读/载/
// 执行失败记 ERROR 并停止——用户根的问题不被默认根掩盖。
static bool prelude_run_script(lua_State* L, const char* root)
{
    if (!root || !root[0]) return false;

    std::string path = std::string(root) + "/data/prelude.lua";
    std::replace(path.begin(), path.end(), '\\', '/');

    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;

    std::string gbk = load_file_as_gbk(path.c_str());
    if (gbk.empty()) {
        LOG_ERROR("[LuaBind] read %s failed", path.c_str());
        return true;
    }
    const std::string chunkname = "@" + path;
    if (luaL_loadbuffer(L, gbk.c_str(), gbk.size(), chunkname.c_str())
        != LUA_OK) {
        LOG_ERROR("[LuaBind] load %s failed: %s", path.c_str(),
                  lua_tostring(L, -1));
        lua_pop(L, 1);
        return true;
    }
    luaL_getmetatable(L, "jianghu_object");
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        LOG_ERROR("[LuaBind] run %s failed: %s", path.c_str(),
                  lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    return true;
}

// 装载前导脚本；两根都未配置（配置未加载的裸状态）静默跳过。
static void lua_bind_run_prelude(lua_State* L)
{
    const char* roots[2] = {ini_get("lua", "script_root", ""),
                            ini_get("lua", "default_script_root", "")};
    bool configured      = roots[0][0] != '\0' || roots[1][0] != '\0';
    if (prelude_run_script(L, roots[0])) return;
    if (prelude_run_script(L, roots[1])) return;
    if (configured)
        LOG_ERROR("[LuaBind] data/prelude.lua missing in all script roots");
}

//---------------------------------------------------------
// 绑定函数的异常护栏
//---------------------------------------------------------
// C++ 异常不穿越 Lua 的 C 栈帧：Lua 以 C 编译，错误处理走 longjmp，异常若
// 从绑定函数一路抛出，会绕过 lua_pcall 的调用簿记把 lua_State 留在半途。护栏
// 在注册处把每个绑定函数包成闭包（upvalue1 是原函数），异常就地转成 Lua
// error，交回既有的 pcall 失败路径——脚本侧看到的报错与其它脚本错误同形。
//
// 表内函数不读 lua_upvalueindex，直接调用安全；带 upvalue 的闭包型绑定
// （如 iter_items 的迭代器）经此包法会读到包装层的 upvalue，不走这条护栏——
// 它们的函数体只做指针与 vector 下标运算，没有 C++ 抛出路径。
// 表项的 func 必须非空（与 luaL_setfuncs 的既有约定一致）。
static int bind_guard_wrapper(lua_State* L)
{
    // upvalue1 = 原函数本身（以 C 闭包压入），lua_tocfunction 取回指针
    lua_CFunction fn = lua_tocfunction(L, lua_upvalueindex(1));
    if (!fn) return 0;  // 结构上不可达：注册时压入的必是 C 函数

    // 异常文本先落 POD 缓冲，标记一并记下：必须等 catch 作用域退出、异常
    // 对象析构完毕，才能调 luaL_error——它走 longjmp，落在 catch 内部会跳过
    // 异常对象的析构
    char msg[512];
    msg[0]      = '\0';
    bool raised = false;

    try {
        return fn(L);
    } catch (...) {
        snprintf(msg, sizeof(msg), "%s", current_what());
        raised = true;
    }

    if (raised) {
        LOG_ERROR("[LuaBind] C++ exception in bound function: %s", msg);
        return luaL_error(L, "[C++ exception] %s", msg);
    }
    return 0;  // 不可达：fn 正常返回时已在 try 内 return
}

// luaL_setfuncs 的护栏版：逐项注册为闭包，表结构与原注册完全一致
static void setfuncs_guarded(lua_State* L, const luaL_Reg* regs)
{
    for (const luaL_Reg* r = regs; r->name != nullptr; r++) {
        lua_pushcfunction(L, r->func);
        lua_pushcclosure(L, bind_guard_wrapper, 1);
        lua_setfield(L, -2, r->name);
    }
}

// 压入一个带异常护栏的 C 函数：供散装注册点（如 require 的文件加载器）复用
void lua_bind_push_guarded(lua_State* L, lua_CFunction fn)
{
    lua_pushcfunction(L, fn);
    lua_pushcclosure(L, bind_guard_wrapper, 1);
}

void lua_bind_init(lua_State* L)
{
    LOG_DEBUG("Lua Bind Initializing...");
    // 创建 metatable
    luaL_newmetatable(L, "jianghu_object");

    // metatable.__index = object_methods
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    setfuncs_guarded(L, object_methods);

    // 弹出 metatable
    lua_pop(L, 1);

    // 物品列表 userdata 类型标识（iter_items 的 luaL_checkudata 依赖此名字）
    luaL_newmetatable(L, "jianghu_item_list");
    lua_pop(L, 1);

    // 注册全局函数到全局环境
    lua_pushglobaltable(L);
    setfuncs_guarded(L, global_funcs);
    lua_pop(L, 1);

    // 注册全局颜色码表 g_Color（对应 g_Color[13]）
    lua_createtable(L, 13, 0);
    for (int i = 0; i < 13; i++) {
        lua_pushstring(L, g_color[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_setglobal(L, "g_Color");

    // 注册枚举常量到全局环境
    // 禁止在 Lua 脚本中使用数字替代枚举！统一用这些常量名
    // 各模块条目数组维护在枚举所属头文件对应的源文件中（见 LuaBindEnums.h）
    lua_pushglobaltable(L);
    // 起始房间（从配置文件读取）
    lua_pushstring(L, g_start_room);
    lua_setfield(L, -2, "START_ROOM");
    lua_pop(L, 1);

    lua_bind_reg_object_attr_enums(L);
    lua_bind_reg_char_enums(L);
    lua_bind_reg_skill_enums(L);
    lua_bind_reg_combat_enums(L);
    lua_bind_reg_wield_enums(L);
    lua_bind_reg_fight_room_enums(L);

    // 钩子机制的全局 hooks/commands 表（幂等，不清已有内容）
    lua_hook_init_tables(L);

    // 内容层前导脚本：紧随绑定注册，晚于钩子表（prelude 可读 hooks/commands）
    lua_bind_run_prelude(L);

    LOG_DEBUG("Lua Bind Finished.");
}

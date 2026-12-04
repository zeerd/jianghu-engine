#include "CmdWizard.h"
#include "../lua/LuaEngine.h"
#include "../skill/Skill.h"
#include "../engine/Channel.h"
#include "../room/Room.h"
#include "../item/FightRoom.h"
#include "../combat/CombatConfig.h"

int CCmdWizard::full(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CChar* target_char;

    if (!(target_char = get_room_char(me, target))
        && !(target_char = find_player(target)))
        return 0;

    target_char->set("hp", target_char->query("max_hp"));
    target_char->set("eff_hp", target_char->query("max_hp"));
    target_char->set("mp", target_char->query("max_mp"));
    target_char->set("eff_mp", target_char->query("max_mp"));
    snprintf(msg, 255, "只见%s浑身金光乍现，散发无穷活力！",
             target_char->name());

    target_char->flush_my_info();
    message_vision_room(target_char, "chat", msg);
    return 1;
}

int CCmdWizard::summon(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CChar* target_char;

    if (!(target_char = find_player(target)))
        return notify_fail("你想抓谁过来？");

    // 判断权限
    if (target_char->query_grant() >= me->query_grant())
        return notify_fail("你的等级不够抓对方过来。");

    message_vision("$HIB突然一道闪电掠过，$N的身影在烟雾中消失了。",
                   target_char);
    target_char->move(me->environment());
    tell_object(
        target_char,
        snprintf(msg, 255, "你一阵头晕目眩，再睁眼时发现是%s把你弄过来的。",
                 me->name()));

    tell_room(
        me->environment(),
        snprintf(msg, 255, "$HIG一朵莲花冉冉盛开，你看到%s从莲心上跳了下来。",
                 target_char->name()),
        target_char);
    return 1;
}

// 瞬间移动
int CCmdWizard::goto_cmd(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CChar* target_char;
    CContainer* env;

    if (arg[0]) {
        if (!(env = load_room(arg))) return notify_fail("你想去哪？");
    }
    else {
        if (!(target_char = find_player(target)))
            return notify_fail("你想去哪里？");

        env = target_char->environment();
    }

    if (!env) return notify_fail("你去不了外太空！");

    // 客座巫师只能去jy
    if (me->query("grant") < 70 && !env->query("wiz_room"))
        return notify_fail("你还是走着去吧。");

    message_vision("$BLK只见$N伸手在空中画了个门，矮身钻了进去。", me);

    me->move(env);

    tell_room(env,
              snprintf(msg, 255, "$BLK空中飘过一朵祥云，%s从云上跳了下来。",
                       me->name()),
              me);

    return 1;
}

// 停止战斗
int CCmdWizard::stop_battle(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CContainer* env = me->environment();

    if (!env->query_attr(CChar::IS_FIGHTROOM)) return 0;
    snprintf(msg, 255, "%s大喝一声：反了反了，上班时间玩游戏！都给我干活去！",
             me->name());
    message_vision_room(me, "chat", msg);

    static_cast<CFightRoom*>(env)->end_fight();  // 结束战斗

    return 1;
}

// 日志级别名称表，下标与 LogLevel 枚举一致
static const char* const s_log_level_names[]
    = {"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};

static const char* log_level_name(LogLevel level)
{
    if (level < LOG_LVL_TRACE || level > LOG_LVL_FATAL) return "???";
    return s_log_level_names[level];
}

// 严格解析级别名（大小写不敏感），失败返回 false 且不修改 out
static bool parse_log_level_name(const char* str, LogLevel& out)
{
    for (int i = LOG_LVL_TRACE; i <= LOG_LVL_FATAL; i++) {
        if (_stricmp(str, s_log_level_names[i]) == 0) {
            out = static_cast<LogLevel>(i);
            return true;
        }
    }
    return false;
}

// 设置系统参数

int CCmdWizard::sys_param(CChar* me, int32_t target, char* arg)
{
    char arg1[255], arg2[255];

    analyse_string(arg, arg1, 255);
    analyse_string(arg1, arg2, 255);

    if (strcmp(arg, "set") == 0 || strcmp(arg, "setstr") == 0) {
        // 保留键 log_level：运行时日志级别
        if (strcmp(arg1, "log_level") == 0) {
            LogLevel level = LOG_LVL_TRACE;
            if (arg2[0] == '-' || (arg2[0] >= '0' && arg2[0] <= '9')) {
                level = static_cast<LogLevel>(atoi(arg2));
                if (level < LOG_LVL_TRACE || level > LOG_LVL_FATAL)
                    return notify_fail("日志级别须为%d-%d或级别名。",
                                       LOG_LVL_TRACE, LOG_LVL_FATAL);
            }
            else if (!parse_log_level_name(arg2, level)) {
                return notify_fail("无效日志级别：%s。", arg2);
            }
            logger_set_level(level);

            snprintf(arg, 255, "%s将日志级别设置为%s (%d)。", me->name(1),
                     log_level_name(level), (int)level);
            tell_object(me, arg);
            g_channel.do_channel(&g_channel, 0, "sys", arg);
            LOG_INFO("日志级别被%s设置为%s", me->name(1),
                     log_level_name(level));
            return 1;
        }

        if (strcmp(arg, "set") == 0
            && (arg2[0] == '-' || (arg2[0] >= '0' && arg2[0] <= '9')))
            g_combat_config.set(arg1, atol(arg2));
        else
            g_combat_config.set(arg1, arg2);

        tell_object(me, snprintf(arg, 255, "%s设定系统参数%s为%s。",
                                 me->name(1), arg1, arg2));
        g_channel.do_channel(&g_channel, 0, "sys", arg);
        return 1;
    }

    if (strcmp(arg, "delete") == 0) {
        if (strcmp(arg1, "log_level") == 0)
            return notify_fail("log_level 不可删除。");
        g_combat_config.del(arg1);
        tell_object(me, snprintf(arg, 255, "删除系统参数%s。", arg1));

        return 1;
    }

    if (strcmp(arg, "query") == 0) {
        if (strcmp(arg1, "log_level") == 0) {
            LogLevel cur = logger_get_level();
            snprintf(arg, 255, "系统参数：%s=%s (%d)", arg1,
                     log_level_name(cur), (int)cur);
            tell_object(me, arg);
            return 1;
        }
        snprintf(arg, 255, "系统参数：%s=%d", arg1,
                 g_combat_config.query(arg1));
        tell_object(me, arg);
        return 1;
    }

    if (strcmp(arg, "querystr") == 0) {
        if (strcmp(arg1, "log_level") == 0) {
            snprintf(arg, 255, "系统参数：%s=%s", arg1,
                     log_level_name(logger_get_level()));
            tell_object(me, arg);
            return 1;
        }
        snprintf(arg, 255, "系统参数：%s=%s", arg1,
                 g_combat_config.querystr(arg1));
        tell_object(me, arg);
        return 1;
    }

    return 0;
}

// 设置技能参数 skillparam tianyu_qijian set valid_force bahuang_gong
int CCmdWizard::skill_param(CChar* me, int32_t target, char* arg)
{
    char arg0[255], arg1[255], arg2[255];

    analyse_string(arg, arg0, 255);
    analyse_string(arg0, arg1, 255);
    analyse_string(arg1, arg2, 255);

    CSkill* sk = load_skill(arg);
    strcpy(arg, sk->name(1));

    if (strcmp(arg0, "set") == 0 || strcmp(arg0, "setstr") == 0) {
        if (strcmp(arg0, "set") == 0
            && (arg2[0] == '-' || (arg2[0] >= '0' && arg2[0] <= '9')))
            sk->set(arg1, atol(arg2));
        else
            sk->set(arg1, arg2);

        tell_object(me, snprintf(arg0, 255, "%s设定技能%s参数%s为%s。",
                                 me->name(1), arg, arg1, arg2));
        g_channel.do_channel(&g_channel, 0, "sys", arg0);
        return 1;
    }

    if (strcmp(arg0, "delete") == 0) {
        sk->del(arg1);
        tell_object(me, snprintf(arg0, 255, "删除技能%s参数%s。", arg, arg1));

        return 1;
    }

    if (strcmp(arg0, "query") == 0) {
        snprintf(arg0, 255, "技能%s参数：%s=" MAPPING_VALUE_FMT, arg, arg1,
                 sk->query(arg1));
        tell_object(me, arg0);
        return 1;
    }

    if (strcmp(arg0, "querystr") == 0) {
        snprintf(arg0, 255, "技能%s参数：%s=%s", arg, arg1, sk->querystr(arg1));
        tell_object(me, arg0);
        return 1;
    }

    return 0;
}

int CCmdWizard::call(CChar* me, int32_t target, char* arg)
{
    char arg1[255], arg2[255];
    CContainer* target_obj;

    if (!target)
        target_obj = me->environment();
    else if (!(target_obj = get_room_object(me, target))
             && !(target_obj = get_self_object(me, target))
             && !(target_obj = find_player(target)))
        return notify_fail("请选中目标。");

    analyse_string(arg, arg1, 255);
    analyse_string(arg1, arg2, 255);

    if (strcmp(arg, "set") == 0 || strcmp(arg, "setstr") == 0) {
        if (strcmp(arg1, "grant") == 0) return notify_fail("请使用promote。");
        if (strcmp(arg1, "点数") == 0)
            return notify_fail("请使用增值服务支票。");

        if (strcmp(arg, "set") == 0
            && (arg2[0] == '-' || (arg2[0] >= '0' && arg2[0] <= '9')))
            target_obj->set(arg1, atol(arg2));
        else {
            if (strcmp(arg1, "name") == 0)
                target_obj->set_name(arg2);
            else if (strcmp(arg1, "id") == 0)
                target_obj->set_name(NULL, arg2);
            else
                target_obj->set(arg1, arg2);
        }

        target_obj->update_me();

        tell_object(me, snprintf(arg, 255, "%s设定%s的%s为%s。", me->name(1),
                                 target_obj->name(1), arg1, arg2));
        g_channel.do_channel(&g_channel, 0, "sys", arg);
        LOG_INFO("%s", arg);
        return 1;
    }

    if (strcmp(arg, "delete") == 0) {
        if (strcmp(arg1, "grant") == 0) return notify_fail("请使用promote。");
        if (strcmp(arg1, "点数") == 0)
            return notify_fail("请使用增值服务支票。");
        if (strcmp(arg1, "family") == 0 && is_user(target_obj))
            static_cast<CChar*>(target_obj)->release_master();

        target_obj->del(arg1);
        target_obj->update_me();
        tell_object(me, snprintf(arg, 255, "删除%s。", arg1));

        return 1;
    }

    if (strcmp(arg, "query") == 0) {
        snprintf(arg, 255, "%s=" MAPPING_VALUE_FMT, arg1,
                 target_obj->query(arg1));
        tell_object(me, arg);
        return 1;
    }

    if (strcmp(arg, "querystr") == 0) {
        snprintf(arg, 255, "%s=%s", arg1, target_obj->querystr(arg1));
        tell_object(me, arg);
        return 1;
    }

    // 临时数据库
    if (strcmp(arg, "set_temp") == 0) {
        if (arg2[0] == '-' || (arg2[0] >= '0' && arg2[0] <= '9'))
            target_obj->set_temp(arg1, atol(arg2));
        else
            target_obj->set_temp(arg1, arg2);

        tell_object(me, snprintf(arg, 255, "设定临时%s为%s。", arg1, arg2));
        return 1;
    }

    if (strcmp(arg, "delete_temp") == 0) {
        target_obj->delete_temp(arg1);
        target_obj->update_me();
        tell_object(me, snprintf(arg, 255, "删除临时%s。", arg1));

        return 1;
    }

    if (strcmp(arg, "query_temp") == 0) {
        snprintf(arg, 255, "临时%s=" MAPPING_VALUE_FMT, arg1,
                 target_obj->query_temp(arg1));
        tell_object(me, arg);
        return 1;
    }

    if (strcmp(arg, "querystr_temp") == 0) {
        snprintf(arg, 255, "临时%s=%s", arg1, target_obj->querystr_temp(arg1));
        tell_object(me, arg);
        return 1;
    }
    return 0;
}

// set_skill sword 20

int CCmdWizard::set_skill(CChar* me, int32_t target, char* arg)
{
    CChar* target_char;
    char level[40];

    if (!(target_char = get_room_char(me, target))
        && !(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    analyse_string(arg, level, 40);
    if (target_char->set_skill(arg, atol(level))) {
        char msg[255];
        me->flush_my_skill(me);
        tell_object(me,
                    snprintf(msg, 255, "%s设置%s的技能%s为%ld级。", me->name(1),
                             target_char->name(1), arg, atol(level)));
        g_channel.do_channel(&g_channel, 0, "sys", msg);
        LOG_INFO("%s", msg);
        return 1;
    }

    return notify_fail("没有这项技能。");
}

// 恢复技能经验1/3
int CCmdWizard::restore_exp(CChar* me, int32_t target, char* arg)
{
    CChar* target_char;

    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    mapping_value_t exp = target_char->query("sk_exp");
    exp_t combat_exp    = target_char->attr("combat_exp");

    if (exp * 3 < combat_exp)
        return notify_fail("此人经验" MAPPING_VALUE_FMT
                           "，技能经验" MAPPING_VALUE_FMT,
                           "，不能恢复。", combat_exp, exp);

    LOG_INFO(
        "恢复%s(%s)的技能经验：" MAPPING_VALUE_FMT " -> " MAPPING_VALUE_FMT,
        target_char->name(1), target_char->querystr("id"), exp, exp * 2 / 3);
    target_char->set("sk_exp", exp * 2 / 3);
    target_char->flush_my_info();
    tell_object(me, "OK!");
    return 1;
}

// 清掉某人所有技能。
int CCmdWizard::clear_skill(CChar* me, int32_t target, char* arg)
{
    CChar* target_char;

    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    CMapping* skills = target_char->query_skills();
    skills->clear();

    skills = target_char->query_skill_prepare();
    skills->clear();

    skills = target_char->query_skill_map();
    skills->clear();

    skills = target_char->query_learned();
    skills->clear();

    target_char->del("sk_exp");
    target_char->send_state(false);

    tell_object(me, "OK!");
    return 1;
}

// 查看更改recruit_exp表
int CCmdWizard::recruit_exp(CChar* me, int32_t target, char* arg)
{
    char arg1[80], arg2[80], arg3[80];

    analyse_string(arg, arg1, 80);
    analyse_string(arg1, arg2, 80);
    analyse_string(arg2, arg3, 80);

    CMapping* ptr = g_channel.query_recruit(arg1);
    if (!ptr) return notify_fail("没有该玩家的收徒记录！");

    if (strcmp(arg, "set") == 0) {
        if (arg3[0] == '-' || (arg3[0] >= '0' && arg3[0] <= '9'))
            ptr->set(arg2, atol(arg3));
        else
            ptr->set(arg2, arg3);

        tell_object(me, snprintf(arg, 80, "设定玩家%s的徒弟%s为%s。", arg1,
                                 arg2, arg3));
        return 1;
    }

    if (strcmp(arg, "delete") == 0) {
        ptr->del(arg2);
        tell_object(me, snprintf(arg, 255, "删除玩家%s的徒弟%s。", arg1, arg2));

        return 1;
    }

    if (strcmp(arg, "query") == 0) {
        snprintf(arg, 255, "玩家%s徒弟：%s=" MAPPING_VALUE_FMT, arg1, arg2,
                 ptr->query(arg2));
        tell_object(me, arg);
        return 1;
    }

    if (strcmp(arg, "querystr") == 0) {
        snprintf(arg, 255, "玩家%s徒弟：%s=%s", arg1, arg2,
                 ptr->querystr(arg2));
        tell_object(me, arg);
        return 1;
    }

    return 0;
}

int CCmdWizard::reboot(CChar* me, int32_t target, char* arg)
{
    g_channel.do_channel(me, NULL, "news", "世界已经毁灭……请各位好自为之……");
    // do_reboot 只读 ob，其 const 契约无法经 CALLOUTFUNC（引擎回调表，
    // 其余 handler 依约改写 me）表达，注册边界处做一次函数指针适配。
    me->call_out(reinterpret_cast<CALLOUTFUNC>(&do_reboot), 1);
    return 1;
}

void CCmdWizard::do_reboot(const CContainer* ob, int32_t param1, int32_t param2)
{
    g_reboot = true;
}

// 奖励玩家等级经验
int CCmdWizard::reward_exp(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CChar* target_char;

    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    level_t level = static_cast<level_t>(target_char->query("level"));
    exp_t exp     = CChar::level2_exp(level + 1) - CChar::level2_exp(level);

    target_char->add("combat_exp", exp);
    target_char->flush_my_info();
    target_char->save();

    tell_object(
        target_char,
        snprintf(msg, 255,
                 "$HIY你被系统奖励一级经验了！+" MAPPING_VALUE_FMT " EXP",
                 exp));
    tell_object(
        me,
        snprintf(msg, 255,
                 "%s(%s)被%s(%s)奖励了一级经验。(+" MAPPING_VALUE_FMT " EXP)",
                 target_char->name(1), target_char->id(1), me->name(1),
                 me->id(1), exp));

    LOG_INFO("%s", msg);
    return 1;
}

// 扣等级经验
int CCmdWizard::sub_exp(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    CChar* target_char;
    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    level_t level = static_cast<level_t>(target_char->query("level"));
    exp_t exp     = CChar::level2_exp(level) - CChar::level2_exp(level - 1);

    target_char->add("combat_exp", -exp);
    target_char->add("level", -1);

    target_char->flush_my_info();
    target_char->save();

    tell_object(
        target_char,
        snprintf(msg, 255,
                 "$HIY你被系统罚掉一级经验了！-" MAPPING_VALUE_FMT " EXP",
                 exp));
    tell_object(
        me,
        snprintf(msg, 255,
                 "%s(%s)被%s(%s)扣掉了一级经验。(-" MAPPING_VALUE_FMT " EXP)",
                 target_char->name(1), target_char->id(1), me->name(1),
                 me->id(1), exp));

    LOG_INFO("%s", msg);
    return 1;
}

int CCmdWizard::print_mapping(const CChar* me, int32_t target, const char* arg)
{
    printf_all_mappings();
    return 1;
}

// 强制刷新
int CCmdWizard::update(CChar* me, int32_t target, char* arg)
{
    CContainer* target_obj;

    if (!target)
        target_obj = me->environment();
    else if (!(target_obj = get_room_object(me, target))
             && !(target_obj = get_self_object(me, target)))
        return notify_fail("请选中目标。");

    target_obj->load();

    if (target_obj->query_attr(CChar::IS_ROOM))
        static_cast<CRoom*>(target_obj)->reset();

    tell_object(me, "OK.");

    return 1;
}

// 热重载 Lua 脚本
// 用法: reload <名>  或  reload all [force]
// <名> 按两路解析（机制见 docs/design/lua-hot-reload.md）：实例脚本按
// bareName（文件名去 .lua）匹配；被 require 的共享模块按 require 名全名
// 或末段命中其依赖闭包——清模块缓存并重跑消费方脚本。
// force 连默认目录（lua-default）脚本一并重载——默认根是随引擎发行的生产
// 基线，自动热重载与普通 reload all 都跳过它，改它原本要重启；调试默认根
// 内容时用 force 显式越权。单发 reload <名> 本就不查默认根标志。
int CCmdWizard::reload_lua(CChar* me, int32_t target, char* arg)
{
    if (!arg || !arg[0])
        return notify_fail("用法: reload <名> 或 reload all [force]");

    // 首词 all → 全量重载；第二词 force → 放开默认根保护；
    // 第二词非 force 或还有第三词都回用法（静默吞掉会掩盖拼写错误）
    char verb[32] = "";
    char opt[32]  = "";
    char extra[4] = "";
    int tokens    = sscanf(arg, "%31s %31s %3s", verb, opt, extra);
    if (cc_strcmp(verb, "all") == 0) {
        if (tokens != (opt[0] ? 2 : 1)
            || (opt[0] && cc_strcmp(opt, "force") != 0))
            return notify_fail("用法: reload <名> 或 reload all [force]");
        bool force = cc_strcmp(opt, "force") == 0;
        // 重载所有已加载脚本；部分失败必须在回执里点出来（失败条目保留旧版本）
        extern int lua_reload_all(bool force);
        int failed        = lua_reload_all(force);
        const char* scope = force ? "（含默认目录）" : "";
        if (failed > 0)
            tell_object(me,
                        snprintf(arg, 255,
                                 "所有 Lua 脚本已重载%s，%d 个失败（保留旧版"
                                 "本）。",
                                 scope, failed));
        else
            tell_object(me,
                        snprintf(arg, 255, "所有 Lua 脚本已重载%s。", scope));
        return 1;
    }

    // 部分失败必须在回执里点出来（失败条目保留旧版本）
    int failed = 0;
    if (lua_reload_script(arg, &failed)) {
        if (failed > 0)
            tell_object(
                me,
                snprintf(arg, 255, "Lua 脚本已重载，%d 个失败（保留旧版本）。",
                         failed));
        else
            tell_object(me, "Lua 脚本已重载。");
    }
    else
        tell_object(me, "Lua 脚本重载失败或未加载。");
    return 1;
}

// 强制存盘
int CCmdWizard::save(CChar* me, int32_t target, const char* arg)
{
    CContainer* target_obj;

    if (strcmp(arg, "all") == 0) {
        MAP2USER* list = users();
        iterator_user p;

        for (p = list->begin(); p != list->end(); p++) {
            (p->second)->save_to_server();
        }

        tell_object(me, "All players save OK.");
        return 1;
    }

    if (!target)
        target_obj = me->environment();
    else if (!(target_obj = get_room_object(me, target))
             && !(target_obj = get_self_object(me, target))
             && !(target_obj = find_player(target)))
        return notify_fail("请选中目标。");
    target_obj->save();
    tell_object(me, "OK.");
    return 1;
}

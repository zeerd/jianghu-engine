#include "CmdWizard.h"
#include "../engine/Channel.h"

int CCmdWizard::promote(CChar* me, int32_t target, const char* arg)
{
    int grant;
    char msg[255];
    CChar* target_char;

    if (!(target_char = find_player(target))) return 0;

    grant = atoi(arg);  // 提升权限级别
    if (grant >= me->query("grant")
        || grant < CChar::
                   GRANT_PLAYER)  // 不可以低于PLAYER。[30~50)为玩家权限区间
        return notify_fail("你不能改变对方的权限到此级别！");

    if (me->query("grant") <= target_char->query("grant"))
        return notify_fail("你无权改变对方的权限！");

    target_char->set("grant", grant);  // 授权

    snprintf(msg, 255, "%s提升%s的权限到%d级。", me->name(),
             target_char->name(), grant);
    tell_object(target_char, msg);
    target_char->save();

    g_channel.do_channel(&g_channel, 0, "sys", msg);
    LOG_INFO("%s", msg);

    return 1;
}

int CCmdWizard::whois(CChar* me, int32_t target, char* arg)
{
    char cmd[255];
    const char* msg;
    CUser* target_char;

    if (!(target_char = find_player(target))) return 0;

    CContainer* env = target_char->environment();
    if (!env) {
        LOG_INFO("%s无环境中。", target_char->name());
        msg = "无环境";
    }
    else
        msg = env->name();

    tell_object(me, snprintf(cmd, 255,
                             "【系统】%s(%s)：位于%s，在线" MAPPING_VALUE_FMT
                             "秒，发呆%ld秒。客户端：%s版",
                             target_char->name(1),
                             get_ip(static_cast<CChar*>(target_char)), msg,
                             g_current_time - target_char->query("login/time"),
                             target_char->query_idle(),
                             target_char->querystr_temp("client/version")));

    return 1;
}

// 踢人
int CCmdWizard::kick(CChar* me, int32_t target, char* arg)
{
    char cmd[255];
    CUser* target_char;

    if (!(target_char = find_online(arg)))
        return notify_fail("格式：kickout <ID>");

    // 判断权限
    if (target_char != me && target_char->query_grant() >= me->query_grant())
        return notify_fail("你没有权力踢出对方。");

    snprintf(cmd, 255, "【系统】%s(%s)被%s请出了这个世界。",
             target_char->name(), get_ip(static_cast<CChar*>(target_char)),
             me->name());
    message_vision_room(me, "notify", cmd);

    me->call_out(do_kick, 1, target_char->object_id());
    return 1;
}

// 踢人容易当机!
void CCmdWizard::do_kick(CContainer* ob, int32_t param1, int32_t param2)
{
    CUser* target_char;

    if (!(target_char = find_player(param1))) return;

    drop_all(target_char);
    target_char->save_to_server();

    LOG_INFO("巫师踢出: %s(id:%s)", target_char->name(1), target_char->id(1));
    target_char->offline();

    DESTRUCT_OB(target_char, "cmd:kickout");
}

// 查找物件位置

int CCmdWizard::ban(CChar* me, int32_t target, char* arg)
{
    char msg[255];

    if (strcmp(arg, "all") == 0) {
        // 列出所有黑名单
        CVector v;

        g_channel.banlist.keys(v);
        for (int i = 0; i < v.count(); i++)
            tell_object(me, snprintf(msg, 255, "地址：%s", v[i]));
        return 1;
    }

    if (target) {
        CChar* target_char;
        if (!(target_char = find_player(target)))
            return notify_fail("没有这个人。");

        // 判断权限
        if (target_char != me
            && target_char->query_grant() >= me->query_grant())
            return notify_fail("你的等级不够。");

        g_channel.banlist.set(get_ip(target_char), 1);
        g_channel.do_channel(
            &g_channel, 0, "rumor",
            snprintf(msg, 255, "$WHT%s将%s(%s)加入黑名单。", me->name(1),
                     target_char->name(1), get_ip(target_char)));
    }
    else {
        g_channel.banlist.set(arg, 1);
        g_channel.do_channel(&g_channel, 0, "rumor",
                             snprintf(msg, 255, "$WHT%s将地址(%s)加入黑名单。",
                                      me->name(1), arg));
    }

    return 1;
}

// UNBAN掉某人
int CCmdWizard::unban(CChar* me, int32_t target, char* arg)
{
    char msg[255];

    if (target) {
        CChar* target_char;
        if (!(target_char = find_player(target)))
            return notify_fail("没有这个人。");

        if (g_channel.banlist.query(get_ip(target_char)))
            g_channel.do_channel(
                &g_channel, 0, "rumor",
                snprintf(msg, 255, "$WHT%s解除%s(%s)的黑名单。", me->name(1),
                         target_char->name(1), get_ip(target_char)));
        else
            return notify_fail("并没有加入黑名单。");
        g_channel.banlist.del(get_ip(target_char));
    }
    else {
        if (g_channel.banlist.query(arg))
            g_channel.do_channel(
                &g_channel, 0, "rumor",
                snprintf(msg, 255, "$WHT%s将地址(%s)从黑名单里删掉。",
                         me->name(1), arg));
        else
            return notify_fail("并没有加入黑名单。");
        g_channel.banlist.del(arg);
    }

    return 1;
}

// 封掉某ID
int CCmdWizard::freeze(CChar* me, int32_t target, char* arg)
{
    if (set_invalid_account(arg, 1)) {
        char msg[255];
        g_channel.do_channel(&g_channel, 0, "rumor",
                             snprintf(msg, 255, "%s的档案被封结了！", arg));
    }
    else
        tell_object(me, "冻结失败!");

    LOG_INFO("%s(%s)封掉了帐号%s.", me->name(1), me->id(1), arg);
    return 1;
}

// 解开某ID
int CCmdWizard::unfreeze(CChar* me, int32_t target, char* arg)
{
    char msg[255];
    set_invalid_account(arg, 0);
    tell_object(me, snprintf(msg, 255, "你解冻了帐号%s.", arg));
    LOG_INFO("%s(%s)解冻了帐号%s.", me->name(1), me->id(1), arg);

    return 1;
}

// 改某ID的密码
int CCmdWizard::chpass(CChar* me, int32_t target, char* arg)
{
    char tmp[80];
    const char *id, *pass;

    analyse_string(arg, tmp, 80);
    id   = arg;
    pass = tmp;

    if (change_password(id, pass)) {
        char msg[255];
        tell_object(me, snprintf(msg, 255, "修改帐号%s密码为%s！", id, pass));
    }
    else
        tell_object(me, "修改密码失败！");
    return 1;
}

// 改某ID的的身份验证密码
int CCmdWizard::chverifypass(CChar* me, int32_t target, char* arg)
{
    char tmp[80];
    const char *id, *pass;

    analyse_string(arg, tmp, 80);

    id   = arg;
    pass = tmp;

    if (change_verify_password(id, pass)) {
        char msg[255];
        tell_object(
            me, snprintf(msg, 255, "修改帐号%s的身份校验密码为%s！", id, pass));
    }
    else
        tell_object(me, "修改身份校验密码失败！");
    return 1;
}

int CCmdWizard::who(CChar* me, int32_t target, char* arg)
{
    iterator_user p;
    MAP2USER* list = users();
    CUser* who;
    char msg[255];

    typedef map<string, CUser*, less<string> > MYLIST;
    MYLIST list2;
    MYLIST::iterator p2;

    CMapping ip;
    int count1 = 0, count2 = 0;
    int count3 = 0, count4 = 0;

    for (p = list->begin(); p != list->end(); p++) {
        who              = p->second;
        const char* myip = get_ip(who);
        snprintf(msg, 255, "%s %s", myip, who->id(1));
        list2[msg] = who;

        if (!ip.query(myip)) {
            count1++;                          // IP计数
            if (!who->query_temp("net_dead"))  // 连线
                count2++;
        }

        count3++;

        if (!who->query_temp("net_dead")) count4++;

        ip.add(myip, 1);
    }

    tell_object(
        me, snprintf(msg, 255,
                     "\n当前在线玩家%d(%d)人。连入机器%d(%d)台。\n---------"
                     "------------------------------------------------------",
                     count4, count3, count2, count1));

    // 排序
    for (p2 = list2.begin(); p2 != list2.end(); ++p2) {
        who = p2->second;

        const char* area  = "";
        const char* place = "";
        CContainer* env   = who->environment();
        if (env) {
            area  = env->querystr("area");
            place = env->name(1);
        }
        tell_object(me, snprintf(msg, 255, "%s(%s)(%d)(%s/%s) (%s)",
                                 who->name(1), who->id(1), who->object_id(),
                                 place, area, get_ip(who)));
    }

    return 1;
}

// 死亡恢复
int CCmdWizard::recover(CChar* me, int32_t target, char* arg)
{
    CChar* target_char;

    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    mapping_value_t exp = target_char->query("death/combat_exp_loss");
    target_char->add("combat_exp", exp);

    LOG_INFO("%s恢复了" MAPPING_VALUE_FMT "点死亡经验！", target_char->name(1),
             exp);

    if (target_char->query("death/skill_loss")) {
        target_char->skill_death_recover();
    }

    target_char->del("death");

    tell_object(me, "恢复完成！");

    return 1;
}

// 监听信息
int CCmdWizard::snoop(CChar* me, int32_t target, const char* arg)
{
    CChar* target_char;
    char msg[255];

    if (strcmp(arg, "none") == 0) {
        target_char = g_channel.query_snooping(me);

        if (target_char && target_char->query_grant() >= me->query_grant())
            tell_object(target_char, snprintf(msg, 255, "%s停止了对你的监听。",
                                              me->name(1)));

        g_channel.snoop(me);
        tell_object(me, "解除监听。");
        return 1;
    }

    if (target == 0) {
        target_char = g_channel.query_snooping(me);

        if (target_char)
            tell_object(me, snprintf(msg, 255, "你当前正在监听%s的信息。",
                                     target_char->name(1)));
        else
            tell_object(me, "你没有监听任何人。");

        return 1;
    }

    if (!(target_char = find_player(target)))
        return notify_fail("没有这个人。");

    if (target_char == me) return notify_fail("用snoop none解除监听。");

    if (target_char->query_grant() >= me->query_grant())
        tell_object(
            target_char,
            snprintf(msg, 255, "%s开始监听你接收到的信息。", me->name(1)));

    tell_object(me, snprintf(msg, 255, "你开始监听%s接收到的信息。",
                             target_char->name(1)));

    g_channel.snoop(me, target_char);

    return 1;
}

// 重新生成场景！！

int CCmdWizard::chblk(CChar* me, int32_t target, char* arg)
{
    CChar* target_char;
    char msg[255], arg1[40];

    analyse_string(arg, arg1, 40);

    if (!(target_char = find_online(arg)))
        return notify_fail("你要关谁的频道。");
    if (is_wizard(target_char)) return notify_fail("不能关闭巫师的频道。");

    if (strcmp(arg1, "open") == 0) {
        target_char->del("chblk");
        tell_object(me, snprintf(msg, 255, "你打开了%s的交谈频道。",
                                 target_char->name(1)));
        tell_object(target_char,
                    snprintf(msg, 255, "%s打开了你的交谈频道。", me->name(1)));
    }
    else {
        target_char->set("chblk/all", g_current_time + 1800);
        tell_object(me, snprintf(msg, 255, "你关闭了%s的交谈频道。",
                                 target_char->name(1)));
    }

    return 1;
}

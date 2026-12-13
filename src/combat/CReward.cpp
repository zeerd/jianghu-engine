/**
 * @file CReward.cpp
 * @brief 战斗奖励函数 */

#include <windows.h>
#include <cstring>

#include "CReward.h"
#include "Channel.h"
#include "User.h"
#include "Container.h"
#include "Global.h"
#include "LuaHook.h"
#include "PartyConfig.h"

extern int g_current_time;

CReward::CReward() {}

// 计算受害者损失的经验
exp_t CReward::victim_lose(CChar* killer, CChar* victim)
{
    exp_t lose, exp_k, exp_v;

    if ((is_wizard(victim) && !is_wizard(killer))
        || (!is_wizard(victim) && is_wizard(killer)))
        return 0;

    exp_k                      = killer->query("combat_exp");
    exp_v                      = victim->query("combat_exp");
    mapping_value_t valid_lose = exp_v - victim->query("sk_exp");

    if (exp_k > exp_v)
        lose = 10 * exp_v / (exp_k + 1) * (4000 + exp_v) / 1500;
    else
        lose = (4000 + exp_v) / 150;

    if (lose > valid_lose) lose = valid_lose;
    if (lose < 0) lose = 0;
    return lose;
}

// 受害者死亡惩罚
void CReward::victim_penalty(CChar* victim)
{
    exp_t combat_exp_loss
        = (victim->query("combat_exp") - victim->query("sk_exp")) / 40;
    combat_exp_loss /= 4;

    if (combat_exp_loss < 0) combat_exp_loss = 0;

    victim->set("death/combat_exp_loss", combat_exp_loss);
    victim->add("combat_exp", -combat_exp_loss);
    victim->reset_level();
    victim->add("mds", 1);

    LOG_INFO("%s死了，损失" MAPPING_VALUE_FMT "点经验。", victim->name(),
             combat_exp_loss);
    victim->set("death/skill_loss", 1);
    victim->skill_death_penalty();
}

// 计算NK基础经验值
exp_t CReward::calc_nkgain_base(CChar* victim)
{
    mapping_value_t eff_dx = victim->query("combat_exp");
    mapping_value_t nkgain = victim->query("nkgain");

    if (!nkgain) {
        if (eff_dx > 667000)
            nkgain = 300;
        else if (eff_dx > 333000)
            nkgain = 255;
        else if (eff_dx > 100000)
            nkgain = 195;
        else if (eff_dx > 33000)
            nkgain = 150;
        else if (eff_dx > 17000)
            nkgain = 99;
        else if (eff_dx > 5000)
            nkgain = 75;
        else if (eff_dx > 2000)
            nkgain = 50;
        else
            nkgain = 35;
    }
    return nkgain;
}

// 计算组队经验奖励
// 有效经验取受害者的实战经验：它与 dx（全队最高历练折算）同量纲，
// 决定这次击杀能否折出正收益；nkgain 只决定奖励的量级
exp_t CReward::calc_party_exp(exp_t eff_dx, exp_t nkgain, exp_t cx)
{
    exp_t dx     = cx * 2 / 3 * 2 / 3;
    double times = (double)(eff_dx - dx / 2) / (double)(dx + 1);
    if (times > 2) times = 2;
    if (times < 0) times = 0;
    return static_cast<exp_t>(nkgain * times);
}

// 分配组队经验给队员
void CReward::distribute_party_exp(CChar* killer, CChar* victim, exp_t reward,
                                   exp_t cx, CUser* player1, CUser* player2,
                                   CUser* player3)
{
    char msg[255];
    exp_t paid[4]         = {0, 0, 0, 0};
    mapping_value_t count = killer->query_temp("party/battle_count");

    // 每人一份：按其实战经验相对全队最高历练的比值折算，再按 level*4+100 封顶；
    // 折算后为 0 的份额同样记在汇总里，否则「分红为 0」在日志里查无实据
    auto pay = [&](CChar* member, int slot) {
        double bili
            = (double)(member->query("combat_exp") + 1) / (double)(cx + 1);
        exp_t exp      = (int32_t)(reward * bili);
        exp_t nk_limit = member->query("level") * 4 + 100;
        if (exp > nk_limit) exp = nk_limit;
        paid[slot] = exp;
        member->add("combat_exp", exp);
        member->add("kill/nkgain", exp);
        tell_object(member, snprintf(msg, 255, "你杀死%s获得%d点NK经验！",
                                     victim->name(1), (int)exp));
    };

    pay(killer, 0);
    if (player1 && count >= 1) pay(player1, 1);
    if (player2 && count >= 2) pay(player2, 2);
    if (player3 && count >= 3) pay(player3, 3);

    LOG_INFO("NK组队分红 reward=" MAPPING_VALUE_FMT " cx=" MAPPING_VALUE_FMT
             " 队长=%s(" MAPPING_VALUE_FMT ") 队员1=" MAPPING_VALUE_FMT
             " 队员2=" MAPPING_VALUE_FMT " 队员3=" MAPPING_VALUE_FMT,
             reward, cx, killer->querystr("id"), paid[0], paid[1], paid[2],
             paid[3]);

    killer->delete_temp("party/battle_count");
}

// 无经验入账的统一出口：reason 说明是哪道闸拦下的，附双方身份与历练，
// 排查「杀怪不涨经验」时按前缀检索这一行即可定位
exp_t CReward::log_zero_gain(const char* reason, CChar* killer, CChar* victim)
{
    LOG_DEBUG("NK经验=0 原因=%s 击杀者=%s 等级=%d 历练=" MAPPING_VALUE_FMT
              " 受害者=%s 历练=" MAPPING_VALUE_FMT,
              reason, killer->querystr("id"), (int)killer->query("level"),
              killer->query("combat_exp"), victim->querystr("id"),
              victim->query("combat_exp"));
    return 0;
}

// NPC击杀经验奖励
exp_t CReward::nk_gain(CChar* killer, CChar* victim)
{
    exp_t reward, nkgain;
    char msg[255];
    CUser* player1 = nullptr;
    CUser* player2 = nullptr;
    CUser* player3 = nullptr;

    // 如果配置关闭组队经验，且击杀者处于组队中，直接返回 0
    if (!CPartyConfig::share_exp()) {
        if (killer->querystr_temp("party/master")[0]
            || killer->query_temp("party/number")) {
            // 夫妻组队不受 share_exp 限制
            if (!killer->query_temp("party/couple")) {
                return log_zero_gain("经验共享已关闭且击杀者在队伍中", killer,
                                     victim);
            }
        }
    }

    // 防止晕倒的NPC给其他人得经验
    if (DIFFERSTR(victim->querystr_temp("last_fainted_from"),
                  killer->querystr("id"))
        && !killer->querymap_temp("party")
        && DIFFERSTR(killer->querystr("couple/id"),
                     victim->querystr_temp("last_fainted_from"))) {
        LOG_INFO("%s was killed by [%s], but fainted by [%s].", victim->name(1),
                 killer->querystr("id"),
                 victim->querystr_temp("last_fainted_from"));
        return log_zero_gain("非最后晕倒者（单杀归属他人）", killer, victim);
    }

    if (DIFFERSTR(victim->querystr_temp("last_fainted_from"),
                  killer->querystr("id"))
        && killer->querymap_temp("party")) {
        if (killer->query_temp("party/number")) {
            CUser* pary_client
                = find_online(victim->querystr_temp("last_fainted_from"));
            if (!pary_client
                || !killer->query_temp(
                    snprintf(msg, 255, "party/friend_%s",
                             victim->querystr_temp("last_fainted_from"))))
                return log_zero_gain("组队分红：最后晕倒者离线或非本队好友",
                                     killer, victim);
            if (pary_client->query_temp("fight/fight_team")
                    != killer->query_temp("fight/fight_team")
                || !pary_client->query_temp("fight/is_fighting")
                || !killer->query_temp("fight/is_fighting")
                || DIFFERSTR((pary_client->environment())->querystr("name"),
                             (killer->environment())->querystr("name")))
                return log_zero_gain("组队分红：与晕倒者不同战斗或不在同一房间",
                                     killer, victim);
        }
        else if (killer->querystr_temp("party/master")[0]) {
            CUser* pary_master
                = find_online(victim->querystr_temp("last_fainted_from"));
            if (!pary_master
                || DIFFERSTR(killer->querystr_temp("party/master"),
                             victim->querystr_temp("last_fainted_from")))
                return log_zero_gain("队长链路：最后晕倒者离线或非本队队长",
                                     killer, victim);
            if (pary_master->query_temp("fight/fight_team")
                    != killer->query_temp("fight/fight_team")
                || !pary_master->query_temp("fight/is_fighting")
                || !killer->query_temp("fight/is_fighting")
                || DIFFERSTR((pary_master->environment())->querystr("name"),
                             (killer->environment())->querystr("name")))
                return log_zero_gain("队长链路：与晕倒者不同战斗或不在同一房间",
                                     killer, victim);
        }
    }

    // 得NPC的声望
    if (killer->query("level") < victim->query("level"))
        killer->add("repute", -victim->query("repute") / 10);

    // 不能杀同门派的NPC得经验
    if (killer->querymap("family")
        && EQUALSTR(killer->querystr("family/family_name"),
                    victim->querystr("family/family_name")))
        return log_zero_gain("同门派不发击杀经验", killer, victim);

    // 有效经验 = 受害者的实战经验：它与全队最高历练折出的 dx 同量纲
    const mapping_value_t eff_dx = victim->query("combat_exp");
    nkgain                       = calc_nkgain_base(victim);
    mapping_value_t cx           = killer->query("combat_exp");

    // 假如玩家处于组队状态且启用经验共享
    if (CPartyConfig::share_exp() && killer->query_temp("party/number")) {
        CContainer* env1       = killer->environment();
        const DTItemList* list = env1->get_item_list();
        for (auto val : *list) {
            CContainer* obj1 = val;
            if (!obj1->is_character()) continue;
            CChar* target = static_cast<CChar*>(obj1);
            if (!is_user(target)) continue;
            if (target->query_temp("fight/fight_team")
                    != killer->query_temp("fight/fight_team")
                || !target->query_temp("fight/is_fighting"))
                continue;
            if (killer->query_temp(snprintf(msg, 255, "party/friend_%s",
                                            target->querystr("id")))) {
                mapping_value_t tx = target->query("combat_exp");
                if (tx > cx) cx = tx;
                mapping_value_t n = killer->add_temp("party/battle_count", 1);
                if (n == 1)
                    player1 = static_cast<CUser*>(target);
                else if (n == 2)
                    player2 = static_cast<CUser*>(target);
                else if (n == 3)
                    player3 = static_cast<CUser*>(target);
            }
        }
    }

    reward = calc_party_exp(eff_dx, nkgain, cx);

    if (killer->query_temp("party/battle_count") > 0) {
        // 组队份额已在 distribute_party_exp 逐份入账并落日志，结算点不再入账
        distribute_party_exp(killer, victim, reward, cx, player1, player2,
                             player3);
        return 0;
    }
    if (reward <= 0)
        return log_zero_gain(
            "受害者历练不足以折出正收益（低于击杀者折半 dx/2）", killer,
            victim);
    return reward;
}

// PK惩罚
void CReward::pk_reward(CChar* killer, CChar* victim)
{
    char msg[255];
    count_t ki, vi;
    time_t t;
    time(&t);

    // 时间戳按 timestamp_t 存取：槽位是 64 位，不再截回 32 位
    const timestamp_t now = static_cast<timestamp_t>(t);
    if (now > killer->query("kill/free")) killer->del("kill/guilt");
    killer->set("kill/free", static_cast<timestamp_t>(t + 86400));

    ki = killer->query("kill/guilt");
    vi = killer->query("kill/guilt");

    const char* city = killer->querystr_temp("pending/PK_city");
    if (vi <= ki) {
        if (city[0])
            killer->add("kill/guilt", 50);
        else
            killer->add("kill/guilt", 10);
    }
    else {
        if (city[0])
            killer->add("kill/guilt", 10);
        else
            killer->add("kill/guilt", 5);
    }

    victim->add("kill/guilt", -20);
    if (victim->query("kill/guilt") < 0) victim->del("kill/guilt");

    killer->add("repute", (vi - ki) * 10);
    tell_object(killer, snprintf(msg, 255,
                                 "$HIY你PK玩家%s，获得了" MAPPING_VALUE_FMT
                                 "点声望。当前罪行" MAPPING_VALUE_FMT "。",
                                 victim->name(1), (vi - ki) * 10,
                                 killer->query("kill/guilt")));

    g_channel.do_channel(
        &g_channel, NULL, "sys",
        snprintf(msg, 255, "%s在%s行凶杀死%s。罪行：" MAPPING_VALUE_FMT "。",
                 killer->name(1), city[0] ? city : "野外", victim->name(1),
                 killer->query("kill/guilt")));

    // PK 结算落地（hooks.post_kill）：罪行档位、悬捕条件等数据集规则的时机，
    // guilt/repute 已更新、播报已发；返回值不消费，纯副作用通知
    CLuaHookCall post("post_kill");
    post.add_object(killer).add_object(victim);
    post.call();
}

// 处理PK奖励逻辑
void CReward::handle_pk_reward(CChar* killer, CChar* victim, int pkreward,
                               int pk_chang, exp_t lose, const char* killerid,
                               CContainer* env)
{
    char msg[255];
    victim->delete_temp("last_fainted_from");

    // PK 击杀者经验收益恒为 0（作者裁定的设计：PK 动机是仇杀与声望，非刷级），
    // 击杀者侧无经验入账；受害方损失由 lose 单独结算。
    const exp_t gain = 0;

    victim->set("kill/kill_time", g_current_time);
    victim->set("kill/last_killer", killerid);
    victim->add("kill/pklose", lose);
    victim->add("combat_exp", -lose);
    victim->reset_level();
    victim->set("death/combat_exp_loss", lose);
    victim->set("death/skill_loss", 1);
    victim->skill_death_penalty();
    victim->add("pds", 1);

    snprintf(msg, 255, "%s(%s)被%s(%s)杀了，损失" MAPPING_VALUE_FMT "点经验。",
             victim->name(1), victim->id(1), killer->name(1), killer->id(1),
             lose);
    g_channel.do_channel(&g_channel, NULL, "sys", msg);
    LOG_INFO("%s", msg);

    count_t ki, vi;
    int pk = 1;
    if (!(ki = killer->query_temp("pending/PK")))
        pk = 0;
    else {
        killer->delete_temp("pending/PK");
        if ((vi = victim->query_temp("pending/PK"))) {
            victim->delete_temp("pending/PK");
            if (vi < ki) pk = 0;
        }
    }
    if (!pkreward && pk) pk_reward(killer, victim);

    std::string ti1, ti2;
    if (killer->querymap("family"))
        ti1 = truncated_copy(killer->querystr("family/family_name"), 19);
    else
        ti1 = "百姓";
    if (victim->querymap("family"))
        ti2 = truncated_copy(victim->querystr("family/family_name"), 19);
    else
        ti2 = "百姓";

    if (pkreward)
        snprintf(msg, 255,
                 "%s%s在%s杀死仇敌%s%s，得经验" MAPPING_VALUE_FMT "点。",
                 ti1.c_str(), killer->name(), env->name(), ti2.c_str(),
                 victim->name(), gain);
    else
        snprintf(msg, 255, "%s%s在%s杀死%s%s，得经验" MAPPING_VALUE_FMT "点。",
                 ti1.c_str(), killer->name(), env->name(), ti2.c_str(),
                 victim->name(), gain);

    if (!pk_chang)
        g_channel.do_channel(&g_channel, 0, "rumor", msg);
    else
        tell_room(env, msg);
}

// 处理NPC击杀奖励
void CReward::handle_npc_kill_reward(CChar* killer, CChar* victim, exp_t reward)
{
    char msg[255];
    mapping_value_t nk_limit = killer->query("level") * 4 + 100;
    if (reward > nk_limit) reward = nk_limit;
    const exp_t capped_reward = reward;
    bool hook_overrode        = false;

    // 击杀奖励的数据集结算（彩票、经验倍率、朱果配额、固定保底经验）：
    // 每次玩家击杀 NPC 都先咨询挂点——nk_gain 的组队分红、晕倒归属、
    // 经验折算都可能把 reward 算成 0，若在咨询之前早返回，脚本写入的
    // 固定奖励会因这些上游因素失效。脚本在场则以其返回的 reward 入账，
    // 缺席/未返回则按 C++ 封顶值入账；咨询后仍 <=0 的奖励不入账、不发提示，
    // 但要落原因日志——静默会让「杀怪不涨经验」在日志里查无实据。
    CLuaHookCall hook("pre_kill_reward");
    if (hook.valid()) {
        hook.add_object(killer).add_object(victim).add_int(reward);
        if (hook.call() && !hook.result_is_nil()) {
            int64_t bonus = reward;
            if (hook.table_field_int("reward", bonus)) {
                reward        = static_cast<int32_t>(bonus);
                hook_overrode = true;
            }
        }
    }

    if (reward <= 0) {
        LOG_DEBUG("NK经验=0 原因=%s nk_gain=" MAPPING_VALUE_FMT
                  " 封顶=" MAPPING_VALUE_FMT
                  " 击杀者=%s 历练=" MAPPING_VALUE_FMT
                  " 受害者=%s 历练=" MAPPING_VALUE_FMT,
                  hook_overrode ? "挂点 pre_kill_reward 改写为 0"
                                : "nk_gain 回传 0（真因见上文日志）",
                  capped_reward, nk_limit, killer->querystr("id"),
                  killer->query("combat_exp"), victim->querystr("id"),
                  victim->query("combat_exp"));
        return;
    }

    killer->add("kill/nkgain", reward);
    killer->add("combat_exp", reward);

    tell_object(killer, snprintf(msg, 255, "你杀死%s获得%d点NK经验！",
                                 victim->name(1), (int)reward));

    // 经验入账后（hooks.post_kill_reward）：击杀结算收尾通知
    CLuaHookCall post("post_kill_reward");
    post.add_object(killer).add_object(victim).add_int(reward);
    post.call();
}

// 杀手奖励主函数
void CReward::killer_reward(CChar* killer, CChar* victim)
{
    exp_t lose;

    if (victim->query_attr(CChar::IS_USER)) {
        if (killer->query_attr(CChar::IS_USER)) {
            int pk_chang    = 0;
            CContainer* env = killer;
            while (env->environment()) env = env->environment();
            if (env->query("PK")) pk_chang = 1;

            int pkreward = 0;

            // 击杀结算（hooks.pre_kill_settle）：任一数据集规则命中
            // （如仇敌名单递减）则奖励加倍
            if (lua_hook_yes("pre_kill_settle", killer, victim)) pkreward++;

            const char* killerid = killer->querystr("id");
            lose                 = victim_lose(killer, victim);
            if (pkreward) lose = lose * 2;

            // 击杀结算判定落定后（hooks.post_kill_settle）
            CLuaHookCall post("post_kill_settle");
            post.add_object(killer).add_object(victim);
            post.call();

            handle_pk_reward(killer, victim, pkreward, pk_chang, lose, killerid,
                             env);
        }
        else {
            victim_penalty(victim);
            char msg[255];
            g_channel.do_channel(&g_channel, 0, "rumor",
                                 snprintf(msg, 255, "%s被%s杀死了。",
                                          victim->name(), killer->name()));
        }
    }
    else {  // NPC is the victim
        if (killer->query_attr(CChar::IS_USER)) {
            exp_t reward;
            if (killer->querystr_temp("party/master")[0]) {
                CUser* pary_master
                    = find_online(killer->querystr_temp("party/master"));
                if (pary_master
                    && pary_master->query_temp("fight/fight_team")
                           == killer->query_temp("fight/fight_team")
                    && pary_master->query_temp("fight/is_fighting")
                    && killer->query_temp("fight/is_fighting")
                    && EQUALSTR((pary_master->environment())->querystr("name"),
                                (killer->environment())->querystr("name"))) {
                    reward = nk_gain(pary_master, victim);
                }
                else {
                    reward = nk_gain(killer, victim);
                }
            }
            else {
                reward = nk_gain(killer, victim);
            }

            handle_npc_kill_reward(killer, victim, reward);
        }
        killer->add("mks", 1);
    }
}

//---------------------------------------------------------
// [LuaBind] auto-managed bindings
//---------------------------------------------------------
#include "LuaBindIncludes.h"  // NOLINT (needed for scattered binds)

// killer_reward(killer, victim) - 击杀奖励（对应 g_Reward.Killer_Reward）
// 野外怪等 Lua 脚本 die() 中给凶手发经验/声望用（原 CNmonster::reward_exp）
int l_killer_reward(lua_State* L)
{
    CChar* killer = lua_check_char(L, 1);
    CChar* victim = lua_check_char(L, 2);
    if (killer && victim) g_reward.killer_reward(killer, victim);
    return 0;
}

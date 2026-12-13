// test_char_fight.cpp - Unit tests for CharFight.cpp (武器/战斗触发/比试).
//
//
//
#include "pch.h"
#include "Char.h"
#include "User.h"
#include "Npc.h"
#include "Room.h"
#include "Item.h"
#include "AutoFight.h"  // CAutoFight::start_* 摘 call_out
#include "Combatd.h"
#include "Global.h"
#include "LuaEngine.h"
#include "CombatConfig.h"
#include "test_lua_env.h"
#include "mock/mock_itemmgr.h"

extern char g_notify_fail_msg[512];

class CharFightTest : public ::testing::Test {
protected:
    CChar* ch = nullptr;
    void SetUp() override
    {
        ensure_lua_env();
        // 本文件测 init 的仇恨自动开战：记仇开关须开，set_killer 才写名单
        g_combat_config.set("grudge", 1);
        ch = new CChar();
        ch->set("name", "f");
        ch->set("id", "f1");
        ch->set("hp", (long)100);
        ch->set("eff_hp", (long)100);
        ch->set("max_hp", (long)100);
    }
    void TearDown() override
    {
        g_combat_config.set("grudge", 0);  // 复位默认，避免污染同分片其他用例
        delete ch;
    }
};

// ---------------- query_weapon / left / shield ----------------
TEST_F(CharFightTest, QueryWeapon_Empty)
{
    EXPECT_EQ(ch->query_weapon(), nullptr);
    EXPECT_EQ(ch->query_left_weapon(), nullptr);
}

// ---------------- query_unarmed ----------------
TEST_F(CharFightTest, QueryUnarmed_None) { EXPECT_EQ(ch->query_unarmed(), 0); }

TEST_F(CharFightTest, QueryUnarmed_MaxOfSkills)
{
    ch->set_skill("unarmed", 10);
    ch->set_skill("strike", 30);
    ch->set_skill("claw", 20);
    EXPECT_EQ(ch->query_unarmed(), 30);
}

// 计入与否由技能脚本的 str_bonus 声明判定，引擎不持有种类清单：
// 清单外但已声明的技能照样计入
TEST_F(CharFightTest, QueryUnarmed_StrBonusDeclaredOutsideLegacyList)
{
    ch->set_skill("str_bonus_sample", 500);
    EXPECT_EQ(ch->query_unarmed(), 500);
}

// 未声明的技能等级不计入
TEST_F(CharFightTest, QueryUnarmed_NoStrBonusDeclarationIgnored)
{
    ch->set_skill("blade", 500);
    EXPECT_EQ(ch->query_unarmed(), 0);
}

// 腿法属空手种类但显式不计加成：例外由脚本声明，不靠清单缺项表达
TEST_F(CharFightTest, QueryUnarmed_LegStrBonusFalseIgnored)
{
    ch->set_skill("leg", 500);
    EXPECT_EQ(ch->query_unarmed(), 0);
}

// ---------------- query_action ----------------
TEST_F(CharFightTest, QueryAction_Human)
{
    ch->set("race", "人类");
    CMapping* m = ch->query_action();
    EXPECT_NE(m, nullptr);
    EXPECT_NE(m->querystr("action")[0], '\0');
}

TEST_F(CharFightTest, QueryAction_Beast)
{
    ch->set("race", "野兽");
    CVector verbs;
    verbs.append("bite");
    ch->set("verbs", verbs);
    CMapping* m = ch->query_action();
    ASSERT_NE(m, nullptr);
    // 单一 verb 确定性命中动作表：文案与伤害系数一一对应
    EXPECT_STREQ("$N扑上来张嘴往$n的$l狠狠地一咬", m->querystr("action"));
    EXPECT_EQ(20, m->query("damage"));
}

// 绕过 set_beast_verbs 直接塞进 dbase 的表外动词：动作表查不到就退回缺省攻击，
// 不让脏动词拿到别人的文案与伤害
TEST_F(CharFightTest, QueryAction_BeastUnknownVerbFallsBackToDefault)
{
    ch->set("race", "野兽");
    CVector verbs;
    verbs.append("bogus");
    ch->set("verbs", verbs);
    CMapping* m = ch->query_action();
    ASSERT_NE(m, nullptr);
    EXPECT_STREQ("$N攻击$n的$l。", m->querystr("action"));
    EXPECT_EQ(0, m->query("damage"));
}

TEST_F(CharFightTest, QueryAction_Default)
{
    ch->set("race", "妖怪");  // neither human nor beast
    CMapping* m = ch->query_action();
    EXPECT_STREQ(m->querystr("action"), "$N攻击$n的$l。");
}

// ---------------- init (auto-fight triggers) ----------------
TEST_F(CharFightTest, Init_NotFightingNoTrigger)
{
    CChar* other = new CChar();
    other->set("id", "o1");
    ch->init(other);  // 三个 auto_fight 分支都不中 -> 不触发
    EXPECT_EQ(0, ch->query_temp("looking_for_trouble"));
    EXPECT_FALSE(ch->is_fighting());
    delete other;
}

TEST_F(CharFightTest, Init_AggressiveUser)
{
    CUser* other = new CUser();
    other->set("id", "o2");
    other->set("name", "玩家");
    ch->set("attitude", "aggressive");
    CContainer* room = new CContainer();
    ch->move(room);
    other->move(room);
    ch->init(other);  // aggressive 分支 -> CAutoFight::auto_fight 排程
    // 契约：auto_fight 已触发（AutoFight.cpp 置 looking_for_trouble）
    EXPECT_EQ(1, ch->query_temp("looking_for_trouble"));
    ch->move(nullptr);
    other->move(nullptr);
    delete other;
    delete room;
}

// ---------------- is_defeated ----------------
TEST_F(CharFightTest, IsDefeated_Winner)
{
    CChar* winner = new CChar();
    winner->set("id", "w1");
    winner->set("name", "胜者");
    CChar* failer = new CChar();
    failer->set("id", "l1");
    CContainer* room = new CContainer();
    winner->move(room);
    failer->move(room);
    winner->is_defeated(winner, failer);  // winner == this -> 消息（mock）
    // 契约：is_defeated 是纯消息函数，不产生战斗状态
    EXPECT_FALSE(winner->is_fighting(failer));
    winner->move(nullptr);
    failer->move(nullptr);
    delete winner;
    delete failer;
    delete room;
}

TEST_F(CharFightTest, IsDefeated_NotWinner)
{
    CChar* winner = new CChar();
    winner->set("id", "w2");
    CChar* failer = new CChar();
    failer->set("id", "l2");
    ch->is_defeated(winner, failer);  // this != winner -> no-op
    // 对照组：非胜者分支同样无状态变化
    EXPECT_FALSE(ch->is_fighting(failer));
    delete winner;
    delete failer;
}

// ---------------- cmd_hit_ob ----------------
TEST_F(CharFightTest, CmdHitOb_NoEnv)
{
    CChar* foe = new CChar();
    foe->set("id", "h1");
    char arg[] = "";
    EXPECT_EQ(ch->cmd_hit_ob(foe, arg), 0);  // no environment -> notify_fail
    delete foe;
}

TEST_F(CharFightTest, CmdHitOb_NoFightRoom)
{
    CContainer* room = new CContainer();
    room->set("no_fight", (long)1);
    ch->move(room);
    CChar* foe = new CChar();
    foe->set("id", "h2");
    foe->move(room);
    char arg[] = "";
    EXPECT_EQ(ch->cmd_hit_ob(foe, arg), 0);  // no_fight -> notify_fail
    ch->move(nullptr);
    foe->move(nullptr);
    delete foe;
    delete room;
}

TEST_F(CharFightTest, CmdHitOb_DifferentEnv)
{
    CContainer* room = new CContainer();
    ch->move(room);
    CChar* foe = new CChar();
    foe->set("id", "h3");  // foe has no env -> different
    char arg[] = "";
    EXPECT_EQ(ch->cmd_hit_ob(foe, arg), 0);
    ch->move(nullptr);
    delete foe;
    delete room;
}

// ---------------- cmd_hit_ob 等级门：玩家互斗需双方 >= 75 级 ----------------
// 玩家互斗的等级限制是数据集规则（hooks.pre_hit，默认声明见
// lua-default/data/hooks.lua）：两例的拒绝文案由默认数据集给出，规则缺席时
// C++ 不做任何等级判断。
static CUser* MakeGateUser(const char* name, const char* id, long level)
{
    CUser* u = new CUser();
    u->set_name(name, id);
    u->set("level", level);
    u->set("hp", (long)100);
    u->set("eff_hp", (long)100);
    return u;
}

TEST_F(CharFightTest, CmdHitOb_LevelGate_LowLevelUsersRejected)
{
    CContainer* room = new CContainer();
    CUser* attacker  = MakeGateUser("刺客", "lv_gate_a", 50);
    CUser* victim    = MakeGateUser("路人", "lv_gate_v", 50);
    attacker->move(room);
    victim->move(room);

    g_notify_fail_msg[0] = '\0';
    char arg[]           = "";
    EXPECT_EQ(attacker->cmd_hit_ob(victim, arg), 0);
    EXPECT_STREQ(g_notify_fail_msg, "才入江湖，何必动刀动枪。");

    victim->move(nullptr);
    attacker->move(nullptr);
    delete victim;
    delete attacker;
    delete room;
}

TEST_F(CharFightTest, CmdHitOb_LevelGate_PassedThenBusyRejected)
{
    CContainer* room = new CContainer();
    CUser* attacker  = MakeGateUser("刺客", "lv_gate_a2", 75);
    CUser* victim    = MakeGateUser("路人", "lv_gate_v2", 75);
    attacker->move(room);
    victim->move(room);
    attacker->start_busy(1);

    g_notify_fail_msg[0] = '\0';
    char arg[]           = "";
    EXPECT_EQ(attacker->cmd_hit_ob(victim, arg), 0);
    EXPECT_STREQ(g_notify_fail_msg, "你现在正忙着。")
        << "双方已达等级，准入门放行后应落到 busy 判定";

    victim->move(nullptr);
    attacker->move(nullptr);
    delete victim;
    delete attacker;
    delete room;
}

// 等级限制纯由数据集给出：规则缺席时同场景的 50 级互斗越过等级判定，直接落到
// busy 判定——cmd_hit_ob 本身不内置等级门。
TEST_F(CharFightTest, CmdHitOb_NewbieGateAbsent_AllowsPastGate)
{
    lua_State* L = CLuaEngine::instance()->get_state();
    EXPECT_EQ(luaL_dostring(L,
                            "__orig_cr_lv = hooks.pre_hit;"
                            "hooks.pre_hit = nil"),
              LUA_OK);

    CContainer* room = new CContainer();
    CUser* attacker  = MakeGateUser("刺客", "lv_gate_a3", 50);
    CUser* victim    = MakeGateUser("路人", "lv_gate_v3", 50);
    attacker->move(room);
    victim->move(room);
    attacker->start_busy(1);

    g_notify_fail_msg[0] = '\0';
    char arg[]           = "";
    EXPECT_EQ(attacker->cmd_hit_ob(victim, arg), 0);
    EXPECT_STREQ(g_notify_fail_msg, "你现在正忙着。")
        << "规则缺席 → 不做等级判定，落到 busy";

    victim->move(nullptr);
    attacker->move(nullptr);
    delete victim;
    delete attacker;
    delete room;

    EXPECT_EQ(luaL_dostring(L,
                            "if __orig_cr_lv then "
                            "hooks.pre_hit = __orig_cr_lv end "
                            "__orig_cr_lv = nil"),
              LUA_OK);
}

// ---------------- CCombatd::fight: 连击链后的追加攻击钩子 ----------------
class CharFightHookTest : public CharFightTest {
protected:
    CContainer fight_room;
    CChar* victim = nullptr;

    void SetUp() override
    {
        CharFightTest::SetUp();
        fight_room.set_name("room", "fight_hook_room");
        victim = new CChar();
        victim->set("name", "v");
        victim->set("id", "fv1");
        ch->set("hp", (long)100000);
        ch->set("eff_hp", (long)100000);
        ch->set("max_hp", (long)100000);
        victim->set("hp", (long)100000);
        victim->set("eff_hp", (long)100000);
        victim->set("max_hp", (long)100000);
        ch->move(&fight_room);
        victim->move(&fight_room);
    }

    void TearDown() override
    {
        ch->move(nullptr);
        victim->move(nullptr);
        CharFightTest::TearDown();
        delete victim;
        victim = nullptr;
    }
};

// 空手备战连击（prepare_count>1 且无武器）：追加一次快击且 flag 复位
TEST_F(CharFightHookTest, Fight_QuickPrepareCombo_ExecutesAndResets)
{
    // prepare_skill 要求 mapped_to 技能已学且基础技能可加载
    ch->set_skill("test_a", 30);
    ch->set_skill("test_b", 30);
    ch->prepare_skill("unarmed", "test_a");
    ch->prepare_skill("finger", "test_b");
    EXPECT_EQ(ch->query_skill_prepare()->get_count(), 2);

    g_combatd.fight(ch, victim);

    EXPECT_EQ(ch->query_temp("action_flag"), 0)
        << "连击后 action_flag 必须复位";
}

// 回合事件三钩子：pre_fight 出手前 → post_attack 整招收尾 → post_fight
// 连击链后；三者返回值均不消费（post 只佐笔）
TEST_F(CharFightHookTest, FightHooks_FireInOrder)
{
    lua_State* L = CLuaEngine::instance()->get_state();
    ASSERT_EQ(luaL_dostring(L,
                            "_G.__fh = ''"
                            "hooks.pre_fight = function() "
                            "_G.__fh = _G.__fh .. 'pre_fight;' end "
                            "hooks.post_attack = function() "
                            "_G.__fh = _G.__fh .. 'post_attack;' end "
                            "hooks.post_fight = function() "
                            "_G.__fh = _G.__fh .. 'post_fight;' end"),
              LUA_OK);

    ch->set_skill("test_a", 30);
    ch->prepare_skill("unarmed", "test_a");
    g_combatd.fight(ch, victim);

    lua_getglobal(L, "__fh");
    std::string seq = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    luaL_dostring(L,
                  "hooks.pre_fight = nil hooks.post_attack = nil "
                  "hooks.post_fight = nil _G.__fh = nil");

    EXPECT_NE(seq.find("pre_fight;"), std::string::npos);
    EXPECT_NE(seq.find("post_fight;"), std::string::npos);
    EXPECT_NE(seq.find("post_attack;"), std::string::npos)
        << "整招收尾（武器特效后）应触发 post_attack";
    EXPECT_LT(seq.find("pre_fight;"), seq.find("post_attack;"));
    EXPECT_LT(seq.find("post_attack;"), seq.find("post_fight;"));
}

// combatd_query 绑定：无该键时返回数值
TEST_F(CharFightHookTest, CombatdQuery_ReturnsNumber)
{
    lua_State* L = CLuaEngine::instance()->get_state();
    ASSERT_EQ(luaL_dostring(L, "_G.__cdq = combatd_query('no_such_key')"),
              LUA_OK);
    lua_getglobal(L, "__cdq");
    EXPECT_TRUE(lua_isnumber(L, -1));
    lua_pop(L, 1);
    luaL_dostring(L, "_G.__cdq = nil");
}

// ---------------- 深路：左手武器/盾、野兽默认动作、init 自动战两支
// ----------------

TEST_F(CharFightTest, QueryLeftWeaponAndShieldWithEquippedHand)
{
    auto* blade = new CItem();
    blade->set("id", "leftblade");
    blade->set("skill_type", "sword");
    blade->set("armor_type", "shield");
    blade->move(ch);
    (*ch->get_equip_list())[WIELD_LEFT_HAND] = blade->object_id();

    EXPECT_EQ(blade, ch->query_left_weapon()) << "左手武器命中并返回(46,49)";
}

TEST_F(CharFightTest, QueryActionBeastWithoutVerbsUsesDefault)
{
    ch->set("race", "野兽");
    CMapping* m = ch->query_action();
    ASSERT_NE(m, nullptr);
    EXPECT_NE(m->querystr("action")[0], '\0') << "无 verbs 走默认文案(140)";
    EXPECT_EQ(0, m->query("damage")) << "默认伤害 0(141)";
}

TEST_F(CharFightTest, InitHatredMarksLookingForTrouble)
{
    auto* a = new CChar();
    a->set_name("甲", "init_a");
    auto* b = new CUser();
    b->set_name("乙", "init_b");
    b->set("id", "init_b");

    a->set_killer(b);  // 名单记角色 id，init(b) 读得到 → hatred 自动战排程
    a->init(b);

    EXPECT_EQ(1, a->query_temp("looking_for_trouble"))
        << "hatred 自动战已排程(67)";

    a->remove_call_out(&CAutoFight::start_hatred);  // 悬垂 call_out 防护
    delete a;
    b->move(nullptr);
    delete b;
}

TEST_F(CharFightTest, InitVendettaMarksLookingForTrouble)
{
    auto* a = new CChar();
    a->set_name("丙", "init_c");
    a->set("vendetta_mark", "血仇");
    auto* b = new CUser();
    b->set_name("丁", "init_d");
    b->set("id", "init_d");
    b->set("vendetta/血仇", 1);

    a->init(b);

    EXPECT_EQ(1, a->query_temp("looking_for_trouble"))
        << "vendetta 自动战已排程(71)";

    a->remove_call_out(&CAutoFight::start_vendetta);  // 悬垂 call_out 防护
    delete a;
    b->move(nullptr);
    delete b;
}

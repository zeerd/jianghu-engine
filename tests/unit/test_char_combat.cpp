// test_char_combat.cpp - Unit tests for CharCombat.cpp (伤害/忙乱/killer).
//
//
//
#include "pch.h"
#include "Char.h"
#include "User.h"
#include "test_lua_env.h"
#include "test_state_recorder.h"
#include "CombatConfig.h"

extern char g_notify_fail_msg[512];

class CharCombatTest : public ::testing::Test {
protected:
    CChar* ch  = nullptr;
    CChar* foe = nullptr;
    void SetUp() override
    {
        // 本文件测杀意名单：记仇开关须开，set_killer 才写名单
        g_combat_config.set("grudge", 1);

        ch = new CChar();
        ch->set("name", "c");
        ch->set("id", "c1");
        ch->set("hp", (long)100);
        ch->set("eff_hp", (long)100);
        ch->set("max_hp", (long)100);
        ch->set("mp", (long)50);
        ch->set("max_mp", (long)50);
        foe = new CChar();
        foe->set("name", "foe");
        foe->set("id", "f1");
    }
    void TearDown() override
    {
        g_combat_config.set("grudge", 0);  // 复位默认，避免污染同分片其他用例

        delete ch;
        delete foe;
    }
};

// ---------------- receive_damage ----------------
TEST_F(CharCombatTest, ReceiveDamage_ReducesHp)
{
    damage_t d = ch->receive_damage("hp", 30, foe);
    EXPECT_EQ(d, 30);
    EXPECT_EQ(ch->query("hp"), 70);
}

TEST_F(CharCombatTest, ReceiveDamage_NegativeIgnored)
{
    EXPECT_EQ(ch->receive_damage("hp", -5, foe), 0);
    EXPECT_EQ(ch->receive_damage("bad_type", 10, foe), 0);
}

TEST_F(CharCombatTest, ReceiveDamage_ZeroesHp)
{
    ch->receive_damage("hp", 200, foe);
    EXPECT_EQ(ch->query("hp"), -1);
}

// ---------------- receive_wound ----------------
TEST_F(CharCombatTest, ReceiveWound_ReducesEffHp)
{
    damage_t d = ch->receive_wound("hp", 40, foe);
    EXPECT_EQ(d, 40);
    EXPECT_EQ(ch->query("eff_hp"), 60);
    // hp follows down to eff if hp > eff
    EXPECT_LE(ch->query("hp"), 60);
}

TEST_F(CharCombatTest, ReceiveWound_NegativeIgnored)
{
    EXPECT_EQ(ch->receive_wound("hp", -1, foe), 0);
    EXPECT_EQ(ch->receive_wound("xx", 5, foe), 0);
}

// ---------------- receive_curing ----------------
TEST_F(CharCombatTest, ReceiveCuring_RaisesEffHp)
{
    ch->set("eff_hp", (long)50);
    damage_t h = ch->receive_curing("hp", 30);
    EXPECT_EQ(h, 30);
    EXPECT_EQ(ch->query("eff_hp"), 80);
}

TEST_F(CharCombatTest, ReceiveCuring_ClampsToMax)
{
    ch->set("eff_hp", (long)90);
    damage_t h = ch->receive_curing("hp", 100);
    EXPECT_EQ(h, 10);  // only up to max 100
    EXPECT_EQ(ch->query("eff_hp"), 100);
}

TEST_F(CharCombatTest, ReceiveCuring_NegativeIgnored)
{
    EXPECT_EQ(ch->receive_curing("hp", -5), 0);
    EXPECT_EQ(ch->receive_curing("bad", 5), 0);
}

// ---------------- receive_healing ----------------
TEST_F(CharCombatTest, ReceiveHealing_RaisesHp)
{
    ch->set("hp", (long)40);
    ch->set("eff_hp", (long)100);
    damage_t h = ch->receive_healing("hp", 30);
    EXPECT_EQ(h, 30);
    EXPECT_EQ(ch->query("hp"), 70);
}

TEST_F(CharCombatTest, ReceiveHealing_NoOverheal)
{
    // hp already >= eff -> no healing
    ch->set("hp", (long)100);
    ch->set("eff_hp", (long)100);
    EXPECT_EQ(ch->receive_healing("hp", 30), 0);
}

TEST_F(CharCombatTest, ReceiveHealing_Clamps)
{
    ch->set("hp", (long)90);
    ch->set("eff_hp", (long)100);
    damage_t h = ch->receive_healing("hp", 50);
    EXPECT_EQ(h, 10);
    EXPECT_EQ(ch->query("hp"), 100);
}

// ---------------- receive_poison ----------------
TEST_F(CharCombatTest, ReceivePoison)
{
    ch->set("hp", (long)100);
    ch->set("eff_hp", (long)100);
    damage_t d = ch->receive_poison("hp", 20, "poison");
    EXPECT_GE(d, 0);
}

// ---------------- hooks.pre_receive / post_receive: 调用点实参契约
// ----------------
TEST_F(CharCombatTest, Receive_HookDispatchesAllKinds)
{
    lua_State* L = ensure_lua_env();
    ASSERT_EQ(luaL_dostring(
                  L,
                  "_G.__orig_receive = hooks.post_receive\n"
                  "_G.__orig_pre_receive = hooks.pre_receive\n"
                  "_G.__recv_log = ''\n"
                  "local function cap(prefix)\n"
                  "    return function(kind, me, who, attr, amount)\n"
                  "        _G.__recv_log = _G.__recv_log .. string.format(\n"
                  "            '%s%s|%s|%d|%s|%s;', prefix, kind, attr, "
                  "amount,\n"
                  "            who and who:id(1) or '-', me:id(1))\n"
                  "    end\n"
                  "end\n"
                  "hooks.pre_receive = cap('pre:')\n"
                  "hooks.post_receive = cap('post:')"),
              LUA_OK);

    ch->receive_damage("hp", 30, foe);
    ch->receive_wound("hp", 20, foe);
    ch->receive_curing("hp", 10);
    ch->receive_healing("hp", 5);

    // 无效输入与无实际生效的调用不征询也不通知
    ch->receive_damage("hp", -5, foe);
    ch->receive_damage("bad", 10, foe);
    ch->receive_curing("bad", 5);
    ch->receive_curing("hp", 0);
    ch->set("hp", (long)90);  // hp 已等于 eff_hp，不再补
    ch->receive_healing("hp", 5);

    lua_getglobal(L, "__recv_log");
    ASSERT_TRUE(lua_isstring(L, -1));
    EXPECT_STREQ(lua_tostring(L, -1),
                 "pre:damage|hp|30|f1|c1;post:damage|hp|30|f1|c1;"
                 "pre:wound|hp|20|f1|c1;post:wound|hp|20|f1|c1;"
                 "pre:curing|hp|10|-|c1;post:curing|hp|10|-|c1;"
                 "pre:healing|hp|5|-|c1;post:healing|hp|5|-|c1;");
    lua_pop(L, 1);

    EXPECT_EQ(luaL_dostring(L,
                            "hooks.post_receive = _G.__orig_receive\n"
                            "hooks.pre_receive = _G.__orig_pre_receive\n"
                            "_G.__orig_receive = nil\n"
                            "_G.__orig_pre_receive = nil\n"
                            "_G.__recv_log = nil"),
              LUA_OK);
}

TEST_F(CharCombatTest, Receive_BigbossAccumulatesOnlyWithAttacker)
{
    ensure_lua_env();

    // 普通角色不累加
    EXPECT_EQ(ch->receive_damage("hp", 30, foe), 30);
    EXPECT_EQ(ch->querymap_temp("bigboss"), nullptr);

    // 大 BOSS 的环境伤害（无攻击者）不累加
    ch->set("bigboss", (long)1);
    EXPECT_EQ(ch->receive_damage("hp", 30, NULL), 30);
    EXPECT_EQ(ch->query("hp"), 40);
    EXPECT_EQ(ch->querymap_temp("bigboss"), nullptr);
}

// ---------------- busy / interrupt ----------------
TEST_F(CharCombatTest, StartBusyByCount)
{
    ch->start_busy(3, NULL, NULL);
    EXPECT_TRUE(ch->is_busy());
}

TEST_F(CharCombatTest, StartBusyFunction)
{
    ch->start_busy((BUSYFUNCTION*)NULL, NULL);  // null busy -> ignored
    ch->start_busy(2, NULL, NULL);
    EXPECT_TRUE(ch->is_busy());
}

TEST_F(CharCombatTest, InterruptMe)
{
    ch->start_busy(5, NULL, NULL);
    ch->interrupt_me(foe, "hit");  // no interrupt fn -> no-op
    EXPECT_TRUE(ch->is_busy());
}

// ---------------- killers ----------------
TEST_F(CharCombatTest, SetAndRemoveKiller)
{
    // 名单以角色 id 为键，写/销/读同一口径：set 之后读得到，remove 之后读不到
    ch->set_killer(foe);
    EXPECT_TRUE(ch->is_killing(foe));
    ch->remove_killer(foe);
    EXPECT_FALSE(ch->is_killing(foe));
    ch->set_killer(foe);
    EXPECT_TRUE(ch->is_killing(foe));
}

TEST_F(CharCombatTest, RemoveAllKiller)
{
    ch->set_killer(foe);
    EXPECT_TRUE(ch->is_killing(foe));
    ch->remove_all_killer();
    EXPECT_FALSE(ch->is_killing(foe));
}

TEST_F(CharCombatTest, IsKillingMatchesOnlyListedFoe)
{
    // 按 id 精确匹配：名单里没有的人读出来仍是假，不会整表误判为真
    CChar other;
    other.set("id", "f2");
    ch->set_killer(foe);
    EXPECT_TRUE(ch->is_killing(foe));
    EXPECT_FALSE(ch->is_killing(&other));
}

TEST_F(CharCombatTest, KillAndFightOb)
{
    // fight_ob -> cmd_hit_ob：无环境 → notify_fail 拒绝且不开战
    ch->kill_ob(foe);
    ch->fight_ob(foe);
    EXPECT_STREQ(g_notify_fail_msg, "此地禁止战斗!");
    EXPECT_FALSE(ch->is_fighting());
}

extern MAP2USER g_user_list;

// 忙碌钩子探针：真值保留 / 假值清除 / 中断放行
namespace {
// continue_action/interrupt_me 是 protected：派生类 using 暴露给直测
struct BusyExposedChar : CChar {
    using CChar::continue_action;
    using CChar::interrupt_me;
};
int g_busy_calls    = 0;
char g_intr_how[40] = {0};
int ProbeBusyKeep(CChar*)
{
    ++g_busy_calls;
    return 1;
}
int ProbeBusyDrop(CChar*)
{
    ++g_busy_calls;
    return 0;
}
int ProbeIntrClear(CChar*, CChar*, const char* how)
{
    strncpy(g_intr_how, how, sizeof(g_intr_how) - 1);
    return 1;
}
}  // namespace

// ---------------- 晕倒链：无 who 时按 last_damage_from 补记 ----------------
TEST_F(CharCombatTest, ReceiveDamage_FaintedNoWho_MarksFaint)
{
    auto* killer = new CUser();
    killer->set("id", "atk1");
    g_user_list[killer->object_id()] = killer;

    ch->set("hp", (long)5);
    ch->set_temp("last_damage_from", killer->object_id());

    EXPECT_EQ(10, ch->receive_damage("hp", 10, nullptr));
    EXPECT_EQ(-1, ch->query("hp")) << "血量打穿";
    EXPECT_STREQ(killer->id(1), ch->querystr_temp("last_fainted_from"))
        << "补记打晕者（字符串型临时量）(68,72)";

    g_user_list.erase(killer->object_id());
    delete killer;
}

TEST_F(CharCombatTest, ReceiveWound_FaintedNoWho_MarksFaintForUser)
{
    auto* killer = new CUser();
    killer->set("id", "atk2");
    g_user_list[killer->object_id()] = killer;

    auto* vic = new CUser();  // 用户受害者 → 123 排 remove_faint 回执
    vic->set("id", "vic2");
    vic->set("hp", (long)5);
    vic->set("eff_hp", (long)5);
    vic->set("max_hp", (long)5);
    vic->set_temp("last_damage_from", killer->object_id());

    EXPECT_EQ(10, vic->receive_wound("hp", 10, nullptr));
    EXPECT_EQ(-1, vic->query("eff_hp")) << "伤值打穿";
    EXPECT_STREQ(killer->id(1), vic->querystr_temp("last_fainted_from"))
        << "补记打晕者（字符串型临时量）(117,121,122)";

    g_user_list.erase(killer->object_id());
    delete killer;
    vic->move(nullptr);
    delete vic;
}

// ---------------- 归因重定向：宠物的主人吃账（damage 侧带 verbose 日志） -----
TEST_F(CharCombatTest, ReceiveDamage_OwnerRedirectAndVerboseLog)
{
    auto* owner = new CUser();
    owner->set("id", "boss1");
    owner->set("grant", (long)CMainObject::GRANT_WIZARD);
    owner->set("env/combat", "verbose");
    g_user_list[owner->object_id()] = owner;

    auto* pet = new CUser();
    pet->set("id", "pet1");
    pet->set("owner", owner->object_id());

    EXPECT_EQ(10, ch->receive_damage("hp", 10, pet));
    EXPECT_EQ((long)owner->object_id(),
              (long)ch->query_temp("last_damage_from"))
        << "记账记到主人头上(53-55)；verbose 日志路(82)随之执行";
    EXPECT_EQ(90, ch->query("hp"));

    g_user_list.erase(owner->object_id());
    delete owner;
    pet->move(nullptr);
    delete pet;
}

TEST_F(CharCombatTest, ReceiveWound_OwnerRedirect)
{
    auto* owner = new CUser();
    owner->set("id", "boss2");
    g_user_list[owner->object_id()] = owner;

    auto* pet = new CUser();
    pet->set("id", "pet2");
    pet->set("owner", owner->object_id());

    EXPECT_EQ(10, ch->receive_wound("hp", 10, pet));
    EXPECT_EQ((long)owner->object_id(),
              (long)ch->query_temp("last_damage_from"))
        << "伤账同样记录主人(102-103)";
    EXPECT_EQ(90, ch->query("eff_hp"));

    g_user_list.erase(owner->object_id());
    delete owner;
    pet->move(nullptr);
    delete pet;
}

// ---------------- 中毒加成：毒师下手伤害加倍 ----------------
TEST_F(CharCombatTest, ReceivePoison_SkillBonusDoublesDamage)
{
    auto* killer = new CUser();
    killer->set("id", "poi1");
    killer->set_skill("poison", 100);
    g_user_list[killer->object_id()] = killer;

    ch->set_temp("condition/who_test_poi", killer->object_id());

    EXPECT_EQ(10, ch->receive_poison("hp", 10, "test_poi"))
        << "返回值仍是基础伤";
    EXPECT_EQ(100 - 20, ch->query("hp"))
        << "毒伤加成 10*(100/100+1)=20(286-288)";
    EXPECT_EQ(100 - 10, ch->query("eff_hp")) << "wound 照常结算";

    g_user_list.erase(killer->object_id());
    delete killer;
}

// ---------------- 忙碌推进与中断 ----------------
TEST_F(CharCombatTest, ContinueAction_BusyCountDecrements)
{
    auto* b = new BusyExposedChar();  // protected → 派生暴露直调
    b->set_name("busy", "b1");
    b->set("hp", (long)100);

    b->start_busy(3);
    EXPECT_TRUE(b->is_busy());
    b->continue_action();  // 3→2(218-219)
    EXPECT_TRUE(b->is_busy());
    b->continue_action();  // 2→1
    b->continue_action();  // 1→0
    EXPECT_FALSE(b->is_busy()) << "计数走完即解除";

    delete b;
}

TEST_F(CharCombatTest, ContinueAction_FuncHookLifecycle)
{
    auto* b = new BusyExposedChar();
    b->set_name("busy", "b2");
    b->set("hp", (long)100);

    b->start_busy(&ProbeBusyKeep);
    g_busy_calls = 0;
    b->continue_action();  // 真值 → 保留(223-224)
    b->continue_action();
    EXPECT_EQ(2, g_busy_calls) << "真值钩子保留，可再次触发";

    b->start_busy(&ProbeBusyDrop);
    b->continue_action();  // 假值 → 清除
    g_busy_calls = 0;
    b->continue_action();  // 钩子已清 → 不再触发
    EXPECT_EQ(0, g_busy_calls) << "假值钩子用后即清";

    delete b;
}

TEST_F(CharCombatTest, Interrupt_HookReturningTrueClearsBusy)
{
    auto* b = new BusyExposedChar();
    b->set_name("busy", "b3");
    b->set("hp", (long)100);
    g_intr_how[0] = 0;

    b->start_busy(&ProbeBusyKeep, &ProbeIntrClear);
    EXPECT_TRUE(b->is_busy());

    b->interrupt_me(foe, "被击退");
    EXPECT_FALSE(b->is_busy()) << "中断钩子放行 → 忙碌全清(241-244)";
    EXPECT_STREQ("被击退", g_intr_how) << "中断原因原样传递";

    delete b;
}

// ---------------- 忙碌翻转推 STATE ----------------
// 客户端对 busy 的观测只有 STATE 这一条通道：三处翻转（起始 / 计数走完 /
// 中断放行）少推任何一次，等待方就会在旧快照上一直等。
namespace {
struct BusyStateRecordingUser : StateRecordingUser {
    using CChar::continue_action;
    using CChar::interrupt_me;
};
}  // namespace

class BusyStatePushTest : public ::testing::Test {
protected:
    BusyStateRecordingUser actor;
    CChar* foe_char = nullptr;

    void SetUp() override
    {
        ensure_lua_env();
        foe_char = new CChar();
        foe_char->set_name("foe", "f_push");
        actor.set_name("actor", "a_push");
        actor.set("hp", (long)100);
        actor.set("max_hp", (long)100);
        actor.set_temp("client/serial", 1);  // 已建立客户端连接，才允许私发
        actor.clear();                       // 隔离出被测调用的效果
    }
    void TearDown() override { delete foe_char; }
};

TEST_F(BusyStatePushTest, StartBusyPushesStateToOwner)
{
    actor.start_busy(2);

    EXPECT_TRUE(actor.is_busy());
    EXPECT_TRUE(actor.has("bsy=1&")) << "进入忙碌即随 STATE 私发";
}

TEST_F(BusyStatePushTest, BusyCountExhaustedPushesStateToOwner)
{
    actor.start_busy(1);
    actor.clear();  // 隔离出「走完这一拍」的效果

    actor.continue_action();  // 1→0

    EXPECT_FALSE(actor.is_busy());
    EXPECT_GT(actor.sent, 0) << "忙碌结束必须推一次 STATE";
    EXPECT_FALSE(actor.has("bsy=")) << "结束包不带 bsy，即「不忙」";
}

TEST_F(BusyStatePushTest, InterruptBusyPushesStateToOwner)
{
    actor.start_busy(&ProbeBusyKeep, &ProbeIntrClear);
    actor.clear();  // 隔离出「中断放行」的效果

    actor.interrupt_me(foe_char, "被击退");

    EXPECT_FALSE(actor.is_busy());
    EXPECT_GT(actor.sent, 0) << "中断同样是翻转，必须推一次 STATE";
    EXPECT_FALSE(actor.has("bsy=")) << "中断包不带 bsy，即「不忙」";
}

// 忙碌翻转除了私发自己，还要让同房玩家看到：cast 的 `target:is_busy()` 闸
// （月影舞步 do_huawu 这类）读的是服务端状态，客户端 busy 只看自己——
// 只私发的话，以我为目标的那侧永远收不到翻转，闸会一直把目标当忙或当闲。
TEST_F(BusyStatePushTest, StartBusyBroadcastsToRoom)
{
    CContainer room;
    StateRecordingUser viewer;
    viewer.set_name("viewer", "v_push");
    actor.move(&room);
    viewer.move(&room);
    actor.clear();
    viewer.clear();  // 隔离出 start_busy 的效果，排除 move 触发的 on_add_object

    actor.start_busy(2);

    EXPECT_TRUE(viewer.has("bsy=1&")) << "同房玩家必须收到目标忙碌的起始";
}

// 结束侧同样要广播：否则目标的 busy 停在客户端旧值上，后续 cast 全被闸挡。
TEST_F(BusyStatePushTest, BusyEndBroadcastsToRoom)
{
    CContainer room;
    StateRecordingUser viewer;
    viewer.set_name("viewer", "v_push");
    actor.move(&room);
    viewer.move(&room);
    actor.start_busy(1);
    actor.clear();
    viewer.clear();  // 只留「走完这一拍」的效果

    actor.continue_action();  // 1→0

    EXPECT_GT(viewer.sent, 0) << "忙碌结束必须广播";
    EXPECT_FALSE(viewer.has("bsy=")) << "结束包不带 bsy，即「不忙」";
}

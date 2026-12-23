// test_game_config.cpp — CGameConfig 服务器配置初始化单元测试
//
// 契约：config.ini [server] / [party] / [bank] 三段的键决定运行期玩法分支与
// 存款日志门槛；缺段/缺键时回落内置默认值，越界值钳到合法区间。
#include "pch.h"

#include <string>

#include "GameConfig.h"
#include "IniParser.h"

namespace {

class GameConfigTest : public ::testing::Test {
protected:
    void SetUp() override { ResetToDefaults(); }

    void TearDown() override { ResetToDefaults(); }

    static void ResetToDefaults()
    {
        ini_load("tests/unit/test_config.ini");  // 复位 [server] 等段
        g_ini_data["party"].clear();             // [party] / [bank] 缺段走默认
        g_ini_data["bank"].clear();
        CGameConfig::init();
    }

    static void SetOption(const char* section, const char* key,
                          const char* value)
    {
        g_ini_data[section][key] = value;
    }
};

}  // namespace

// 三段全部缺键 → 全部回落内置默认值
TEST_F(GameConfigTest, Init_UsesBuiltInDefaultsWhenSectionMissing)
{
    g_ini_data["server"].clear();
    g_ini_data["party"].clear();
    g_ini_data["bank"].clear();
    CGameConfig::init();

    // [server]：内功加血四项关闭、限流开启
    EXPECT_FALSE(CGameConfig::force_add_hp());
    EXPECT_FALSE(CGameConfig::no_force_conflict());
    EXPECT_FALSE(CGameConfig::force_no_need_prepare());
    EXPECT_FALSE(CGameConfig::no_betrayer_valid());
    EXPECT_TRUE(CGameConfig::rate_limit()) << "限流默认开启";

    // [party]
    EXPECT_EQ(CGameConfig::max_members(), 4);
    EXPECT_TRUE(CGameConfig::share_exp());
    EXPECT_TRUE(CGameConfig::auto_follow_fight());
    EXPECT_EQ(CGameConfig::couple_level_diff(), 10);

    // [bank]
    EXPECT_EQ(CGameConfig::deposit_log_info_min(), 1000000);
}

// --- [party] 组队 ---

TEST_F(GameConfigTest, Init_ReadsPartyValues)
{
    SetOption("party", "max_members", "6");
    SetOption("party", "share_exp", "no");
    SetOption("party", "auto_follow_fight", "off");
    SetOption("party", "couple_level_diff", "20");
    CGameConfig::init();

    EXPECT_EQ(CGameConfig::max_members(), 6);
    EXPECT_FALSE(CGameConfig::share_exp());
    EXPECT_FALSE(CGameConfig::auto_follow_fight());
    EXPECT_EQ(CGameConfig::couple_level_diff(), 20);
}

TEST_F(GameConfigTest, Init_ClampsMaxMembersToPlayableRange)
{
    SetOption("party", "max_members", "1");
    CGameConfig::init();
    EXPECT_EQ(CGameConfig::max_members(), 2);

    SetOption("party", "max_members", "99");
    CGameConfig::init();
    EXPECT_EQ(CGameConfig::max_members(), 10);
}

TEST_F(GameConfigTest, Init_ClampsCoupleLevelDiffToNonNegative)
{
    SetOption("party", "couple_level_diff", "-5");
    CGameConfig::init();
    EXPECT_EQ(CGameConfig::couple_level_diff(), 0);

    SetOption("party", "couple_level_diff", "999");
    CGameConfig::init();
    EXPECT_EQ(CGameConfig::couple_level_diff(), 50);
}

// --- [server] 玩法开关 ---

TEST_F(GameConfigTest, Init_ReadsServerSwitches)
{
    SetOption("server", "force_add_hp", "1");
    SetOption("server", "no_force_conflict", "1");
    SetOption("server", "force_no_need_prepare", "1");
    SetOption("server", "no_betrayer_valid", "1");
    CGameConfig::init();

    EXPECT_TRUE(CGameConfig::force_add_hp());
    EXPECT_TRUE(CGameConfig::no_force_conflict());
    EXPECT_TRUE(CGameConfig::force_no_need_prepare());
    EXPECT_TRUE(CGameConfig::no_betrayer_valid());
}

TEST_F(GameConfigTest, Init_AcceptsBooleanAliases)
{
    SetOption("server", "no_force_conflict", "yes");
    CGameConfig::init();

    EXPECT_TRUE(CGameConfig::no_force_conflict());
}

TEST_F(GameConfigTest, Init_ReadsRateLimitToggle)
{
    SetOption("server", "rate_limit", "0");
    CGameConfig::init();

    EXPECT_FALSE(CGameConfig::rate_limit());
}

// --- [bank] 钱庄 ---

TEST_F(GameConfigTest, Init_ReadsConfiguredThreshold)
{
    SetOption("bank", "deposit_log_info_min", "5000");
    CGameConfig::init();

    EXPECT_EQ(CGameConfig::deposit_log_info_min(), 5000);
}

TEST_F(GameConfigTest, Init_ClampsNegativeThresholdToZero)
{
    SetOption("bank", "deposit_log_info_min", "-5");
    CGameConfig::init();

    EXPECT_EQ(CGameConfig::deposit_log_info_min(), 0)
        << "负门槛等于把所有存款都判成巨额，钳到 0（全部记 INFO）";
}

#if defined(_WIN64) || defined(__LP64__)
TEST_F(GameConfigTest, Init_ReadsThresholdBeyondInt32Range)
{
    // 门槛是金额（money_t），64 位槽位下可配到 int32 之上
    SetOption("bank", "deposit_log_info_min", "5000000000");
    CGameConfig::init();

    EXPECT_EQ(CGameConfig::deposit_log_info_min(), 5000000000LL);
}
#endif

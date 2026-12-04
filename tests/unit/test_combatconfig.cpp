// test_combatconfig.cpp - Unit tests for CombatConfig.
//
// Build:  msbuild tests.vcxproj /p:Configuration=Debug /p:Platform=x64
// Run:    x64\Debug\tests.exe --gtest_filter=CombatConfig*
//
#include "pch.h"
#include "CombatConfig.h"
#include "IniParser.h"  // g_ini_data：load_ini 的读取来源

// ====================================================================
// Default values
// ====================================================================
TEST(CCombatConfig, DefaultValues)
{
    CCombatConfig cfg;
    EXPECT_EQ(cfg.query("ip_limit"), 30);
    EXPECT_EQ(cfg.query("login_limit"), 2500);
    EXPECT_EQ(cfg.query("kick_idle"), 1);
    EXPECT_EQ(cfg.query("no_check_house"), 1);
    EXPECT_EQ(cfg.query("debug"), 0);
    EXPECT_EQ(cfg.query("makelove"), 0);
    EXPECT_EQ(cfg.query("grudge"), 0) << "记仇默认关闭";
    EXPECT_FALSE(cfg.grudge());
}

// ====================================================================
// set(int) + query for typed members
// ====================================================================
TEST(CCombatConfig, SetIpLimit)
{
    CCombatConfig cfg;
    cfg.set("ip_limit", 100);
    EXPECT_EQ(cfg.ip_limit(), 100);
    EXPECT_EQ(cfg.query("ip_limit"), 100);
}

TEST(CCombatConfig, SetLoginLimit)
{
    CCombatConfig cfg;
    cfg.set("login_limit", 5000);
    EXPECT_EQ(cfg.login_limit(), 5000);
    EXPECT_EQ(cfg.query("login_limit"), 5000);
}

TEST(CCombatConfig, SetKickIdle)
{
    CCombatConfig cfg;
    cfg.set("kick_idle", 0);
    EXPECT_FALSE(cfg.kick_idle());
    EXPECT_EQ(cfg.query("kick_idle"), 0);

    cfg.set("kick_idle", 1);
    EXPECT_TRUE(cfg.kick_idle());
    EXPECT_EQ(cfg.query("kick_idle"), 1);
}

TEST(CCombatConfig, SetNoCheckHouse)
{
    CCombatConfig cfg;
    cfg.set("no_check_house", 0);
    EXPECT_FALSE(cfg.no_check_house());
}

TEST(CCombatConfig, SetDebug)
{
    CCombatConfig cfg;
    cfg.set("debug", 1);
    EXPECT_TRUE(cfg.debug());
    EXPECT_EQ(cfg.query("debug"), 1);
}

TEST(CCombatConfig, SetGrudge)
{
    CCombatConfig cfg;
    EXPECT_FALSE(cfg.grudge());

    cfg.set("grudge", 1);
    EXPECT_TRUE(cfg.grudge());
    EXPECT_EQ(cfg.query("grudge"), 1);

    cfg.set("grudge", 0);
    EXPECT_FALSE(cfg.grudge());
    EXPECT_EQ(cfg.query("grudge"), 0);
}

// 巫师 config 命令的字符串重载：非数字值走 set(key, const char*)
TEST(CCombatConfig, SetGrudgeFromString)
{
    CCombatConfig cfg;
    cfg.set("grudge", "1");
    EXPECT_TRUE(cfg.grudge());

    cfg.set("grudge", "0");
    EXPECT_FALSE(cfg.grudge());
}

// ====================================================================
// Dynamic key-value (fallback store)
// ====================================================================
TEST(CCombatConfig, DynamicSetQuery)
{
    CCombatConfig cfg;
    cfg.set("custom_key", 42);
    EXPECT_EQ(cfg.query("custom_key"), 42);
}

TEST(CCombatConfig, DynamicSetQueryString)
{
    CCombatConfig cfg;
    cfg.set("msg", "hello");
    EXPECT_STREQ(cfg.querystr("msg"), "hello");
}

TEST(CCombatConfig, DynamicDelete)
{
    CCombatConfig cfg;
    cfg.set("temp_key", 99);
    EXPECT_EQ(cfg.query("temp_key"), 99);
    cfg.del("temp_key");
    EXPECT_EQ(cfg.query("temp_key"), 0);
}

TEST(CCombatConfig, QueryMissingKey)
{
    CCombatConfig cfg;
    EXPECT_EQ(cfg.query("nonexistent"), 0);
    EXPECT_STREQ(cfg.querystr("nonexistent"), "");
}

// ====================================================================
// load_ini：启动期把 [server] ip_limit 快照进实例（init_game 调用）
// ====================================================================
TEST(CCombatConfig, LoadIni_ReadsServerIpLimit)
{
    g_ini_data["server"]["ip_limit"] = "17";
    CCombatConfig cfg;
    EXPECT_EQ(cfg.ip_limit(), 30) << "构造默认不读 ini";
    cfg.load_ini();
    EXPECT_EQ(cfg.ip_limit(), 17) << "load_ini 后取 ini 值";
    g_ini_data["server"].erase("ip_limit");  // 恢复，不污染其他用例
}

TEST(CCombatConfig, LoadIni_MissingKeyKeepsDefault)
{
    g_ini_data["server"].erase("ip_limit");
    CCombatConfig cfg;
    cfg.load_ini();
    EXPECT_EQ(cfg.ip_limit(), 30);
}

TEST(CCombatConfig, LoadIni_ReadsServerGrudge)
{
    g_ini_data["server"]["grudge"] = "1";
    CCombatConfig cfg;
    EXPECT_FALSE(cfg.grudge()) << "构造默认不读 ini";
    cfg.load_ini();
    EXPECT_TRUE(cfg.grudge()) << "load_ini 后取 ini 值";
    g_ini_data["server"].erase("grudge");  // 恢复，不污染其他用例
}

TEST(CCombatConfig, LoadIni_MissingGrudgeKeepsDefaultOff)
{
    g_ini_data["server"].erase("grudge");
    CCombatConfig cfg;
    cfg.load_ini();
    EXPECT_FALSE(cfg.grudge()) << "ini 无该项时保持默认关闭";
}

// ====================================================================
// Edge cases
// ====================================================================
TEST(CCombatConfig, NullKey)
{
    CCombatConfig cfg;
    cfg.set(nullptr, 1);
    EXPECT_EQ(cfg.query(nullptr), 0);
    cfg.del(nullptr);
}

TEST(CCombatConfig, EmptyKey)
{
    CCombatConfig cfg;
    cfg.set("", 1);
    EXPECT_EQ(cfg.query(""), 0);
}

TEST(CCombatConfig, OverwriteTypedKey)
{
    CCombatConfig cfg;
    cfg.set("ip_limit", 50);
    EXPECT_EQ(cfg.ip_limit(), 50);
    cfg.set("ip_limit", 200);
    EXPECT_EQ(cfg.ip_limit(), 200);
}

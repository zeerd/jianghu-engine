// test_lua_script_path.cpp — 脚本路径解析与 reload 发现能力
//
// 构建/运行：.\run-unit-tests.ps1（从仓库根执行）
//
// 契约（src/lua/LuaEngine.cpp）：
//   - get_script_path：扫描树平时只在启动时建立（手动 reload 与「找不到」
//     事件另会重建）。查不到映射时按
//     用户根 → 默认根 的顺序探平铺路径（同名时用户根覆盖默认根，
//     与 require 的用户优先语义一致），两根都缺席才回用户根路径。
//   - 失败驱动重扫：load_script / reload_script 判定「找不到」时按节流
//     窗口重扫扫描树并重解析——子目录新增文件无需手动 reload 即可被按需
//     加载发现；窗口内至多重扫一次，负缓存观测态与防刷屏语义不变。
//   - script_exists 与 load_script 同口径：判否时先失败驱动重扫再复核。
//     它是 create_npc 等装载的门，门判否即落 fn- 空壳（Fail NPC）——
//     门不自愈，启动后新增的子目录脚本会永远被挡在门外。
//   - 启动后新增到默认根的脚本（不在扫描树）必须能被 load_script
//     直接加载成功，并带 fromDefault 标记：默认根是生产基线，
//     不参与自动热重载、reload all 非 force 跳过。
//   - 负缓存自愈：首载失败记下当时的解析路径，文件出现后 load_script
//     必须按新解析结果重试首载，而不是永远命中负缓存。
//   - reload_script 每次重载重新解析路径（负缓存条目存的可能是首载
//     时的旧路径）；reload_script_by_name / reload_all_scripts 重载前
//     重扫脚本树，启动后新增（含子目录）的文件才能被 reload 发现。
//
// 临时脚本建在配置的两个根下（用例退出即删）；引擎缓存与扫描树的
// 残留由 TearDown 清理（friend 访问）。
#include "pch.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "LuaEngine.h"
#include "test_lua_env.h"

namespace {

// 临时脚本文件：构造落盘、析构删除。父目录一并尝试删除——非空时
// 删除失败被忽略，不会碰别人的东西。
class ScopedScriptFile {
public:
    ScopedScriptFile(const std::string& path, const std::string& content)
        : m_path(path)
    {
        std::error_code ec;
        std::filesystem::create_directories(m_path.parent_path(), ec);
        std::ofstream out(m_path, std::ios::trunc | std::ios::binary);
        out << content;
    }

    ~ScopedScriptFile()
    {
        std::error_code ec;
        std::filesystem::remove(m_path, ec);
        std::filesystem::remove(m_path.parent_path(), ec);
    }

    ScopedScriptFile(const ScopedScriptFile&)            = delete;
    ScopedScriptFile& operator=(const ScopedScriptFile&) = delete;

private:
    std::filesystem::path m_path;
};

}  // namespace

class CLuaScriptPathTest : public ::testing::Test {
protected:
    CLuaEngine* engine = nullptr;

    void SetUp() override
    {
        ASSERT_NE(ensure_lua_env(), nullptr);
        engine = CLuaEngine::instance();
        // 节流窗口跨用例隔离：清零后本用例的第一次「找不到」必触发重扫
        engine->m_last_miss_rescan = 0;
    }

    void TearDown() override
    {
        if (!engine) return;
        engine->m_last_miss_rescan = 0;
        // 用例动过的复合 key：清脚本缓存（连带 unref 注册表引用）与
        // 扫描树残留，后续用例看到的引擎状态与用例前一致
        lua_State* L = engine->get_state();
        for (const std::string& key : m_tracked) {
            std::map<std::string, LuaScript>::iterator it
                = engine->m_scripts.find(key);
            if (it != engine->m_scripts.end()) {
                if (L && it->second.ref != LUA_NOREF)
                    luaL_unref(L, LUA_REGISTRYINDEX, it->second.ref);
                engine->m_scripts.erase(it);
            }
            engine->m_script_map.erase(key);
            engine->m_script_default_flag.erase(key);
        }
        m_tracked.clear();
    }

    // 登记本用例动过的复合 key（type_dir/bareName）
    void track(const std::string& composite_key)
    {
        m_tracked.push_back(composite_key);
    }

    std::string data_key(const char* name) const
    {
        return std::string("data/") + name;
    }

    std::string user_data_path(const char* name) const
    {
        return std::string(engine->get_script_root()) + "/data/" + name
               + ".lua";
    }

    std::string default_data_path(const char* name) const
    {
        return std::string(engine->get_default_script_root()) + "/data/" + name
               + ".lua";
    }

    // 当前路径解析结果（friend 访问私有 get_script_path）
    std::string resolve(const char* name)
    {
        return engine->get_script_path(name, LUA_SCRIPT_DATA);
    }

    // 节流窗口控制（friend 访问私有 m_last_miss_rescan）：
    // allow = 清掉窗口，下一次「找不到」触发失败驱动重扫；
    // hold  = 把窗口钉在当下，随后的「找不到」落在窗口内、不重扫
    void allow_miss_rescan() { engine->m_last_miss_rescan = 0; }
    void hold_miss_rescan_window()
    {
        engine->m_last_miss_rescan = GetTickCount64();
    }

private:
    std::vector<std::string> m_tracked;
};

// ====================================================================
// 平铺回退：两根都有同名文件时用户根覆盖默认根
// ====================================================================
TEST_F(CLuaScriptPathTest, FlatFallbackPrefersUserRoot)
{
    const char* name = "t_path_priority_zzz";
    track(data_key(name));

    const ScopedScriptFile in_default(default_data_path(name),
                                      "return { marker = 2 }\n");
    const ScopedScriptFile in_user(user_data_path(name),
                                   "return { marker = 1 }\n");

    EXPECT_EQ(resolve(name), user_data_path(name))
        << "用户根必须覆盖默认根（与 require 的用户优先一致）";

    const int ref = engine->load_script(name, LUA_SCRIPT_DATA);
    ASSERT_NE(ref, LUA_NOREF);
    lua_State* L = engine->get_state();
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_getfield(L, -1, "marker");
    EXPECT_EQ(1, (int)lua_tointeger(L, -1)) << "装入的必须是用户根那份";
    lua_pop(L, 2);

    EXPECT_FALSE(engine->get_script(name, LUA_SCRIPT_DATA)->fromDefault)
        << "用户根脚本不带生产基线标记";
}

// ====================================================================
// 平铺回退：不在扫描树的默认根文件必须解析得到并按基线标记
// ====================================================================
TEST_F(CLuaScriptPathTest, FlatFallbackResolvesDefaultRootFile)
{
    const char* name = "t_path_default_zzz";
    track(data_key(name));

    const ScopedScriptFile in_default(default_data_path(name),
                                      "return { marker = 7 }\n");

    EXPECT_EQ(resolve(name), default_data_path(name))
        << "扫描树缺席时平铺回退必须探到默认根";
    ASSERT_NE(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF);
    LuaScript* script = engine->get_script(name, LUA_SCRIPT_DATA);
    ASSERT_NE(script, nullptr);
    EXPECT_TRUE(script->fromDefault) << "默认根脚本必须带生产基线标记";
    EXPECT_EQ(script->file, default_data_path(name));
}

// ====================================================================
// 负缓存自愈：首载时文件还不存在，文件出现后必须加载成功
// ====================================================================
TEST_F(CLuaScriptPathTest, NegativeCacheSelfHealsWhenFileAppears)
{
    const char* name = "t_path_appeared_zzz";
    track(data_key(name));

    ASSERT_EQ(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：文件缺席建立负缓存";

    const ScopedScriptFile in_default(default_data_path(name),
                                      "return { marker = 8 }\n");

    EXPECT_NE(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "默认根新增文件必须让负缓存自愈";
    EXPECT_TRUE(engine->get_script(name, LUA_SCRIPT_DATA)->fromDefault);
}

// ====================================================================
// reload 重新解析路径：负缓存记的是首载时的路径，重载必须读到新位置
// ====================================================================
TEST_F(CLuaScriptPathTest, ReloadScriptReResolvesPath)
{
    const char* name = "t_path_reload_zzz";
    track(data_key(name));

    ASSERT_EQ(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：负缓存记下首载时的解析路径";

    const ScopedScriptFile in_default(default_data_path(name),
                                      "return { marker = 9 }\n");

    bool ok = false;
    engine->reload_script(data_key(name).c_str(), &ok);
    EXPECT_TRUE(ok) << "reload 必须重新解析路径，读到默认根新文件";
    LuaScript* script = engine->get_script(name, LUA_SCRIPT_DATA);
    ASSERT_NE(script, nullptr);
    EXPECT_NE(script->ref, LUA_NOREF);
    EXPECT_TRUE(script->fromDefault) << "重载装入默认根文件必须补上基线标记";
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// reload 单发先重扫：启动后新增到子目录的文件（平铺回退探不到）也能被发现
// ====================================================================
TEST_F(CLuaScriptPathTest, ReloadByNameRescansTreeForNewNestedFile)
{
    const char* name = "t_path_nested_zzz";
    track(data_key(name));

    ASSERT_EQ(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：子目录文件不在扫描树，首载走平铺回退失败";

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 10 }\n");

    EXPECT_TRUE(engine->reload_script_by_name(name))
        << "reload 必须重扫脚本树，发现启动后新增的子目录文件";
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 端到端：负缓存 + 运行中补默认根文件 + reload all force 载入
// ====================================================================
TEST_F(CLuaScriptPathTest, ReloadAllForceDiscoversNewDefaultFile)
{
    const char* name = "t_path_all_force_zzz";
    track(data_key(name));

    ASSERT_EQ(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：文件缺席建立负缓存";

    const ScopedScriptFile in_default(default_data_path(name),
                                      "return { marker = 11 }\n");

    extern int lua_reload_all(bool force);
    lua_reload_all(true);

    LuaScript* script = engine->get_script(name, LUA_SCRIPT_DATA);
    ASSERT_NE(script, nullptr);
    EXPECT_NE(script->ref, LUA_NOREF)
        << "reload all force 必须载入默认根新增的文件";
    EXPECT_TRUE(script->fromDefault);
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 失败驱动重扫：扫描树未收录的子目录新文件，首载「找不到」即触发重扫，
// 无需手动 reload
// ====================================================================
TEST_F(CLuaScriptPathTest, LoadScriptMissRescanFindsNewNestedFile)
{
    const char* name = "t_path_miss_zzz";
    track(data_key(name));

    allow_miss_rescan();

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 12 }\n");

    EXPECT_NE(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "首载找不到必须失败驱动重扫，装入扫描树未收录的子目录文件";
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 失败驱动重扫：负缓存钉死后子目录文件才出现，再次请求必须重扫复活
// ====================================================================
TEST_F(CLuaScriptPathTest, NegativeCacheHealsViaMissDrivenRescan)
{
    const char* name = "t_path_neg_miss_zzz";
    track(data_key(name));

    allow_miss_rescan();
    ASSERT_EQ(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：文件缺席建立负缓存";

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 13 }\n");

    allow_miss_rescan();
    EXPECT_NE(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "负缓存条目必须经失败驱动重扫复活，装入子目录新文件";
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 失败驱动重扫受节流窗口约束：窗口内不再重扫，窗口过后恢复
// ====================================================================
TEST_F(CLuaScriptPathTest, MissDrivenRescanIsThrottled)
{
    const char* first  = "t_path_thr_a_zzz";
    const char* second = "t_path_thr_b_zzz";
    track(data_key(first));
    track(data_key(second));

    allow_miss_rescan();
    ASSERT_EQ(engine->load_script(first, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：找不到触发一次失败驱动重扫（窗口开启）";

    // 钉住窗口：随后这次「找不到」必须落在窗口内、不再重扫
    hold_miss_rescan_window();

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + second + ".lua",
        "return { marker = 14 }\n");

    EXPECT_EQ(engine->load_script(second, LUA_SCRIPT_DATA), LUA_NOREF)
        << "节流窗口内不得再次重扫，子目录文件应当仍不可发现";

    allow_miss_rescan();
    EXPECT_NE(engine->load_script(second, LUA_SCRIPT_DATA), LUA_NOREF)
        << "窗口过后再次找不到必须重扫并装入子目录文件";
    EXPECT_TRUE(
        engine->get_script_bool_field(second, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 失败驱动重扫（重载侧）：文件从根层挪进子目录，重载找不到时重扫接住新位置
// ====================================================================
TEST_F(CLuaScriptPathTest, ReloadScriptMissRescanFollowsFileMovedToSubdir)
{
    const char* name = "t_path_moved_zzz";
    track(data_key(name));

    const ScopedScriptFile in_flat(user_data_path(name),
                                   "return { marker = 15 }\n");
    ASSERT_NE(engine->load_script(name, LUA_SCRIPT_DATA), LUA_NOREF)
        << "前置：根层文件首载成功";

    std::error_code ec;
    std::filesystem::remove(user_data_path(name), ec);  // 根层文件被挪走

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 16 }\n");

    allow_miss_rescan();
    bool ok = false;
    engine->reload_script(data_key(name).c_str(), &ok);
    EXPECT_TRUE(ok) << "重载找不到必须失败驱动重扫，接住挪进子目录的新位置";
    EXPECT_TRUE(engine->get_script_bool_field(name, LUA_SCRIPT_DATA, "marker"));
}

// ====================================================================
// 失败驱动重扫（存在性侧）：script_exists 是 create_npc 等装载的门，
// 门判否即落 fn- 空壳（Fail NPC）——扫描树未收录的子目录新文件，
// 判否时必须先重扫再复核，与 load_script 的 miss 路径同口径
// ====================================================================
TEST_F(CLuaScriptPathTest, ScriptExistsMissRescanFindsNewNestedFile)
{
    const char* name = "t_path_exists_zzz";
    track(data_key(name));

    allow_miss_rescan();

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 17 }\n");

    EXPECT_TRUE(engine->script_exists(name, LUA_SCRIPT_DATA))
        << "script_exists 判否必须失败驱动重扫，发现扫描树未收录的子目录新文件";
}

// ====================================================================
// 存在性侧重扫同样受节流窗口约束：窗口内不重扫、判否照旧，窗口过后恢复
// ====================================================================
TEST_F(CLuaScriptPathTest, ScriptExistsMissRescanIsThrottled)
{
    const char* name = "t_path_exists_thr_zzz";
    track(data_key(name));

    allow_miss_rescan();
    ASSERT_FALSE(engine->script_exists(name, LUA_SCRIPT_DATA))
        << "前置：文件缺席——判否并触发一次失败驱动重扫（窗口开启）";

    const ScopedScriptFile in_nested(
        std::string(engine->get_script_root()) + "/data/sub/" + name + ".lua",
        "return { marker = 18 }\n");

    EXPECT_FALSE(engine->script_exists(name, LUA_SCRIPT_DATA))
        << "节流窗口内不得重扫，子目录新文件应当仍判否";

    allow_miss_rescan();
    EXPECT_TRUE(engine->script_exists(name, LUA_SCRIPT_DATA))
        << "窗口过后判否必须重扫并发现子目录新文件";
}

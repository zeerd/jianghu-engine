// test_lua_script_path.cpp — 脚本路径解析与 reload 发现能力
//
// 构建/运行：.\run-unit-tests.ps1（从仓库根执行）
//
// 契约（src/lua/LuaEngine.cpp）：
//   - get_script_path：扫描树只在启动时建立一次。查不到映射时按
//     用户根 → 默认根 的顺序探平铺路径（同名时用户根覆盖默认根，
//     与 require 的用户优先语义一致），两根都缺席才回用户根路径。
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
    }

    void TearDown() override
    {
        if (!engine) return;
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

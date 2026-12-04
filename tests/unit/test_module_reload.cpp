// test_module_reload.cpp — 共享模块（require 模块）的依赖闭包重载
//
// 构建/运行：仓库根 `.\run-unit-tests.ps1`（唯一认可方式）。
//
// 契约：被 require 的共享模块不进 m_scripts，按名重载走依赖闭包——
//   1. 清闭包内所有模块的 package.loaded 缓存（含模块嵌套 require 的中层）；
//   2. 重跑闭包内的依赖实例脚本——消费方在 chunk 顶层把模块表捕获成了
//      局部量，只清缓存不重跑消费方等于没换；
//   3. 失败保留旧版本：模块损坏时消费方旧表原样可用，修好后重试成功
//      （失败路径不得在 package.loaded 里留下毒化条目）；
//   4. 心跳（check_for_reload）对模块文件变化同样触发闭包重载；
//   5. 从未被任何脚本 require 过的模块按「未加载」上报（false）。
//
// 夹具由 fixture 在 SetUp 写出、TearDown 删除（tests/unit/lua-tests/npc/
// t_dep_*），模块用 _G 计数器标记「chunk 被重新执行过」。

#include "pch.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "LuaEngine.h"
#include "test_log_hits.h"
#include "test_lua_env.h"

namespace {

const char* const kModA      = "tests/unit/lua-tests/npc/t_dep_mod_a.lua";
const char* const kConsumerA = "tests/unit/lua-tests/npc/t_dep_consumer_a.lua";
const char* const kDeep      = "tests/unit/lua-tests/npc/t_dep_deep.lua";
const char* const kMid       = "tests/unit/lua-tests/npc/t_dep_mid.lua";
const char* const kConsumerB = "tests/unit/lua-tests/npc/t_dep_consumer_b.lua";
const char* const kModC      = "tests/unit/lua-tests/npc/t_dep_mod_c.lua";
const char* const kConsumerC = "tests/unit/lua-tests/npc/t_dep_consumer_c.lua";
const char* const kModD      = "tests/unit/lua-tests/npc/t_dep_mod_d.lua";
const char* const kConsumerD = "tests/unit/lua-tests/npc/t_dep_consumer_d.lua";
const char* const kOrphan    = "tests/unit/lua-tests/npc/t_dep_orphan.lua";

const char* const kModAGood
    = "_G.t_dep_mod_a_runs = (_G.t_dep_mod_a_runs or 0) + 1\n"
      "return { runs = _G.t_dep_mod_a_runs }\n";

const char* const kModCGood
    = "_G.t_dep_mod_c_runs = (_G.t_dep_mod_c_runs or 0) + 1\n"
      "return { runs = _G.t_dep_mod_c_runs }\n";

const char* const kModDGood
    = "_G.t_dep_mod_d_runs = (_G.t_dep_mod_d_runs or 0) + 1\n"
      "return { runs = _G.t_dep_mod_d_runs }\n";

void write_file(const std::string& path, const std::string& content)
{
    FILE* fp = fopen(path.c_str(), "wb");
    ASSERT_NE(fp, nullptr) << path;
    fwrite(content.data(), 1, content.size(), fp);
    fclose(fp);
}

// 把文件 mtime 往回拨 seconds 秒：自动重载先做 mtime 快筛，同一秒内改写
// 会被当成「没变」跳过——测试不能 sleep 赌秒进位，直接改时间戳制造确定性
// 差异（各次写入用不同拨幅，彼此必然错开）。
void rewind_file_mtime(const std::string& path, int seconds)
{
    std::error_code ec;
    auto tp = std::filesystem::last_write_time(path, ec);
    ASSERT_FALSE(ec) << path;
    std::filesystem::last_write_time(path, tp - std::chrono::seconds(seconds),
                                     ec);
    ASSERT_FALSE(ec) << path;
}

class ModuleReloadTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        ASSERT_NE(ensure_lua_env(), nullptr);
        write_file(kModA, kModAGood);
        write_file(kConsumerA,
                   "local mod = require(\"npc.t_dep_mod_a\")\n"
                   "return { mod_runs = mod.runs }\n");
        write_file(kDeep,
                   "_G.t_dep_deep_runs = (_G.t_dep_deep_runs or 0) + 1\n"
                   "return { runs = _G.t_dep_deep_runs }\n");
        write_file(kMid,
                   "local deep = require(\"npc.t_dep_deep\")\n"
                   "_G.t_dep_mid_runs = (_G.t_dep_mid_runs or 0) + 1\n"
                   "return { runs = _G.t_dep_mid_runs, "
                   "deep_runs = deep.runs }\n");
        write_file(
            kConsumerB,
            "local mid = require(\"npc.t_dep_mid\")\n"
            "return { mid_runs = mid.runs, deep_runs = mid.deep_runs }\n");
        write_file(kModC, kModCGood);
        write_file(kConsumerC,
                   "local mod = require(\"npc.t_dep_mod_c\")\n"
                   "return { mod_runs = mod.runs }\n");
        write_file(kModD, kModDGood);
        write_file(kConsumerD,
                   "local mod = require(\"npc.t_dep_mod_d\")\n"
                   "return { mod_runs = mod.runs }\n");
        write_file(kOrphan, "return { runs = 0 }\n");
    }

    void TearDown() override
    {
        const char* const files[]
            = {kModA, kConsumerA, kDeep, kMid,       kConsumerB,
               kModC, kConsumerC, kModD, kConsumerD, kOrphan};
        for (const char* f : files) std::remove(f);
    }

    // 读实例脚本返回表里的整数字段（-1 = 脚本未装载或字段非数字）
    static long script_field(const char* name, const char* field)
    {
        CLuaEngine* engine = CLuaEngine::instance();
        LuaScript* script  = engine->get_script(name, LUA_SCRIPT_NPC);
        if (!script || script->ref == LUA_NOREF) return -1;
        lua_State* L = engine->get_state();
        lua_rawgeti(L, LUA_REGISTRYINDEX, script->ref);
        long value = -1;
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, field);
            if (lua_isnumber(L, -1)) value = (long)lua_tointeger(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        return value;
    }

    static long global_counter(const char* name)
    {
        lua_State* L = CLuaEngine::instance()->get_state();
        lua_getglobal(L, name);
        long value = lua_isnumber(L, -1) ? (long)lua_tointeger(L, -1) : -1;
        lua_pop(L, 1);
        return value;
    }
};

// 按模块名单发重载：消费方必须重跑，且 require 到重新执行过的模块表。
// mod_runs==2 同时钉住两件事：消费方 chunk 被重新执行（否则读到的还是
// 旧表 1），package.loaded 被清（否则重跑的 require 仍命中旧表 1）。
TEST_F(ModuleReloadTest, ReloadByModuleName_RerunsConsumerWithFreshModule)
{
    CLuaEngine* engine = CLuaEngine::instance();
    ASSERT_NE(engine->load_script("t_dep_consumer_a", LUA_SCRIPT_NPC),
              LUA_NOREF);
    ASSERT_EQ(script_field("t_dep_consumer_a", "mod_runs"), 1);

    EXPECT_TRUE(engine->reload_script_by_name("t_dep_mod_a"));
    EXPECT_EQ(script_field("t_dep_consumer_a", "mod_runs"), 2)
        << "依赖脚本必须重跑并 require 到新模块表";
    EXPECT_EQ(global_counter("t_dep_mod_a_runs"), 2);

    // 完整模块名（require 时的点号名）同样命中
    EXPECT_TRUE(engine->reload_script_by_name("npc.t_dep_mod_a"));
    EXPECT_EQ(script_field("t_dep_consumer_a", "mod_runs"), 3);
}

// 嵌套 require 的中层模块必须一并进闭包：只清叶子（deep）不清中层（mid）时，
// 消费方重跑拿到的 mid 还是旧表，其 deep_runs 停在 1。
TEST_F(ModuleReloadTest, ReloadByModuleName_ClearsNestedClosure)
{
    CLuaEngine* engine = CLuaEngine::instance();
    ASSERT_NE(engine->load_script("t_dep_consumer_b", LUA_SCRIPT_NPC),
              LUA_NOREF);
    ASSERT_EQ(script_field("t_dep_consumer_b", "mid_runs"), 1);
    ASSERT_EQ(script_field("t_dep_consumer_b", "deep_runs"), 1);

    EXPECT_TRUE(engine->reload_script_by_name("t_dep_deep"));
    EXPECT_EQ(script_field("t_dep_consumer_b", "mid_runs"), 2)
        << "中层模块缓存必须一并清除";
    EXPECT_EQ(script_field("t_dep_consumer_b", "deep_runs"), 2);
    EXPECT_EQ(global_counter("t_dep_mid_runs"), 2);
    EXPECT_EQ(global_counter("t_dep_deep_runs"), 2);
}

// 从未被任何脚本 require 过的模块：没有依赖者可重载，按「未加载」上报
TEST_F(ModuleReloadTest, ReloadByModuleName_OrphanModuleReportsNotLoaded)
{
    EXPECT_FALSE(CLuaEngine::instance()->reload_script_by_name("t_dep_orphan"));
    EXPECT_FALSE(
        CLuaEngine::instance()->reload_script_by_name("no_such_module_zzz"));
}

// 模块损坏时闭包重载失败必须保留旧版本（消费方旧表可用），修好后重试成功
// ——后者同时钉住「失败路径不在 package.loaded 留毒化条目」。
TEST_F(ModuleReloadTest, ReloadByModuleName_FailingModuleKeepsOldConsumer)
{
    CLuaEngine* engine = CLuaEngine::instance();
    ASSERT_NE(engine->load_script("t_dep_consumer_c", LUA_SCRIPT_NPC),
              LUA_NOREF);
    ASSERT_EQ(script_field("t_dep_consumer_c", "mod_runs"), 1);

    write_file(kModC, "local x = {\n");
    {
        int before
            = count_log_hits("Lua reload pcall failed [t_dep_consumer_c]");
        EXPECT_FALSE(engine->reload_script_by_name("t_dep_mod_c"));
        EXPECT_EQ(count_log_hits("Lua reload pcall failed [t_dep_consumer_c]"),
                  before + 1)
            << "消费方重跑失败必须落一条 pcall 失败日志";
    }
    EXPECT_EQ(script_field("t_dep_consumer_c", "mod_runs"), 1)
        << "失败必须保留旧版本";

    // 修好文件（内容与首载不同）→ 重试成功，消费方换到新模块
    write_file(kModC, std::string(kModCGood) + "-- repaired\n");
    EXPECT_TRUE(engine->reload_script_by_name("t_dep_mod_c"));
    EXPECT_EQ(script_field("t_dep_consumer_c", "mod_runs"), 2);
    EXPECT_EQ(global_counter("t_dep_mod_c_runs"), 2);
}

// 心跳：模块文件变化（消费方文件未动）也要触发闭包重载；观测态前进后
// 内容不再变化就不再触发。
TEST_F(ModuleReloadTest, CheckForReload_ReloadsConsumersWhenModuleFileChanges)
{
    CLuaEngine* engine = CLuaEngine::instance();
    ASSERT_NE(engine->load_script("t_dep_consumer_d", LUA_SCRIPT_NPC),
              LUA_NOREF);
    ASSERT_EQ(script_field("t_dep_consumer_d", "mod_runs"), 1);

    // 空转一遍：把其他夹具的 mtime 漂移同步掉，后续计数只归本用例
    engine->check_for_reload();

    // 改模块文件：内容追加 + 拨动 mtime（消费方文件不动）
    write_file(kModD, std::string(kModDGood) + "-- touched\n");
    rewind_file_mtime(kModD, 150);

    EXPECT_EQ(engine->check_for_reload(), 1)
        << "心跳必须连带重载依赖消费方脚本";
    EXPECT_EQ(script_field("t_dep_consumer_d", "mod_runs"), 2)
        << "消费方必须换到新模块表";

    EXPECT_EQ(engine->check_for_reload(), 0) << "内容未再变化不重复触发";
}

}  // namespace

// test_bind_exception_guard.cpp — Lua 绑定边界的 C++ 异常护栏
//
// 护栏把绑定函数包成闭包：C++ 异常就地转成 Lua error，不穿越 Lua 栈帧。
// 用真实绑定 l_db_execute（global_funcs 表项）驱动：ThrowingDatabase 让
// g_db->execute 抛 std::runtime_error，正好从绑定函数体内穿出。
//
// 构建与运行：.\run-unit-tests.ps1（仓库根）
#include "pch.h"

#include <lua.hpp>
#include <cstdio>
#include <string>

#include "IDatabase.h"
#include "LuaBind.h"
#include "mock/mock_database.h"

extern IDatabase* g_db;

namespace {

class BindExceptionGuardTest : public ::testing::Test {
protected:
    lua_State* L          = nullptr;
    IDatabase* m_saved_db = nullptr;

    void SetUp() override
    {
        L = luaL_newstate();
        ASSERT_NE(L, nullptr);
        luaL_openlibs(L);
        lua_bind_init(L);  // 注册走 setfuncs_guarded，即被测护栏
        m_saved_db = g_db;
    }

    void TearDown() override
    {
        g_db = m_saved_db;
        if (L) lua_close(L);
    }

    // 以脚本形式调用绑定名，返回 pcall 状态码；结果串落在
    // out（出错时是错误信息）
    int call_global(const char* expr, std::string& out)
    {
        out.clear();
        const std::string chunk = std::string("return ") + expr;
        if (luaL_loadbuffer(L, chunk.c_str(), chunk.size(), "=guard_test")
            != LUA_OK) {
            out = lua_tostring(L, -1);
            lua_pop(L, 1);
            return LUA_ERRSYNTAX;
        }
        const int rc = lua_pcall(L, 0, 1, 0);
        if (rc == LUA_OK) {
            // 绑定返回类型不一：string/number 取原文，boolean 单列——
            // lua_isstring 对 boolean 为假，只判它会把 true 读成空串
            switch (lua_type(L, -1)) {
                case LUA_TSTRING:
                    out = lua_tostring(L, -1);
                    break;
                case LUA_TBOOLEAN:
                    out = lua_toboolean(L, -1) ? "true" : "false";
                    break;
                case LUA_TNUMBER: {
                    char buf[64];
                    snprintf(buf, sizeof(buf), "%.14g", lua_tonumber(L, -1));
                    out = buf;
                    break;
                }
                case LUA_TNIL:
                    out = "nil";
                    break;
                case LUA_TNONE:
                    out = "(no value)";
                    break;
                default:
                    out = "(non-scalar value)";
                    break;
            }
        }
        else {
            const char* msg = lua_tostring(L, -1);
            out             = msg ? msg : "(non-string error)";
            lua_pop(L, 1);
        }
        return rc;
    }
};

}  // namespace

// 前置：护栏不改变正常路径的返回值
TEST_F(BindExceptionGuardTest, NormalReturnIsUnchanged)
{
    ThrowingDatabase tdb;  // 开关全关 → execute 正常返回 0
    g_db = &tdb;

    std::string out;
    EXPECT_EQ(LUA_OK, call_global("db_execute(\"create table t(a int)\")", out))
        << "无异常时护栏必须原样透传返回值";
    EXPECT_EQ("true", out) << "execute 成功 → lua_pushboolean(1)";
}

// 核心：C++ 异常转成 Lua error，且消息带出 what()
TEST_F(BindExceptionGuardTest, CppExceptionBecomesLuaError)
{
    ThrowingDatabase tdb;
    tdb.throwOnExecute = true;
    g_db               = &tdb;

    std::string out;
    EXPECT_EQ(LUA_ERRRUN, call_global("db_execute(\"drop table t\")", out))
        << "绑定函数抛出的 C++ 异常必须被护栏转成 Lua 运行时错误";
    EXPECT_NE(out.find("db execute"), std::string::npos)
        << "异常的 what() 必须出现在错误消息里，实际: " << out;
    EXPECT_NE(out.find("[C++ exception]"), std::string::npos)
        << "错误消息须标明来源是 C++ 异常，便于与脚本错误区分，实际: " << out;
}

// 关键契约：一次异常之后 lua_State 仍可用——异常若穿栈会破坏 Lua 调用簿记
TEST_F(BindExceptionGuardTest, StateRemainsUsableAfterException)
{
    ThrowingDatabase tdb;
    tdb.throwOnExecute = true;
    g_db               = &tdb;

    std::string out;
    EXPECT_EQ(LUA_ERRRUN, call_global("db_execute(\"x\")", out));

    // 同一状态继续跑正常绑定
    tdb.throwOnExecute = false;
    EXPECT_EQ(LUA_OK, call_global("db_execute(\"y\")", out))
        << "异常之后 lua_State 必须仍可继续调用绑定";
    EXPECT_EQ("true", out);

    // 未护栏的普通脚本求值也照常
    EXPECT_EQ(LUA_OK, call_global("1 + 1", out));
    EXPECT_EQ("2", out);
}

// query 路径同样受护栏保护（l_db_query 与 l_db_execute 是两条独立绑定）
TEST_F(BindExceptionGuardTest, QueryPathIsAlsoGuarded)
{
    ThrowingDatabase tdb;
    tdb.throwOnQuery = true;
    g_db             = &tdb;

    std::string out;
    EXPECT_EQ(LUA_ERRRUN, call_global("db_query(\"select 1\")", out));
    EXPECT_NE(out.find("db query"), std::string::npos)
        << "query 路径的异常同样须带出 what()，实际: " << out;
}

// 护栏不吞掉脚本自身的错误：非 C++ 异常的 pcall 失败路径形状不变
TEST_F(BindExceptionGuardTest, ScriptErrorShapeIsUnchanged)
{
    std::string out;
    EXPECT_EQ(LUA_ERRRUN, call_global("db_execute()", out))
        << "luaL_checkstring 参数缺失仍走 Lua 自己的报错路径";
    EXPECT_EQ(std::string::npos, out.find("[C++ exception]"))
        << "脚本错误不得被误标成 C++ 异常，实际: " << out;
}

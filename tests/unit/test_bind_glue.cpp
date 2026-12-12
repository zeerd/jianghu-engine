// test_bind_glue.cpp — cross-class Lua glue binds in lua/LuaBindGlue.cpp
// (base_* dispatchers, item-list iterator, call_out).
#include "test_bind_common.h"
#include "Container.h"
#include "LuaRoom.h"
#include "test_lua_env.h"
#include "LuaNpc.h"    // CLuaNpc/Vendor/BankOwner/MirrorNpc
#include "LuaSkill.h"  // CLuaSkill

// 随身物品替身：四参 handle_action 被问到即吞掉命令——用来验证「四参基类
// 回退 = 角色基类的随身物品转发」这条链确实走到了物品上。
class InterceptingGear : public CItem {
public:
    int handle_action(char*, CChar*, char*, char*) override { return 1; }
};

class BindGlueTest : public BindTest {
protected:
    CChar ch;  // not a CLua* template -> base_* guards return 0
    std::vector<DTItemList*> m_lists;
    void SetUp() override
    {
        BindTest::SetUp();
        ensure_lua_env();  // CLua*::create / 通用对话钩子 依赖全局引擎
        ch.set_name("glue", "glue1");
    }
    void TearDown() override
    {
        for (auto* p : m_lists) delete p;
        BindTest::TearDown();
    }
    // build an empty jianghu_item_list userdata (get_item_list return shape)
    void push_empty_list()
    {
        auto* list = new DTItemList();
        m_lists.push_back(list);
        DTItemList** ud = (DTItemList**)lua_newuserdata(L, sizeof(DTItemList*));
        *ud             = list;
        luaL_getmetatable(L, "jianghu_item_list");
        lua_setmetatable(L, -2);
    }
};

// base_* dispatchers: self is a plain CChar -> no CLua* branch matches.
// each pushes a 0 result and returns 1.
TEST_F(BindGlueTest, BaseDispatchersGuard)
{
    lua_bind_push_object(L, &ch);
    lua_bind_push_object(L, &ch);  // me slot must hold a real object
    EXPECT_EQ(0, CallRetCount(l_base_init, 2));
    lua_bind_push_object(L, &ch);
    EXPECT_EQ(0, CallRetCount(l_base_setup, 1));
    lua_bind_push_object(L, &ch);
    EXPECT_EQ(0, CallRetCount(l_base_reset, 1));
}

// 房间脚本接管 valid_leave 后用 base_valid_leave 取 C++ 基类判定；
// CRoom::valid_leave 恒放行，普通对象无房间分支 -> 0。
TEST_F(BindGlueTest, BaseValidLeaveDispatch)
{
    CLuaRoom room("nonexistent_script");

    lua_bind_push_object(L, &room);
    lua_bind_push_object(L, &ch);  // me
    lua_pushstring(L, "north");
    int k = call(l_base_valid_leave, 3);
    ASSERT_EQ(1, k);
    EXPECT_EQ(1, (int)lua_tointeger(L, -1));
    lua_pop(L, k);

    lua_bind_push_object(L, &ch);
    lua_bind_push_object(L, &ch);  // me
    lua_pushstring(L, "north");
    k = call(l_base_valid_leave, 3);
    ASSERT_EQ(1, k);
    EXPECT_EQ(0, (int)lua_tointeger(L, -1));
    lua_pop(L, k);
}

TEST_F(BindGlueTest, BaseHandleActionNeedsMe)
{
    // 新签名 self:base_handle_action(comm, me, arg)：me 在第 3 槽。
    // object 槽位是真实 userdata、但类型不匹配 CLuaNpc -> 守卫推 0 返回 1。
    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "go north");
    lua_bind_push_object(L, &ch);  // me 槽
    EXPECT_EQ(1, CallRetCount(l_base_handle_action, 3));

    // self:base_handle_action4(comm, me, arg, tar) 同样以第 3 槽为 me
    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "go north");
    lua_bind_push_object(L, &ch);  // me 槽
    EXPECT_EQ(1, CallRetCount(l_base_handle_action4, 3));
}

TEST_F(BindGlueTest, BaseDoTalkGuard)
{
    lua_bind_push_object(L, &ch);
    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "hello");
    // plain CChar is not CLuaVendor/CLuaNpc -> pushes 0 and returns 1
    EXPECT_EQ(1, CallRetCount(l_base_do_talk, 3));
}

// base_query：脚本子类在 query 尾部回退基类属性查询（对应原版子类 Query
// 中 `return CNpc::Query(nAttr)` 的基类回退语义）
TEST_F(BindGlueTest, BaseQueryGuard)
{
    lua_bind_push_object(L, &ch);
    lua_pushinteger(L, CChar::IS_NPC);
    // plain CChar 不是 CLuaVendor/CLuaBankOwner/CLuaNpc -> 守卫推 0 返回 1
    EXPECT_EQ(1, CallRetCount(l_base_query, 2));
}

// base_query 真类型分发：IS_NPC 由基类 CNpc::query_attr 裁决
// （Vendor/BankOwner 同样落到该实现）
TEST_F(BindGlueTest, BaseQueryDispatchRealTypes)
{
    {
        CLuaNpc n("t_error_npc");
        lua_bind_push_object(L, &n);
        lua_pushinteger(L, CChar::IS_NPC);
        EXPECT_EQ(1, (int)CallInt(l_base_query, 2)) << "Npc 支";
    }
    {
        CLuaVendor v("t_error_vendor");
        lua_bind_push_object(L, &v);
        lua_pushinteger(L, CChar::IS_NPC);
        EXPECT_EQ(1, (int)CallInt(l_base_query, 2)) << "Vendor 支";
    }
    {
        CLuaBankOwner b("t_error_bankowner");
        lua_bind_push_object(L, &b);
        lua_pushinteger(L, CChar::IS_NPC);
        EXPECT_EQ(1, (int)CallInt(l_base_query, 2)) << "BankOwner 支";
    }
}

// item-list iterator over an empty list
TEST_F(BindGlueTest, IterItemsEmpty)
{
    push_empty_list();
    // a valid (even empty) list yields an iterator closure -> returns 1
    int k = call(l_iter_items, 1);
    EXPECT_EQ(1, k);
    EXPECT_TRUE(lua_isfunction(L, -1));
    lua_pop(L, k);
}

// non-empty list: the closure yields the element, then nil
TEST_F(BindGlueTest, IterItemsNonEmpty)
{
    auto* list = new DTItemList();
    m_lists.push_back(list);
    list->push_back(&ch);
    DTItemList** ud = (DTItemList**)lua_newuserdata(L, sizeof(DTItemList*));
    *ud             = list;
    luaL_getmetatable(L, "jianghu_item_list");
    lua_setmetatable(L, -2);

    int k = call(l_iter_items, 1);  // list -> closure
    ASSERT_EQ(1, k);
    ASSERT_TRUE(lua_isfunction(L, -1));
    lua_pushvalue(L, -1);  // keep a copy: lua_pcall consumes the function

    // first step yields the element itself (object userdata)
    ASSERT_EQ(LUA_OK, lua_pcall(L, 0, 1, 0));
    EXPECT_EQ(LUA_TUSERDATA, lua_type(L, -1));
    lua_pop(L, 1);

    // second step: list exhausted -> nil
    ASSERT_EQ(LUA_OK, lua_pcall(L, 0, 1, 0));
    EXPECT_TRUE(lua_isnil(L, -1));
    lua_pop(L, 1);
}

// ---- call_out family: self has no script ref and no active script -> 0 ----
TEST_F(BindGlueTest, CallOutNoScript)
{
    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "some_func");
    lua_pushinteger(L, 1);
    int k = call(l_call_out, 3);
    ASSERT_EQ(1, k) << "无脚本时也要压一个 0";
    EXPECT_EQ(0, (int)lua_tointeger(L, -1));
    lua_pop(L, k);

    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "some_func");
    lua_pushinteger(L, 1);
    k = call(l_call_out_combat, 3);
    ASSERT_EQ(1, k) << "无脚本时也要压一个 0";
    EXPECT_EQ(0, (int)lua_tointeger(L, -1));
    lua_pop(L, k);

    lua_bind_push_object(L, &ch);
    lua_pushstring(L, "some_func");
    k = call(l_remove_call_out, 2);
    EXPECT_EQ(1, k);
    lua_pop(L, k);
}

// ====================================================================
// 真类型分发：各 l_base_* 命中真实 CLua* 分支（守卫测试只覆盖 plain CChar）
// ====================================================================

TEST_F(BindGlueTest, BaseDispatchersRealTypes)
{
    // ---- l_base_do_talk：Vendor/BankOwner/MirrorNpc/Npc 四支(344-362) ----
    {
    }

    {
        CLuaNpc n("t_error_npc");
        lua_bind_push_object(L, &n);
        lua_bind_push_object(L, &ch);
        lua_pushstring(L, "hi");
        EXPECT_EQ(1, CallRetCount(l_base_do_talk, 3)) << "Npc 支(361,362)";
    }

    // ---- l_base_handle_action4：Room/FBRoom/Vendor/BankOwner/Npc 五支 ----
    {
        CLuaRoom r("fixture_prefix_room");
        lua_bind_push_object(L, &r);
        lua_pushstring(L, "go north");
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(1, CallRetCount(l_base_handle_action4, 3)) << "Room(472)";
    }
    {
        CLuaFBRoom fr("fr");
        lua_bind_push_object(L, &fr);
        lua_pushstring(L, "go north");
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(1, CallRetCount(l_base_handle_action4, 3))
            << "FBRoom(488,492)";
    }
    {
        CLuaNpc n("t_error_npc");
        lua_bind_push_object(L, &n);
        lua_pushstring(L, "go north");
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(1, CallRetCount(l_base_handle_action4, 3)) << "Npc(496,500)";
    }
    // 商家/银行只重写了三参业务入口（名字隐藏掉 CChar 的四参版本）：四参
    // 回退必须落到角色基类的随身物品转发，否则环境转发会把命令当成
    // list/buy/deposit 先交给业务入口。
    {
        CLuaVendor v("t_error_vendor");
        InterceptingGear gear;
        gear.set_name("货", "bind_vendor_gear");
        gear.move(&v);

        lua_bind_push_object(L, &v);
        lua_pushstring(L, "north");
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(1, (int)CallInt(l_base_handle_action4, 3)) << "Vendor 支";

        gear.move(nullptr);
    }
    {
        CLuaBankOwner b("t_error_bankowner");
        InterceptingGear gear;
        gear.set_name("银票", "bind_bank_gear");
        gear.move(&b);

        lua_bind_push_object(L, &b);
        lua_pushstring(L, "north");
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(1, (int)CallInt(l_base_handle_action4, 3)) << "BankOwner 支";

        gear.move(nullptr);
    }

    // ---- l_base_init：Npc/FB 两支(542,567) ----
    {
        CLuaNpc n("t_error_npc");
        lua_bind_push_object(L, &n);
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(0, CallRetCount(l_base_init, 2)) << "Npc init(542)";
    }
    {
        CLuaFB fb("fb");
        lua_bind_push_object(L, &fb);
        lua_bind_push_object(L, &ch);
        EXPECT_EQ(0, CallRetCount(l_base_init, 2)) << "FB init(567)";
    }

    // ---- l_base_valid_leave：FB 支(617,619) ----
    {
        CLuaFB fb("fb");
        lua_bind_push_object(L, &fb);
        lua_bind_push_object(L, &ch);
        lua_pushstring(L, "north");
        int k = call(l_base_valid_leave, 3);
        ASSERT_EQ(1, k) << "FB valid_leave 回推(617,619)";
        lua_pop(L, k);
    }

    // ---- l_base_setup：Room/FBRoom/FB 三支(643,649,655,661) ----
    {
        CLuaRoom r("fixture_prefix_room");
        lua_bind_push_object(L, &r);
        EXPECT_EQ(0, CallRetCount(l_base_setup, 1)) << "Room setup(643)";
    }
    {
        CLuaFBRoom fr("fr2");
        lua_bind_push_object(L, &fr);
        EXPECT_EQ(0, CallRetCount(l_base_setup, 1)) << "FBRoom setup(655)";
    }
    {
        CLuaFB fb("fb2");
        lua_bind_push_object(L, &fb);
        EXPECT_EQ(0, CallRetCount(l_base_setup, 1)) << "FB setup(661)";
    }

    // ---- l_base_reset：Room/FB 两支 ----
    {
        CLuaRoom r("fixture_prefix_room");
        lua_bind_push_object(L, &r);
        EXPECT_EQ(0, CallRetCount(l_base_reset, 1)) << "Room reset";
    }
    {
        CLuaFB fb("fb3");
        lua_bind_push_object(L, &fb);
        EXPECT_EQ(0, CallRetCount(l_base_reset, 1)) << "FB reset(717)";
    }
}

TEST_F(BindGlueTest, CallOutRegisterReturnsId)
{
    CLuaRoom room("fixture_prefix_room");
    room.create();

    lua_bind_push_object(L, &room);
    lua_pushstring(L, "reset");  // fixture_prefix_room 真实存在的钩子
    lua_pushinteger(L, 999999);  // delay 极大 → 桥不触发（无悬垂）
    lua_pushinteger(L, 0);
    lua_pushinteger(L, 0);
    int k = call(l_call_out, 5);
    ASSERT_EQ(1, k) << "回推 calloutId(287-289)";
    int id = (int)lua_tointeger(L, -1);
    EXPECT_GE(id, 0) << "register_callout 成功(281-285)";
    lua_pop(L, k);

    room.remove_call_out_by_id(id);  // 出队防栈对象悬垂
}

TEST_F(BindGlueTest, IniGetBindReturnsDefault)
{
    lua_pushstring(L, "server");
    lua_pushstring(L, "no_such_key");
    lua_pushstring(L, "fallback_value");
    int k = call(l_ini_get, 3);
    ASSERT_EQ(1, k) << "回推一个字符串(732-733)";
    EXPECT_STREQ(lua_tostring(L, -1), "fallback_value")
        << "配置缺失 → 返回默认值(731-732)";
    if (k > 0) lua_pop(L, k);
}

// 配置文件是 UTF-8、Lua 字符串空间是 GBK（与 load_file_as_gbk 同口径）：
// 文件值在绑定边界归一为 GBK，脚本拿到的字符串与引擎内部一致。
TEST_F(BindGlueTest, IniGetBindNormalizesConfigValueToGbk)
{
    const std::string saved = g_ini_data["server"]["name"];
    g_ini_data["server"]["name"]
        = "\xE9\x87\x91\xE5\x89\x91\xE6\xB1\x9F\xE6\xB9\x96";  // 金剑江湖 UTF-8

    lua_pushstring(L, "server");
    lua_pushstring(L, "name");
    int k = call(l_ini_get, 2);
    ASSERT_EQ(1, k) << "回推一个字符串";
    EXPECT_STREQ(lua_tostring(L, -1), "金剑江湖") << "文件值按 GBK 归一进 Lua";
    if (k > 0) lua_pop(L, k);

    g_ini_data["server"]["name"] = saved;
}

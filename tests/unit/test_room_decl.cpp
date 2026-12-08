// test_room_decl.cpp — 房间脚本声明键 npcs / doors 的消费与出口重建
//
// 契约（CLuaRoomT<T>::create() 在 create 回调桥接之后展开声明键）：
//   1. 裸串条目 = self:add_object("npc", 名)；表条目 = name（缺省载体
//      blank_npc）+ opts 摆放 + setup 二次捏人，setup 的 self 是该 NPC。
//   2. doors 四元组 = self:add_object("door", 门id, 目标房[, 回程门[, 方向]])，
//      后两参可缺省，落 m_door_list 后经绑定 l_present_door 可取。
//   3. 畸形条目（非串/表、空 name、name/setup 类型不符、声明键非表、门不足
//      两参或字段非串）跳过并记日志，其余条目与房间创建不中断。
//   4. 缺声明键的脚本行为逐项不变（缺键 = 零开销）；create 钩子可缺省。
//
// 契约（CLuaRoomT<T>::reload_script() —— 热重载与 wiz update 的共用入口）：
//   5. 声明 doors 的房间以声明为出口全集：重建出口，声明里删掉的门消失、
//      新增的门落地，create 命令式加的门不属声明、重建后不复存在。
//   6. 未声明 doors 的房间、doors 键不是表的房间，出口原样保留。
//
// 构建与运行（仓库根）：
//   msbuild jianghu.sln /t:tests /p:Configuration=Release /p:Platform=x64
//   x64\Release\tests.exe --gtest_filter=RoomDecl*
#include "test_bind_common.h"

#include <string>
#include <vector>

#include "Global.h"
#include "LuaRoom.h"
#include "NpcMgr.h"
#include "Room.h"
#include "RoomDecl.h"

namespace {

// 六键是否等于给定值
bool map_keys_are(CContainer* obj, int bx, int by, int ex, int ey, int dir,
                  int active)
{
    return obj->query("map/bx") == bx && obj->query("map/by") == by
           && obj->query("map/ex") == ex && obj->query("map/ey") == ey
           && obj->query("map/dir") == dir
           && obj->query("map/active") == active;
}

// 按 base_name 统计 NPC 表条数（用例按增量断言，不受他例残留影响）
int count_npcs(const char* base_name)
{
    int n = 0;
    for (auto& kv : g_npc_list) {
        if (EQUALSTR(kv.second->querystr("base_name"), base_name)) ++n;
    }
    return n;
}

// 按 base_name + dbase 标志定位 NPC（setup 用例据此找到被回调的那只）
CNpc* find_npc_with(const char* base_name, const char* flag)
{
    for (auto& kv : g_npc_list) {
        if (EQUALSTR(kv.second->querystr("base_name"), base_name)
            && kv.second->query(flag) != 0)
            return kv.second;
    }
    return nullptr;
}

// 按 base_name + 所在房间定位 NPC（跨用例残留不串）
CNpc* find_npc_in(const char* base_name, CContainer* env)
{
    for (auto& kv : g_npc_list) {
        if (kv.second->environment() == env
            && EQUALSTR(kv.second->querystr("base_name"), base_name))
            return kv.second;
    }
    return nullptr;
}

// 摘除停在指定房间里的 NPC：去心跳 -> 脱离房间 -> 出 NPC 表 -> 销毁
void discard_npcs_in(CContainer* env)
{
    std::vector<CNpc*> victims;
    for (auto& kv : g_npc_list) {
        if (kv.second->environment() == env) victims.push_back(kv.second);
    }
    for (CNpc* npc : victims) {
        npc->set_heart_beat(0);
        npc->move(nullptr);
        g_npc_list.erase(npc->object_id());
        delete npc;
    }
}

}  // namespace

// 夹具 t_decl_room：create 回调之后展开 npcs / doors（畸形条目在前）
class RoomDeclTest : public BindEngineTest {
protected:
    CLuaRoom room{"t_decl_room"};
    int base_blank = 0;
    int base_fix   = 0;

    void SetUp() override
    {
        BindEngineTest::SetUp();
        room.set_name("声明键房", "t_decl_room");
        room.set("base_name", "t_decl_room");
        base_blank = count_npcs("blank_npc");
        base_fix   = count_npcs("t_fixture_npc");
        room.create();
    }

    void TearDown() override
    {
        discard_npcs_in(&room);
        BindEngineTest::TearDown();
    }
};

// 裸串条目 = add_object("npc", 名)：NPC 落进本房间
TEST_F(RoomDeclTest, BareStringEntryLoadsNpcIntoRoom)
{
    CNpc* npc = find_npc_in("t_fixture_npc", &room);
    ASSERT_NE(nullptr, npc);
    EXPECT_EQ(1, count_npcs("t_fixture_npc") - base_fix);
}

// 表条目：opts 六键落 NPC，setup 被回调且 self 就是这只 NPC
TEST_F(RoomDeclTest, TableEntryRunsSetupOnNpcWithOpts)
{
    CNpc* npc = find_npc_with("blank_npc", "decl_setup_ran");
    ASSERT_NE(nullptr, npc) << "setup 应作用于条目新建的 blank_npc";
    EXPECT_EQ(static_cast<CContainer*>(&room), npc->environment());
    EXPECT_TRUE(map_keys_are(npc, 5, 6, 7, 8, 2, 1)) << "opts 摆放参数落地";
}

// 空 name 条目：载体缺省 blank_npc，纯 setup 照样被回调
TEST_F(RoomDeclTest, EmptyNameEntryDefaultsToBlankNpc)
{
    CNpc* npc = find_npc_with("blank_npc", "decl_default_ran");
    ASSERT_NE(nullptr, npc);
    EXPECT_STREQ("blank_npc", npc->querystr("base_name"));
    EXPECT_EQ(2, count_npcs("blank_npc") - base_blank)
        << "表条目 + 空 name 条目各一只";
}

// 畸形条目（非串/表、name 非串、setup 非函数、门不足两参）跳过并记日志，
// 其余条目照常处理，房间创建不中断
TEST_F(RoomDeclTest, MalformedEntriesSkippedRestStillProcessed)
{
    EXPECT_EQ(1, count_npcs("t_fixture_npc") - base_fix)
        << "畸形 setup 条目不得加载 NPC";
    EXPECT_EQ(2, count_npcs("blank_npc") - base_blank);
    EXPECT_EQ(1, room.query("decl_created")) << "create 回调照常执行";
    EXPECT_NE(nullptr, room.present_door("t_decl_door_a"))
        << "畸形门条目不阻断后续门";
    EXPECT_EQ(2, (int)room.query_exits()->size());
}

// doors 四元组落 m_door_list：绑定 present_door 可按门 id 取到，
// 后两参（回程门、方向）可缺省
TEST_F(RoomDeclTest, DoorQuadsLandInDoorList)
{
    auto door_of = [this](const char* id) -> CDoor* {
        lua_bind_push_object(L, &room);
        lua_pushstring(L, id);
        int k       = call(l_present_door, 2);
        CDoor* door = nullptr;
        if (k == 1 && lua_type(L, -1) == LUA_TUSERDATA)
            door = static_cast<CDoor*>(lua_bind_check_object(L, -1));
        if (k > 0) lua_pop(L, k);
        return door;
    };

    CDoor* a = door_of("t_decl_door_a");
    ASSERT_NE(nullptr, a);
    EXPECT_STREQ("t_decl_room_b", a->querystr("next_room"));
    EXPECT_STREQ("t_decl_room_a", a->querystr("next_door"));
    EXPECT_STREQ("", a->querystr("dir")) << "第四参缺省";

    CDoor* b = door_of("t_decl_door_b");
    ASSERT_NE(nullptr, b);
    EXPECT_STREQ("t_decl_room_c", b->querystr("next_room"));
    EXPECT_STREQ("t_decl_room_b", b->querystr("next_door"));
    EXPECT_STREQ("east", b->querystr("dir"));
}

// 表条目缺 setup：只加载 NPC，不回调
TEST_F(RoomDeclTest, TableEntryWithoutSetupLoadsNpcOnly)
{
    CNpc* npc = find_npc_in("t_quiet_npc", &room);
    ASSERT_NE(nullptr, npc);
    EXPECT_EQ(0, npc->query("decl_setup_ran"));
}

// 空 name 是畸形：整条跳过，不落到缺省载体
TEST_F(RoomDeclTest, EmptyNameEntrySkippedNotDefaulted)
{
    EXPECT_EQ(2, count_npcs("blank_npc") - base_blank)
        << "空 name 条目不得按缺省载体加载";
}

// setup 抛错：NPC 已建、错误只记日志，后续条目照常展开
TEST_F(RoomDeclTest, FailingSetupKeepsRemainingEntriesRunning)
{
    ASSERT_NE(nullptr, find_npc_in("animal_littlebee", &room))
        << "setup 失败前 NPC 已加载";
    EXPECT_NE(nullptr, room.present_door("t_decl_door_b"))
        << "后续门条目不受 setup 错误影响";
    EXPECT_EQ(2, (int)room.query_exits()->size());
}

// 声明键非表、门条目非表、门字段非串：逐条跳过，合法门条目照常落出口
TEST(RoomDeclKeyTest, MalformedDeclShapesSkipAndKeepRoomUsable)
{
    ensure_lua_env();

    CLuaRoom room("t_decl_bad");
    room.create();

    EXPECT_EQ(nullptr, room.present_door("t_decl_bad_a"))
        << "畸形门条目不落出口";
    EXPECT_NE(nullptr, room.present_door("t_decl_bad_b")) << "合法门条目照常";
    EXPECT_EQ(1, (int)room.query_exits()->size());
}

// 无声明键的脚本：行为与加键之前逐项一致（缺键 = 零开销）
TEST(RoomDeclKeyTest, ScriptWithoutDeclKeysAddsNothing)
{
    ensure_lua_env();

    const int base_blank = count_npcs("blank_npc");
    const int base_fix   = count_npcs("t_fixture_npc");

    CLuaRoom room("fixture_prefix_room");
    room.create();

    EXPECT_EQ(1, room.query("fx_created")) << "create 回调不受影响";
    EXPECT_EQ(base_blank, count_npcs("blank_npc"));
    EXPECT_EQ(base_fix, count_npcs("t_fixture_npc"));
    EXPECT_TRUE(room.query_exits()->empty()) << "不产生出口";
}

// create 钩子可缺省：只声明 npcs / doors 的脚本照样展开
TEST(RoomDeclKeyTest, ScriptWithoutCreateStillConsumesKeys)
{
    ensure_lua_env();

    CLuaRoom room("t_decl_nocreate");
    const int base_fix = count_npcs("t_fixture_npc");
    room.create();

    EXPECT_EQ(base_fix + 1, count_npcs("t_fixture_npc"));
    EXPECT_NE(nullptr, room.present_door("t_decl_nc_a"));

    discard_npcs_in(&room);
}

// ========================================================================
//  reload / update 的出口重建（rebuild_room_doors）
// ========================================================================

namespace {

// 换装房间脚本：写入 → 按名重载读到新文件 → 收尾还原原文件并再重载一次，
// 把引擎缓存的 ref 一并复位，改写版不留给后续用例
class ScopedRoomScript {
public:
    ScopedRoomScript(const char* name, const char* content) : m_name(name)
    {
        const std::string root = ini_get("lua", "script_root", "");
        m_file     = std::filesystem::path(root) / "room" / (m_name + ".lua");
        m_had_orig = std::filesystem::exists(m_file);
        if (m_had_orig)
            std::filesystem::copy_file(
                m_file, std::filesystem::path(m_file.string() + ".bak"),
                std::filesystem::copy_options::overwrite_existing);
        std::ofstream out(m_file);
        out << content;
    }

    ~ScopedRoomScript()
    {
        std::error_code ec;
        if (m_had_orig)
            std::filesystem::rename(
                std::filesystem::path(m_file.string() + ".bak"), m_file, ec);
        else
            std::filesystem::remove(m_file, ec);
        lua_reload_script(m_name.c_str());
    }

    ScopedRoomScript(const ScopedRoomScript&)            = delete;
    ScopedRoomScript& operator=(const ScopedRoomScript&) = delete;

private:
    std::string m_name;
    std::filesystem::path m_file;
    bool m_had_orig = false;
};

// 把一张自造的脚本表压到 L 栈顶，供 rebuild_room_doors 直接消费
void push_script_table(lua_State* L, const char* doors_value)
{
    lua_newtable(L);
    if (!doors_value) return;
    lua_pushstring(L, doors_value);
    lua_setfield(L, -2, "doors");
}

}  // namespace

// 夹具 t_rebuild_room：声明两扇门，create 另加一扇命令式门
class RoomRebuildTest : public BindEngineTest {
protected:
    CLuaRoom room{"t_rebuild_room"};

    void SetUp() override
    {
        BindEngineTest::SetUp();
        room.set_name("出口重建测试房", "t_rebuild_room");
        room.set("base_name", "t_rebuild_room");
        room.create();
    }
};

// 初态：声明的两扇与 create 命令式的一扇都在
TEST_F(RoomRebuildTest, CreateLaysDownDeclaredAndImperativeDoors)
{
    EXPECT_NE(nullptr, room.present_door("t_rb_a"));
    EXPECT_NE(nullptr, room.present_door("t_rb_b"));
    EXPECT_NE(nullptr, room.present_door("t_rb_cmd"));
    EXPECT_EQ(3, (int)room.query_exits()->size());
}

// 重载：出口回到声明全集，声明之外的命令式门消失
TEST_F(RoomRebuildTest, ReloadShedsDoorsOutsideDeclaration)
{
    ASSERT_TRUE(lua_reload_script("t_rebuild_room")) << "夹具脚本重载失败";

    EXPECT_EQ(nullptr, room.present_door("t_rb_cmd"));
    EXPECT_NE(nullptr, room.present_door("t_rb_a"));
    EXPECT_NE(nullptr, room.present_door("t_rb_b"));
    EXPECT_EQ(2, (int)room.query_exits()->size());
}

// wiz update 走 reset 入口，同样按声明重建出口
TEST_F(RoomRebuildTest, UpdatePathRebuildsDeclaredDoors)
{
    room.reset();

    EXPECT_EQ(nullptr, room.present_door("t_rb_cmd"));
    EXPECT_EQ(2, (int)room.query_exits()->size());
}

// 脚本改了声明再重载：删掉的门消失、新增的门落地
TEST_F(RoomRebuildTest, ReloadPicksUpEditedDoorDeclaration)
{
    ScopedRoomScript edited(
        "t_rebuild_room",
        "-- t_rebuild_room.lua  改写版：删掉 t_rb_a、新增 t_rb_c\n"
        "return {\n"
        "    type = \"room\",\n"
        "    name = \"出口重建测试房\",\n"
        "    doors = {\n"
        "        { \"t_rb_b\", \"t_rb_room_c\", \"t_rb_room_b\", \"east\" },\n"
        "        { \"t_rb_c\", \"t_rb_room_d\", \"t_rb_room_c\" },\n"
        "    },\n"
        "}\n");
    ASSERT_TRUE(lua_reload_script("t_rebuild_room"));

    EXPECT_EQ(nullptr, room.present_door("t_rb_a")) << "声明里删掉的门应消失";
    EXPECT_NE(nullptr, room.present_door("t_rb_b"));
    EXPECT_NE(nullptr, room.present_door("t_rb_c")) << "声明里新增的门应落地";
    EXPECT_EQ(2, (int)room.query_exits()->size());
}

// 没有 doors 声明键：出口原样保留，重建不介入
TEST(RoomDeclKeyTest, RebuildWithoutDeclKeyKeepsDoors)
{
    lua_State* L = ensure_lua_env();

    CLuaRoom room("fixture_prefix_room");
    room.create();
    room.add_door("t_keep_a", "t_keep_room_b", "t_keep_room_a");
    room.add_door("t_keep_b", "t_keep_room_c", "t_keep_room_b");

    push_script_table(L, nullptr);
    rebuild_room_doors(L, &room, "fixture_prefix_room");
    lua_pop(L, 1);

    EXPECT_EQ(2, (int)room.query_exits()->size());
    EXPECT_NE(nullptr, room.present_door("t_keep_a"));
    EXPECT_NE(nullptr, room.present_door("t_keep_b"));
}

// doors 键不是表：只记日志，出口一扇不删（清空却无从重建会把房间变死路）
TEST(RoomDeclKeyTest, RebuildWithNonTableDoorsKeyKeepsDoors)
{
    lua_State* L = ensure_lua_env();

    CLuaRoom room("fixture_prefix_room");
    room.create();
    room.add_door("t_keep_a", "t_keep_room_b", "t_keep_room_a");

    push_script_table(L, "not_a_list");
    rebuild_room_doors(L, &room, "fixture_prefix_room");
    lua_pop(L, 1);

    EXPECT_EQ(1, (int)room.query_exits()->size());
    EXPECT_NE(nullptr, room.present_door("t_keep_a"));
}

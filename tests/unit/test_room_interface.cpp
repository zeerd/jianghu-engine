// test_room_interface.cpp - CRoom 的接口实现（RoomInterface.cpp）

//

// 锁定三块可观察契约：

//   1) IDialogSource::say —— me 为空时以房间口吻广播（chat 通道投递房内玩家）；

//   2) IClientObject::download —— 向观看者下行 DOWNOBJECT 封包；

//   3) get_info —— 房间信息串拼装：基础字段 + locked 状态位 + 标题位；
//
//   4) Room.cpp::handle_action —— 房间自身不处理的命令转给室内物件截获。

//

//

#include "pch.h"

#include <cstring>
#include <string>

#include "Global.h"

#include "Room.h"

#include "Mapping.h"  // corps 映射构造

#include "User.h"

#include "test_lua_env.h"

#include "test_scoped_room.h"

#include "test_state_recorder.h"

class RoomInterfaceTest : public ::testing::Test {
protected:
    std::unique_ptr<ScopedRoom> room;

    StateRecordingUser* viewer = nullptr;

    void SetUp() override

    {
        ASSERT_NE(ensure_lua_env(), nullptr);

        room = std::make_unique<ScopedRoom>("pk");

        ASSERT_NE(room->get(), nullptr);

        viewer = new StateRecordingUser();

        viewer->set_name("看客", "iface_viewer");

        viewer->set("level", (long)10);

        viewer->move(room->get());

        viewer->delete_temp("client/loading");
    }

    void TearDown() override

    {
        viewer->move(nullptr);

        delete viewer;

        room.reset();
    }
};

// ---------------- say：房间口吻广播到发言者所在容器的成员 ----------------

TEST_F(RoomInterfaceTest, Say_BroadcastsChatToRoomUsers)

{
    // message_vision_room(chat) 取发言者 environment 的成员作为收听面：

    // 顶层层房间无 environment 会早退，故套一层区域容器、观众同级放置

    auto* region = new CContainer();

    region->set_name("大千世界", "iface_region");

    room->get()->move(region);

    viewer->move(region);

    int rc = room->get()->say("劳驾让让路", nullptr, nullptr);

    EXPECT_EQ(1, rc);

    EXPECT_TRUE(viewer->has("说：")) << "房间口吻前缀(53)";

    EXPECT_TRUE(viewer->has("劳驾让让路")) << "原话入包(53)";

    viewer->move(nullptr);

    room->get()->move(nullptr);

    delete region;
}

// ---------------- download：DOWNOBJECT 封包与 locked 状态位 ----------------

TEST_F(RoomInterfaceTest, Download_LockedRoom_CarriesLockField)

{
    room->get()->set("status", "locked");

    room->get()->set("reason", "维修中");

    room->get()->download(viewer);

    EXPECT_TRUE(viewer->has("O=")) << "DOWNOBJECT 封包头(73)";

    EXPECT_TRUE(viewer->has("N=")) << "基础字段(83)";

    EXPECT_TRUE(viewer->has("l=维修中")) << "locked 状态位(87-88)";

    EXPECT_TRUE(viewer->has("t=")) << "标题位(91)";
}

TEST_F(RoomInterfaceTest, Download_UnlockedRoom_HasNoLockField)

{
    room->get()->download(viewer);

    EXPECT_TRUE(viewer->has("t=")) << "非 locked 也带标题位(91)";

    EXPECT_FALSE(viewer->has("l=")) << "未锁不带状态位(87 短路)";
}

// ---------------- Room.cpp: handle_action("back") 认尸返魂跳转(341-358)

// ----------------

TEST_F(RoomInterfaceTest, HandleActionBackJumpsToCorpseRoom)

{
    // 尸房登记：corps={pk:1} —— 认尸后跳回 pk

    CMapping corps;

    corps.set("pk", (long)1);

    room->get()->set("corps", corps);

    CChar me;

    me.set_name("返魂者", "back_me");

    me.set("corps/id", "pk");

    CContainer* stage = new CContainer();

    stage->set_name("停尸间", "back_stage");

    me.move(stage);

    char comm[] = "back";

    char arg[] = "";

    int rc = room->get()->handle_action(comm, &me, arg, nullptr);

    EXPECT_EQ(1, rc) << "认尸成功返回(358)";

    EXPECT_NE(stage, me.environment()) << "已跳离原地(355)";

    EXPECT_EQ(nullptr, room->get()->querymap("corps")->querymap("nonexistent"))

        << "corps 映射仍可查(占位观察)";

    me.move(nullptr);

    delete stage;
}

// ---------------- ContainerItem.cpp: query_short 两支(62-64) ----------------
TEST_F(RoomInterfaceTest, QueryShortPrefersShortDesc)
{
    auto* r = room->get();
    EXPECT_STREQ(r->name(), r->query_short()) << "无 short → 回落 name(64)";

    r->set("short", "一间暗室");
    EXPECT_STREQ("一间暗室", r->query_short()) << "有 short → 短描述(62-63)";
    r->del("short");
}

// ---------------- Room.cpp: handle_action →室内物件转发 ----------------
// 房间是玩家命令的第一站：房间自身不处理的命令必须继续问房间里的每个物件，
// 否则 NPC/物品的四参钩子（脚本 handle_action4）在命令链上无路可达。
// 任一物件返回非 0 即吞掉命令；发令者本人不参与——他的随身物由命令分发器的
// 目标截获（三参）负责。

namespace {

// 室内物件的截获替身：被房间问到四参命令时记账，并按 intercept 吞掉命令
class InterceptingProp : public CChar {
public:
    int handle_action(char* comm, CChar*, char*, char*) override
    {
        ++asked;
        std::strncpy(last_comm, comm ? comm : "", sizeof(last_comm) - 1);
        last_comm[sizeof(last_comm) - 1] = '\0';
        return intercept;
    }

    int asked          = 0;
    int intercept      = 1;
    char last_comm[32] = {0};
};

// 发令者替身：被房间问到四参命令即记账
class RecordingSender : public CChar {
public:
    int handle_action(char*, CChar*, char*, char*) override
    {
        ++asked;
        return 0;
    }

    int asked = 0;
};

}  // namespace

TEST_F(RoomInterfaceTest, HandleActionForwardsToRoomContents)
{
    InterceptingProp prop;
    prop.set_name("拦路石", "iface_prop");
    prop.move(room->get());

    CChar me;
    me.set_name("路人", "iface_cmd_sender");

    char comm[] = "go";
    char arg[]  = "泰山岱宗坊";
    char tar[]  = "";
    EXPECT_EQ(1, room->get()->handle_action(comm, &me, arg, tar))
        << "室内物件截获即吞掉命令";
    EXPECT_EQ(1, prop.asked) << "房间必须把命令转给室内物件";
    EXPECT_STREQ("go", prop.last_comm) << "命令原样转达";

    prop.move(nullptr);
}

TEST_F(RoomInterfaceTest, HandleActionSkipsCommandSender)
{
    InterceptingProp prop;
    prop.set_name("旁观物", "iface_onlooker");
    prop.intercept = 0;
    prop.move(room->get());

    RecordingSender sender;
    sender.set_name("发令者", "iface_sender");
    sender.move(room->get());

    char comm[] = "go";
    char arg[]  = "";
    char tar[]  = "";
    EXPECT_EQ(0, room->get()->handle_action(comm, &sender, arg, tar))
        << "无人截获时命令继续走";
    EXPECT_EQ(1, prop.asked) << "室内其余物件照常被问";
    EXPECT_EQ(0, sender.asked) << "发令者本人不参与转发";

    sender.move(nullptr);
    prop.move(nullptr);
}

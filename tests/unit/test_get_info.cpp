// test_get_info.cpp — IClientObject::get_info 的字段归属契约
//
// DOWNOBJECT 分两段：公共段（N/I/P/a/U/W + l= + t=）由所有类型携带，其余
// 标志位按类型归属——一个字段只由能把它判真的对象类型发出。字段归属表见
// docs/protocol.md §6.5。
//
// 运行：.\run-unit-tests.ps1
// 聚焦：x64\Release\tests.exe --gtest_filter=GetInfoTest.*

#include "pch.h"

#include <cstring>
#include <string>

#include "test_lua_env.h"
#include "test_state_recorder.h"

#include "BankOwner.h"
#include "Box.h"
#include "Char.h"
#include "Corpse.h"
#include "FightRoom.h"
#include "Item.h"
#include "Mapping.h"
#include "Npc.h"
#include "Room.h"
#include "User.h"
#include "Vendor.h"

class GetInfoTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_NE(ensure_lua_env(), nullptr); }
};

// 收集 DOWNOBJECT 信息串；viewer 为观察者（角色段的师徒判定按它计算）
static std::string collect(IClientObject& obj, CChar* viewer)
{
    std::string out;
    obj.get_info(viewer, out);
    return out;
}

// 缺失即为「该类型不携带此字段」
static void expect_absent(const std::string& s, const char* field)
{
    EXPECT_EQ(s.find(field), std::string::npos) << field << " 不应出现：" << s;
}

// ---------------- 角色：公共段 + NPC 活动范围 ----------------

TEST_F(GetInfoTest, CharCarriesCommonAndRangeFields)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CChar ch;
    ch.set_name("行者", "gi_char");

    const std::string s = collect(ch, &viewer);

    EXPECT_NE(s.find("N=行者&"), std::string::npos) << s;
    EXPECT_NE(s.find("I=gi_char&"), std::string::npos) << s;
    EXPECT_NE(s.find("&P="), std::string::npos) << s;
    EXPECT_NE(s.find("&a=1&"), std::string::npos) << "角色数量恒为 1" << s;
    EXPECT_NE(s.find("&U="), std::string::npos) << s;
    EXPECT_NE(s.find("&W="), std::string::npos) << s;
    EXPECT_NE(s.find("t="), std::string::npos) << "标题位恒在" << s;
    // 非玩家角色带活动包围盒，未配置时全为 0
    EXPECT_NE(s.find("bx="), std::string::npos) << s;
    EXPECT_NE(s.find("&ac="), std::string::npos) << s;
}

TEST_F(GetInfoTest, UserOmitsRangeFields)
{
    StateRecordingUser user;
    user.set_name("玩家", "gi_user");

    const std::string s = collect(user, &user);

    expect_absent(s, "bx=");
    expect_absent(s, "&ac=");
}

TEST_F(GetInfoTest, CharOmitsItemOwnedFields)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CChar ch;
    ch.set_name("行者", "gi_char");

    const std::string s = collect(ch, &viewer);

    // 箱子/可用/可装备/可读书是物品类型面，角色恒判不真
    expect_absent(s, "x=1&");
    expect_absent(s, "f=1&");
    expect_absent(s, "w=");
    expect_absent(s, "bk=1&");
    // 角色是活的，未死亡即不可拾取
    expect_absent(s, "g=1&");
}

// ---------------- 角色：身份标志位 ----------------

TEST_F(GetInfoTest, CorpseCarriesGetFlagWithoutRange)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CCorpse corpse;
    corpse.set_name("尸体", "gi_corpse");

    const std::string s = collect(corpse, &viewer);

    EXPECT_NE(s.find("g=1&"), std::string::npos) << "尸体可拾取" << s;
    expect_absent(s, "bx=");  // 尸体不是 IS_CHAR，不带活动范围
    expect_absent(s, "x=1&");
}

TEST_F(GetInfoTest, VendorCarriesVendorFlag)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CVendor vendor;
    vendor.set_name("掌柜", "gi_vendor");

    const std::string s = collect(vendor, &viewer);

    EXPECT_NE(s.find("v=1&"), std::string::npos) << s;
    expect_absent(s, "b=1&");
}

TEST_F(GetInfoTest, BankerCarriesBankerFlag)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CBankOwner bank;
    bank.set_name("掌柜", "gi_bank");

    const std::string s = collect(bank, &viewer);

    EXPECT_NE(s.find("b=1&"), std::string::npos) << s;
    expect_absent(s, "v=1&");
}

TEST_F(GetInfoTest, CharLockCarriesReason)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CChar ch;
    ch.set_name("行者", "gi_char");
    ch.set("status", "locked");
    ch.set("reason", "正在比武");

    const std::string s = collect(ch, &viewer);

    EXPECT_NE(s.find("l=正在比武&"), std::string::npos) << s;
}

// ---------------- 物品：公共段 + 物品标志位 ----------------

TEST_F(GetInfoTest, PlainItemCarriesGetFlagOnly)
{
    CItem item;
    item.set_name("木剑", "gi_item");

    const std::string s = collect(item, nullptr);

    EXPECT_NE(s.find("N=木剑&"), std::string::npos) << s;
    EXPECT_NE(s.find("g=1&"), std::string::npos) << "缺省可拾取" << s;
    EXPECT_NE(s.find("t="), std::string::npos) << s;
    expect_absent(s, "x=1&");  // 不是箱子
    expect_absent(s, "f=1&");  // 不可用
    expect_absent(s, "w=");    // 未装备到角色身上，不可再装备
    expect_absent(s, "bk=1&");
}

TEST_F(GetInfoTest, BoxCarriesBoxFlagWithoutGetFlag)
{
    CBox box;
    box.set_name("樟木箱", "gi_box");

    const std::string s = collect(box, nullptr);

    EXPECT_NE(s.find("x=1&"), std::string::npos) << "箱子带容器标志" << s;
    expect_absent(s, "g=1&");  // 箱子不可拾取
}

TEST_F(GetInfoTest, BookCarriesBookFlag)
{
    CItem book;
    book.set_name("剑谱", "gi_book");

    CMapping skill;
    skill.set("lvl", 1);
    book.set("skill", skill);

    const std::string s = collect(book, nullptr);

    EXPECT_NE(s.find("bk=1&"), std::string::npos) << "可读书带 bk" << s;
}

// ---------------- 房间 / 战斗房间 ----------------

TEST_F(GetInfoTest, RoomCarriesCommonOnly)
{
    CRoom room;
    room.set_name("客栈", "gi_room");

    const std::string s = collect(room, nullptr);

    EXPECT_NE(s.find("N=客栈&"), std::string::npos) << s;
    EXPECT_NE(s.find("t="), std::string::npos) << s;
    // 房间不是角色也不是物品：无活动范围、无物品标志位
    expect_absent(s, "bx=");
    expect_absent(s, "g=1&");
    expect_absent(s, "x=1&");
    expect_absent(s, "f=1&");
    expect_absent(s, "w=");
}

TEST_F(GetInfoTest, FightRoomCarriesTeamFields)
{
    CFightRoom fr;
    fr.set_name("演武场", "gi_fr");

    const std::string s = collect(fr, nullptr);

    EXPECT_NE(s.find("F=1&"), std::string::npos) << s;
    EXPECT_NE(s.find("TA="), std::string::npos) << s;
    EXPECT_NE(s.find("TB="), std::string::npos) << s;
    expect_absent(s, "g=1&");  // 战场不可拾取
    expect_absent(s, "x=1&");
}

// ---------------- 观察者与容量 ----------------

TEST_F(GetInfoTest, NullViewerStillSerializesCommonFields)
{
    CChar ch;
    ch.set_name("行者", "gi_char");

    std::string out;
    ch.get_info(nullptr, out);

    EXPECT_NE(out.find("N=行者&"), std::string::npos) << out;
    EXPECT_NE(out.find("t="), std::string::npos) << out;
    expect_absent(out, "m=1&");  // 无观察者即无师徒关系可言
}

// 拼装层不设字段级上限：超长名称完整进入信息串，限长只在下发处收口
TEST_F(GetInfoTest, LongNameSurvivesAssemblyIntact)
{
    CChar viewer;
    viewer.set_name("看客", "gi_viewer");

    CChar ch;
    const std::string long_name(600, 'x');
    ch.set_name(long_name.c_str(), "gi_long");

    std::string out;
    ch.get_info(&viewer, out);

    EXPECT_NE(out.find("N=" + long_name + "&"), std::string::npos)
        << "完整名称不被截断";
}

// 下发按 kMaxProtoMsg 收口：超限报文截断告警，不把残缺推给发送缓冲
TEST_F(GetInfoTest, DownloadIsCappedAtProtoLimit)
{
    StateRecordingUser viewer;
    viewer.set_name("看客", "gi_cap_viewer");

    CChar ch;
    const std::string huge_name(2000, 'y');
    ch.set_name(huge_name.c_str(), "gi_huge");

    viewer.clear();
    ch.download(&viewer);

    ASSERT_EQ(1u, viewer.msgs.size()) << "DOWNOBJECT 已投递";
    EXPECT_LT(viewer.msgs[0].size(), kMaxProtoMsg) << "受 kMaxProtoMsg 约束";
}

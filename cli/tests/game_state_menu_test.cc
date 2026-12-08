#include <gtest/gtest.h>

#include <initializer_list>
#include <map>
#include <string>
#include <utility>

#include "game_state.h"
#include "mock_connection.h"

// 对象菜单（`.menu`）与 DOWNOBJECT 能力标志。
//
// 对象菜单是**客户端本地**按标志拼的，所以这里同时钉两段：
//   ① 标志能不能从 DOWNOBJECT 落到对象条目上（服务端漏发 = 菜单少项）；
//   ② 拼装规则本身——书出「研读」不出「使用」，药出「使用」不出「研读」。

class GameStateMenuTest : public ::testing::Test {
protected:
    MockConnection mock_conn_;
    GameState state_;

    GameStateMenuTest() : state_(mock_conn_) {}

    static GameMessage make_msg(
        int cmd,
        std::initializer_list<std::pair<std::string, std::string>> p = {})
    {
        GameMessage m;
        m.cmd = cmd;
        for (auto& [k, v] : p) m.params[k] = v;
        return m;
    }

    // 登录：ADDOBJECT 判断「是自己的背包」用 player_id
    void login(ObjectID uid = 1001)
    {
        state_.handle_message(make_msg(18, {{"U", std::to_string(uid)},
                                            {"G", "0"},
                                            {"V", "1"},
                                            {"R", "0"},
                                            {"M", "S"},
                                            {"l", "0"}}));
    }

    // 走一遍真实的下发次序（协议 6.6）：ADDOBJECT 建条目 → DOWNOBJECT 填详情
    // 与能力标志。flags 是协议里「存在即为真」的标志位（g/bk/f/w/…）。
    ObjectID add_item(ObjectID oid, ObjectID container, const std::string& name,
                      const std::string& iid,
                      std::initializer_list<const char*> flags = {})
    {
        state_.handle_message(make_msg(11, {{"E", std::to_string(container)},
                                            {"T", std::to_string(oid)},
                                            {"i", "1"},
                                            {"U", "0"}}));
        GameMessage down = make_msg(
            17,
            {{"O", std::to_string(oid)}, {"N", name}, {"I", iid}, {"U", "0"}});
        for (const char* f : flags) down.params[f] = "1";
        state_.handle_message(down);
        return oid;
    }

    static bool has_item(const GameState& s, const std::string& text)
    {
        for (const auto& it : s.menu_items()) {
            if (it.text.find(text) != std::string::npos) return true;
        }
        return false;
    }
};

// ==================== 标志下发 ====================

TEST_F(GameStateMenuTest, DownObjectFlagsReachInventory)
{
    login();
    // 书只带 bk=，药只带 f=，装备只带 w=
    add_item(601, 1001, "内功秘籍", "sample_book_force", {"bk"});
    add_item(602, 1001, "回春丹", "hui chun dan", {"f"});
    add_item(603, 1001, "铁剑", "sample_sword_basic", {"w"});

    const auto& inv = state_.inventory();
    ASSERT_EQ(inv.size(), 3u);

    EXPECT_TRUE(inv[0].can_study);
    EXPECT_FALSE(inv[0].can_use);
    EXPECT_FALSE(inv[0].can_equip);

    EXPECT_TRUE(inv[1].can_use);
    EXPECT_FALSE(inv[1].can_study);

    EXPECT_TRUE(inv[2].can_equip);
    EXPECT_FALSE(inv[2].can_study);
}

// ADDOBJECT 重发（改名等）不带能力标志，合并若把它一起覆盖，对象菜单会凭空少项
TEST_F(GameStateMenuTest, ReAddObjectKeepsFlags)
{
    login();
    add_item(610, 1001, "内功秘籍", "sample_book_force", {"bk"});

    state_.handle_message(
        make_msg(11, {{"E", "1001"}, {"T", "610"}, {"i", "1"}, {"U", "0"}}));

    const auto& inv = state_.inventory();
    ASSERT_EQ(inv.size(), 1u);
    EXPECT_TRUE(inv[0].can_study)
        << "重发 ADDOBJECT 不得清掉 DOWNOBJECT 的标志";
}

// ==================== 背包物品菜单 ====================

TEST_F(GameStateMenuTest, BookMenuHasStudyButNoUse)
{
    login();
    add_item(701, 1001, "内功秘籍", "sample_book_force", {"bk"});

    ASSERT_TRUE(state_.open_object_menu(701));
    EXPECT_TRUE(state_.in_menu());
    EXPECT_EQ(state_.menu_items().size(), 3u) << "观察 / 丢弃 / 研读";

    EXPECT_TRUE(has_item(state_, "观察内功秘籍"));
    EXPECT_TRUE(has_item(state_, "丢弃内功秘籍"));
    EXPECT_TRUE(has_item(state_, "研读内功秘籍"));
    EXPECT_FALSE(has_item(state_, "使用"))
        << "书不声明 can_use，菜单不得出现「使用」";
    EXPECT_FALSE(has_item(state_, "装备")) << "书不能装备";
}

TEST_F(GameStateMenuTest, UsableItemMenuHasUseButNoStudy)
{
    login();
    add_item(702, 1001, "回春丹", "hui chun dan", {"f"});

    ASSERT_TRUE(state_.open_object_menu(702));
    EXPECT_TRUE(has_item(state_, "使用回春丹"));
    EXPECT_FALSE(has_item(state_, "研读"))
        << "不带 bk= 的物品菜单不得出现「研读」";
}

// 装备/卸下按**实际槽位**二选一：戴不着就不许同时出现「卸下」
TEST_F(GameStateMenuTest, EquipMenuTogglesWithWieldSlot)
{
    login();
    add_item(703, 1001, "铁剑", "sample_sword_basic", {"w"});

    ASSERT_TRUE(state_.open_object_menu(703));
    EXPECT_TRUE(has_item(state_, "装备铁剑"));
    EXPECT_FALSE(has_item(state_, "卸下"));

    // RTNITEM 把它钉到右手槽
    state_.handle_message(
        make_msg(14, {{"B", "0"}, {"I0", "703"}, {"E0", "7"}}));

    ASSERT_TRUE(state_.open_object_menu(703));
    EXPECT_TRUE(has_item(state_, "卸下铁剑"));
    EXPECT_FALSE(has_item(state_, "装备")) << "已装备就不再给「装备」";
}

// 选中菜单项 → 命令经 $0/$1 解析直发，与 `/t <id>` + `/study` 同形
TEST_F(GameStateMenuTest, SelectStudyResolvesToObjectCommand)
{
    login();
    add_item(704, 1001, "内功秘籍", "sample_book_force", {"bk"});
    ASSERT_TRUE(state_.open_object_menu(704));

    std::string cmd = state_.select_menu_item(0);
    EXPECT_EQ(cmd, "look 704");
    EXPECT_FALSE(state_.in_menu());

    ASSERT_TRUE(state_.open_object_menu(704));
    int study_idx     = -1;
    const auto& items = state_.menu_items();
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].text.rfind("研读", 0) == 0) {
            study_idx = static_cast<int>(i);
        }
    }
    ASSERT_GE(study_idx, 0) << "书的菜单必须有「研读」";
    EXPECT_EQ(state_.select_menu_item(study_idx), "study 704");
}

// ==================== 地面物品菜单 ====================

TEST_F(GameStateMenuTest, GroundPickableItemMenuHasGet)
{
    // 登录后玩家自己不在房间表里，这里拿一个房间当容器
    login();
    add_item(801, 5001, "回春丹", "hui chun dan", {"g", "f"});

    ASSERT_TRUE(state_.open_object_menu(801));
    EXPECT_EQ(state_.menu_items().size(), 1u) << "地面只有「拾起」";
    EXPECT_TRUE(has_item(state_, "拾起回春丹"));
    EXPECT_FALSE(has_item(state_, "使用"))
        << "没进背包就不能 use（服务端 use 只认自己背包里的物件）";
    EXPECT_FALSE(has_item(state_, "观察")) << "没进背包就没有「观察/丢弃」";
}

TEST_F(GameStateMenuTest, GroundItemWithoutGetFlagOpensNoMenu)
{
    login();
    // 不带 g=：既不能拾，也不在背包里 → 一项都拼不出来
    state_.handle_message(
        make_msg(11, {{"E", "5001"}, {"T", "802"}, {"i", "1"}, {"U", "0"}}));
    state_.handle_message(make_msg(
        17, {{"O", "802"}, {"N", "青石板"}, {"I", "stone"}, {"U", "0"}}));

    EXPECT_FALSE(state_.open_object_menu(802));
    EXPECT_FALSE(state_.in_menu());
}

// ==================== 打不开的情况 ====================

TEST_F(GameStateMenuTest, UnknownOrNonItemHasNoMenu)
{
    login();
    // 房间里的 NPC（i 缺省 = 不是物品）
    state_.handle_message(make_msg(
        11, {{"E", "5001"}, {"T", "901"}, {"u", "0"}, {"i", "0"}, {"U", "0"}}));
    state_.handle_message(make_msg(
        17, {{"O", "901"}, {"N", "老李头"}, {"I", "lao li tou"}, {"U", "0"}}));

    EXPECT_FALSE(state_.open_object_menu(901)) << "角色不走对象菜单";
    EXPECT_FALSE(state_.open_object_menu(0));
    EXPECT_FALSE(state_.open_object_menu(123456));
    EXPECT_FALSE(state_.in_menu());
}

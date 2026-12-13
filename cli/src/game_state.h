#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "connection.h"
#include "game_state_question.h"
#include "types.h"

class GameState {
public:
    GameState(Connection& conn) : conn_(conn) {}

    // Parse a GameMessage and update internal state.
    // Returns any display text that should be shown to the user.
    std::vector<std::string> handle_message(const GameMessage& msg);

    // Handle C=27 QUESTION (menu/dialog) messages.
    std::vector<std::string> handle_question(const GameMessage& msg);

    // ---- Accessors ----

    void set_account_id(const std::string& id) { account_id_ = id; }
    const std::string& account_id() const { return account_id_; }
    ObjectID player_id() const { return player_id_; }
    ObjectID current_room() const { return current_room_; }
    ObjectID target_id() const { return target_id_; }
    void set_target_id(ObjectID id) { target_id_ = id; }

    std::string room_name() const;
    std::string room_map() const;
    bool in_battle() const { return room_fight_flag_ != 0; }

    const PlayerAttr& player_attr() const { return player_attr_; }
    PlayerAttr& mutable_player_attr() { return player_attr_; }

    const std::vector<SkillInfo>& skills() const { return skills_; }
    const std::map<ObjectID, std::vector<ObjectInfo>>& room_objects() const
    {
        return room_objects_;
    }
    const std::vector<OnlineUser>& online_users() const
    {
        return online_users_;
    }

    bool is_logged_in() const { return logged_in_; }

    // 忙碌起始锁存：bsy=1 在接收线程即时记账——起始/结束 STATE 的窗口可窄于
    // wait 的轮询粒度，wait busy 靠它不漏；wait busy 命中或 wait not_busy
    // 收口时消费（clear），不串进下一次命令。实时 player_attr().busy 契约不变。
    bool busy_latched() const { return busy_latched_; }
    void clear_busy_latched() { busy_latched_ = false; }

    // 目标忙碌：cast 的 `target:is_busy()` 闸（月影舞步 do_huawu 这类）读的是
    // 服务端状态，而上面的 busy 只看自己。服务端在忙碌翻转时把 STATE 的 T=
    // 推给同房玩家，这里只认自己 /t 的那个目标；起始窗同样窄于轮询粒度，
    // 故照 busy 的做法锁存，由 wait target_busy 命中或 target_not_busy
    // 收口时消费。
    bool target_busy() const { return target_busy_; }
    bool target_busy_latched() const { return target_busy_latched_; }
    void clear_target_busy_latched() { target_busy_latched_ = false; }

    // Target system: note target_id() and set_target_id() are declared above.

    // Exits of the current room
    const std::vector<DoorInfo>& exits() const { return exits_; }

    // 当前目标的货架表（SENDTABLE C=37 T=vendor 解析产物）。/list 探到
    // 商人后非空；换房即清（目标随房间失效）。
    const std::vector<VendorItem>& vendor_items() const
    {
        return vendor_items_;
    }

    // Inventory items
    const std::vector<ObjectInfo>& inventory() const { return inventory_; }

    // Filter helpers for room objects
    std::vector<ObjectInfo> room_npcs() const;   // NPCs in current room
    std::vector<ObjectInfo> room_chars() const;  // PCs in current room
    std::vector<ObjectInfo> room_items()
        const;  // Items on ground in current room

    // Lookup: find object ID by name or internal_id (account ID).
    // Searches room objects and online users. Returns 0 if not found.
    ObjectID find_target(const std::string& name_or_id) const;
    // 按显示名定向（/tn）：对象表 I= 英文 id 丢失（战斗房往返/对象重发后
    // 客户端拿到名却没拿到 id）时的兜底；只做精确名匹配，/t 的「只收 ID」
    // 契约不变。
    ObjectID find_target_by_name(const std::string& display_name) const;

    // Simple status line text
    std::string status_line() const;

    // Detailed player info panels (used by .info CLI command).
    std::vector<std::string> player_info_panels() const;
    std::vector<std::string> player_info_panel(
        const std::string& panel_name) const;

    // ---- Channel management ----
    const std::vector<std::string>& channels() const { return channels_; }
    const std::string& current_channel() const { return current_channel_; }
    void set_current_channel(const std::string& ch) { current_channel_ = ch; }

    const std::map<ObjectID, ObjectInfo>& objects() const { return objects_; }

    // ---- Test helpers ----
    void set_battle_flag_for_test(bool enabled)
    {
        room_fight_flag_ = enabled ? 1 : 0;
    }
    void set_current_room_for_test(ObjectID room) { current_room_ = room; }
    void set_room_name_for_test(const std::string& name) { room_name_ = name; }
    // 注册名（协议 I=，缺省 = 房间表 name 键）：.go 起点定位按它优先，
    // 与显示名分别注入才能覆盖「显示名撞车、注册名唯一」的定位口径。
    void set_room_map_for_test(const std::string& name)
    {
        room_map_name_ = name;
    }

    // ---- NPC Menu / Dialog (QUESTION system) ----

    // Is the user currently in an NPC menu?
    bool in_menu() const;

    // Is the user currently in an NPC dialog? (n=name + m=message variant)
    bool in_dialog() const { return menu_state_.in_dialog; }

    // Get the current menu items for display
    const std::vector<MenuItem>& menu_items() const
    {
        return menu_state_.items;
    }

    // Select menu item by 0-based index. Returns the command string to send to
    // server. Closes the menu. Returns empty string if index is invalid or if
    // waiting for more input.
    std::string select_menu_item(int index);

    // Check if we're waiting for additional input for a menu command (e.g., $2,
    // $3 placeholders)
    bool is_waiting_for_menu_input() const;

    // Get the prompt text for pending menu input
    std::string get_pending_menu_prompt() const;

    // Complete a pending menu command with user input
    // Returns the completed command string, or empty if still waiting for more
    // input
    std::string complete_pending_menu_command(const std::string& user_input);

    // Cancel/close the current menu or dialog.
    void cancel_menu();

    // 按对象能力标志**本地**拼一份对象菜单：服务端只下发 g=/bk=/f=/w=，菜单项
    // 由客户端按标志拼（拼装规则见 game_state_menu.cc）。拼装结果落在既有菜单
    // 状态上，`wait menu` / `menu <文本>` / `menuitem` 都照常可用。
    // 返回 false = 无菜单可开（对象不存在 / 不是物品 / 一项都拼不出来）。
    bool open_object_menu(ObjectID obj_id);

    void map_changed();

private:
    Connection& conn_;
    // --- Login & Identity ---
    bool logged_in_         = false;
    std::string account_id_ = "";  // account ID string
    ObjectID player_id_     = 0;
    int grant_level_        = 0;
    std::string server_name_;
    std::string server_version_;
    int64_t server_uptime_ = 0;
    int remaining_points_  = 0;

    // --- Player ---
    PlayerAttr player_attr_;
    bool busy_latched_ = false;  // 忙碌起始锁存，见 busy_latched()
    bool target_busy_  = false;  // /t 目标的忙碌，见 target_busy()
    bool target_busy_latched_
        = false;  // 目标忙碌起始锁存，见 target_busy_latched()

    // --- Skills ---
    std::vector<SkillInfo> skills_;

    // --- Room ---
    ObjectID current_room_ = 0;
    std::string room_name_;
    std::string room_map_name_;
    int room_fight_flag_ = 0;
    std::string room_entry_dir_;

    // --- Room objects ---
    // Key: container ID, Value: objects inside
    std::map<ObjectID, std::vector<ObjectInfo>> room_objects_;
    std::map<ObjectID, ObjectInfo> objects_;

    // --- Inventory ---
    std::vector<ObjectInfo> inventory_;

    // --- Online users ---
    std::vector<OnlineUser> online_users_;

    // --- Emotes ---
    std::vector<std::string> emotes_;

    // --- Bulletin ---
    bool bulletin_active_ = false;

    // --- Exits ---
    std::vector<DoorInfo> exits_;

    // --- Vendor table (SENDTABLE C=37, T=vendor) ---
    std::vector<VendorItem> vendor_items_;
    bool collecting_vendor_ = false;  // 分段收集中（st=1..st=2 之间）

    // --- Target ---
    ObjectID target_id_ = 0;

    // --- NPC Menu / Dialog ---
    MenuState menu_state_;

    // --- Channel management ---
    std::vector<std::string> channels_
        = {"chat",  "new",   "ad",    "noise",
           "rumor", "party", "corps", "answer"};  // 服务端可发言频道
    std::string current_channel_ = "chat";        // active channel

    mutable std::mutex mutex_;
};
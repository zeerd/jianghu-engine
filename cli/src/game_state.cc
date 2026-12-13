#include "game_state.h"

#include <algorithm>
#include <iostream>
#include <sstream>

#include "color.h"
#include "dbg.h"
#include "game_state_info.h"
#include "protocol.h"

namespace {

// 合并重复的 ADDOBJECT（改名重发会再发一次 11+17）：同一容器内按 object
// id 幂等——只刷新可见状态位，保留已通过 DOWNOBJECT 下载的名字等详情；
// 不在则追加一条。
void merge_object_info(ObjectInfo& dst, const ObjectInfo& src)
{
    dst.is_user = src.is_user;
    dst.is_item = src.is_item;
    dst.updated = src.updated;
    dst.tea     = src.tea;
    dst.ap      = src.ap;
    dst.sta     = src.sta;
}

void merge_object_info(std::vector<ObjectInfo>& list, const ObjectInfo& src)
{
    for (auto& o : list) {
        if (o.id == src.id) {
            merge_object_info(o, src);
            return;
        }
    }
    list.push_back(src);
}

void merge_object_info(std::map<ObjectID, ObjectInfo>& table,
                       const ObjectInfo& src)
{
    auto it = table.find(src.id);
    if (it == table.end()) {
        table.emplace(src.id, src);
        return;
    }
    merge_object_info(it->second, src);
}

// DOWNOBJECT(17) 回填：把详情与能力标志并进既有条目（条目由 ADDOBJECT 先建）。
// 能力标志只由 DOWNOBJECT 赋值、不在 ADDOBJECT 的合并里被覆盖——服务端重发
// ADDOBJECT（改名等）不带标志，覆盖掉会让对象菜单凭空少项。
void fill_object_detail(ObjectInfo& dst, const ObjectInfo& src)
{
    dst.name        = src.name;
    dst.internal_id = src.internal_id;
    dst.title       = src.title;
    dst.qty         = src.qty;
    dst.weight      = src.weight;
    dst.updated     = src.updated;
    dst.can_get     = src.can_get;
    dst.can_study   = src.can_study;
    dst.can_use     = src.can_use;
    dst.can_equip   = src.can_equip;
}

}  // namespace

std::vector<std::string> GameState::handle_message(const GameMessage& msg)
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> output_lines;

    // DBG("Cmd:" << msg.cmd << ": " << msg.to_string());
    switch (msg.cmd) {
        // --- 10: GOTOROOM ---
        case 10: {
            DBG("GOTOROOM: " << msg.to_string());
            current_room_    = msg.get_int("R");
            room_map_name_   = msg.get("I");  // 佛山英雄会馆
            room_name_       = msg.get("N");  // 英雄会馆
            room_fight_flag_ = static_cast<int>(msg.get_int("F"));
            room_entry_dir_  = msg.get("D");  // 佛山

            // Clear room objects on room change
            room_objects_.clear();
            exits_.clear();
            vendor_items_.clear();  // 货架随目标离开当前房间失效
            collecting_vendor_ = false;

            output_lines.push_back(
                color::convert("$GRN你进入了" + room_name_ + "。\n$COM"));

            map_changed();
            break;
        }

        // 11: ADDOBJECT — object enters container/room
        case 11: {
            DBG("ADDOBJECT: " << msg.to_string());
            ObjectID env = msg.get_int("E");
            ObjectInfo obj;
            obj.id      = msg.get_int("T");
            obj.is_user = (msg.get_int("u") != 0);
            obj.is_item = (msg.get_int("i") != 0);
            obj.updated = (msg.get_int("U") != 0);
            obj.tea     = static_cast<int>(msg.get_int("tea"));
            obj.ap      = static_cast<int>(msg.get_int("ap"));
            obj.sta     = static_cast<int>(msg.get_int("sta"));

            // If this is an inventory item (env is player itself), track it
            if (env == player_id_ && obj.is_item) {
                merge_object_info(inventory_, obj);
            }

            merge_object_info(objects_, obj);  // Store in objects_ map
            // Add to room_objects_ map
            merge_object_info(room_objects_[env], obj);
            break;
        }

        // 12: REMOVEOBJECT
        case 12: {
            DBG("REMOVEOBJECT: " << msg.to_string());
            ObjectID env_id    = msg.get_int("E");
            ObjectID target_id = msg.get_int("T");

            // Remove from inventory if applicable (try all items, not
            // env-dependent)
            inventory_.erase(
                std::remove_if(inventory_.begin(), inventory_.end(),
                               [target_id](const ObjectInfo& o) {
                                   return o.id == target_id;
                               }),
                inventory_.end());

            // Remove from room objects
            auto it = room_objects_.find(env_id);
            if (it != room_objects_.end()) {
                auto& vec = it->second;
                vec.erase(std::remove_if(vec.begin(), vec.end(),
                                         [target_id](const ObjectInfo& o) {
                                             return o.id == target_id;
                                         }),
                          vec.end());
            }
            objects_.erase(target_id);  // Remove from objects_ map
            break;
        }

        // 13: RTNSKILL
        case 13: {
            DBG("RTNSKILL: " << msg.to_string());
            SkillInfo sk;
            sk.id           = msg.get_int("T");
            sk.base_name    = msg.get("S");
            sk.level        = static_cast<int>(msg.get_int("L"));
            sk.need_exp     = static_cast<int>(msg.get_int("P"));
            sk.mapped_skill = msg.get("M");
            sk.prepared     = msg.has("K");
            // 服务端每次技能变化都全量重推技能列表（flush_my_skill），
            // 按 base_name 幂等合并：已存在则更新动态字段，保留已下载
            // 的元数据（显示名/图标/法术表由后续推送刷新）。
            bool merged = false;
            for (auto& s : skills_) {
                if (s.base_name != sk.base_name) continue;
                s.id           = sk.id;
                s.level        = sk.level;
                s.need_exp     = sk.need_exp;
                s.mapped_skill = sk.mapped_skill;
                s.prepared     = sk.prepared;
                merged         = true;
                break;
            }
            if (!merged) skills_.push_back(sk);

            conn_.send_command_utf8("0 downloadskill 0 " + sk.base_name + "\t");
            break;
        }

        // 14: RTNITEM — player's unified item list (all items with wield pos)
        case 14: {
            DBG("RTNITEM: " << msg.to_string());
            // 分批下发：服务端每 10 件一批，头部 B= 是本批首条的全局编号
            // （CChar::flush_my_equip），条目键 I/E 也用全局编号——解析必须
            // 从 B= 起步，否则后续批次因首键对不上而被整体跳过。
            int idx = static_cast<int>(msg.get_int("B", 0));
            while (true) {
                std::string ikey = "I" + std::to_string(idx);
                std::string ekey = "E" + std::to_string(idx);
                if (!msg.has(ikey) && !msg.has(ekey)) break;
                ObjectID item_oid = msg.get_int(ikey, 0);
                int wield_pos     = static_cast<int>(msg.get_int(ekey, 0));

                // Update inventory item's wield position
                bool found = false;
                for (auto& inv_item : inventory_) {
                    if (inv_item.id == item_oid) {
                        inv_item.wield = wield_pos;
                        found          = true;
                        break;
                    }
                }
                // Add new entry for items not yet tracked in inventory_
                if (!found && item_oid > 0) {
                    ObjectInfo obj;
                    obj.id      = item_oid;
                    obj.is_item = true;
                    obj.wield   = wield_pos;
                    inventory_.push_back(std::move(obj));
                }
                ++idx;
            }
            break;
        }

        // 15: RTNINFO
        case 15: {
            ObjectID target_id = msg.get_int("T");
            if (target_id == player_id_) {
                DBG("RTNINFO: " << msg.to_string());
                player_attr_.id           = target_id;
                player_attr_.name         = msg.get("p");
                player_attr_.icon         = static_cast<int>(msg.get_int("P"));
                player_attr_.gender       = msg.get("q");
                player_attr_.job          = msg.get("r");
                player_attr_.race         = msg.get("s");
                player_attr_.title        = msg.get("t");
                player_attr_.carry_weight = msg.get_int("u");
                player_attr_.max_carry    = msg.get_int("v");
                player_attr_.exp          = msg.get_int("exp");
                player_attr_.next_exp     = msg.get_int("nex");
                player_attr_.skill_exp    = msg.get_int("sk");
                player_attr_.master       = msg.get("master");
                player_attr_.age          = static_cast<int>(msg.get_int("a"));
                player_attr_.level        = static_cast<int>(msg.get_int("b"));
                player_attr_.attack       = msg.get_int("I");  // attack
                player_attr_.damage       = msg.get_int("J");  // apply/damage
                player_attr_.defense      = msg.get_int("K");  // defense
                player_attr_.armor        = msg.get_int("L");  // apply/armor
                player_attr_.str          = static_cast<int>(msg.get_int("E"));
                player_attr_.con          = static_cast<int>(msg.get_int("F"));
                player_attr_.intel        = static_cast<int>(msg.get_int("G"));
                player_attr_.dex          = static_cast<int>(msg.get_int("H"));
                player_attr_.hp           = msg.get_int("e");
                player_attr_.max_hp       = msg.get_int("g");
                player_attr_.mp           = msg.get_int("f");
                player_attr_.max_mp       = msg.get_int("h");
                player_attr_.eff_hp       = msg.get_int("i");
                player_attr_.shen         = msg.get_int("c");  // 声望（repute）
                player_attr_.combat_exp   = msg.get_int("d");
                player_attr_.pks          = msg.get_int("m");
                player_attr_.mks          = msg.get_int("n");
            }
            break;
        }

        // 16: DOWNSKILL
        case 16: {
            // Skill metadata download
            DBG("DOWNSKILL: " << msg.to_string());
            std::string base_name  = msg.get("S");  // huashan_jianfa
            std::string skill_name = msg.get("N");  // 华山剑法
            std::string base_skill = msg.get("E");  // sword
            int16_t icon           = static_cast<int16_t>(msg.get_int("P"));
            for (auto& s : skills_) {
                if (s.base_name == base_name) {
                    s.skill_name = skill_name;
                    s.base_skill = base_skill;
                    s.icon       = icon;
                }
            }
            break;
        }

        // 17: DOWNOBJECT — detailed object info
        case 17: {
            ObjectID obj_id = msg.get_int("O");
            ObjectInfo info;
            info.id          = obj_id;
            info.name        = msg.get("N");
            info.internal_id = msg.get("I");
            info.icon        = static_cast<int>(msg.get_int("P"));
            info.qty         = static_cast<int>(msg.get_int("a", 1));
            info.updated     = (msg.get_int("U") != 0);  // 版本更新标记
            info.weight      = msg.get_int("W");
            info.bx          = static_cast<int>(msg.get_int("bx"));
            info.by          = static_cast<int>(msg.get_int("by"));
            info.ex          = static_cast<int>(msg.get_int("ex"));
            info.ey          = static_cast<int>(msg.get_int("ey"));
            info.direction   = static_cast<int>(msg.get_int("dr"));
            info.active      = static_cast<int>(msg.get_int("ac"));
            info.title       = msg.get("t");

            // 能力标志位（存在即为真，协议 6.5）：对象菜单（.menu）按它们
            // 决定出哪些项，故须随 DOWNOBJECT 一并回填。
            info.can_get   = msg.has("g");
            info.can_study = msg.has("bk");
            info.can_use   = msg.has("f");
            info.can_equip = msg.has("w");

            // Search for AddObject entry and fill in name
            for (auto& [container, objs] : room_objects_) {
                for (auto& o : objs) {
                    if (o.id == obj_id) fill_object_detail(o, info);
                }
            }
            for (auto& [container, o] : objects_) {
                if (o.id == obj_id) fill_object_detail(o, info);
            }

            // Sync to player inventory as well
            for (auto& inv_item : inventory_) {
                if (inv_item.id == obj_id) {
                    fill_object_detail(inv_item, info);
                    break;
                }
            }
            break;
        }

        // 18: LOGINUSER
        case 18: {
            if (msg.has("F")) {
                // Login failure
                output_lines.push_back(color::convert(
                    "$RED" + msg.get("M", "Login failed") + "$COM"));
            }
            else {
                player_id_        = msg.get_int("U");
                grant_level_      = static_cast<int>(msg.get_int("G"));
                server_version_   = msg.get("V");
                server_uptime_    = msg.get_int("R");
                server_name_      = msg.get("M");
                remaining_points_ = static_cast<int>(msg.get_int("l"));
                logged_in_        = true;

                // seconds to days, hours, minutes, seconds
                int days    = static_cast<int>(server_uptime_ / 86400);
                int hours   = static_cast<int>((server_uptime_ % 86400) / 3600);
                int minutes = static_cast<int>((server_uptime_ % 3600) / 60);
                int seconds = static_cast<int>(server_uptime_ % 60);
                std::ostringstream oss;
                oss << "$HIG【系统】" << server_name_ << "已经运行了 " << days
                    << "天" << hours << "小时" << minutes << "分" << seconds
                    << "秒。当前版本" << server_version_ << "。$COM";
                output_lines.push_back(color::convert(oss.str()));
                map_changed();

                // Refresh all player info (including inventory) after login
                conn_.send_command_utf8("0 downloaduser "
                                        + std::to_string(player_id_) + "\t");
            }
            break;
        }

        // 19: NOTIFY
        case 19: {
            DBG("NOTIFY: " << msg.to_string());
            std::string text = msg.get("M");
            output_lines.push_back(color::convert(text));
            break;
        }

        // 20: WAKEUP
        case 20: {
            output_lines.push_back(color::convert("$CYNYou wake up.$COM"));
            break;
        }

        // 21: DOWNEMOTE
        case 21: {
            emotes_.push_back(msg.get("e"));
            break;
        }

        // 22: COMMON_ATTACK
        case 22: {
            DBG("COMMON_ATTACK: " << msg.to_string());
            output_lines.push_back(color::convert(msg.get("M")));
            break;
        }

        // 23: STATE
        case 23: {
            ObjectID target_id = msg.get_int("T");
            if (target_id == player_id_) {
                DBG("STATE: " << msg.to_string());
                if (msg.has("tea")) {
                    // tea field present (player is in battle)
                }
                if (msg.has("sta"))
                    player_attr_.state = (int8_t)msg.get_int("sta");
                if (msg.has("idl")) player_attr_.idle = msg.get_int("idl") != 0;
                // bsy 每次私发 STATE 都是全量标志集：缺失即「翻回不忙」，
                // 所以这里无条件重算，而不是只在有字段时置真
                player_attr_.busy = msg.has("bsy") && msg.get_int("bsy") != 0;
                // 起始锁存（接收线程即时）：忙窗可窄于轮询——起始与结束 STATE
                // 可能只隔数毫秒，见 bsy=1 即记账，供 wait busy 消费
                if (player_attr_.busy) busy_latched_ = true;
                if (msg.has("hp")) player_attr_.hp = msg.get_int("hp");
                if (msg.has("mp")) player_attr_.mp = msg.get_int("mp");
                if (msg.has("eh")) player_attr_.eff_hp = msg.get_int("eh");
                if (player_attr_.state > 0)
                    player_attr_.max_hp
                        = player_attr_.hp * 100 / player_attr_.state;
                if (msg.has("mm")) player_attr_.max_mp = msg.get_int("mm");
                if (msg.has("att")) player_attr_.attack = msg.get_int("att");
                if (msg.has("def")) player_attr_.defense = msg.get_int("def");
                if (msg.has("jl")) player_attr_.enforce = msg.get_int("jl");
            }
            else if (target_id != 0 && target_id == target_id_) {
                // 别人的 STATE：只有他是自己 /t 的目标时才记账——cast 的
                // `target:is_busy()` 闸读的就是这个（月影舞步 do_huawu:141）。
                // 翻转由服务端在 CharCombat 的忙碌起止两处广播过来。
                target_busy_ = msg.has("bsy") && msg.get_int("bsy") != 0;
                if (target_busy_) target_busy_latched_ = true;
            }
            break;
        }

        // 24: ADDDOOR
        case 24: {
            DBG("ADDDOOR: " << msg.to_string());
            ObjectID room_id = msg.get_int("R");
            if (room_id == current_room_) {
                DoorInfo door;
                door.door_key  = msg.get("D");
                door.dir_label = msg.get("A");
                door.room_name = msg.get("N");
                door.dest_room_id
                    = msg.get_int("R2");  // Try to get destination room ID
                if (door.dest_room_id == 0) {
                    door.dest_room_id = msg.get_int("T");  // Alternative field
                }
                exits_.push_back(std::move(door));
            }
            break;
        }

        // 25: SENDUSER — 玩家上线/下线通告
        case 25: {
            DBG("SENDUSER message: " << msg.to_string());
            bool online = (msg.get_int("O") != 0);
            int64_t uid = msg.get_int("U");
            if (online && player_id_ != 0) {
                // 上线：拉取对方资料（DOWNUSER 回填姓名/账号进在线表，
                // /t <数字ID> 跨房间解析即依赖该表）
                conn_.send_command_utf8(std::to_string(player_id_)
                                        + " downloaduser " + std::to_string(uid)
                                        + "\t");
            }
            else if (!online) {
                // 下线：按 UID 从在线表移除（UID 会话内唯一，重名不影响）
                online_users_.erase(
                    std::remove_if(
                        online_users_.begin(), online_users_.end(),
                        [uid](const OnlineUser& u) { return u.uid == uid; }),
                    online_users_.end());
            }
            break;
        }

        // 26: VENDOR_LIST
        case 26: {
            DBG("VENDOR_LIST: " << msg.to_string());
            int page      = static_cast<int>(msg.get_int("P"));
            int start_idx = static_cast<int>(msg.get_int("B", 0));
            output_lines.push_back("--- Shop (page " + std::to_string(page + 1)
                                   + ") ---");
            for (int i = 0; i < 10; ++i) {
                std::string gkey = "g" + std::to_string(start_idx + i);
                std::string nkey = "n" + std::to_string(start_idx + i);
                std::string bkey = "b" + std::to_string(start_idx + i);
                std::string akey = "a" + std::to_string(start_idx + i);
                if (!msg.has(gkey)) break;
                int code          = static_cast<int>(msg.get_int(gkey));
                std::string name  = msg.get(nkey);
                std::string price = msg.get(bkey);
                int qty           = static_cast<int>(msg.get_int(akey));
                output_lines.push_back("  [" + std::to_string(code) + "] "
                                       + name + "  $" + price + "  (x"
                                       + std::to_string(qty) + ")");
            }
            break;
        }

        // 27: QUESTION → NPC menu/dialog
        case 27: {
            auto menu_lines = handle_question(msg);
            output_lines.insert(output_lines.end(), menu_lines.begin(),
                                menu_lines.end());
            break;
        }

        // 28: DOWNMAGIC
        case 28: {
            DBG("DOWNMAGIC: " << msg.to_string());
            std::string skill_base_name = msg.get("S");      // 所属技能
            std::string magic_name      = msg.get("M");      // 法术标识
            std::string display_name    = msg.get("N");      // 法术显示名称
            int force = static_cast<int>(msg.get_int("R"));  // 内力消耗
            int ap    = static_cast<int>(msg.get_int("A"));  // 气消耗
            int valid_cast
                = static_cast<int>(msg.get_int("V"));         // 有效施展条件
            int target = static_cast<int>(msg.get_int("T"));  // 目标类型

            // Find the skill and add magic to it
            for (auto& sk : skills_) {
                if (sk.base_name != skill_base_name) continue;
                // 法术随技能全量重推反复下发，按 name 幂等合并
                MagicInfo* slot = nullptr;
                for (auto& m : sk.magics) {
                    if (m.name == magic_name) {
                        slot = &m;
                        break;
                    }
                }
                if (!slot) {
                    sk.magics.emplace_back();
                    slot = &sk.magics.back();
                }
                slot->name         = magic_name;
                slot->display_name = display_name;
                slot->force        = force;
                slot->ap           = ap;
                slot->valid_cast   = valid_cast;
                slot->target       = target;
                break;
            }
            break;
        }

        // 29: NOTIFY_FAIL
        case 29: {
            output_lines.push_back(color::convert(
                "$RED" + msg.get("M", "Command failed") + "$COM"));
            break;
        }

        // 30: BULLET
        case 30: {
            DBG("BULLET: " << msg.to_string());
            if (msg.has("B") && msg.get_int("B") == 1) {
                bulletin_active_ = true;
            }
            else if (msg.has("M")) {
                output_lines.push_back(color::convert(msg.get("M")));
            }
            else {
                bulletin_active_ = false;
            }
            break;
        }

        // 31: TELLOBJECT
        case 31: {
            output_lines.push_back(color::convert(msg.get("M")));
            break;
        }

        // 32: LOCATION
        case 32: {
            DBG("LOCATION: " << msg.to_string());
            break;
        }

        // 33: USERLIST（/who 的在线名单，分页、仅会话号）
        case 33: {
            // 合并而非清空：已知条目保留姓名/账号字段（/t 数字账号
            // 解析依赖 internal_id），只补进新 uid——名单摘除统一由
            // SENDUSER O=0（下线广播）负责
            int count = static_cast<int>(msg.get_int("n", 0));
            for (int i = 0; i < count; ++i) {
                std::string key = "i" + std::to_string(i);
                if (!msg.has(key)) break;
                ObjectID uid = msg.get_int(key);
                bool found   = false;
                for (const auto& u : online_users_) {
                    if (u.uid == uid) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    OnlineUser user;
                    user.uid = uid;
                    online_users_.push_back(user);
                }
            }
            break;
        }

        // 34: DOWNUSER
        case 34: {
            ObjectID uid           = msg.get_int("U");
            std::string name       = msg.get("N");
            std::string account_id = msg.get("I");  // account ID string
            std::string rank       = msg.get("r");  // 称谓（query_rank）
            std::string title      = msg.get("t");

            // Update existing entry or add new one
            bool found = false;
            for (auto& u : online_users_) {
                if (u.uid == uid) {
                    u.rank        = rank;
                    u.title       = title;
                    u.name        = name;
                    u.internal_id = account_id;
                    found         = true;
                    break;
                }
            }
            if (!found) {
                OnlineUser user;
                user.uid         = uid;
                user.name        = name;
                user.internal_id = account_id;
                user.rank        = rank;
                user.title       = title;
                online_users_.push_back(user);
            }

            // Also update room_objects if this user is in the room
            for (auto& [container, objs] : room_objects_) {
                for (auto& o : objs) {
                    if (o.id == uid) {
                        o.name        = name;
                        o.internal_id = account_id;
                    }
                }
            }
            break;
        }

        // 35: MAGICCAST
        case 35: {
            DBG("MAGICCAST: " << msg.to_string());
            output_lines.push_back(color::convert("$HIM[MAGIC]$COM"));
            break;
        }

        // 36: SYN_AP
        case 36: {
            DBG("SYN_AP: " << msg.to_string());
            break;
        }

        // 37: SENDTABLE — 分段表格下发；商店货架（T=vendor）解析进
        // vendor_items_，供 bot 识别商人与取商品号。段语义见 protocol §6.23：
        // st=1 首行（带表名+首条数据）、中间行无 st、st=2 末行、st=3 单行。
        case 37: {
            const std::string table = msg.get("T");
            const std::string st    = msg.get("st");
            if (st == "1" || st == "3") {
                vendor_items_.clear();
                collecting_vendor_ = (table == "vendor");
            }
            if (collecting_vendor_ && msg.has("good")) {
                VendorItem item;
                item.code  = static_cast<int>(msg.get_int("good"));
                item.name  = msg.get("name");
                item.price = msg.get("value");
                item.qty   = static_cast<int>(msg.get_int("amount"));
                vendor_items_.push_back(std::move(item));
            }
            if (st == "2") collecting_vendor_ = false;
            break;
        }

        // 38: CONTROLNPC
        case 38: {
            break;
        }

        // 39: ADDLOG
        case 39: {
            break;
        }

        default:
            break;
    }

    return output_lines;
}

void GameState::map_changed()
{
    if (player_id_ == 0) return;
    conn_.send_command_utf8(std::to_string(player_id_) + " loc 0 12 12\t");
}

// 读侧必须加锁。handle_message 全程持 mutex_，其中 GOTOROOM 分支是
// 「先写 room_name_/room_map_name_，后经 map_changed() 向服务端回 loc」
// —— loc 是清服务端 client/loading 的唯一途径，而 CmdHandle::command 对
// loading 态的命令是静默 return 0（零回执）。不加锁时 .go 的 wait_for_room
// 可能在写入之后、loc 发出之前读到新房名，紧接着发出的下一跳 go 就会抢在
// loc 之前到达并被丢弃，表现为「未能进入 X，停止寻路」且日志里既无
// 「你进入了」也无 notify_fail。加锁后观察到新房名即意味着 handle_message
// 已走完、loc 已上线路，下一跳 go 必然后到。
std::string GameState::room_name() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return room_name_;
}

std::string GameState::room_map() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return room_map_name_;
}

std::string GameState::status_line() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::ostringstream ss;
    ss << room_map_name_ << " | " << room_name_;
    if (room_fight_flag_) ss << " [BATTLE]";
    ss << " | HP:" << player_attr_.hp << "/" << player_attr_.max_hp;
    ss << " | MP:" << player_attr_.mp << "/" << player_attr_.max_mp;
    ss << " | EXP:" << player_attr_.exp;
    return ss.str();
}

std::vector<std::string> GameState::player_info_panels() const
{
    return ::player_info_panels(*this);
}

std::vector<std::string> GameState::player_info_panel(
    const std::string& panel_name) const
{
    return ::player_info_panel(*this, panel_name);
}

bool GameState::in_menu() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return menu_state_.in_menu;
}

std::vector<ObjectInfo> GameState::room_npcs() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ObjectInfo> npcs;
    auto it = room_objects_.find(current_room_);
    if (it == room_objects_.end()) return npcs;
    for (const auto& obj : it->second) {
        if (!obj.is_user && !obj.is_item) {
            npcs.push_back(obj);
        }
    }
    return npcs;
}

std::vector<ObjectInfo> GameState::room_chars() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ObjectInfo> chars;
    auto it = room_objects_.find(current_room_);
    if (it == room_objects_.end()) return chars;
    for (const auto& obj : it->second) {
        if (obj.is_user) {
            chars.push_back(obj);
        }
    }
    return chars;
}

std::vector<ObjectInfo> GameState::room_items() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ObjectInfo> items;
    auto it = room_objects_.find(current_room_);
    if (it == room_objects_.end()) return items;
    for (const auto& obj : it->second) {
        if (obj.is_item) {
            items.push_back(obj);
        }
    }
    return items;
}

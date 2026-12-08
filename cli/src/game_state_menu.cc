// 对象菜单：按服务端下发的能力标志**本地**拼装。
//
// 服务端只声明「这东西能干什么」（DOWNOBJECT 6.5 的 g=/bk=/f=/w=），菜单项由
// 客户端按标志拼——服务端漏发一个标志，菜单上就少一项。所以标志语义与下面的
// 分支是一对，改一侧必须同步改另一侧。
//
// 菜单项命令一律 `$0<comm> $1` 形态（`$0` 是被跳过的格式前缀、`$1` 是目标槽，
// 见 docs/handle_action.md §7.4 的菜单命令回灌契约），选中后经
// select_menu_item 的既有解析通道直发，发出的 wire 与 `/t <id>` + `/study`
// 完全同形。

#include "game_state.h"

#include <utility>

namespace {

// 一条菜单项：显示文本 + 服务端命令（不含 $0/$1，拼装时补齐）。
void push_item(std::vector<MenuItem>& items, const std::string& show,
               const std::string& comm)
{
    MenuItem item;
    item.text    = show;
    item.raw_cmd = "$0" + comm + " $1";
    items.push_back(std::move(item));
}

}  // namespace

bool GameState::open_object_menu(ObjectID obj_id)
{
    if (obj_id == 0) return false;

    std::lock_guard<std::mutex> lock(mutex_);

    const ObjectInfo* obj = nullptr;
    bool in_packs         = false;

    // 背包优先：`/t` 的英文 id 也是背包优先，两者对同一 id 的归属必须一致，
    // 否则会出现「定向到背包里的书、菜单却按地面物拼」。
    for (const auto& o : inventory_) {
        if (o.id == obj_id) {
            obj      = &o;
            in_packs = true;
            break;
        }
    }
    if (!obj) {
        for (const auto& [container, objs] : room_objects_) {
            for (const auto& o : objs) {
                if (o.id == obj_id) {
                    obj = &o;
                    break;
                }
            }
            if (obj) break;
        }
    }

    if (!obj || !obj->is_item || obj->name.empty()) return false;

    std::vector<MenuItem> items;
    if (in_packs) {
        push_item(items, "观察" + obj->name, "look");
        push_item(items, "丢弃" + obj->name, "drop");
        // 「装备/卸下」按**实际槽位**（RTNITEM 的 E=）二选一：没戴才可能戴，
        // 戴着才可能卸——两个都出会让同一命令互斥项同时在场。
        if (obj->can_equip && obj->wield == 0) {
            push_item(items, "装备" + obj->name, "wield");
        }
        if (obj->wield != 0) push_item(items, "卸下" + obj->name, "unwield");
        if (obj->can_use) push_item(items, "使用" + obj->name, "use");
        if (obj->can_study) push_item(items, "研读" + obj->name, "study");
    }
    else if (obj->can_get) {
        push_item(items, "拾起" + obj->name, "get");
    }

    if (items.empty()) return false;

    menu_state_.items             = std::move(items);
    menu_state_.npc_id            = obj_id;
    menu_state_.in_menu           = true;
    menu_state_.building          = false;
    menu_state_.waiting_for_input = false;
    menu_state_.pending_cmd.clear();
    menu_state_.pending_item_text.clear();
    menu_state_.pending_placeholders.clear();
    return true;
}

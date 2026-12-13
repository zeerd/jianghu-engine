#include "game_state.h"

ObjectID GameState::find_target(const std::string& target_key) const
{
    // /t 只收 ID（不支持显示名——全服允许重名，名字无法唯一定位目标）：
    //   玩家      → 数字账号 ID，全服有效（在线表条目经 DOWNUSER 回填，
    //                无论目标是否同房间）
    //   NPC/物品等 → 英文 id（对象 dbase"id"，服务器 I= 字段），当前环境
    //                （所在房间 + 背包）有效
    // 先按数字 ID 试（会话内对象号 / 在线玩家会话号），再按英文 id 精确匹配。

    // 1. Try numeric ID first
    try {
        ObjectID id = std::stoll(target_key);
        // Check room objects
        for (const auto& [container, objs] : room_objects_) {
            for (const auto& o : objs) {
                if (o.id == id) return id;
            }
        }
        // Check inventory (equipped/worn items)
        for (const auto& o : inventory_) {
            if (o.id == id) return id;
        }
        // Check online users
        for (const auto& u : online_users_) {
            if (u.uid == id) return id;
        }
        // Also check the player's own ID — otherwise "/t 1" fails when your own
        // ID is 1
        if (player_id_ == id) return id;
    } catch (...) {
    }

    // 2. Try matching by English id (dbase "id", 服务器对象信息 I= 字段)
    // 背包优先：房间视角可能残留与背包同名的他物/遗留对象，英文 id 同名多义时
    // 以自己背包里的为准
    for (const auto& o : inventory_) {
        if (o.internal_id == target_key) return o.id;
    }
    for (const auto& [container, objs] : room_objects_) {
        for (const auto& o : objs) {
            if (o.internal_id == target_key) return o.id;
        }
    }
    for (const auto& u : online_users_) {
        if (u.internal_id == target_key) return u.uid;
    }

    return 0;
}

ObjectID GameState::find_target_by_name(const std::string& display_name) const
{
    if (display_name.empty()) return 0;

    // 与 find_target 同域（背包 → 房间对象 → 在线玩家），比对键与
    // `wait object` 的 object 条件完全同谓词（名 /内部 id / 名子串）：
    // 剧本先 wait object 钉住、再 /tn 定向，两者必须看到同一批对象，
    // 否则会出现「wait 过了 /tn 找不到」。重名取首个。
    auto match = [&](const ObjectInfo& o) {
        if (o.name.empty() && o.internal_id.empty()) return false;
        return o.name == display_name || o.internal_id == display_name
               || (!o.name.empty()
                   && o.name.find(display_name) != std::string::npos);
    };
    for (const auto& o : inventory_) {
        if (match(o)) return o.id;
    }
    for (const auto& [container, objs] : room_objects_) {
        (void)container;
        for (const auto& o : objs) {
            if (match(o)) return o.id;
        }
    }
    for (const auto& u : online_users_) {
        if (u.name == display_name || u.internal_id == display_name
            || (!u.name.empty()
                && u.name.find(display_name) != std::string::npos)) {
            return u.uid;
        }
    }
    return 0;
}
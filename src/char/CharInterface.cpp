/**
 * @file CharInterface.cpp
 * @brief CChar 实现的接口方法（IHittable / IEquippable
 * / IActionHandler / IDialogSource / IClientObject）。 */

#include <windows.h>
#include <cstring>
#include <cstdio>

#include "Char.h"
#include "User.h"
#include "Npc.h"
#include "CmdHandle.h"
#include "Channel.h"
#include "Room.h"
#include "Sql.h"

// ========================================================================
//  IHittable
// ========================================================================

const char* CChar::hit_ob(CChar* me, CChar* victim, damage_t damage_bonus)
{
    return "";
}

void CChar::owner_is_killed(CChar* killer) {}

// ========================================================================
//  IEquippable
// ========================================================================

// 角色侧的装备接口占位：装备动作的语义主体是物品——wield 命令与
// 脚本 :wield() 都对物品做 do_action(DO_WIELD)，由 CEquip::do_wield
// 完成装备；角色侧恒返回 0，wield()/wear() 对角色无效果。
// 不可删的理由是接口契约而非功能：二者实现 IEquippable 纯虚函数，
// 只删定义会链接失败；连声明一起删则 CChar 缺实现成为抽象类，
// CNpc/CUser 等实例化点全部编译失败；彻底删除须连 Char.h 的
// public IEquippable 一并摘除，那会翻转 l_wield/l_wear 对角色的
// 返回契约（转换成功返回 0、失败返回 nil，0 为真 nil 为假），
// 角色也不再属于「可装备对象」类型面（CChar 与 CItem 同实现该接口）。
int CChar::wield() { return do_action(DO_WIELD); }

// 同 wield：角色侧没有独立的穿戴动作，与 wield 共用 DO_WIELD 语义。
int CChar::wear() { return do_action(DO_WIELD); }

// ========================================================================
//  IActionHandler
// ========================================================================

// 角色自身不处理装备/使用类动作，默认恒返回 0；需要响应的动作由
// 具体实现类（CEquip、CVendor、CRoom）覆写。同 IEquippable：
// do_action 是 IActionHandler 的纯虚实现，同样不可单独删除。
int CChar::do_action(int act, CChar* me) { return 0; }

int CChar::handle_action(char* comm, CChar* me, char* arg) { return 0; }

int CChar::handle_action(char* comm, CChar* me, char* arg, char* target)
{
    for (auto obj : m_item_list) {
        if (obj == me) continue;
        IActionHandler* handler = dynamic_cast<IActionHandler*>(obj);
        if (handler && handler->handle_action(comm, me, arg, target)) return 1;
    }
    return 0;
}

// ========================================================================
//  IDialogSource
// ========================================================================

void CChar::send_menu(CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&e=1&", QUESTION, object_id());
    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);

    m_begin_menu = 0;
}

void CChar::add_menu_item(string show, string cmd, CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&s=%s&c=%s&", QUESTION, object_id(),
                show.c_str(), cmd.c_str());
    if (m_begin_menu) {
        msg += "b=1&";
        m_begin_menu = 0;
    }

    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}

int CChar::say(const char* arg, CChar* me, const char* tips)
{
    if (!me) {
        const std::string chat = truncated_copy(arg, 400);
        std::string msg;
        append_info(msg, "%s说：%s", name(), chat.c_str());
        message_vision_room(this, "chat", msg.c_str());
    }
    else {
        std::string msg;
        append_info(msg, "&C=%d&N=%d&n=%s&m=%s&", QUESTION, object_id(),
                    tips ? tips : name(), arg);
        me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
    }

    return 1;
}

// ========================================================================
//  IClientObject
// ========================================================================

void CChar::download(CChar* me) { download_object(this, me); }

// 角色侧只发角色语义的字段：物品字段（x/f/bk/w）由 CItem::get_info 承载，
// 角色对它们恒判不真，字段归属见 docs/protocol.md §6.5。
void CChar::get_info(CChar* me, std::string& out)
{
    append_base_fields(this, out);

    // NPC 角色传活动范围坐标
    if (query_attr(IS_CHAR) && !query_attr(IS_USER)) {
        append_info(out,
                    "bx=" MAPPING_VALUE_FMT "&by=" MAPPING_VALUE_FMT
                    "&ex=" MAPPING_VALUE_FMT "&ey=" MAPPING_VALUE_FMT
                    "&dr=" MAPPING_VALUE_FMT "&ac=" MAPPING_VALUE_FMT "&",
                    query("map/bx"), query("map/by"), query("map/ex"),
                    query("map/ey"), query("map/dir"), query("map/active"));
    }

    if (query_attr(CAN_GET)) append_info(out, "g=1&");

    if (EQUALSTR(querystr("status"), "locked"))
        append_info(out, "l=%s&", querystr("reason"));

    if (query_attr(IS_VENDOR)) append_info(out, "v=1&");
    if (query_attr(IS_BANKER)) append_info(out, "b=1&");

    // 师徒字段按观察者判定：无观察者时无从谈起
    if (me && query_attr(IS_CHAR)
        && (me->is_apprentice_of(this) || recognize_apprentice(me)))
        append_info(out, "m=1&");

    append_info(out, "t=%s&", title());
}

void CChar::send_command(const char* msg, int wait) {}

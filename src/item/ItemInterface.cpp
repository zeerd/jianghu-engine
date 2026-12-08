/** @file ItemInterface.cpp @brief CItem 实现的接口方法（IHittable / IEquippable
 * / IActionHandler / IDialogSource / IClientObject）。 */

#include <windows.h>
#include <cstring>
#include <cstdio>

#include "Item.h"
#include "User.h"
#include "Npc.h"
#include "CmdHandle.h"
#include "Channel.h"
#include "Room.h"
#include "Sql.h"

// ========================================================================
//  IHittable
// ========================================================================

const char* CItem::hit_ob(CChar* me, CChar* victim, damage_t damage_bonus)
{
    return "";
}

void CItem::owner_is_killed(CChar* killer) {}

// ========================================================================
//  IEquippable
// ========================================================================

int CItem::wield() { return do_action(CChar::DO_WIELD); }

int CItem::wear() { return do_action(CChar::DO_WIELD); }

// ========================================================================
//  IActionHandler
// ========================================================================

int CItem::handle_action(char* comm, CChar* me, char* arg) { return 0; }

int CItem::handle_action(char* comm, CChar* me, char* arg, char* target)
{
    return 0;
}

// ========================================================================
//  IDialogSource
// ========================================================================

void CItem::send_menu(CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&e=1&", QUESTION, object_id());
    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}

void CItem::add_menu_item(string show, string cmd, CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&s=%s&c=%s&", QUESTION, object_id(),
                show.c_str(), cmd.c_str());
    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}

int CItem::say(const char* arg, CChar* me, const char* tips)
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

void CItem::download(CChar* me) { download_object(this, me); }

void CItem::get_info(CChar* me, std::string& out)
{
    append_base_fields(this, out);

    if (query_attr(CAN_GET)) append_info(out, "g=1&");
    if (query_attr(IS_BOX)) append_info(out, "x=1&");

    if (EQUALSTR(querystr("status"), "locked"))
        append_info(out, "l=%s&", querystr("reason"));

    if (query_attr(CAN_USE)) append_info(out, "f=1&");

    if (querymap("skill")) append_info(out, "bk=1&");  // 可读的书

    if (query_attr(CAN_EQUIPPED)) {
        append_info(out, "w=" MAPPING_VALUE_FMT "&", query("wield_position"));
    }

    append_info(out, "t=%s&", title());
}

void CItem::send_command(const char* msg, int wait) {}

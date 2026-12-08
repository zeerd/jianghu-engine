/**
 * @file RoomInterface.cpp
 * @brief CRoom 实现的接口方法（IActionHandler /
 * IDialogSource / IClientObject）。 */

#include <windows.h>
#include <cstring>
#include <cstdio>

#include "Room.h"
#include "User.h"
#include "Npc.h"
#include "CmdHandle.h"
#include "Channel.h"
#include "Sql.h"

// ========================================================================
//  IActionHandler
// ========================================================================

int CRoom::do_action(int act, CChar* me) { return 0; }

int CRoom::handle_action(char* comm, CChar* me, char* arg) { return 0; }

// ========================================================================
//  IDialogSource
// ========================================================================

void CRoom::send_menu(CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&e=1&", QUESTION, object_id());
    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}

void CRoom::add_menu_item(string show, string cmd, CChar* me)
{
    std::string msg;

    append_info(msg, "&C=%d&N=%d&s=%s&c=%s&", QUESTION, object_id(),
                show.c_str(), cmd.c_str());
    me->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}

int CRoom::say(const char* arg, CChar* me, const char* tips)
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

void CRoom::download(CChar* me) { download_object(this, me); }

void CRoom::get_info(CChar* me, std::string& out)
{
    append_base_fields(this, out);

    if (EQUALSTR(querystr("status"), "locked"))
        append_info(out, "l=%s&", querystr("reason"));

    append_info(out, "t=%s&", title());
}

void CRoom::send_command(const char* msg, int wait) {}

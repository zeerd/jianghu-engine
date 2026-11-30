/**
 * @file Box.h
 * @brief 箱子物件，可上锁/开锁，内容物可存盘。
 */

#pragma once

#include <cstdint>

#include "Item.h"

/**
 * @brief 箱子物件，可上锁/开锁，内容物可存盘。
 */
class CBox : public CItem {
public:
    void remove_objects();
    // 读档：t_box 中读到该箱的行则还原内容并返回 1；行不存在（尚未首次
    // 存盘，新建房间的首箱即此态）或读取失败返回 0。无行不是故障，不记错误。
    int load_object();
    int save_object();

    int handle_action(char* comm, CChar* me, char* arg) override;
    int save_local();
    void download(CChar* me) override;
    void on_leave(CContainer* me) override;
    void on_enter(CContainer* me) override;
    void locked(const char* season, count_t duration, CChar* me = NULL);
    count_t un_locked(count_t resume = 0)
    {
        count_t dur = 0;

        if (!resume)
            del("duration");
        else
            dur = add("duration", -resume);

        if (dur <= 0) {
            del("owner");
            del("duration");
            set("status", "open");
            update_me();
            return 0;
        }

        return dur;
    };

    // 设定钥匙
    void set_key(int32_t passwd) { set("password", passwd); }

    // 往箱子里放东西
    CContainer* add_object(const char* obj_name, int32_t amount = 1);

    int32_t query_attr(int attr) override
    {
        switch (attr) {
            case CAN_GET:
                return 0;
            case IS_BOX:
                return 1;
        }
        return CItem::query_attr(attr);
    };

    CBox()
    {
        set_name("箱子");
        set("status", "open");
        set("infinity", 1);  // 不受容量限制
        set("no_clean_up", 1);
        set("max_items", 10);

        set("no_fight", 1);  // 我晕,竟然有人在箱子里战斗
        set("no_cast", 1);
    };

    ~CBox() override;
};

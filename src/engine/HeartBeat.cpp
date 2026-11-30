/**
 * @file HeartBeat.cpp
 * @brief 心跳系统  */

#include "HeartBeat.h"
#include "../object/Global.h"
#include "../object/Container.h"
#include "Room.h"
#include "../lua/LuaEngine.h"
#include "../util/ExceptionGuard.h"
#include "../util/Logger.h"

#include <Windows.h>
#include <process.h>
#include <ctime>

//---------------------------------------------------------
// 心跳链表定义
//---------------------------------------------------------
typedef map<int32_t, CContainer*, less<int32_t> > MAP2HEARTBEAT;
MAP2HEARTBEAT g_heart_beat;

// 延迟销毁列表定义
std::list<CContainer*> g_destruct_list;
std::mutex g_destruct_list_mutex;

//---------------------------------------------------------
// 冲刷延迟销毁列表：停止心跳、脱离容器并销毁
//---------------------------------------------------------
void flush_destruct_list()
{
    std::lock_guard<std::mutex> lock(g_destruct_list_mutex);
    auto it = g_destruct_list.begin();
    while (it != g_destruct_list.end()) {
        CContainer* me = *it;
        // 单个对象销毁失败只丢这一个：异常若冲出本函数，延迟销毁队列会
        // 整体卡死，后续所有对象都无人回收
        guard_scope("flush_destruct_list", [&] {
            me->set_destructed();
            me->set_heart_beat(0);  // 停止心跳
            me->move(NULL);
            me->clean_up();
            delete me;
        });
        it = g_destruct_list.erase(it);
    }
}

//---------------------------------------------------------
// 内部函数：NPC 刷新（每 15 分钟）
//---------------------------------------------------------
static void look_for_objects_to_swap()
{
    static int next_time = g_boot_time;

    if (g_current_time < next_time) return;
    next_time = g_current_time + 900;

    iterator_room pos;

    LOG_TRACE("reset room %zu>>", g_room_list.size());
    for (pos = g_room_list.begin(); pos != g_room_list.end(); ++pos) {
        (pos->second)->reset();
    }
    LOG_TRACE(">>");
}

//---------------------------------------------------------
// 心跳主循环
//---------------------------------------------------------
void call_heart_beat()
{
    LOG_TRACE("IN");
    g_current_time = static_cast<int>(time(NULL));

    // Lua 脚本自动重载检查（每 5 秒扫描一次）
    static time_t lastLuaCheck = 0;
    if (g_current_time - lastLuaCheck >= 5) {
        lastLuaCheck = g_current_time;
        g_LuaEngine->check_for_reload();
    }

    MAP2HEARTBEAT::iterator p, prep;

    for (p = g_heart_beat.begin(); p != g_heart_beat.end();) {
        prep = p;
        ++p;

        CContainer* obj = prep->second;

        if (obj) {
            // 单个对象心跳抛异常只跳过它自己：异常若冲出本循环，本轮心跳
            // 中断，其后所有对象这一拍都不再被驱动
            guard_scope("heart_beat.item", [&] { obj->heart_beat(); });
        }
        else
            g_heart_beat.erase(prep);
    }

    look_for_objects_to_swap();
    LOG_TRACE("OUT");
}

//---------------------------------------------------------
// 添加/移除心跳对象
//---------------------------------------------------------
void set_heart_beat_obj(CContainer* obj, int flag)
{
    MAP2HEARTBEAT::iterator p;
    int32_t id = obj->object_id();
    p          = g_heart_beat.find(id);

    if (flag) {
        if (p != g_heart_beat.end()) return;
        g_heart_beat[id] = obj;
    }
    else {
        if (p == g_heart_beat.end()) return;
        p->second = 0;
    }
}

//---------------------------------------------------------
// 心跳释放（空实现，延迟销毁由主循环处理）
//---------------------------------------------------------
void heart_beat_release() {}

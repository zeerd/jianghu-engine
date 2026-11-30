/**
 * @file NpcMgr.cpp
 * @brief NPC 管理  */

#include "NpcMgr.h"
#include "../object/Global.h"
#include "../object/Container.h"
#include "Npc.h"
#include "Vendor.h"
#include "../util/Logger.h"

//---------------------------------------------------------
// NPC 加载
//---------------------------------------------------------
std::unique_ptr<CNpc> create_npc(string base_name);
CNpc* load_npc(const char* base_name)
{
    std::unique_ptr<CNpc> npc = create_npc(base_name);
    if (!npc) {
        LOG_ERROR("load_npc: Create_NPC failed for %s", base_name);
        return NULL;
    }

    npc->set("base_name", base_name);
    npc->set("infinity", 1);

    npc->create();
    npc->setup();
    npc->del("infinity");

    CNpc* obj                    = npc.release();
    g_npc_list[obj->object_id()] = obj;
    if (obj->query_attr(CMainObject::IS_VENDOR)) {
        g_vendor_list[obj->object_id()] = reinterpret_cast<CVendor*>(obj);
    }

    return obj;
}

//---------------------------------------------------------
// NPC 释放
//---------------------------------------------------------
void npc_release()
{
    iterator_npc p;

    for (p = g_npc_list.begin(); p != g_npc_list.end();) {
        CNpc* npc     = p->second;
        int32_t npcid = p->first;

        npc->set_destructed();
        ++p;

        npc->set_heart_beat(0);
        npc->move(NULL);

        if (g_last_destruct_object == npcid) continue;

        npc->clean_up();
        delete npc;
    }

    g_npc_list.clear();
}

//---------------------------------------------------------
// NPC 查找 / 删除
//---------------------------------------------------------
void remove_npc(int32_t id) { g_npc_list.erase(id); }

CNpc* find_npc(int32_t id)
{
    iterator_npc p;

    p = g_npc_list.find(id);
    if (p == g_npc_list.end()) return 0;
    return p->second;
}

//---------------------------------------------------------
// 随机 NPC
//---------------------------------------------------------
CNpc* random_npc()
{
    MAP2NPC::iterator p2;
    int i = 0;

    int index = static_cast<int>(g_utils.random(g_npc_list.size()));

    for (p2 = g_npc_list.begin(); p2 != g_npc_list.end(); ++p2) {
        if (i == index) {
            CNpc* npc = p2->second;
            return npc;
        }
        i++;
    }

    return 0;
}

//---------------------------------------------------------
// [LuaBind] auto-managed bindings
//---------------------------------------------------------
#include "LuaBindIncludes.h"  // NOLINT (needed for scattered binds)

// random_npc() -> object - 随机选取一个 NPC
int l_random_npc(lua_State* L)
{
    extern CNpc* random_npc();
    lua_bind_push_object(L, random_npc());
    return 1;
}

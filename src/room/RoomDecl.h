/**
 * @file RoomDecl.h
 * @brief 房间脚本声明键 npcs / doors 的消费入口。
 */

#pragma once

struct lua_State;
class CRoom;

/**
 * @brief 消费房间脚本返回表（当前位于栈顶）上的 npcs / doors 声明键。
 *
 * 逐条等价于 self:add_object("npc", ...) / self:add_object("door", ...)，
 * 由 CLuaRoomT<T>::create() 在 create 回调桥接之后调用；缺键即零开销。
 * 畸形条目跳过并记日志，不中断房间创建。调用前后 Lua 栈保持不变
 * （脚本表仍在栈顶）。
 *
 * @param L           脚本表位于栈顶的 Lua 状态
 * @param room        承载声明的房间（NPC 与出口的落点）
 * @param script_name 脚本名，仅用于日志定位
 */
void consume_room_decl(lua_State* L, CRoom* room, const char* script_name);

/**
 * @brief 按脚本的 doors 声明重建房间出口（重载 / 更新路径）。
 *
 * 声明了 doors 的房间以声明为出口全集：先清空出口列表再逐条展开，脚本里
 * 删掉的门随之消失、新增的门随之落地。声明未覆盖的门（create 命令式添加
 * 的、运行期开出来的）不属出口全集，重建后不复存在——声明了 doors 的房间
 * 把出口全写进声明，命令式出口留给不声明 doors 的房间。
 *
 * 未声明 doors 的房间出口原样保留；声明键存在但不是表时不动出口、只记
 * 日志（清空却无从重建会把房间变死路）。条目畸形的处理与消费路径一致：
 * 逐条跳过并记日志。由 CLuaRoomT<T>::reload_script() 调用，create 路径
 * 不需要（房间初建时出口为空）。调用前后 Lua 栈保持不变（脚本表仍在栈顶）。
 *
 * @param L           脚本表位于栈顶的 Lua 状态
 * @param room        出口落点房间
 * @param script_name 脚本名，仅用于日志定位
 */
void rebuild_room_doors(lua_State* L, CRoom* room, const char* script_name);

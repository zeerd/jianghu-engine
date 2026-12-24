# 游戏数据分类与刷新契约 — 数据清单（草案·待裁定）

> **状态：草稿，等逐行裁定。** 本文是重构「游戏数据机制 + reload/update 语义」的起点。
>
> **怎么批注**：直接改每张表最后一列「你的裁定」，可选值：
> - `刷新` — 必须随 reload/update 生效，脚本是权威源；
> - `定住` — reload/update 禁止触碰，碰了即数据事故；
> - `需裁定` — 保持并写明你的理由/附加条件。
>
> 「我的建议」列是我的初判，你可以直接覆盖，不必保留。全部填完后把文件交回，我按裁定结果出正式设计。

## 表 0 ｜ 默认规则（供逐行对照，可整体修改）

| 规则 | 内容 |
|---|---|
| 权威源 = 脚本 | 随 reload 刷新；存档里同键只是快照，**禁止反向覆盖脚本**（`update` 的 `load()` 整包覆盖与此冲突，待裁定 Q3） |
| 权威源 = 玩家 / 运行期 | reload 与 update 都禁止写；只由玩家动作与 save/load 管 |
| 权威源 = 存档 | 只由 save/load 管，脚本与刷新路径不得直接改 |

---

## 表 1 ｜ 对象持有的内存结构（不走 dbase 的 C++ 结构）

| # | 数据 | 持有者（作用域） | 权威源 | 落盘 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|---|
| 1.1 | 门表 `m_door_list`（含每扇门 `dir`/`next_room`/`next_door`/锁定态） | **`CRoom` 成员**（`src/room/Room.h:110`），每房间实例一份；副本房 `CFBRoom` 继承同一成员 | 脚本（`create`/`setup` 里 `add_object("door")`，或 `doors` 声明） | 否，开机由脚本重建 | 声明 `doors` 的房间按声明重建（`rebuild_room_doors`），其余不碰 | 刷新 | |
| 1.2 | NPC/物件摆放表 `m_object_list`（`base_name`+坐标+`interval`+当前 `object_id`） | **`CRoom` 成员**（`Room.h:111`），每房间实例一份；行内 `object_id` 指向房内实例 | 混：「谁该在场」=脚本；「当前实例 id」=运行期 | 否 | 不碰（15 分钟 reset 拿它补员） | 需裁定 | |
| 1.3 | 房间地面物 `m_item_list` | **`CContainer` 成员**（`src/object/Container.h:187`），**凡容器皆有**——房间/角色/箱子各一份；本行特指房间那份 | 玩家丢弃/怪掉落/脚本投放 | 否 | 不碰 | 定住 | |
| 1.4 | 箱内容（内存 `m_item_list` → 存档 `t_box`） | **`CBox`（`CContainer` 子类）的 `m_item_list`**，每箱一份 + 全服存档行 `t_box`（`obj_id=db_room_id`） | 玩家（存放动作） | 是（条件：房 `saveobjects`） | 不碰 | 定住 | |
| 1.5 | 玩家背包（`m_item_list` + `auto_load` 键） | **`CUser`/`CChar` 的 `m_item_list`**，每角色一份；`auto_load` 键在其 `_M` 里 | 玩家 | 是（`jianghudb`） | 不碰 | 定住 | |
| 1.6 | 装备槽 `m_equip_list` + 物品 `equipped` 键 | **`CChar` 成员**（`src/char/Char.h:264`），每角色一份；`equipped` 键在物品自己的 `_M` 里 | 玩家 | 否（靠 `equipped` 恢复） | 不碰 | 定住 | |
| 1.7 | 角色技能四表 `skills/learned/skill_map/skill_prepare` | **`CChar` 成员**，每角色一份 | 玩家（学习动作） | 是（`cc_savedata`） | 不碰（reload all 清的是技能**定义**缓存 `g_skill_list`，与本行两回事） | 定住 | |
| 1.8 | callout 队列 `m_callout_list` | **`CContainer` 成员**（`Container.h:199`），每个容器实例一份（房间/角色/NPC/物品都有） | 脚本 `call_out` 注册 | 否 | **不迁移**：重载成功即旧 ref 失效，挂起回调被丢 | 需裁定（改了脚本后，已挂起的回调是否跟随） | |
| 1.9 | NPC 问询表 `m_list_lua_inquiry` | **`CLuaNpcT` 成员**（`src/lua/LuaNpc.h:179`），每个 Lua NPC 实例一份 | 脚本（`set_inquiry`） | 否 | 只增不减——脚本删掉的 topic 残留 | 刷新 | |
| 1.10 | 心跳注册链 `g_heart_beat` | **进程全局一条链**（成员为对象指针，`src/engine/HeartBeat.cpp` 遍历） | 运行期（setup/战斗入链） | 否 | 不碰 | 定住 | |

## 表 2 ｜ dbase `_M` 键（按权威源分组）

> 作用域统一前提：`_M` 是 **`CMainObject` 成员**（`src/object/CObject.h:200`），**每个对象实例各一份**；下表的「组」是同一份 mapping 里按权威源划分的键簇。全服没有共享的 `_M`。

| # | 组 | 代表键 | 权威源 | 落盘 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|---|
| 2.A | 身份/路由镜像（构造期写） | `base_name`、`save_table`、`save_key`、`can_save`(物品)、`id`/`name` | 脚本（脚本字段镜像） | 是 | 不碰 | 刷新（注意不对称：房间 `CAN_SAVE` 已改读脚本字段，物品还在读 dbase 镜像） | |
| 2.B | 脚本 `create/setup` 写的配置 | 房：`map`/`area`/`city`/`max_items`/`saveobjects`/`no_fight`/`long`/`name`；NPC/物品同理 | 脚本 | 是（快照） | 不碰；**且 `update` 的 `load()` 拿盘上旧值整包盖回** | 刷新（与 2.C 的冲突即 update 对撞点） | |
| 2.C | 世界运行期状态（房） | `owner`/`desc`/`size`/`pay_time`/`need_pays`/`box_count`/`map/bx..active`/`start_city`/`fail_ob` | 运行期（玩家动作+引擎） | 是 | 不碰 | 定住 | |
| 2.D | 角色状态与资产 | `hp`/`mp`/`equipped`/等级/经验/余额… | 玩家/运行期 | 是 | 不碰 | 定住 | |
| 2.E | 一次性标志 | `spawned`（进房刷怪）、`wait_clean`、房产倒计时类 | 混 | 部分 | 不碰 | 需裁定（脚本改了刷怪规则，旧标志要不要作废） | |

## 表 3 ｜ 临时状态 `_T`

> 作用域统一前提：`_T` 同为 **`CMainObject` 成员**（`CObject.h:201`），每对象实例一份，不落盘、随对象析构消亡，也没有清空整张表的接口。

| # | 代表键 | 权威源 | 落盘 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|
| 3.1 | `apply/*`（装备修正）、`fight/*`、`pending/*`、`client/*`、`net_dead`、`init_door` | 运行期 | 否 | 不碰 | 定住 | |
| 3.2 | 房产申请暂存 `house/*`、清房倒计时 `wait_clear`、仆役句柄 `yongren` | 运行期（流程中） | 否 | 不碰 | 定住 | |
| 3.3 | 脚本写入的 temp 句柄（如 `yongren` 指向某 NPC 实例） | 脚本 | 否 | 不碰——脚本重载后句柄可能指向已失效实例 | 需裁定 | |

## 表 4 ｜ 脚本表字段（不进 dbase，直接读 Lua 表）

> 作用域：**每个脚本文件一份 Lua 表**，同脚本的所有实例共享（改一处、全体实例下一次读取即变）。

| # | 字段 | 权威源 | 落盘 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|
| 4.1 | `type`/`base`/`prefix`/`name`/`save_table`/`save_key`/`can_save`/`resident_area`/`can_combine*`/`query_autoload` | 脚本 | 否（只读） | **实时生效**（读取即指纹比对） | 刷新（全系统唯一已做到强一致的层，作为标杆） | |
| 4.2 | 生命周期钩子 `create`/`setup`/`reset`/`init`/`do_look`/`handle_action`/`reload` | 脚本 | 否 | 钩子函数体换新；但**谁在何时被调用由 C++ 决定**（房间 `create`/`setup` 从不被 reload 重跑） | 需裁定（调用时机的契约就是本次重构核心） | |

## 表 5 ｜ 引擎全局缓存与注册表

| # | 数据 | 持有者（作用域） | 权威源 | 落盘 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|---|
| 5.1 | 房间实例缓存 `g_room_list` | **进程全局**（`src/object/Global.cpp:31`），key=`base_name`，每注册名一份实例 | 实例（由脚本 `create` 建出） | 否 | **永不重建** ← 门问题的根源 | 需裁定（实例要不要随重载重建/重装配） | |
| 5.2 | 脚本缓存 `m_scripts` + `package.loaded` | **`CLuaEngine` 成员 + Lua 状态**，进程单例 | 脚本文件 | 否 | 刷新（这正是 reload 的职责） | 刷新 | |
| 5.3 | 技能定义缓存 `g_skill_list`、condition 缓存 `g_condition_list` | **进程全局**（`Global.cpp:32-33`），按名各一份 | 脚本 | 否 | 单发按名摘除 / `reload all` 整清 | 刷新 | |
| 5.4 | 房间中文地名索引 | **`CLuaEngine` 成员**，进程单例 | 脚本 `name` | 否 | 三条路径都重建 | 刷新 | |
| 5.5 | 命令分发器已解析缓存 | Lua 命令分发器 + C++ 已解析缓存，进程单例 | 脚本 `command/*.lua` | 否 | **只 `reload all` 刷，单发不刷** | 需裁定（单发是否也该刷） | |
| 5.6 | 模块/脚本指纹表 | **`CLuaEngine` 成员**，进程单例 | 文件系统 | 否 | 刷新（判变基线） | 刷新 | |
| 5.7 | 新建的脚本文件 | — | 脚本文件 | — | **不自动加载**（只扫 `m_scripts` 既有条目） | 需裁定（要不要自动纳入） | |
| 5.8 | char 类实例注册表 | **不存在**（NPC/ITEM/ROOM 三注册表在 `src/lua/LuaReload.cpp`，进程单例） | — | — | 玩家脚本不进热重载 | 需裁定（要不要建） | |

## 表 6 ｜ 持久化表（存档侧）

> 作用域：**全服共享**，行级隔离（`obj_id` 主键）；脚本经 `save_table` 声明的专表 C++ 对内容零知识。

| # | 表 | 存什么 | 权威源 | reload 现状 | 我的建议 | 你的裁定 |
|---|---|---|---|---|---|---|
| 6.1 | `t_room` | 房间 `_M` 整包（**混合了 2.B 脚本键与 2.C 运行期键**） | 混 | 不碰（但 `update` 读它反向覆盖内存） | 需裁定（拆分 2.B/2.C 后此表归属要重定） | |
| 6.2 | `t_npc` | NPC dbase+技能四表；**NPC reload 默认路径会 `purge()` 删本行** | 混 | 不碰（reload 除外——它会删） | 需裁定（reload 删存档行是否算事故） | |
| 6.3 | `t_item` | 普通物品 `_M`（`CAN_SAVE` 门禁） | 混 | 不碰 | 按 2.A/2.B/2.C 分组裁定继承 | |
| 6.4 | `t_box` | 箱内容（房需 `saveobjects`） | 玩家 | 不碰 | 定住 | |
| 6.5 | `jianghudb`（含 `cc_savedata`、`auto_load`、冗余列） | 玩家全部资产 | 玩家 | 不碰 | 定住 | |
| 6.6 | 数据集专用表（`save_table` 声明，C++ 零知识） | 数据集自定义 | 数据集 | 不碰 | 需裁定（给出默认值即可） | |

---

## 附：所有「需裁定」行速查

1.2 摆放表（声明+运行态混写） · 1.8 挂起 callout 跟不跟 · 2.E 一次性标志作废规则 · 3.3 脚本 temp 句柄失效 · 4.2 钩子调用时机契约 · 5.1 房间实例要不要随重载重建 · 5.5 命令缓存单发 · 5.7 新文件自动加载 · 5.8 char 注册表 · 6.1 `t_room` 混合归属 · 6.2 reload 删 NPC 存档行 · 6.6 数据集专表默认值

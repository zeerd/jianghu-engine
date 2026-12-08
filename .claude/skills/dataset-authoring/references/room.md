# 房间脚本（room）

> 事实来源：`lua-sample/room/*.lua`、`src/room/RoomDecl.cpp` 及头注；
> dataset 侧以存量房间为准，冲突时以代码为准。

## 1. 调研

- 列目标区域 `room\<区>\*.lua`，挑结构最接近的作模板。
- 读相邻房间的 `doors` 声明确认连通与门名写法。
- 机关房看存量的 `handle_action` / `valid_leave` / `do_look`。
- 新房 `name` grep 全 dataset 查重（全局唯一）。

## 2. 骨架

**NPC 与出口在声明键里写，`create` 只留房间属性等命令式部分**
（`lua-sample/room/sample_mountain_mid.lua` 即此格式）：

```lua
-- <文件名>.lua  <中文名>
local common = require("room.sample_room_common")

return {
    type = "room",
    name = "中文地名",              -- 全局唯一，load("room", "<中文名>") 按它解析

    npcs = {
        "sample_master",            -- 裸串：按 base_name 直接加载
        {                           -- 表条目：加载 + 摆放 + 就地捏人
            name = "blank_npc",     -- 缺省载体（省略 = blank_npc 素体）
            opts = { x = 0, y = 0, ex = 0, ey = 0, dir = 0, active = 0, interval = 0 },
            setup = function(self)  -- self = 刚建好的 NPC，二次捏人写它自己的属性
                self:set_name("重伤山贼", "zhong shang shan zei")
                self:set("hp", 1)
            end,
        },
    },

    doors = {
        -- 门id, 目标房, 目标房回程门 [, 方向]（后两参可缺省）
        { "青云山山脚", "青云山山脚", "青云山半山腰" },
    },

    create = function(self)
        self:set_name("中文地名")
        self:set("long", "房间描述……")
        self:set("no_fight", 1)
    end,

    do_look = function(self, me) ... end,   -- 观察钩子
    init = function(self, me) ... end,      -- 玩家进房时
}
```

代表：`lua-sample/room/sample_mountain_mid.lua`（声明键格式）、
`lua-sample/room/sample_tea_stall.lua`（资源 + 进房事件）。

**格式分工**：固定房间的 NPC 与出口一律走 `npcs` / `doors` 声明键；
`add_object("npc", ...)` / `add_object("door", ...)` 只用于
**任务等情况的非固定门与运行期 NPC 管理**（按需增删、剧情临时门），
新建固定房间不用它们摆位。

## 3. 声明键语义（`src/room/RoomDecl.cpp`）

### `npcs`

- 裸串条目：按 `base_name`（文件名去 `.lua`）加载 NPC。
- 表条目三键：
  - `name`：载体脚本名，缺席取 `blank_npc` 素体——只给 `setup`
    的纯捏人条目可省；
  - `opts`：摆放参数，与 `add_object("npc", …)` 的 opts 同键
    （`x`/`y`/`ex`/`ey`/`dir`/`active`/`interval`），缺表按全 0；
  - `setup(self)`：NPC 建好后调用，写它自己的属性（就地捏人）。
- 畸形条目（name 非串、opts 非表、setup 非函数）**跳过并记
  `LOG_WARN`**，其余条目照常——写错了不会整房失败，但会少人，
  验证时看日志。

### `doors`

- 条目 = 2..4 个字符串的序列：`{ 门id, 目标房, 回程门 [, 方向] }`，
  后两参缺省空串。
- 门id：导航键，`/go` 与出口列表 `D=` 按它匹配；**惯例写成目标房的
  注册名**，玩家才按名走得动。
- 目标房：按它加载目标房（注册名或脚本名）。
- 回程门：目标房里回程门的 id，进房时当来路标签下发。
- 方向：方向别名（如 `"out"`），出口列表 `A=` 字段。
- 显示标签默认 = 门id；单独换标签用 `door:set_name("…")`
  （只改显示不改导航键）。
- **声明即出口全集**：重建时先清后建（`rebuild_room_doors`）；
  缺 `doors` 键则不动现有出口。
- 互指成对：A 房的门指向 B，B 房须有回程门指回 A，否则断链；
  `_roomcheck.ps1` 校验这些引用（UNRESOLVED 必须为 0）。

## 4. 运行期摆位（任务/剧情用）

```lua
self:add_object("npc", "<base_name>", {x=,y=,dir=,active=,interval=})
self:add_object("door", "<门id>", "<目标房>", "<回程门>" [, dir])
local box = self:add_object("box")
box:add_object("object", "<item_base_name>", 数量)
box:set_name("木箱", "mu xiang")          -- 中文名 + /t 用英文 id
self:add_object("item", "<item_base_name>")
```

- 用途限定：任务链的临时门、剧情刷人、房间陈设（箱子）——
  固定出入口与常驻 NPC 不走这里（§2 格式分工）。
- `set_name` 第二参是 `/t` 用的英文 id：单参会被构造期的 id 回落
  固化成空串，同房多物各给独立 id 才能精确定位。
- 捡不走的陈设物放 item 侧标 `no_get` / `no_clean_up`，
  见 `references/item.md`。

## 5. 房间字段与钩子

| 字段/钩子 | 用途 |
|---|---|
| `set("long", ...)` | 房间描述 |
| `set("no_fight", 1)` | 禁武区域 |
| `set("valid_startroom", 1)` / `set("sleep_room", 1)` | 起始房 / 可歇息房 |
| `set("resource/water", 1)` 等 | 水源：`water_name` / `water_type` / `fee`（>0 时 fill 扣费） |
| `do_look(self, me)` | 观察钩子；定义后完全接管，可复用公共模块 |
| `init(self, me)` | 玩家进房时（`me:is_user()` 过滤非玩家） |
| `handle_action(self, comm, me, arg)` | 房间动词/菜单截获，返回非 0 终止命令链 |
| `valid_leave` | 离开把关（机关房、门禁） |

## 6. 复用与特殊房型

- **公共模块**：`require("room.sample_room_common")` 复用
  `say_long` / `do_look`——简单房间直接 `return common.do_look(self, me)`，
  要加菜单的房间复用 `say_long` 后自己 `AddMenuItem` + `SendMenu`。
- **双名**：注册名（门与寻址用）vs 显示名（客户端抬头用），
  设定见 `lua-sample/room/sample_bank.lua` 头注。
- **住宅区**：`type = "resident"` + `require("room.resident_base")`
  的 `install`（`lua-sample/room/sample_resident.lua`）。
- **副本房**：`type = "fb"`（总控，预加载入口）/ `type = "fbroom"`；
  副本门同走 `doors` 声明（出口名, 目标房, 目标房出口名），经父副本
  `load_fb_room` 按需加载，见 `lua-sample/room/sample_stronghold*.lua`。
- **瞬移/引用房间对象**：`load("room", "<中文名>")`，可传给
  `npc:move` / `me:move`。

## 7. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| `_roomcheck` 报 UNRESOLVED | door 条目指向的房名不存在或拼错 | grep 目标房真实 `name` |
| `_roomcheck` 报 duplicate | room `name` 与既有房间重复 | 改 `name`（连同引用它的 door 一起） |
| 房间里少人/少门 | 声明条目畸形被跳过（`LOG_WARN: room decl [...] skipped`） | 按 §3 字段类型修条目 |
| 固定房间用了 `add_object` 摆人/开门 | 格式用错 | 迁到 `npcs` / `doors` 声明键 |
| 刷出的物件在看不见的地方 | 按脚本文件名 `load("room", ...)`，而房间按门引用的 id 索引 | 按注册名/门 id 取房（`sample_guide.lua` 头注有完整说明） |
| `--check-lua` 报未定义全局 | 用了没绑定的函数 | 改用存量房间里出现过的写法 |
| 出口不显示 / 走不过去 | 漏 `doors` 条目，或互指不成对 | 补条目并核对回程门 |

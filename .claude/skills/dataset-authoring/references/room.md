# 房间脚本（room）

> 参考资料：`lua-sample/room/*.lua`、`src/room/RoomDecl.cpp` 及其文件头注释。
> dataset 以既有房间为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 列出目标区域 `room\<区域>\*.lua`，选择结构最接近的房间作为模板。
- 阅读相邻房间的 `doors` 声明，确认路线是否连通以及门 id 的写法。
- 机关房参考既有 `handle_action`、`valid_leave`、`do_look`。
- 在全 dataset 检索新房间的 `name`，确保没有重复。

## 2. 基本结构

**在 `npcs` 和 `doors` 中声明固定 NPC 与出口，`create` 只设置房间属性等
需要执行的内容**。完整示例见 `lua-sample/room/sample_mountain_mid.lua`：

```lua
-- <文件名>.lua  <中文名>
local common = require("room.sample_room_common")

return {
    type = "room",
    name = "某某半山腰",            -- 全局唯一，load("room", "<中文名>") 按它加载

    npcs = {
        "sample_master",            -- 字符串：按 base_name 直接加载
        {                           -- 表：加载、设置位置，并在创建后修改属性
            name = "blank_npc",     -- 空白模板；省略时也使用 blank_npc
            opts = { x = 0, y = 0, ex = 0, ey = 0, dir = 0, active = 0, interval = 0 },
            setup = function(self)  -- self = 刚创建的 NPC
                self:set_name("张三", "zhang san")
                self:set("hp", 1)
            end,
        },
    },

    doors = {
        -- 门 id、目标房、目标房回程门 [, 方向]（后两参可省略）
        { "某某山脚", "某某山脚", "某某半山腰" },
    },

    create = function(self)
        self:set_name("某某半山腰")
        self:set("long", "房间描述……")
        self:set("no_fight", 1)
    end,

    do_look = function(self, me) ... end,   -- 观察时调用
    init = function(self, me) ... end,      -- 玩家进房时调用
}
```

`create` 排在 `type`、`name`、`npcs`、`doors` 等声明字段之后，是返回表的第一个
函数；`do_look`、`init`、`handle_action` 等回调按调用顺序排在它后面。文件头第一行
写文件名与中文名，随后说明房间用途。

其他示例：`lua-sample/room/sample_tea_stall.lua` 演示房间资源和进房事件。

**固定内容与临时内容分开写**：固定房间的 NPC 和出口使用 `npcs`、`doors`；
`add_object("npc", ...)`、`add_object("door", ...)` 只用于任务等场景中的
运行时添加，例如剧情生成 NPC、临时门。新建固定房间时不要用它们放置固定内容。
运行时生成 NPC 分为固定刷新和临时出现两种，见 §4.1、§4.2。

## 3. `npcs` 和 `doors` 的字段

字段处理见 `src/room/RoomDecl.cpp`。

### `npcs`

- 字符串条目：按 `base_name`（去掉 `.lua` 的文件名）加载 NPC。
- 表条目包含三个字段：
  - `name`：模板脚本名，省略时使用空白模板 `blank_npc`。只需要通过 `setup`
    设置 NPC 属性时，可以不写 `name`。
  - `opts`：位置参数，与 `add_object("npc", …)` 相同，包括
    `x`/`y`/`ex`/`ey`/`dir`/`active`/`interval`；省略时全部为 0。
  - `setup(self)`：NPC 创建后调用，用于设置该 NPC 的名称和属性。
- 字段类型错误时，例如 `name` 不是字符串、`opts` 不是表、`setup` 不是函数，
  引擎会跳过该条目并记录 `LOG_WARN`，其余条目仍正常加载。因此写错字段可能只表现为
  房间里少了一个 NPC，验证时应检查日志。

### `doors`

- 每个条目是由 2～4 个字符串组成的序列：
  `{ 门 id, 目标房, 回程门 [, 方向] }`，后两项省略时为空串。
- **门 id**：导航使用的键，`/go` 和出口列表 `D=` 按它匹配。通常写成目标房的
  注册名，玩家才能按房间名导航。
- **目标房**：用于加载目标房间，可以写注册名或脚本名。
- **回程门**：目标房中返回本房间的门 id，进房时作为来路标签下发。
- **方向**：方向别名，例如 `"out"`，对应出口列表的 `A=` 字段。
- 显示标签默认等于门 id；只修改显示文字时使用 `door:set_name("…")`，导航键不变。
- **声明的 `doors` 是完整出口列表**：重建时先清除再创建
  （`rebuild_room_doors`）。没有 `doors` 字段时，不修改现有出口。
- 两个房间的出口应互相指向：A 指向 B 时，B 也应有返回 A 的门。
  `_roomcheck.ps1` 检查这些引用，UNRESOLVED 必须为 0。

## 4. 运行时放置对象（任务和剧情使用）

运行时生成的 NPC 分两种：固定刷新 NPC 会在消失后由房间补回；临时 NPC 在
`destruct` 后不再出现。

### 4.1 固定刷新 NPC：`add_object("npc", ...)`

```lua
local npc = self:add_object("npc", "<base_name>", {x=,y=,dir=,active=,interval=})
```

- 函数返回 NPC 实例，并将其加入房间刷新登记；不能用 `destruct` 取消该登记。
- NPC 被 `destruct` 后，下一轮房间刷新会按 `base_name` 重新创建；
  `interval` 只会推迟这次刷新。
- 要彻底禁止刷新，在房间设置 `set("no_reset_npc", 1)`。副本房通常已有此设置，
  因此副本房中的两类 NPC 都不会自动补回。
- 适用于长期守点、任务期间消失后需要自动补回的 NPC 和刷新怪。

### 4.2 临时 NPC：`load("npc", ...)` + `move`

```lua
local npc = load("npc", "<base_name>")  -- 需要现场设置全部属性时使用 "blank_npc"
npc:set_name("张三", "zhang san")        -- blank_npc 没有名字，必须设置
npc:move(self)                           -- 放进本房间
...
destruct(npc)                            -- 结束后移除，不会重新出现
```

- 临时 NPC 不加入房间刷新登记，`destruct` 后不会被补回。
- 用 `find("npc", npc:object_id())` 按 id 查找仍在场的 NPC。该查找不限于当前房间；
  可将 `object_id()` 保存到房间临时状态，下次进房时先检查 NPC 是否仍存在。
- 既有用法见 `lua-default/room/house_base.lua`；`blank_npc` 是临时 NPC 的空白模板。
- 临时 NPC 不会自动写入 `map/bx` 等六个定位键，客户端按默认位置放置；
  需要精确定位时自行 `set("map/bx", ...)`。

### 4.3 门、箱子与陈设

```lua
self:add_object("door", "<门 id>", "<目标房>", "<回程门>" [, dir])
local box = self:add_object("box")
box:add_object("object", "<item_base_name>", 数量)
box:set_name("木箱", "mu xiang")          -- 中文名 + /t 使用的英文 id
self:add_object("item", "<item_base_name>")
```

- 这些写法用于任务临时门、剧情生成 NPC、房间箱子等运行时内容；固定出口和
  常驻 NPC 按 §2 使用声明字段。
- `set_name` 的第二个参数是 `/t` 使用的英文 id。只传一个参数时，构造阶段的 id
  回退可能最终保存为空串；同一房间有多个对象时，应分别提供独立 id 以便精确定位。
- 不能捡走的陈设物在 item 脚本中设置 `no_get`、`no_clean_up`，
  见 `references/item.md`。

## 5. 常用房间字段与回调

| 字段或回调 | 用途 |
|---|---|
| `set("long", ...)` | 房间描述 |
| `set("no_fight", 1)` | 禁止战斗 |
| `set("valid_startroom", 1)` / `set("sleep_room", 1)` | 起始房间 / 可休息房间 |
| `set("resource/water", 1)` 等 | 水源；相关字段为 `water_name`、`water_type`、`fee`，`fee > 0` 时 `fill` 扣费 |
| `do_look(self, me)` | 观察房间；定义后完全替代默认处理，可调用公共模块 |
| `init(self, me)` | 玩家进房时调用；用 `me:is_user()` 排除非玩家 |
| `handle_action(self, comm, me, arg)` | 处理房间动词和菜单，返回非 0 终止后续命令 |
| `valid_leave` | 检查能否离开，用于机关和门禁 |

## 6. 复用模块与特殊房型

- **公共模块**：通过 `require("room.sample_room_common")` 复用 `say_long`、
  `do_look`。简单房间可直接 `return common.do_look(self, me)`；需要增加菜单时，
  先复用 `say_long`，再自行调用 `AddMenuItem`、`SendMenu`。
- **注册名与显示名**：注册名用于门和房间查找，显示名用于客户端标题；
  设置方法见 `lua-sample/room/sample_bank.lua` 文件头注释。
- **住宅区**：使用 `type = "resident"`，并调用
  `require("room.resident_base")` 的 `install` 注册住宅区功能，示例见
  `lua-sample/room/sample_resident.lua`。
- **副本房**：总控使用 `type = "fb"` 并预加载入口，单个房间使用
  `type = "fbroom"`。副本门也通过 `doors` 声明，参数为出口名、目标房、目标房
  出口名；由父副本的 `load_fb_room` 按需加载，见
  `lua-sample/room/sample_stronghold*.lua`。
- **加载房间对象**：`load("room", "<中文名>")` 的返回值可传给
  `npc:move`、`me:move`。

## 7. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| `_roomcheck` 报 UNRESOLVED | door 指向的房间不存在或名字拼错 | 检索目标房间真实的 `name` |
| `_roomcheck` 报 duplicate | room `name` 与既有房间重复 | 修改 `name`，并同步修改引用它的 door |
| 房间里少 NPC 或少门 | 字段类型错误，条目被跳过并记录 `LOG_WARN: room decl [...] skipped` | 按 §3 修正字段类型 |
| 固定房间用 `add_object` 放置 NPC 或出口 | 固定内容与运行时内容混用 | 改用 `npcs`、`doors` 声明 |
| 任务结束时 `destruct` 的 NPC 又出现 | 使用了 `add_object`，房间刷新时补回 | 改用 `load("npc", ...)` + `move`，见 §4.2 |
| 生成的对象出现在错误位置 | 按脚本文件名 `load("room", ...)`，而房间实际按注册名或门 id 建立索引 | 按注册名或门 id 获取房间；详见 `sample_guide.lua` 文件头注释 |
| `--check-lua` 报未定义全局 | 使用了未绑定函数 | 改用既有房间中出现过的写法 |
| 出口不显示或无法通过 | 漏写 `doors`，或两个房间的出口没有互相指向 | 补全条目并核对回程门 |

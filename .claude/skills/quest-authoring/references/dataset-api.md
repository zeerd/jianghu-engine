# dataset 任务 API 与编码规则

本文件适用于任务所用 dataset 根目录下的 NPC、room、item Lua 脚本。
与代码冲突时以代码为准；引擎行为以绑定签名和既有用法为准。

## 1. 目录与索引

| 目录 | 内容 | 用途 |
|---|---|---|
| `npc\<类别>\<主题>\*.lua` | NPC，一个文件一个主 NPC | 修改复用 NPC 的任务交互 |
| `room\<区域>\*.lua` | 房间；顶层 `name` 是全局唯一的中文地名 | 放置 NPC、连接路线、实现机关 |
| `item\**\*.lua` | 物品 | 优先修改既有模板，减少新文件 |
| `\<脚本根目录>\quest\<前缀>\*.lua` | 任务新建的 NPC、房间、物品等 | 集中存放任务专属脚本 |
| `quest\` | 商人任务专用（`tradepro/*`） | 剧情任务不放在这里 |
| `npc\class\zushi.lua` | 门派祖师日常派单 | 可选的门派日常入口，见 `reward-rules.md` §7 |

- **任务新建的文件放在 `npc\quest\<前缀>\`、`room\quest\<前缀>\`、
  `item\quest\<前缀>\` 等目录**。前缀使用任务状态键前缀。这里的 `quest`
  位于各脚本根目录内，不是 dataset 根目录下商人任务使用的 `quest\`。
  复用的既有文件不移动。
- 各脚本根目录由 `scan_dir` 递归扫描，`base_name` 与子目录无关。因此
  `add_object`、`load("item", …)` 等按名引用不受新目录影响，校验脚本也会
  递归收集文件。
- **NPC `base_name` 等于去掉 `.lua` 的文件名**，与所在子目录无关。不同目录中的
  同名文件仍会发生索引冲突。`add_object("npc", "<脚本文件名>")` 使用这个名称。
- room 的 `name` 用于建立中文地名索引，`load("room", "<房间中文名>")`
  可直接加载；`_roomcheck.ps1` 检查重名和断链。

## 2. NPC 回调签名

```lua
return {
    create         = function(self) end,                       -- 属性、注册询问；先于 setup
    setup          = function(self) end,                       -- 被接管时需 self:base_setup()
    init           = function(self, me) end,                   -- 玩家进入 NPC 所在房间时
    do_talk        = function(self, me, ask) end,              -- 返回非 0 接管；回退 self:base_do_talk(me, ask)
    handle_action  = function(self, comm, me, arg) end,        -- 菜单/命令截获，非 0 终止命令链
    handle_action4 = function(self, comm, me, arg, tar) end,   -- 四参版（带目标 id）
    accept_object  = function(self, me, item) end,             -- 1 收 / 0 拒
    do_look        = function(self, me) end,                   -- 被观察
    die            = function(self) end,                       -- 死亡处理和战斗结算
    finish_kill / hit_ob / attack / accept_fight = ...,       -- 战斗流程
    chat_msg       = function(self) end,                       -- 闲聊，需配 chat_chance
    chat_msg_combat = function(self) end,                      -- 战斗闲聊，需配 chat_chance_combat
}
```

**文件头与函数顺序**：文件头注释写明文件名、中文名与用途。返回表或模块表把
`create` 放在第一个函数位置，`type`、`name`、`npcs`、`doors` 等表级声明字段可以
写在它前面；其余回调和辅助函数按调用顺序排在其后。`require`、常量和局部辅助
函数放在文件开头，只在 `create` 需要引用且 Lua 要求先定义时才排在 `create`
之前。房间、物品、技能脚本同样遵循这一顺序。没有 `create` 的脚本
（`condition/*.lua`、`data/*.lua`）把入口函数放在第一个函数位置。

## 3. 状态 API（玩家 dbase）

```lua
me:set(key, value)          -- 持久状态；me:set(key, value, "T") 临时状态（下线即失）
me:query(key)               -- 数值，缺省 0；me:query(key, "T")
me:querystr(key[, "T"])     -- 字符串，缺省 ""
me:del(key[, "T"])          -- del 沿 "/" 递归：me:del("ry") 清整棵子树
me:add(key, delta)          -- 数值累加
```

- 任务进行中的状态使用 `"T"`；完成标记、上次完成时的 `age` 或时间戳使用持久状态。
- 数值判断使用 `~= 0` / `== 0`，因为 Lua 中 `0` 为真；`querystr` 判空用 `== ""`。
- 任务道具用 `set("<任务标记>", 1)` 标记，并用 `set("owner1", me:id(1))`
  记录归属，避免不同玩家的任务物品混用。

## 4. 询问、对话与菜单

```lua
self:set_inquiry("话题", "字面回答")            -- 只是预置文本回答
self:set_inquiry_func("话题", "函数名")          -- 回调：调用脚本 table 里的同名函数
self:send_menu(me)                             -- 发送前必须先 add_menu_item
self:add_menu_item("显示文字", "命令", me)
```

- **回调必须用 `set_inquiry_func`**。`set_inquiry(话题, "do_xxx")` 会把
  `do_xxx` 作为回答直接显示给玩家。既有代码即使有这种写法，新代码也不要沿用。
- 回调返回非空字符串时，引擎会通过 `say` 显示该字符串并立刻弹出菜单；返回
  空串、`nil` 或数字时引擎不追加任何输出，要发菜单就由回调自己
  `add_menu_item` + `send_menu`。字符串由引擎代说，是否再写「X 道：……」
  参照同类既有文本。
- **再点该 NPC 重新进入对话**：玩家直接点该 NPC 时 `talk` 不带话题，`ask`
  收到空字符串。空话题先交给脚本的 `do_talk`，由脚本按当前状态决定这一轮发
  什么；脚本没接住时（未定义 `do_talk`，或转交 `base_do_talk`），引擎拿 `ask`
  找已注册的询问项，空话题和未注册的话题都找不到，就把已注册的询问项全部重新
  列成菜单。对话拆成多轮时菜单何时出现，见 `script-model.md` §3 第 15 条。
- **没有菜单项时调用 `send_menu` 不会产生菜单输出**。只需说话时不要调用它。
- 菜单命令有两种写法：
  - 裸关键词，例如 `"wen"`、`"y"`：点击后作为 `ask` 命令回到
    `do_talk(me, ask)`。引擎自动生成的询问菜单项也使用这种方式。
  - `"$0动词 $1"`：由目标的 `handle_action(comm, me, arg)` 处理。
    **必须带 `$1`**，否则裸动词不会进入 `handle_action`。房间菜单同理。
- **用作比较的关键词一律 ASCII**：命令串和 `ask ==` 中比较的字符串写
  `"giveback"`、`"wen"` 这类，中文只放在显示文字 `show` 里。比较时，脚本源码中
  的关键词必须与引擎送来的字节逐字节相等；ASCII 字符串不依赖两边编码一致。
- 跨阶段或延时调用：`self:call_out("函数名", 秒, object_id())`（传函数值）；
  撤销用 `self:remove_call_out("fn")`。

### 4.1 常驻的菜单与临时的菜单

菜单只有两种：

- **常驻的菜单**：用 `set_inquiry` / `set_inquiry_func` 注册，写进 NPC，所有玩家
  点开都看得到，不随任务状态消失。
- **临时的菜单**：用 `add_menu_item` + `send_menu` 发，只发给传进去的那个玩家，
  不写进 NPC，下次点开不会自动带上。

任务菜单一律用临时的菜单。临时的菜单在任何一个能取到 `me` 的回调里都能发——
`do_talk`、`accept_object`、`init`、`handle_action`，以及 `create` 里
`set_inquiry_func` 注册的入口回调皆可。

菜单可以在任何回调里发出，但菜单项的命令只由 `do_talk` 或 `handle_action`
接住，否则点击只提示「未知的命令」。

- 裸关键词（如 `"giveback"`）：由 NPC 脚本的 `do_talk` 接——它收得到所有话题，
  包括没注册过的。未命中的话题（含空话题）用
  `return self:base_do_talk(me, ask)` 交回原有流程，NPC 的原菜单和原回答照旧。
- `"$0动词 $1"`：由 `handle_action` 接，NPC 脚本没有 `do_talk` 时用这个。

需要一个可点的第一层入口时，才在 `create` 里用 `set_inquiry_func` 注册：它与 NPC
原有选项并列、人人可见；入口回调里再按状态把本轮菜单发出去。

```lua
-- NPC 脚本：任务分支在这里，不进任何全局钩子
function npc.do_talk(self, me, ask)
    local state = me:query("xx/talk")

    if state == 2 and ask == "" then
        -- 玩家点开 NPC：只发给该玩家
        -- show 是给玩家看的文字，cmd 是回到 do_talk 的 ASCII 关键词
        self:add_menu_item("交还物品", "giveback", me)
        self:send_menu(me)
        return 1
    end

    if state == 2 and ask == "giveback" then
        self:say("东西带来了吗？", me)
        me:set("xx/talk", 3)
        return 1
    end

    -- 其余话题（含空话题）交回原有流程
    return self:base_do_talk(me, ask)
end
```

状态不命中时整段走 `base_do_talk`。菜单内容随状态改变，修改后玩家下次点开该
NPC 即可看到新菜单。

## 5. 战斗处理

**共享场景的战斗放进玩家各自的隔离场景**。直接 `kill_ob` 会让同房玩家引到或干扰战斗，也容易把任务归属和缩放写到场景常驻 NPC 上。用 `fight_room` 让每个玩家只带着自己的对手进入战斗：

```lua
me:set("<前缀>/fight", 1, "T")
self:set("owner", me:id(1))          -- 玩家专属战斗体的归属
local fr = load("item", "fight_room")
fr:set_name("XX的战斗", "fight_room_<前缀>_" .. me:id(1))
fr:move(self:environment())
me:move(fr)
fr:join_team(me, FIGHT_TEAM_B)
self:move(fr)
fr:join_team(self, FIGHT_TEAM_A)
fr:begin_fight(0)
```

- **对象分两类**：场景常驻对象（房间原有 NPC、固定刷新 NPC）属于世界，保持原
  id、属性、缩放和默认交互；玩家专属对象（任务临时对手、战斗体）才绑定
  `owner`、任务状态与缩放。任务进度、归属与数值差异只写在玩家或玩家专属对象上。
- 对手是场景常驻对象时，由它在 `do_talk` 里按当前玩家的任务状态给菜单和台词，
  未命中回退 `base_do_talk`；开战时为当前玩家 `load` 一个临时战斗体进
  `fight_room`，结束后清理这个临时体，场景里始终只有原对象。多个玩家因此可以
  先后或同时对话、各自开战。
- 对手本身是任务临时对象时，把它移进 `fight_room`；战斗场景结束时存活的它会回到
  原房间，同一玩家重试时继续使用同一对象。只用于本次战斗的临时体不让它回到公共
  场景，可用 `fight_room:set("mine", 1)` 在结束时清理。对手按玩家与任务阶段
  存在，离房、战败或逃跑只影响战斗过程，不重建对手实例。
- 只在场景本身已按玩家隔离时（单人副本等）才在场景内直接
  `self:kill_ob(me); me:kill_ob(self)`。
- 默认不锁战斗：不给 `fight_room` 设置 `room_locked` 的禁逃跑或禁守卫位，让玩家
  可以 `halt` / 逃跑退出。只有剧本明确设定了“无法脱身、必须死战”一类的约束时，
  才按需要的位设置 `room_locked`。

**死亡结算**（写在 NPC `die` 中，不依赖单独的「打赢」标志）：

```lua
local me = find("object", self:query("last_damage_from", "T"))
if me and me:query("<前缀>/fight", "T") ~= 0 and self:querystr("owner") == me:id(1) then
    -- 发推进消息、置完成位、发奖
end
self:die("base")                     -- 让默认死亡逻辑收尾
```

- 奖励直接进包：`local bot = load("item", "模板"); bot:set_name(...); bot:move(me)`。
- 需要玩家 `get` 时：`bot:move(self:environment())`。
- 进房即战时使用 `init(self, me)`，引擎会在玩家进入房间视野时调用。
- 房间限制用 `valid_leave` 检查状态。

### 5.1 按进场玩家的实力缩放 NPC

阶段表中的百分比表示 NPC 相对于开怪玩家的强度。在开怪时读取玩家等级、
`max_hp` 和同名技能等级进行计算，不写死固定数值：

```lua
-- init / 开怪回调里，me = 进场玩家
local tier = 0.9                          -- 本阶段强度，取自阶段表
self:set("level", math.floor(me:query("level") * tier))    -- 显式设置，避免 combat_exp 再推导等级
self:set("max_hp", math.floor(me:query("max_hp") * tier))
self:set("hp", self:query("max_hp"))                       -- 调整后补满，避免保留旧血量
local base = me:query_skill("sword")
if base == 0 then base = <调研得到的默认值> end             -- 玩家没学时不能让 NPC 技能变成 0
self:set_skill("sword", math.floor(base * tier))
-- combat_exp 不乘 tier：它会经 exp2level 推高等级，并通过 Attack.cpp 的
-- defense factor 降低玩家伤害，使实际强度偏离 tier
```

- 玩家未学对应技能时，`query_skill` 返回 0，应使用调研得到的同类 NPC 默认值；
  默认值和最终计算方式写入交付说明。
- **主要调整 `max_hp` 与 `set_skill`**。它们直接参与战斗结算，不会再经过
  `combat_exp` → `level` 的推导。
- 计算必须放在 `init` 或开怪回调中，不放 `create`；`create` 执行时通常还拿不到
  进场玩家 `me`。
- 最终总 BOSS 同样只按比例提高 `max_hp`、`set_skill` 等战斗数值，
  不提高 `combat_exp`。

### 5.2 用 `skill_map` 配置技能槽位

复用 NPC 时，已学高级技能还要通过 `skill_map` 配置到对应槽位，战斗结算才会
使用它。攻击槽位没有映射时会退回基础技能，高级技能及按百分比计算出的技能等级
就不会生效，详见 `src/combat/Attack.cpp`。

```lua
-- create 中配置；技能的 usages 决定它能用于哪些槽位
self:skill_map("set", "club", "mou_qiang_fa") -- usages 含 club 的枪法
self:skill_map("set", "parry", "mou_qiang_fa") -- usages 含 parry 时也可用于招架
```

- 只映射 NPC 已学习、且 `usages` 声明支持该槽位的技能。高级身法或内功没有映射时，
  对应槽位同样不会使用其招式和比率。
- 没有高级内功且 `mp_factor > 0` 时，将 `force` 映射到自身。内功反震的 `hit_ob`
  只在映射非空时执行；`mp_factor` 为 0 时，该映射没有实际效果。
- 技能映射和强度计算分别处理：前者决定使用哪个技能，后者调整技能等级。
  只有映射正确，强度调整才会作用于实际参与战斗的技能。

### 5.3 让复用 NPC 自动使用绝招

战斗对手需要会使用绝招，否则难度变化只能体现为普通攻击和血量变化。
复用 NPC 原本不会自动出招时，在 `create` 中补充：

```lua
self:set("chat_chance_combat", 20)      -- 战斗中自动出招概率(%)
...
chat_msg_combat = function(self)        -- 回调只收 self，不带进场玩家参数
    -- 第二参 1 = 战斗房内选对手为目标；0 = 对自身（回血类招）
    self:perform_action("sword qi", 1)
end
```

- 招名必须来自该 NPC 已配置技能通过 `add_magic` 注册的绝招，例如
  `"sword qi"`、`"force roar"`。`perform_action` 返回 1 才表示成功出招，
  脚本可据此处理低血自救等分支。
- 出招概率和招式组合参照同类既有战斗 NPC，不自行发明一套数值。

### 5.4 为新增 NPC 配置内功和轻功

新增 NPC 先参照 dataset 中同类角色的 `set_skill`、`skill_map` 选择内功和轻功。
无法确定合适门派或角色技能时，使用 `lua-default/skill/high` 的通用高级技能。
内功 `force` 和轻功 `dodge` 都不能留空，否则只会使用基础技能，高级技能的招式
和比率不会生效，见 §5.2。

```lua
-- create 中与其他技能一起配置；先 set_skill，再 skill_map
self:set_skill("force", lvl)             -- 基本内功
self:set_skill("qigong", lvl)            -- 气功（lua-default/skill/high/qigong.lua）
self:skill_map("set", "force", "qigong")
self:set_skill("dodge", lvl)             -- 基本轻功
self:set_skill("babu_ganchan", lvl)      -- 八步赶蝉（lua-default/skill/high/babu_ganchan.lua）
self:skill_map("set", "dodge", "babu_ganchan")
```

- `lvl` 使用该 NPC 其他技能采用的同类数值，既是强度计算前的基础值，也是玩家
  未学对应技能时使用的默认值，见 §5.1。
- 这两个技能可通过 `default_script_root` 加载，dataset 不必自带同名文件。
- 这里的通用技能只用于**新增** NPC；复用 NPC 按 §5.2 检查，不随意改动其技能组合。

## 6. 交付物品（`accept_object`）

- 任务物品按“丢失后能否继续”决定防丢字段，不默认加 `no_drop`：只有交给 NPC 的唯一凭证、丢失后无法补发且会卡住流程时才设 `no_drop`（它会同时禁止丢弃、转交和出售）；只禁止转交或出售分别用 `no_give` / `no_sell`。线索、证据等丢失不影响推进的物品保持可丢弃，在任务结清时统一清理。
- 可丢弃的任务物品不设 `no_clean_up`；该字段只用于房间固定陈设或必须长期留在地上的物件，否则玩家把它丢在任意房间都会永久残留。

```lua
accept_object = function(self, who, ob)
    if ob:querystr("base_name") == "<任务物>" and who:query("<前缀>/have", "T") ~= 0 then
        destruct(ob)                 -- 收下即用必须 destruct，否则物品仍落到 NPC 手上
        who:del("<前缀>/have", "T")
        who:set("<前缀>/done", 1)    -- 或发奖
        self:say("……", who)           -- 得物/推进消息（唯一文本）
        return 1
    end
    return 0                         -- 0 = notify_fail("对方不要你的东西")
end
```

## 7. 房间与路线

```lua
-- room 文件：return { type="room", name="中文地名", create=function(self) ... end }
self:add_object("npc", "<base_name>" [, {x=,y=,dir=,active=,interval=}])
self:add_object("door", "<本房出口名>", "<目标房间名>", "<目标侧出口名>" [, dir])
self:add_object("item", "fight_room")
load("room", "<中文名>")             -- 加载房间；room_obj 可传给 npc:move / me:move
```

- 出口由 `add_object("door", ...)` 声明，引擎根据 door 列表生成出口和寻路信息，
  `_roomcheck.ps1` 也检查这些引用。
- 机关和提示分别写在 `do_look`（观察时提供菜单与台词）、`handle_action`
  （执行动词）和 `valid_leave`（检查能否离开）。
- 可达路线要求相邻房间的 door 正确互指，并通过 `_roomcheck.ps1` 检查。

### 固定刷新 NPC 与临时 NPC

| 行为 | 固定刷新：`add_object("npc", …)` | 临时出现：`load("npc", …)` + `npc:move(self)` |
|---|---|---|
| 是否加入房间刷新登记 | 是 | 否 |
| `destruct` 后 | 下一轮房间刷新按 `base_name` 补回 | 不再出现 |
| 如何找到在场实例 | 由房间的登记和刷新逻辑管理 | 用保存的 `object_id()` 调用 `find("npc", id)` |
| 适用场景 | 长期守点、消失后要自动补回的 NPC | 任务结束后需要彻底移除的 NPC |

- 按玩家变化的对话、菜单与任务状态记在玩家身上，不写进场景常驻对象。常驻对象
  保留原 id、属性与默认交互；`do_talk` 按当前玩家状态分流，未命中回退
  `base_do_talk`。需要按玩家隔离的战斗按 §5 进入各自场景，公共场景里同类 NPC
  只保留一份主体。
- 任务临时对象按“玩家 + 阶段”存在：同一玩家再次来到同一阶段时继续使用已有实例，
  清理只由玩家离线或阶段失效触发；公共场景中同类 NPC 只保留一份主体。

```lua
-- 用 blank_npc 创建临时 NPC，必须调用 set_name
local npc = load("npc", "blank_npc")
npc:set_name("张三", "zhangsan")
npc:move(self)
self:set("task_npc", npc:object_id(), "T")   -- 保存 id，下次进房先检查是否在场
```

```lua
-- 收尾：id 找不到就表示不在场，可以安全地再次创建
local npc = find("npc", self:query("task_npc", "T"))
if npc then
    destruct(npc)
end
self:del("task_npc", "T")
```

- `add_object` 的固定刷新登记不能靠 `destruct` 移除。要彻底禁止刷新，只能在房间
  设置 `set("no_reset_npc", 1)`，副本房通常已经这样设置。
- 临时 NPC 不会自动写入 `map/bx` 等六个定位键；需要精确定位时自行设置。
  既有用法见 `lua-default/room/house_base.lua`。
- 示例文件：固定刷新见 `lua-sample/room/sample_stronghold.lua`，临时 NPC 见
  `lua-sample/room/sample_tea_stall.lua`。

## 8. 常用发奖和消息函数

```lua
who:add("combat_exp", exp)             -- 经验
who:add("repute", repute)              -- 声望
who:update_me() / who:flush_my_info()  -- 刷新面板
tell_object(me, "文本")                 -- 私发
message("vision", "文本", me)           -- 当前场景可见
message("channel", "news", "文本", me)
do_channel(self, nil, "chat|sys|news", "文本")
load("item", "<模板>"):move(me)         -- 发物品
```

**消息函数的选择**：NPC 台词用 `self:say`，会带说话人标签；两人动作的场景叙述用
`message("vision", 文本, me, you)`，其中 `$N` 表示第一人（对本人显示为「你」），
`$n` 表示第二人，全场景可见；只给当事人看的得物、结算、私语用 `tell_object`。
动作叙述不要用 `say`，否则会被错误地加上说话人标签。

### 称谓

台词需要随对象的身份、性别、年龄或门派选择称呼时，显式调用称谓函数并把返回的
字符串拼进文本：

```lua
query_respect(ob)        -- 对 ob 的尊称
query_rude(ob)           -- 对 ob 的贬称
query_self(ob)           -- ob 的谦称（自称）
query_self_rude(ob)      -- ob 的粗俗自称
```

```lua
self:say("这位" .. query_respect(me) .. "，留步。", me)
self:say(string.format("%s怎么可能是%s的对手？", query_self(self), query_respect(me)), me)
```

- 在 `self:say`、`tell_object`、`message("vision", …)` 里拼接这些函数的返回值。
  称谓文本由 `rules.rank` 钩子给出，角色可用 `rank_info/respect`、
  `rank_info/rude`、`rank_info/self`、`rank_info/self_rude` 覆写；传入非角色对象时
  返回空串，拼进句子前先检查返回值不为空。
- 剧本已把称呼写成固定字面时照原字面写入；剧本要求称呼随对象变化，或把称呼
  标为待定、占位时，改用称谓函数拼接。

奖励公式与消息模板见 `reward-rules.md`。

## 9. 编码前必须检查的规则

1. **不用 `self:do_xxx()` 调用脚本自定义函数**。`self` 是 C++ userdata，
   方法表没有该函数时可能静默回退基类，表现为点击菜单没有反应。同文件用
   `local function` 直接调用，跨文件传函数值。
2. **按状态出现的任务菜单一律用临时的菜单**，见 §4.1；只有第一层入口用
   `set_inquiry_func`，见 §4。
3. **`send_menu` 前先 `add_menu_item`**；点击后立即执行动作的菜单命令写
   `"$0动词 $1"`。
4. **出口用 `add_object("door", ...)`**；room `name` 全局唯一，NPC `base_name`
   等于文件名。
5. **数值状态判断使用 `~= 0` / `== 0`**，字符串判空用 `== ""`。
6. **收下后立即使用的物品必须在 `accept_object` 中 `destruct(ob)`**；
   否则返回 1 后物品会留在 NPC 手上，见 §6。
7. **奖励只写在任务完成处理里**，用完成标记和持久时间记录防止重复发奖。
8. **每段发送唯一推进消息**；重复执行段内动作不会卡死或重复结算。
9. **注释只写功能、接口和设计理由**，不写测试计划、剧本、覆盖率、文档编号、
   迁移记录或版本变化。
10. **命名**：Lua 标识符用 `snake_case`，文件名等于对象 `base_name`，常量用
    `UPPER_SNAKE`。`set_name` 的第二参数是按词合并的拼音或英文标识，同词连写、
    词间用单个空格，不逐字拆开：`张三` 写 `zhangsan`，`守门弟子` 写
    `shoumen dizi`，不写 `zhang san`、`shou men di zi`。
11. **编码**：UTF-8 无 BOM；单文件不超过 500 行，单函数不超过 50 行。
    超过时将任务推进函数拆到独立文件。
12. **不在 workspace 留下测试用的错误脚本**；需要试验时在临时目录创建，用完即删。
13. **临时 NPC 不用 `add_object("npc", ...)`**。该方式会在 `destruct` 后的房间
    刷新中补回 NPC；临时 NPC 应使用 `load("npc", ...)` + `move`，见 §7。
14. **称谓拼接**：台词里的称呼用 §8「称谓」的称谓函数拼接，剧本写定的称呼
    照抄字面。
15. **场景常驻对象不记玩家专属状态**：任务进度、归属与缩放只记在玩家或玩家
    专属对象上；常驻对象保留原 id、属性与交互，按玩家变化的对话在 `do_talk`
    中分流。
16. **任务对象按玩家与阶段存在**：共享场景的战斗放进隔离场景；同一玩家重试时
    复用原对象，只为本次战斗创建的临时体在战斗结束时清理，不留在公共场景。
17. **脚本结构与排版**：文件头注释写明文件名、中文名与用途；返回表把
    `create` 放在第一个函数位置，其余回调和辅助函数按调用顺序排在后面；
    没有 `create` 的脚本把入口函数放在第一个函数位置，见 §2。

## 10. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 玩家询问话题时看到 `do_xxx` 字样 | 用 `set_inquiry` 传了函数名 | 改用 `set_inquiry_func` |
| 任务选项谁都看得到，任务做完也还在 | 把按状态出现的选项用 `set_inquiry_func` 注册成了常驻的菜单 | 改用临时的菜单：任一能取到 `me` 的回调用 `add_menu_item` + `send_menu` 发出，见 §4.1 |
| 点任务菜单项提示「未知的命令」 | 菜单项的命令没有能接住它的入口 | 裸关键词走 NPC 脚本的 `do_talk`，或把命令写成 `"$0动词 $1"` 走 `handle_action` |
| 菜单点击后提示「未知的命令」 | `self:do_xxx()` 静默失败，或命令缺 `$1` | 改用 `local function`，或补 `"$0动词 $1"` |
| `send_menu` 后没有菜单 | 之前没有 `add_menu_item`，或菜单为空 | 先添加菜单项 |
| 应消耗的任务物品留在 NPC 手上 | `accept_object` 返回 1 但没有 `destruct` | 收下即用时调用 `destruct(ob)` |
| 提示「对方不要你的东西」 | `accept_object` 没进入接受分支，返回 0 | 核对任务物品和状态后 `return 1` |
| 房间校验报 UNRESOLVED / duplicate | door 指向不存在的房间，或 room `name` 重复 | 改为真实且唯一的 `name` |
| 任务结束时 `destruct` 的 NPC 又出现 | 使用了 `add_object`，房间刷新时补回 | 改用 `load("npc", ...)` + `move`，见 §7 |
| 场景里出现两个同名 NPC，或常驻 NPC 被任务改动后其他玩家交互异常 | 在公共场景另建了同名副本，或把玩家归属、缩放、任务交互写到常驻对象上 | 常驻对象保留一份且不绑定玩家；玩家专属交互与战斗放进玩家或隔离场景，见 §5、§7 |
| 一个玩家开战后，其他玩家被占用或无法继续 | 把共享对象设成了某个玩家的任务实例 | 共享对象不写任务归属；按玩家状态接话，战斗各进隔离场景，见 §5、§7 |
| 玩家逃跑、战败或离房后重进，又出现新对手 | 实例在离房或计时清理后被销毁，重进又 `load` 一个 | 任务对象按玩家与阶段复用；隔离战斗结束按对象类型清理或返回原处，见 §5、§7 |
| `--check-lua` 报未定义全局 | 使用了未绑定函数或名字拼错 | 核对绑定和既有用法 |
| 重复接任务或重复领奖 | 没有持久保存完成时的 `age`、时间戳或完成标记 | 同时设置持久记录和接取检查 |
| 玩家中途无法继续 | 进度只依赖一条只发送一次的消息 | 允许重复 `ask` / `look` 继续当前阶段 |

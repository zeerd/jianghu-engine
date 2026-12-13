# dataset 任务搭建 API 速查与硬规则

> 适用范围：任务所用的 dataset 根目录（Step 3 确认的输入项，下文以
> "dataset 根目录"泛指）下的 NPC / room / item Lua。
> 与代码冲突时以代码为准；引用的行号来自引擎与 dataset 现状，可能漂移，
> 用作定位线索而非契约。引擎侧行为以绑定签名与存量用法为准。

## 1. 目录与索引

| 目录 | 内容 | 任务链落点 |
|---|---|---|
| `npc\<类>\<主题>\*.lua` | NPC，一文件一主 NPC | 推进函数全在这 |
| `room\<区域>\*.lua` | 房间，顶层 `name` = 中文地名（全局唯一） | 摆位、路线、机关 |
| `item\**\*.lua` | 物品 | 优先模板改造，少新建 |
| `quest\` | **商人任务**专用（`tradepro/*`） | 剧情链不进这里 |
| `npc\class\zushi.lua` | 门派祖师日常派单 | 可选挂接点（既有任务各占一个 step 分支，新任务另取，见 `reward-rules.md` §7） |

- **NPC `base_name` = 文件名（去 `.lua`）**，与所在子目录无关，引擎按扫描树建索引；
  同名文件撞索引。`add_object("npc", "<脚本文件名>")` 用的就是这个裸名。
- room 的 `name` 建中文地名索引，`load("room", "<房间中文名>")` 直接可用；
  `_roomcheck.ps1` 查重名与断链。

## 2. NPC 回调签名表

```lua
return {
    create        = function(self) end,                       -- 属性、注册询问；先于 setup
    setup         = function(self) end,                       -- 被接管时需 self:base_setup()
    init          = function(self, me) end,                   -- 玩家进入 NPC 所在房间时
    do_talk       = function(self, me, ask) end,              -- 返回非 0 接管；回退 self:base_do_talk(me, ask)
    handle_action = function(self, comm, me, arg) end,        -- 菜单/命令截获，非 0 终止命令链
    handle_action4= function(self, comm, me, arg, tar) end,   -- 四参版（带目标 id）
    accept_object = function(self, me, item) end,             -- 1 收 / 0 拒
    do_look       = function(self, me) end,                   -- 被观察
    die           = function(self) end,                       -- 死亡结算（战斗环节的判定主场）
    finish_kill / hit_ob / attack / accept_fight = ...,      -- 战斗链
    chat_msg      = function(self) end,                       -- 闲聊，需配 chat_chance
    chat_msg_combat= function(self) end,                      -- 战斗闲聊，需配 chat_chance_combat
}
```

## 3. 状态 API（玩家 dbase）

```lua
me:set(key, value)          -- 持久袋；me:set(key, value, "T") 临时袋（下线即失）
me:query(key)               -- 数值，缺省 0；me:query(key, "T")
me:querystr(key[, "T"])     -- 字符串，缺省 ""
me:del(key[, "T"])          -- del 沿 "/" 递归：me:del("ry") 清整棵子树
me:add(key, delta)          -- 数值累加
```

- 推进中的段状态用 `"T"`；完成标记、防重复水位用持久。
- 判定一律 `~= 0` / `== 0`（Lua 里 `0` 为真）；`querystr` 判空用 `== ""`。
- 任务道具上的标记（`set("<任务标记>", 1)`）配 `set("owner1", me:id(1))` 防串号。

## 4. 询问、对话与菜单

```lua
self:set_inquiry("话题", "字面回答")            -- 只是预置文本回答
self:set_inquiry_func("话题", "函数名")          -- 回调：调用脚本 table 里的同名函数
self:send_menu(me)                             -- 发送前必须先 add_menu_item
self:add_menu_item("显示文字", "命令", me)
```

- **回调必须用 `set_inquiry_func`**。`set_inquiry(话题, "do_xxx")` 会让玩家
  看到字面 `do_xxx`（dataset 存量有约 47 处这种写法，新建一律不学）。
- 回调函数返回**非 nil 字符串**才会 `say` 并弹菜单；返回空串只弹菜单。
  返回的字符串由引擎代说（以说话人标签呈现），句内要不要再写「X道：……」
  随基准句。
- **空 `send_menu` = 无输出**（刻意用来"只说不弹"，或干脆别调）。
- 菜单命令两种落点：
  - 裸关键词（`"wen"`、`"y"` 这类短词）→ 点击后回灌为 `ask` 命令，回到 `do_talk(me, ask)`；
    引擎自动生成的询问菜单项就是这种。
  - `"$0动词 $1"` → 目标截获进 `handle_action(comm, me, arg)`；
    **必须带 `$1`**（目标槽），裸动词不进 `handle_action`。
    房间菜单同理走房间的 `handle_action`。
- 跨段/延时转移：`self:call_out("函数名", 秒, object_id())`（传函数值），
  撤销用 `self:remove_call_out("fn")`。

## 5. 战斗环节范式

**开怪**（`ask` 或 `init` 进房触发）：

```lua
message("vision", "XX冷笑一声：『打赢我再说。』", player)
player:set("<前缀>/fight", 1, "T")
self:set("owner", me:id(1))          -- 归属：奖励算给开怪人
self:kill_ob(player); player:kill_ob(self)
```

**结算**（写在 NPC `die` 里，不看"打赢"标志）：

```lua
local me = find("object", self:query("last_damage_from", "T"))
if me and me:query("<前缀>/fight", "T") ~= 0 and self:querystr("owner") == me:id(1) then
    -- 发推进消息、置完成位、发奖
end
self:die("base")                     -- 让默认死亡逻辑收尾
```

- 奖励直接进包：`local bot = load("item", "模板"); bot:set_name(...); bot:move(me)`
- 要玩家 `get`：`bot:move(self:environment())`
- 进房即战：`init(self, me)`（引擎在玩家进入房间视野时调）
- 房间门禁/副本房：`valid_leave` 无状态位则踢回；有守卫则
  `load("item", "fight_room")` 建战斗房（存量任务的房间门禁范式）

### 5.1 战力分档换算（开怪点实时算）

档位 = 对进场玩家的战力百分比（阶段表定，沿链 90%→110% 递增、总 BOSS
上探）。在开怪点读进场玩家换算，三把锚——等级、`max_hp`、同名技能等级
——**全取进场玩家自己的数值**；写死绝对数值只对一个等级段成立：

```lua
-- init / 开怪回调里，me = 进场玩家
local tier = 0.9                          -- 本段档位，取自阶段表
self:set("level", math.floor(me:query("level") * tier))    -- 显式设，截断 exp2level(combat_exp)
self:set("max_hp", math.floor(me:query("max_hp") * tier))  -- 血量锚：玩家 max_hp
self:set("hp", self:query("max_hp"))                      -- 换算后补满，别留旧档残血
local base = me:query_skill("sword")      -- 技能锚：玩家同名技能等级
if base == 0 then base = <调研惯例值> end  -- 玩家没练过该技能 → 回退 NPC 惯例值
self:set_skill("sword", math.floor(base * tier))
-- combat_exp 不随档位抬：它会经 exp2level 推高等级，玩家伤害在
-- Attack.cpp 的 defense factor 循环里被连砍 1/3，档位越高玩家越打不动
```

- 玩家没练过该技能（`query_skill` 取 0）→ 回退该 NPC 的调研惯例值，
  避免技能归零变木桩；回退档与换算结果写进交付说明。
- **强度落点是 `max_hp` 与 `set_skill`**：两者直接进战斗结算，
  不经 `combat_exp` → `level` 的推导链，不会反过来扣玩家伤害。
- 换算放在**开怪点**（`init` 或开怪回调），不放 `create`——`create`
  时进场玩家还没出现，拿不到 `me`。
- 总 BOSS 的上探同样只乘 `max_hp` / `set_skill`，`combat_exp` 照旧不动。

### 5.2 攻防位映射（复用 NPC 先对账）

复用的 NPC 学了高级技能，还要把攻防槽位映射上去（`skill_map`），战斗结算
才走它：攻击位取映射值，没映射就回落攻击位本身的基础技能（取值见
`src/combat/Attack.cpp`），练到手的高级技能与档位换算出来的技能等级都不
进结算——等于白练。

```lua
-- create 里对号入座：技能的 usages 声明它能站哪些槽位
self:skill_map("set", "club", "mou_qiang_fa") -- usages 含 club 的枪法
self:skill_map("set", "parry", "mou_qiang_fa") -- usages 含 parry 时同站招架位
```

- 只映射该 NPC 真学过、且 `usages` 声明了该槽位的技能；学了高级身法、
  高级内功而不映射，同样丢该槽位的招式表与比率。
- 没有高级内功而 `mp_factor > 0` 时，把 `force` 恒等映射到自身——内功
  反震的 `hit_ob` 只在映射非空时执行；`mp_factor` 为 0 时该映射无机械
  效应。
- 映射与档位换算正交：换算按技能等级做乘法、不碰映射表；映射齐全，
  换算才落到真正进结算的技能上。

### 5.3 出招能力（复用不会出绝招的 NPC 时补齐）

战斗段的对手要会出绝招，只会平砍打不出档位差距。复用既有 NPC 而原
NPC 没有出招能力时，在其 `create` 补两件：

```lua
self:set("chat_chance_combat", 20)      -- 战斗中自动出招概率(%)
...
chat_msg_combat = function(self)        -- 回调只收 self，不带进场玩家参
    -- 第二参 1 = 战斗房内选对手为目标；0 = 对自身（回血类招）
    self:perform_action("sword qi", 1)
end
```

- 招名取该 NPC 已配技能注册的绝招（技能脚本 `add_magic` 注册的招，
  如 `"sword qi"`、`"force roar"`）；`perform_action` 返回 1 才是真出手，
  脚本可据此分流（低血自救这类）。
- 出招清单对齐同类存量战斗 NPC 的惯例档（概率、招式组合），别自创概率。

### 5.4 新增 NPC 的内功/轻功补位

新增 NPC 的内功、轻功线先按 dataset 惯例判归属（grep 存量 NPC 的
`set_skill` / `skill_map` 即可看出线跟着什么走）；惯例判不出明确归属的，
用 `lua-default/skill/high` 的公共高级线补位——内功、轻功两条都
**不留空槽**：空着则 force/dodge 只剩基础线进结算，高级技能的招式与
比率全不体现（§5.2）。

```lua
-- create 里与其余技能同批配置；set_skill 在前，skill_map 只认已在手的技能
self:set_skill("force", lvl)             -- 基本内功打底
self:set_skill("qigong", lvl)            -- 气功（lua-default/skill/high/qigong.lua）
self:skill_map("set", "force", "qigong")
self:set_skill("dodge", lvl)             -- 基本轻功打底
self:set_skill("babu_ganchan", lvl)      -- 八步赶蝉（lua-default/skill/high/babu_ganchan.lua）
self:skill_map("set", "dodge", "babu_ganchan")
```

- `lvl` 取该 NPC 配其余技能的同一惯例值——它是换算前的底与玩家没练过
  对应技能时的回退档（§5.1）。
- 两条技能经 `default_script_root` 兜底解析，dataset 未自带同名技能即可取到。
- 补位只落在**新增** NPC 上：复用既有 NPC 走 §5.2 对账，它的既有技能线不动。

## 6. 交付环节范式（accept_object）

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
load("room", "<中文名>")             -- 瞬移：room_obj 可传给 npc:move / me:move
```

- 出口只由 `add_object("door", ...)` 声明构成，引擎按 door 列表生成出口，
  `_roomcheck.ps1` 校验的也正是这些引用。
- 机关/提示写在 `do_look`（观察时给菜单与台词）、`handle_action`（执行动词）、
  `valid_leave`（把关）。
- 路线可达性：相邻房间 door 互指 + `_roomcheck.ps1` 零断链。

## 8. 发奖原语

```lua
who:add("combat_exp", exp)           -- 经验
who:add("repute", repute)            -- 声望
who:update_me() / who:flush_my_info()  -- 刷新面板
tell_object(me, "文本")               -- 私发
message("vision", "文本", me)         -- 当前场景可见
message("channel", "news", "文本", me)
do_channel(self, nil, "chat|sys|news", "文本")
load("item", "<模板>"):move(me)       -- 发物品
```

**消息原语分工**：台词进 `self:say`（带说话人标签）；两人动作的场景叙述进
`message("vision", 文本, me, you)`——`$N` = 第一人（对本人渲染为「你」），
`$n` = 第二人，全场景可见；只给当事人看的提示（得物、结算、私语）用
`tell_object`。动作叙述不进 `say`，否则挂上说话人标签，读起来像 NPC 念旁白。

公式与模板见 `reward-rules.md`。

## 9. 硬规则（写码前通读）

1. **不 `self:do_xxx()` 调脚本自定义函数**：`self` 是 C++ userdata，
   方法表里只有绑定方法，找不到就静默回退基类——菜单点了毫无反应。
   同文件用 `local function` 直调；跨文件把函数当值传。
2. **回调注册用 `set_inquiry_func`**（§4）。
3. **`send_menu` 前先 `add_menu_item`**；要"点击即生效"的菜单命令写
   `"$0动词 $1"`。
4. **出口用 `add_object("door", ...)`**，room `name` 全局唯一，
   NPC `base_name` = 文件名。
5. **状态判定 `~= 0`**，字符串判空 `== ""`。
6. **收下即用的物品在 `accept_object` 里须 `destruct(ob)`**；不 `destruct`
   则物品移交 NPC 手上（§6）。
7. **奖励只写在完成点**，用状态位 + 水位键防重复（同一次完成不重复发）。
8. **每段推进发唯一消息**（专名 + 固定动词），段内动作幂等。
9. **注释只写设计理由**：测试计划、剧本、覆盖率、文档编号这类依据
   不进注释；迁移记录与版本痕迹也不写。
10. **命名**：Lua `snake_case`，文件名 = 对象 `base_name`；
    常量 `UPPER_SNAKE`。
11. **编码** UTF-8 无 BOM；单文件 ≤ 500 行、单函数 ≤ 50 行，
    超了就把该任务的推进函数拆到独立文件。
12. **不给 workspace 留测试用的错误脚本**；要试就在临时目录用完即删。

## 10. 常见坑速查

| 症状 | 病因 | 动作 |
|---|---|---|
| 玩家问话题，看到 `do_xxx` 字样 | 用了 `set_inquiry` 传函数名 | 改 `set_inquiry_func` |
| 菜单点了变"未知的命令" | `self:do_xxx()` 静默失败，或命令缺 `$1` | `local function` / 补 `"$0动词 $1"` |
| `send_menu` 后没反应 | 之前没 `add_menu_item`，或菜单为空 | 先加项 |
| 想消耗的任务物却落到 NPC 手上 | `accept_object` 返回 1 没 `destruct` | 收下即用须 `destruct(ob)` |
| 提示「对方不要你的东西」 | `accept_object` 没进接受分支（返回 0） | 对上任务物与状态位后 `return 1` |
| 房间校验报 UNRESOLVED / duplicate | door 指向不存在的房间名 / room `name` 重复 | 对齐真实 `name` |
| `--check-lua` 报未定义全局 | 用了没绑定的函数或拼错 | 改用存量用法里出现过的函数 |
| 重复接任务 / 重复领奖 | 无水位键 | 持久 `age` 水位 + 完成标记 |
| 玩家卡在半路无法继续 | 段状态依赖一次性消息 | 段状态可重入：重发 ask/look 能续上 |

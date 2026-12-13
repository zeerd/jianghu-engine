# NPC 脚本（npc）

> 事实来源：`lua-sample/npc/*.lua`、`lua-default/npc/*.lua` 及头注；
> dataset 侧以存量 NPC 为准，冲突时以代码为准。

## 1. 调研

- 按职能 grep（店小二/掌柜/师父/守卫…），同职能存量优先复用或改造。
- 读同类 NPC 的回调写法：聊天型看 `sample_guide`，战斗型看
  `sample_bandit_low`，商人看 `sample_vendor`。
- 新 NPC 文件名 grep 查重（`base_name` = 文件名，同名撞索引）；
  反查哪些房间 `add_object("npc", ...)` 摆了同名者。

## 2. 骨架

两种等价写法，跟 dataset 存量走：

```lua
-- 写法一：表模块（lua-sample 常用）
local npc = {}
function npc.create(self) ... end
function npc.do_talk(self, me, ask) ... end
return npc

-- 写法二：内联 return 表
return {
    create = function(self) ... end,
    do_talk = function(self, me, ask) ... end,
}
```

`create` 里的基本属性：

```lua
self:set_name("中文名", "pin yin")     -- 中文名 + /t 用英文 id
self:set("title", "山脚向导")
self:set("gender", "男性")
self:set("age", 55)
self:set("long", "外观描述……")
self:set("attitude", "friendly")
self:set("chat_chance", 5)             -- 闲聊概率(%)，需配 chat_msg
```

战斗型另设 `level` / `combat_exp` / `max_hp` / `hp` / `race`，
见 `lua-sample/npc/sample_qingshe.lua`。

## 3. 回调表

```lua
create         = function(self) end,                    -- 属性、注册询问；先于 setup
setup          = function(self) end,                    -- 被接管时需 self:base_setup()
init           = function(self, me) end,                -- 玩家进入 NPC 所在房间时
do_talk        = function(self, me, ask) end,           -- 返回非 0 接管；回退 self:base_do_talk(me, ask)
handle_action  = function(self, comm, me, arg) end,     -- 菜单/命令截获，非 0 终止命令链
handle_action4 = function(self, comm, me, arg, tar) end,-- 四参版（带目标 id）
accept_object  = function(self, me, item) end,          -- 1 收 / 0 拒
do_look        = function(self, me) end,                -- 被观察（定义后完全接管）
die            = function(self) end,                    -- 死亡结算
chat_msg       = function(self) end,                    -- 闲聊，需配 chat_chance
chat_msg_combat= function(self) end,                    -- 战斗闲聊，需配 chat_chance_combat
relay_say      = function(self, me, msg) end,           -- 玩家定向 say 时
finish_kill / hit_ob / attack / accept_fight = ...,    -- 战斗链
```

**接管与回退**：定义了钩子即接管，想保留基座行为就显式回退
（`self:base_do_talk(me, ask)`、`self:base_setup()`）。

## 4. 询问与菜单

```lua
self:set_inquiry("话题", "字面回答")        -- 只是预置文本回答
self:set_inquiry_func("话题", "函数名")     -- 回调：调脚本 table 里的同名函数
self:add_menu_item("显示文字", "命令", me)
self:send_menu(me)
```

- **回调必须用 `set_inquiry_func`**：`set_inquiry(话题, "do_xxx")`
  会让玩家看到字面 `do_xxx`（dataset 存量有旧写法，新建一律不学）。
- 回调返回**非 nil 字符串**才会 `say` 并弹菜单；返回空串只弹菜单。
- **空 `send_menu` = 无输出**；`send_menu` 前必须先 `add_menu_item`。
- 菜单命令两种落点：
  - 裸关键词 → 点击回灌为 `ask`，回到 `do_talk(me, ask)`；
  - `"$0动词 $1"` → 进 `handle_action(comm, me, arg)`，
    **必须带 `$1`**（目标槽），裸动词不进 `handle_action`。
- 延时/跨段：`self:call_out("函数名", 秒, object_id())`（传函数值），
  撤销 `self:remove_call_out("fn")`。

## 5. 死亡接管

脚本定义 `die` 即**整个接管**死亡，顺序固定：

```lua
function npc.die(self)
    -- 1. 先做掉落/结算
    -- 2. 后 self:die("base") 回链标准死亡流程
end
```

- **不回链 `die("base")` 就既不掉尸体、也不结算击杀经验**
  （例外：镜像 NPC 一类刻意不回链的，见 `mirror_base` 装配注释）。
- 击杀者判定：`find("object", self:query("last_damage_from", "T"))`
  + 归属键 `self:querystr("owner") == me:id(1)`。
- 固定击杀经验写 `set("nk_bonus", N)`，由 `hooks.pre_kill_reward` 挂点入账
  （不受 nk_gain 历练折算影响）；挂点契约见 `references/data.md`。

## 6. 战斗 NPC 要点

- `chat_chance_combat` 控制战斗中自动出招概率，`chat_msg_combat()`
  里调 `perform_action()` 出绝招
  （`lua-sample/npc/sample_bandit_low.lua`）。
- 动物无技能体系：`self:set_beast_verbs({ "poke" })` 白名单取内置动作。
- 记仇 vs 切磋：`/kill` 双向 `set_killer` 记入追杀名单，
  `/fight` 不碰名单；读法 `is_killing`、销账 `remove_all_killer`。
- 镜像 NPC：`require("npc.mirror_base")` + 文件末尾
  `mirror_base.install(npc)`——**必须在全部脚本定义之后调用**
  （install 只补缺省钩子，早调会被覆盖逻辑反转）；
  `make_mirror` 经模块引用调用（不是 `self:` 方法），且不设名字，
  抄完必须把名字写回来。

## 7. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| 玩家问话题看到 `do_xxx` 字样 | 用 `set_inquiry` 传了函数名 | 改 `set_inquiry_func` |
| 菜单点了没反应 | `self:do_xxx()` 静默失败，或命令缺 `$1` | 同文件 `local function` 直调；补 `"$0动词 $1"` |
| `send_menu` 后无输出 | 之前没 `add_menu_item`，或菜单为空 | 先加项 |
| NPC 不死/不死透 | `die` 掉落后没回链 `die("base")` | 按 §5 顺序补回链 |
| 同名 NPC 行为错乱 | 文件名撞索引 | 改文件名（= `base_name`） |
| 镜像 NPC 钩子不生效 | `install` 调在自定义函数之前 | 移到全部定义之后 |
| 收了东西却还在玩家包里 | `accept_object` 返回 1 没 `destruct` | 收下即用必须 `destruct(ob)` |

# NPC 脚本（npc）

> 参考资料：`lua-sample/npc/*.lua`、`lua-default/npc/*.lua` 及其文件头注释。
> dataset 以既有 NPC 为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 按职能检索，例如店小二、掌柜、师父、守卫，优先复用或修改同职能 NPC。
- 阅读同类 NPC 的回调：聊天型参考 `sample_guide`，战斗型参考
  `sample_bandit_low`，商人参考 `sample_vendor`。
- 检索新 NPC 文件名，确保没有重复；`base_name` 等于文件名，同名会发生索引冲突。
- 查找 NPC 被哪些房间使用时，分别检索三处：`npcs` 声明、
  `add_object("npc", ...)`、`load("npc", ...)` + `move`。最后一种是临时 NPC，
  只检索 `add_object` 会漏掉，见 `room.md` §4.2。

## 2. 基本结构

以下两种写法等价，按 dataset 的既有习惯选择：

```lua
-- 写法一：表模块（lua-sample 常用）
local npc = {}
function npc.create(self) ... end
function npc.do_talk(self, me, ask) ... end
return npc

-- 写法二：直接返回表
return {
    create = function(self) ... end,
    do_talk = function(self, me, ask) ... end,
}
```

两种写法都把 `create` 放在第一个函数位置，其余回调按调用顺序排在后面；`require`
和 `create` 需要调用的局部辅助函数放在文件开头。文件头第一行写文件名与中文名，
随后说明 NPC 的用途。

`create` 中常用的基本属性：

```lua
self:set_name("中文名", "pin yin")     -- 中文名 + /t 使用的英文 id
self:set("title", "山脚向导")
self:set("gender", "男性")
self:set("age", 55)
self:set("long", "外观描述……")
self:set("attitude", "friendly")
self:set("chat_chance", 5)             -- 闲聊概率(%)，需配 chat_msg
```

战斗 NPC 还需要设置 `level`、`combat_exp`、`max_hp`、`hp`、`race` 等，
参考 `lua-sample/npc/sample_qingshe.lua`。

## 3. 回调表

```lua
create         = function(self) end,                     -- 属性、注册询问；先于 setup
setup          = function(self) end,                     -- 覆盖时需调用 self:base_setup()
init           = function(self, me) end,                 -- 玩家进入 NPC 所在房间时
do_talk        = function(self, me, ask) end,            -- 返回非 0 接管；回退 self:base_do_talk(me, ask)
handle_action  = function(self, comm, me, arg) end,      -- 菜单/命令截获，非 0 终止命令链
handle_action4 = function(self, comm, me, arg, tar) end, -- 四参版（带目标 id）
accept_object  = function(self, me, item) end,           -- 1 收 / 0 拒
do_look        = function(self, me) end,                 -- 被观察（定义后完全接管）
die            = function(self) end,                     -- 死亡处理
chat_msg       = function(self) end,                     -- 闲聊，需配 chat_chance
chat_msg_combat = function(self) end,                    -- 战斗闲聊，需配 chat_chance_combat
relay_say      = function(self, me, msg) end,            -- 玩家定向 say 时
finish_kill / hit_ob / attack / accept_fight = ...,     -- 战斗流程
```

**覆盖与基类行为**：脚本定义某个回调后，就会替代对应的默认处理。需要保留基类
行为时，显式调用 `self:base_do_talk(me, ask)`、`self:base_setup()` 等基类函数。

## 4. 询问与菜单

```lua
self:set_inquiry("话题", "字面回答")        -- 预置文本回答
self:set_inquiry_func("话题", "函数名")     -- 调用脚本 table 中的同名函数
self:add_menu_item("显示文字", "命令", me)
self:send_menu(me)
```

- **回调必须使用 `set_inquiry_func`**。`set_inquiry(话题, "do_xxx")` 会把
  `do_xxx` 作为回答直接显示给玩家。既有代码中的旧写法不要沿用。
- 回调返回非 nil 字符串时，引擎会通过 `say` 显示该字符串并弹出菜单；返回空串时
  只弹菜单。
- 没有菜单项时调用 `send_menu` 不会显示菜单；调用前必须先 `add_menu_item`。
- 菜单命令有两种写法：
  - 裸关键词：点击后作为 `ask` 命令回到 `do_talk(me, ask)`。
  - `"$0动词 $1"`：进入 `handle_action(comm, me, arg)`。必须带 `$1` 目标参数，
    裸动词不会进入 `handle_action`。
- 延时或跨阶段调用：`self:call_out("函数名", 秒, object_id())`（传函数值）；
  撤销使用 `self:remove_call_out("fn")`。

## 5. 自定义死亡处理

脚本定义 `die` 后会完全替代默认死亡处理，按以下顺序编写：

```lua
function npc.die(self)
    -- 1. 先处理掉落和任务结算
    -- 2. 再调用基础死亡流程
    self:die("base")
end
```

- **不调用 `self:die("base")`，就不会生成尸体，也不会结算击杀经验**。
  镜像 NPC 等会刻意不调用基础流程，这类例外见 `mirror_base` 的模块注释。
- 击杀者通过 `find("object", self:query("last_damage_from", "T"))` 查找，
  并用 `self:querystr("owner") == me:id(1)` 核对归属。
- 固定击杀经验使用 `set("nk_bonus", N)`，由 `hooks.pre_kill_reward` 发放，
  不经过 `nk_gain` 历练折算；钩子接口见 `references/data.md`。

## 6. 战斗 NPC 要点

- `chat_chance_combat` 控制战斗中自动出招的概率，在 `chat_msg_combat()` 中调用
  `perform_action()` 使用绝招，参考 `lua-sample/npc/sample_bandit_low.lua`。
- 没有技能体系的动物通过 `self:set_beast_verbs({ "poke" })` 指定允许使用的内置动作。
- `/kill` 会双向调用 `set_killer`，将对方加入追杀名单；`/fight` 不修改该名单。
  查询追杀名单用 `is_killing`，清除用 `remove_all_killer`。
- 镜像 NPC 使用 `require("npc.mirror_base")`，并在文件末尾调用
  `mirror_base.install(npc)`。**必须等全部自定义函数定义完再调用 `install`**：
  它只补充缺失的回调，提前调用会使后续定义覆盖错误的函数。
- `make_mirror` 通过模块调用，不是 `self:` 方法；它不会设置名称，创建镜像后
  必须重新设置名称。

## 7. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 玩家询问话题时看到 `do_xxx` | 用 `set_inquiry` 传了函数名 | 改用 `set_inquiry_func` |
| 菜单点击后没有反应 | `self:do_xxx()` 静默失败，或命令缺 `$1` | 同文件用 `local function` 直接调用，或补 `"$0动词 $1"` |
| `send_menu` 后没有菜单 | 之前没有 `add_menu_item`，或菜单为空 | 先添加菜单项 |
| NPC 没有正常死亡或没有完整结算 | 自定义 `die` 处理掉落后未调用 `die("base")` | 按 §5 调用基础死亡流程 |
| 同名 NPC 行为混乱 | 文件名重复导致索引冲突 | 修改文件名，即 `base_name` |
| 镜像 NPC 回调不生效 | 在自定义函数之前调用了 `install` | 移到全部函数定义之后 |
| 收下物品后仍留在玩家包里 | `accept_object` 返回 1 但没有 `destruct` | 收下即用时调用 `destruct(ob)` |

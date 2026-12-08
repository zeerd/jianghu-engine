# 技能脚本（skill）

> 事实来源：`lua-sample/skill/*.lua`、`lua-default/skill/**` 及头注；
> dataset 侧以存量技能为准，冲突时以代码为准。

## 1. 调研

- 列 `skill\**\*.lua`，同系（剑/拳/内功…）挑结构最接近的作模板。
- 看基础技能是否已在 `lua-default/skill/basic/`（按 script_root →
  default_script_root 回退加载，**基础技能通常不用重写**）。
- 新技能名 grep 查重（文件名 = 技能名，学习/激发按它引用）。

## 2. 骨架

```lua
-- <技能名>.lua
return {
    create = function(self)
        self:set_name("中文技能名")
        -- 绝招注册（可选）：add_magic(类型, 招名, 耗时, 威力, 施放目标, 战斗限制, 回调)
        self:add_magic("qi", "剑气三连", 100, 100, CAST_TO_OTHER, CAST_IN_COMBAT, "do_qi")
    end,

    query_action = function(self, me) ... end,      -- 出招表
    valid_enable = function(self, usage) ... end,   -- 能激发到哪些槽
    valid_learn  = function(self, me) ... end,      -- 学习准入
    practice_skill = function(self, me) ... end,    -- 练习准入与代价
}
```

代表：`lua-sample/skill/sword_adv.lua`（战斗技能全套）、
`lua-sample/skill/qingyun_xinfa.lua`（知识类最小实现）。

## 3. 出招表（query_action）

按等级挑招：返回一张表的随机/条件选取，条目字段：

```lua
query_action = function(self, me)
    local level = me:query_skill("sword_adv", 1)
    local actions = {
        { action = "$N使一招「白虹贯日」，手中$w化作一道寒光，直取$n。",
          dodge = -40, damage = 80,  lvl = 0 },
        { action = "……", dodge = -30, damage = 120, lvl = 20 },
    }
    -- 找到 lvl < level 的最高档，从该档及以下随机取一招
    ...
    return { action = a.action, dodge = a.dodge, damage = a.damage }
end
```

- `action` 是战报模板：`$N` 攻方、`$n` 守方、`$w` 武器。
- `dodge` 负值 = 削闪避；`damage` 基础伤害；`lvl` 解锁等级。

## 4. 准入三件套

| 钩子 | 语义 | 写法要点 |
|---|---|---|
| `valid_enable(self, usage)` | 能激发到哪些槽 | `return (usage == "sword" or usage == "parry") and 1 or 0` |
| `valid_learn(self, me)` | 能不能学 | 查前置技能（`me:query_skill("sword", 1)`）、查手持武器（`me:query_weapon()` + `skill_type`）；拒绝用 `notify_fail("……")` |
| `practice_skill(self, me)` | 练习代价/门槛 | 扣血扣蓝后 `return 1` |

- **知识类**（`type = function(self) return "knowledge" end`）：
  不入战斗链、不占 enable/prepare 槽，`valid_learn` 可只看师承
  （`qingyun_xinfa.lua`）。

## 5. 绝招（add_magic 回调）

```lua
do_qi = function(self, me, target)
    if not target or not target:is_character() then
        return notify_fail("只能对战斗中的对手使用。")
    end
    -- 前置逐项判定（修为、内力、武器、激发、组合准备）→ 不满足 notify_fail
    me:add("mp", -100)
    combat_attack("normal", me, target, TYPE_QUICK)   -- 武器招
    combat_attack("unarmed", me, target, "hand", TYPE_QUICK)  -- 空手招（指定攻击位）
    me:improve_skill("sword_adv", 1 + me:query("level") // 5, 1)  -- 攒熟练度
    me:start_busy(1 + math.random(0, 1))              -- 收招硬直
    return 1
end
```

- `combat_attack` 第三参是攻击位/武器位，第四参是招式类型
  （`TYPE_QUICK` 常规快击 / `TYPE_HIT` 必中档——后者配
  `finish_sure_hit` 标记的武器做收尾保底）。
- 组合绝招两半各有独立前置，**缺一即整招不发**（剑气三连写法）。
- 攒熟练度 `improve_skill(技能名, n, weak_mode)`：
  `weak_mode = 1` 只累计不即时升级（突破 NPC 上限的方案），
  `0` 满了自动升级。

## 6. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| 技能学不了 | `valid_learn` 前置没对齐（基础技能等级/手持武器 `skill_type`） | 对照模板逐项核 |
| 激发不到槽 | `valid_enable` 没含该 usage | 补槽位判断 |
| 绝招点了没反应 | 前置判定全走 `notify_fail`，或回调名与 `add_magic` 第七参不一致 | 核回调名 |
| 出招全一样 | `query_action` 没按 level 分档 | 按 §3 分档 |
| 知识技能占了战斗槽 | 没声明 `type = "knowledge"` | 补 `type` 钩子 |
| `--check-lua` 报未定义全局 | 用了没绑定的战斗原语 | 改用存量技能里出现过的写法 |

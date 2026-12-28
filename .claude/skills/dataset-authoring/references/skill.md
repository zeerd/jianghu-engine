# 技能脚本（skill）

> 参考资料：`lua-sample/skill/*.lua`、`lua-default/skill/**` 及其文件头注释。
> dataset 以既有技能为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 列出 `skill\**\*.lua`，按剑、拳、内功等类别选择结构最接近的模板。
- 检查基础技能是否已存在于 `lua-default/skill/basic/`。加载时先查
  `script_root`，未找到再查 `default_script_root`，因此基础技能通常无需重写。
- 检索新技能名，确保没有重复；文件名就是技能名，学习和激发时按它引用。

## 2. 基本结构

```lua
-- <技能名>.lua
return {
    create = function(self)
        self:set_name("中文技能名")
        -- 注册绝招（可选）：add_magic(类型, 招名, 耗时, 威力, 施放目标, 战斗限制, 回调)
        self:add_magic("qi", "某绝招", 100, 100, CAST_TO_OTHER, CAST_IN_COMBAT, "do_qi")
    end,

    query_action = function(self, me) ... end,      -- 出招表
    usages = { "sword", "parry" },                  -- 可配置到哪些技能槽位
    valid_learn  = function(self, me) ... end,      -- 学习条件
    practice_skill = function(self, me) ... end,    -- 练习条件与代价
}
```

`create` 是返回表的第一个函数，`query_action`、`valid_learn`、`practice_skill`
以及 `do_qi` 等绝招回调按调用顺序排在它后面。文件头第一行写文件名与中文技能名，
随后说明技能用途。

示例：`lua-sample/skill/sword_adv.lua` 包含完整战斗技能，
`lua-sample/skill/qingyun_xinfa.lua` 演示知识类技能的最小实现。

## 3. 出招表（`query_action`）

根据技能等级选择招式，可以从符合条件的招式中随机或按条件返回。条目字段如下：

```lua
query_action = function(self, me)
    local level = me:query_skill("sword_adv", 1)
    local actions = {
        { action = "$N使出一招，手中$w化作一道寒光，直取$n。",
          dodge = -40, damage = 80,  lvl = 0 },
        { action = "……", dodge = -30, damage = 120, lvl = 20 },
    }
    -- 找到 lvl < level 的最高等级条目，从该等级及以下的招式中随机选择
    ...
    return { action = a.action, dodge = a.dodge, damage = a.damage }
end
```

- `action` 是战报模板：`$N` 表示攻方，`$n` 表示守方，`$w` 表示武器。
- `dodge` 为负值时降低对方闪避；`damage` 是基础伤害；`lvl` 是解锁等级。

## 4. 技能槽位与学习、练习条件

| 字段或回调 | 含义 | 写法 |
|---|---|---|
| `usages` | 可配置到哪些技能槽位 | `usages = { "sword", "parry" }`；静态列表，由引擎判断能否配置 |
| `unarmed` | 该技能类别是否算空手 | `unarmed = true`；引擎只在技能类别上查询，例如 `skill_map` 槽位反查、空手施法，因此通常只有基础技能需要写；默认 `false` |
| `str_bonus` | 技能等级是否计入力量加成 | `str_bonus = true`；`query_unarmed` 遍历角色已学技能并查询该字段，计入 `attr("str")`，继而影响攻击和 `max_encumbrance`；默认 `false` |
| `valid_learn(self, me)` | 是否能学习 | 检查前置技能 `me:query_skill("sword", 1)`、手持武器 `me:query_weapon()` 和 `skill_type`；拒绝时使用 `notify_fail("……")` |
| `practice_skill(self, me)` | 练习条件和代价 | 扣除气血、内力等代价后 `return 1` |

- `unarmed`、`str_bonus` 和 `usages` 都是**返回表中的静态字段**，加载时读取，
  不要写成 `self:set("unarmed", 1)`。`set` 修改的是运行期间的 dbase 状态，
  不能声明技能类别的固有特性。
- 既有声明见 `lua-default/skill/basic/`。其中 `leg` 显式设置
  `str_bonus = false`，说明腿法虽然算空手，但不计入力量加成。基础技能通常无需
  重写，只有新增技能类别时才需要补充这些字段。
- **知识类技能**使用 `type = function(self) return "knowledge" end`，不参与
  战斗流程，也不占用 `enable`/`prepare` 槽位；`valid_learn` 可以只检查师承，
  参考 `qingyun_xinfa.lua`。

## 5. 绝招（`add_magic` 回调）

```lua
do_qi = function(self, me, target)
    if not target or not target:is_character() then
        return notify_fail("只能对战斗中的对手使用。")
    end
    -- 逐项检查修为、内力、武器、技能激发和组合准备；不满足时 notify_fail
    me:add("mp", -100)
    combat_attack("normal", me, target, TYPE_QUICK)   -- 武器招
    combat_attack("unarmed", me, target, "hand", TYPE_QUICK)  -- 空手招（指定攻击位）
    me:improve_skill("sword_adv", 1 + me:query("level") // 5, 1)  -- 增加熟练度
    me:start_busy(1 + math.random(0, 1))              -- 收招后的动作占用时间
    return 1
end
```

- `combat_attack` 的第三个参数是攻击位或武器位，第四个参数是招式类型：
  `TYPE_QUICK` 表示常规快击，`TYPE_HIT` 表示必中类型；后者可配合带
  `finish_sure_hit` 标记的武器，确保收尾攻击命中。
- 由两部分组成的组合绝招分别检查使用条件，任一条件不满足时都不施展。
- `improve_skill(技能名, n, weak_mode)` 用于增加熟练度：
  `weak_mode = 1` 时只累计、不立即升级，可用于突破 NPC 教导上限；
  `weak_mode = 0` 时熟练度足够后自动升级。

## 6. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 技能无法学习 | `valid_learn` 的前置条件不符合预期，例如基础技能等级或手持武器 `skill_type` | 对照模板逐项检查 |
| 技能无法配置到槽位 | `usages` 没有包含该技能类别 | 在列表中补充类别 |
| 空手组合或施法不识别新类别 | 没有声明 `unarmed`，或误写成 `self:set(...)` | 在基础技能返回表中设置 `unarmed = true` |
| 力量或负重未获得技能加成 | 没有声明 `str_bonus`，或误写成 `self:set(...)` | 在该技能返回表中设置 `str_bonus = true` |
| 绝招点击后没有反应 | 所有使用条件都进入 `notify_fail`，或回调名与 `add_magic` 第七个参数不一致 | 检查条件与回调名 |
| 每次出招都相同 | `query_action` 没有按 `level` 选择招式 | 按 §3 根据等级选择 |
| 知识技能占用战斗槽位 | 没有声明 `type = "knowledge"` | 补充 `type` 回调 |
| `--check-lua` 报未定义全局 | 使用了未绑定的战斗函数 | 改用既有技能中出现过的写法 |

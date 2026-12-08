# 状态脚本（condition）

> 事实来源：`lua-sample/condition/*.lua`、`lua-sample/README.md`
> 「状态体系」节；dataset 侧以存量状态为准，冲突时以代码为准。

## 1. 调研

- 列 `condition\*.lua`，挑同类（持续伤害 / 控制 / 增益）作模板。
- 找挂载方：grep `apply_condition("<条件名>"` 看谁会挂它、传什么拍数。
- 新条件名 grep 查重（**条件名即脚本名**，同名撞）。

## 2. 契约

**条件名即脚本名**：`condition/<条件名>.lua`，脚本返回 table，
引擎只调两个函数：

```lua
-- <条件名>.lua
return {
    -- 挂载瞬间调用一次；抛错则状态挂不上
    init = function(self, me)
        tell_object(me, "……进入状态的播报……")
        return 1
    end,

    -- 每次心跳调用一次；duration = 剩余拍数
    update_condition = function(self, me, duration)
        if duration <= 1 then
            -- 到期：返回 0（不带 CND_CONTINUE）→ 引擎清除该条件项
            return 0
        end
        -- 每拍效果……
        return CND_CONTINUE, duration - 1     -- 继续倒数
    end,
}
```

代表：`lua-sample/condition/snake_poison.lua`（叠加型伤害）、
`lua-sample/condition/drunk.lua`（倒计时状态变化）。

## 3. 拍数语义

- `duration` 单位是**心跳拍数**不是秒——角色心跳约每 5~9 秒一拍。
- 拍数换算设计意图写进注释（为什么是 N 拍）。
- **可叠加**：再次 `apply_condition("<条件名>", 当前值 + 增量)`
  累加 duration，吞越多持续越久（蛇毒写法）。

## 4. 挂载与摘除（物品/脚本侧）

```lua
me:apply_condition("<条件名>", 拍数)    -- 挂载/累加
me:apply_condition("<条件名>", 0)       -- 传 0：定向摘除这一项
me:clear_condition()                    -- 整表解状态（毒与醉一并散，贵）
```

- 挂载方通常在物品 `do_use` 里（毒药见 `references/item.md`）。
- 挂载时引擎按 `condition/who_<条件名>` 找施加者记录，供伤害原语
  吃施加者的毒术加成——见 §5。

## 5. 每拍效果的原语选择

```lua
me:receive_poison("hp", damage, "<条件名>")  -- wound 语义：扣气血上限 eff_hp，
                                             -- 并把当前气血压到其下；
                                             -- 第三参 = 条件名，按它找施加者
                                             -- 吃毒术加成，找不到按无归属
me:receive_damage("hp", damage)             -- 只扣当前气血 hp
```

- 两者都让气血往下走，路径不同：**持续侵蚀上限用 `receive_poison`**，
  只压当前血用 `receive_damage`。
- 每拍输出用 `tell_object(me, "……")`（只给当事人），
  场景叙述才用 `message("vision", ...)`。

## 6. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| 状态挂不上 | `init` 抛错，或条件名与文件名不一致 | 条件名即文件名；看日志修 `init` |
| 状态永不结束 | 返回 `CND_CONTINUE` 却没递减 duration | 返回 `CND_CONTINUE, duration - 1` |
| 状态比预期晚一拍才结束 | 到期分支返回 `CND_CONTINUE, 0` 而非 `0`（下拍才被清） | 到期分支直接返回 `0` |
| 毒伤不吃施加者加成 | `receive_poison` 第三参没传条件名 | 补第三参 |
| 摘不掉指定状态 | 用了 `clear_condition()` 整表解 | 定向摘用 `apply_condition(name, 0)` |
| 以为 duration 是秒 | 按秒设计拍数 | 按 §3 拍数语义重算 |

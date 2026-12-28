# 状态脚本（condition）

> 参考资料：`lua-sample/condition/*.lua`、`lua-sample/README.md` 的「状态体系」一节。
> dataset 以既有状态为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 列出 `condition\*.lua`，选择同类状态作为模板，例如持续伤害、控制或增益。
- 检索 `apply_condition("<条件名>"`，查找哪些脚本会添加该状态，以及传入多少
  心跳次数。
- 检索新条件名，确保没有重复；**条件名就是脚本文件名**。

## 2. 脚本接口

**条件名就是脚本文件名**：`condition/<条件名>.lua`。脚本返回 table，
引擎调用其中两个函数：

```lua
-- <条件名>.lua
return {
    -- 添加状态时调用一次；抛错会导致状态添加失败
    init = function(self, me)
        tell_object(me, "……进入状态的提示……")
        return 1
    end,

    -- 每次心跳调用一次；duration = 剩余心跳次数
    update_condition = function(self, me, duration)
        if duration <= 1 then
            -- 到期直接返回 0，引擎随即清除该状态
            return 0
        end
        -- 每次心跳的效果……
        return CND_CONTINUE, duration - 1
    end,
}
```

条件脚本没有 `create`，入口函数 `init` 放在返回表的第一个函数位置，
`update_condition` 排在它后面。文件头第一行写文件名与状态名，随后说明状态效果
与心跳次数依据。

示例：`lua-sample/condition/snake_poison.lua` 演示可叠加的持续伤害，
`lua-sample/condition/drunk.lua` 演示随倒计时变化的状态。

## 3. 心跳次数

- `duration` 的单位是**心跳次数，不是秒**。角色心跳约每 5～9 秒一次。
- 在注释中说明为什么选择该次数，以及它对应的设计时长。
- 需要叠加时，再次调用 `apply_condition("<条件名>", 当前值 + 增量)`，
  累加 `duration`。例如多次中毒会延长持续时间，参考 `snake_poison.lua`。

## 4. 添加与移除状态

```lua
me:apply_condition("<条件名>", 心跳次数)  -- 添加状态或累加持续时间
me:apply_condition("<条件名>", 0)         -- 只移除指定状态
me:clear_condition()                       -- 移除全部状态，包括毒和醉等
```

- 通常在物品的 `do_use` 中添加状态，毒药示例见 `references/item.md`。
- 添加状态时，引擎通过 `condition/who_<条件名>` 查找施加者记录，用于计算施加者的
  毒术加成，见 §5。
- `clear_condition()` 会同时移除其他状态；只需移除一个状态时使用
  `apply_condition(name, 0)`。

## 5. 每次心跳的效果函数

```lua
me:receive_poison("hp", damage, "<条件名>")  -- 降低气血上限 eff_hp，并将当前气血
                                             -- 限制在上限以内；第三参用于查找施加者
                                             -- 并计算其毒术加成，找不到则按无归属处理
me:receive_damage("hp", damage)             -- 只降低当前气血 hp
```

- 两者都会降低气血，但作用不同：**持续侵蚀气血上限用 `receive_poison`**，
  只降低当前气血用 `receive_damage`。
- 每次心跳的提示用 `tell_object(me, "……")`，只发给当事人；需要让整个场景看到时
  才使用 `message("vision", ...)`。

## 6. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 状态添加失败 | `init` 抛错，或条件名与文件名不一致 | 保持条件名与文件名一致，并根据日志修复 `init` |
| 状态永不结束 | 返回 `CND_CONTINUE` 但没有递减 `duration` | 返回 `CND_CONTINUE, duration - 1` |
| 状态比预期晚一次心跳才结束 | 到期时返回 `CND_CONTINUE, 0`，下一次心跳才被清除 | 到期时直接返回 `0` |
| 毒伤没有获得施加者加成 | `receive_poison` 没有传第三个条件名参数 | 补上条件名 |
| 无法只移除指定状态 | 使用了 `clear_condition()` 移除全部状态 | 改用 `apply_condition(name, 0)` |
| 状态持续时间严重不符 | 把 `duration` 当成秒数 | 按 §3 使用心跳次数重新计算 |

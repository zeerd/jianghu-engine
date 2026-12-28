# 物品脚本（item）

> 参考资料：`lua-sample/item/*.lua`、`lua-default/item/*.lua` 及其文件头注释。
> dataset 以既有物品为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 按用途检索既有物品，例如武器、药品、食物、容器、装备、陈设，选择同类模板。
- 检查可复用基类：`lua-default/item/food_base.lua`（食物）、
  `poison_base.lua`（毒药）、`liquid_base.lua`（容器）、
  `lua-sample/item/sample_book_common.lua`（秘籍）。
- 检索新文件名，确保没有重复；`base_name` 等于文件名。

## 2. 基本结构

```lua
-- <文件名>.lua  <中文名>
return {
    type = "food",                      -- 类型标签，参照同类模板

    create = function(self, nFlag)
        self:set_name("中文名", "pin yin")
        self:set("unit", "个")
        self:set("long", "物品描述……")
        self:set("value", 200)
        -- 类型字段见 §4
    end,

    -- 声明可使用：客户端据此显示「使用」选项，use 命令据此放行
    Can_Use = function(self) return 1 end,

    -- use 命令入口
    do_use = function(self, me, target) ... end,
}
```

`create` 排在 `type` 等声明字段之后，是返回表的第一个函数；`Can_Use`、`do_use`
等字段与回调按使用流程排在它后面。文件头第一行写文件名与中文名，随后说明物品
用途。

示例：`lua-sample/item/sample_heal.lua` 自行实现 `do_use`，
`lua-sample/item/sample_baozi.lua` 复用基类。

**两种实现方式，能复用时不要重写：**

- **复用基类**：`local food_base = require("item.food_base")`，然后设置
  `Can_Use = food_base.Can_Use`、`do_use = food_base.do_use`，本文件只声明数据字段。
- **自行实现**：基类不符合需求，例如治疗量、使用时机或副作用不同，自行实现
  `do_use`。

## 3. 使用流程（`do_use`）

```lua
do_use = function(self, me, target)
    if me:is_busy() then
        return notify_fail("……")              -- 拒绝使用并说明原因
    end
    -- 检查数量、目标和使用条件；不满足时同样 notify_fail
    me:receive_curing("hp", 100)               -- 实际效果，按 §4 选择函数
    me:flush_my_info()                         -- 刷新面板
    message("vision", "$N服下一包药……", me)    -- 场景叙述
    me:start_busy(1)                           -- 设置动作占用时间
    destruct(self)                             -- 用完销毁（仅消耗品）
    return 1
end
```

- `Can_Use` 只决定是否允许使用；实际效果、拒绝条件和销毁逻辑都写在 `do_use`。
- 消耗品用完后调用 `destruct(self)`；装备、容器等不应消耗的物品不要调用。

## 4. 类型字段与效果函数

| 类型或用途 | 关键字段 | 实现效果的函数或机制 |
|---|---|---|
| 食物 | `food_remaining`（可食用次数）、`food_supply`（总供给） | 由基类 `do_use` 处理恢复效果 |
| 回血药 | — | `receive_curing("hp", n)` 影响 `eff_hp`；或使用 `receive_healing` |
| 毒药 | `poison_supply` 等 | 造成即时伤害，并用 `apply_condition("<条件名>", 心跳次数)` 添加持续状态，见 `references/condition.md` |
| 解毒 | — | `clear_condition` 移除全部状态；`apply_condition(name, 0)` 只移除指定状态 |
| 武器 | `skill_type`（如 `"sword"`） | 战斗引擎据此选择招式 |
| 装备 | 槽位标记（`WIELD_ARMOR`、`WIELD_BOOT`、`WIELD_HEAD`、`WIELD_NECK` 等） | `apply/<属性>` 在穿上时增加属性，卸下时移除 |
| 暗器 | `can_combine_in_box`（箱内是否合并堆叠） | `skill_type = "throwing"` |
| 秘籍 | 通过 `book_common` 的数据配置 | 学习技能 |
| 容器 | liquid 相关字段 | `fill` 装填、`do_use` 饮用，基类为 `liquid_base` |
| 陈设物 | `no_get`（不能捡走）、`no_clean_up`（reset 时不清理） | `handle_action`、`relay_say` 处理互动 |

### 不可流转与清理字段

| 字段 | 禁止或保留的行为 | 何时设置 |
|---|---|---|
| `no_drop` | 禁止 `drop`、`give`、卖给商人；可写字符串作为拒绝提示，写 `1` 用默认提示 | 物品必须始终留在持有人身上，离开后无法补回或会破坏唯一性、卡住任务时；普通物品、可再获取的线索或可丢弃的凭证不设 |
| `no_give` | 只禁止 `give` | 允许丢弃或出售，但不允许转交时 |
| `no_sell` | 只禁止卖给商人 | 允许持有或转交，但不允许换钱时 |
| `no_clean_up` | 房间 reset 清扫时不销毁 | 房间固定陈设或必须长期留在地上的物件；可被玩家随身带走或丢弃的物品不设，否则丢在任意房间都会永久残留 |

- `no_drop` 的范围比 `no_give` 宽：它同时拦住丢弃、转交和出售。只需要其中一项限制时，用对应的窄字段。
- 防丢或防流转要求来自物品本身的设定，不按习惯给所有任务物品统一加字段。

## 5. 任务标记与物品归属

- 任务道具使用 `set("<任务标记>", 1)` 和 `set("owner1", me:id(1))`，
  防止不同玩家的任务物品混用或被倒卖。
- 不需要新物品类型时，优先 `load("item", "模板")` 后修改 `set_name` 并添加标记，
  不为每个任务单独新建物品文件。

## 6. 生成与摆放

```lua
local bot = load("item", "<base_name>")   -- 创建物品对象
bot:set_name("……")                       -- 需要时改名
bot:move(me)                             -- 放入玩家背包
bot:move(self:environment())             -- 放到地上让玩家 get
```

在房间中放置物品和向箱子装物品，见 `references/room.md` §4。

## 7. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 「使用」选项不显示或 `use` 被拒绝 | 没有声明 `Can_Use` | 补充返回 1 的 `Can_Use` |
| 使用后没有效果 | 只写了 `Can_Use`，缺少 `do_use` 或未调用实际效果函数 | 按 §3 补全 `do_use` |
| 消耗品用完后不消失 | `do_use` 没有调用 `destruct(self)` | 补充销毁 |
| 装备属性不生效 | 槽位标记错误或 `apply/<属性>` 键拼错 | 对照同一槽位的既有装备 |
| 持续状态未添加 | `apply_condition` 的条件名与 `condition/` 下文件名不一致 | 条件名必须与文件名一致，见 `references/condition.md` |
| 箱内物品被错误合并 | 没有声明 `can_combine_in_box = false` | 按物品需求补充该字段 |

# 物品脚本（item）

> 事实来源：`lua-sample/item/*.lua`、`lua-default/item/*.lua` 及头注；
> dataset 侧以存量物品为准，冲突时以代码为准。

## 1. 调研

- 按用途 grep 存量（武器/药品/食物/容器/装备/陈设），挑同类作模板。
- 查基类复用面：`lua-default/item/food_base.lua`（食物）、
  `poison_base.lua`（毒药）、`liquid_base.lua`（容器）、
  `lua-sample/item/sample_book_common.lua`（秘籍）。
- 新文件名 grep 查重（`base_name` = 文件名）。

## 2. 骨架

```lua
-- <文件名>.lua  <中文名>
return {
    type = "food",                      -- 类型标签，随模板取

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

代表：`lua-sample/item/sample_heal.lua`（自带 `do_use`）、
`lua-sample/item/sample_baozi.lua`（复用基类）。

**两条落地路线，能复用不重写**：

- **复用基类**：`local food_base = require("item.food_base")`，
  然后 `Can_Use = food_base.Can_Use, do_use = food_base.do_use`，
  自己只声明数据字段（包子写法）。
- **自带逻辑**：基类语义不合（治疗量、时机、副作用自定义）时
  自写 `do_use`（金创药写法）。

## 3. 使用链（do_use 通用套路）

```lua
do_use = function(self, me, target)
    if me:is_busy() then
        return notify_fail("……")              -- 拒绝：notify_fail 文案
    end
    -- 前置判定（够不够、需不需要）→ 不满足同样 notify_fail
    me:receive_curing("hp", 100)               -- 生效原语（§4 按类型选）
    me:flush_my_info()                         -- 刷新面板
    message("vision", "$N吃下一包金创药……", me) -- 场景叙述
    me:start_busy(1)                           -- 使用硬直
    destruct(self)                             -- 用完销毁（可消耗品才有）
    return 1
end
```

- `Can_Use` 只管放行；真正的效果、拒绝、销毁都在 `do_use`。
- 可消耗品用完 `destruct(self)`；不销毁的（装备、容器）不调。

## 4. 类型字段与原语速查

| 类型/用途 | 关键字段 | 生效原语 |
|---|---|---|
| 食物 | `food_remaining`（几口）、`food_supply`（总供给） | 基类 `do_use` 回血回气 |
| 回血药 | — | `receive_curing("hp", n)`（eff_hp 侧）/ `receive_healing` |
| 毒药 | `poison_supply` 等 | 即时损伤 + `apply_condition("<条件名>", 拍数)` 挂状态（见 `references/condition.md`） |
| 解毒 | — | `clear_condition` 整表解 / `apply_condition(name, 0)` 定向摘一项 |
| 武器 | `skill_type`（"sword" 等） | 战斗引擎按它取招 |
| 装备 | 槽位标记（`WIELD_ARMOR` / `WIELD_BOOT` / `WIELD_HEAD` / `WIELD_NECK`…） | `apply/<属性>` 穿上加成、卸下即撤 |
| 暗器 | `can_combine_in_box`（箱内是否并堆） | `skill_type = "throwing"` |
| 秘籍 | 走 `book_common` 数据驱动 | 学技能 |
| 容器 | liquid 字段 | `fill` 装填、`do_use` 饮用（基类 `liquid_base`） |
| 陈设物 | `no_get`（捡不走）、`no_clean_up`（不被 reset 清扫） | `handle_action` / `relay_say` 截获互动 |

## 5. 任务/归属标记

- 任务道具：`set("<任务标记>", 1)` + `set("owner1", me:id(1))`
  ——owner 防串号/防倒卖（传送符同款）。
- 模板改造：`load("item", "模板")` 出来改 `set_name` + 打标记，
  比新建文件划算（任务链的物品落点惯例，见 quest-authoring）。

## 6. 生成与摆放

```lua
local bot = load("item", "<base_name>")   -- 取物品对象
bot:set_name("……")                       -- 需要时改名
bot:move(me)                             -- 进包
bot:move(self:environment())             -- 丢在地上让玩家 get
```

房间摆位与箱子装物见 `references/room.md` §4。

## 7. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| 「使用」选项不显示 / use 被拒 | 没声明 `Can_Use` | 补 `Can_Use` 返回 1 |
| 用了没效果 | 只写了 `Can_Use`，`do_use` 缺失或没走生效原语 | 按 §3 补 `do_use` |
| 吃完不消失 | `do_use` 没 `destruct(self)` | 可消耗品补销毁 |
| 装备属性不生效 | 槽位标记写错 / `apply/<属性>` 键拼错 | 对照存量同槽装备 |
| 毒没挂上 | `apply_condition` 条件名与 `condition/` 下文件名不一致 | 条件名即文件名，见 `references/condition.md` |
| 箱子里物品乱并堆 | 没声明 `can_combine_in_box = false` | 按需补声明 |

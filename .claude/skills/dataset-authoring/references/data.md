# 挂点与数据文件（data）

> 事实来源：`lua-default/data/hooks.lua`（挂点契约源头）、
> `lua-sample/data/*.lua`；dataset 侧以存量为准，冲突时以代码为准。

## 1. 调研

- 挂点签名**以 `lua-default/data/hooks.lua` 的注释为准**（每条都写了
  调用点与返回值契约），grep dataset 的 `data/hooks.lua` 看本世界
  已实现哪些。
- 查同类先例：要改的行为先 grep 有没有现成挂点在管（改既有挂点
  比新开口子便宜）。
- 新 `data/*.lua` 文件名 grep 查重。

## 2. 加载与回退规则

- 开机按 `script_root` → `default_script_root` **逐级回退，
  整文件先命中者生效**（`lua-default/data/hooks.lua` 头注）——
  dataset 提供同名 `data/hooks.lua` 即整体覆盖默认实现。
- **钩子未定义 = 缺席**：C++ 照常执行自身默认逻辑，不视为错误；
  定义后按返回值契约生效。
- 部分世界级数据文件可缺席（如 `chanbanword.lua` 缺失按空词表）。

## 3. 写法：实现 + install 装配

`data/hooks.lua` 是挂点表的实现文件，子模块模式
（`lua-sample/data/hooks.lua` 开头）：

```lua
require("data.rank").install(rules)          -- 称谓查询装进 rules 表
require("data.quest").install(hooks)         -- 子模块把挂点装进 hooks 表
require("data.box_draw_log")                 -- 纯数据/建表的只需 require

function hooks.post_setup(me) ... end        -- 直接实现的挂点
function hooks.pre_kill_reward(killer, victim, reward) ... end
```

子模块（`data/rank.lua` 一类）导出 `install(t)`，在其中给 `t.xxx` 赋函数
（rank 装 `rules`，其余装 `hooks`）——**契约不变，只是组织方式**。

## 4. 常用挂点速查

完整契约见 `lua-default/data/hooks.lua` 注释与 `docs/design/hooks.md`
（事件词表），这里只列常见入口：

| 挂点 | 调用点 | 返回值契约 |
|---|---|---|
| `post_setup(me)` | 属性/气血初始化末尾（NPC 与玩家都走，自行 `is_user()` 区分） | 无；用 dbase 标记防重复发放 |
| `post_look(target, observer)` | 观察时 | 无（纯输出） |
| `post_fight(me, victim)` | 每次常规出手结算后 | 无（可 `combat_attack*` 追加，注意 `action_flag` 置位/复位） |
| `pre_kill_reward(killer, victim, reward)` | 击杀经验封顶后、入账前 | `{reward=N}` 覆盖入账；nil = 按常规 |
| `pre_buy(vendor, buyer, goods)` | 成交前 | `{price=N}` 改价；nil = 基准价 |
| `post_buy(vendor, buyer, goods)` | 成交后 | 无（补话头） |
| `pre_talk(npc, me, ask)` | 每次对话咨询 | `{handled=true}` 接管；nil = 照常 |
| `pre_accept_object(npc, me, item)` | 交物时 | `{handled=true}` 接管；nil = 照常 |
| `pre_hit(actor, target, detail)` | 出手准入 | `{reason=文案}` 否决（世界观策略：能不能动手）；nil = 放行 |
| `pre_attack` / `pre_damage` / `pre_land` / `post_parry` / `post_damage` / `post_attack` | 战斗结算链各节点 | pre 按字段覆盖/接管，post 只佐笔 `{text=…}`（详见契约注释） |

**任务链只挂在 `pre_talk` / `pre_accept_object` 两个通用挂点上**
（引擎不认「任务」类型）——任务侧完整用法转 `quest-authoring`。

## 5. 世界级数据文件

`data/` 下除 hooks 外还有配置/数据文件，按需提供：

| 文件 | 用途 |
|---|---|
| `channel_config.lua` | 扩展频道配置 |
| `chanbanword.lua` | 频道禁词表（可缺席） |
| `city_data.lua` | 城市区域配置 |
| `rank.lua` / `exam.lua` / `quest.lua` | 子模块，经 `install(...)` 装配（rank 进 `rules`，其余进 `hooks`） |

- **建表时序**：DB 建表语句须在 `require` 期登记——建表由开机
  `prepare_tables` 统一执行，晚于它登记的表永远建不出来
  （`lua-sample/data/box_draw_log.lua` 头注）。
- DB 四连：`db_register_ddl` / `db_execute` / `db_query` 等，
  写法照抄存量。

## 6. 本类专属坑

| 症状 | 病因 | 动作 |
|---|---|---|
| 改了 hooks 不生效 | dataset 没提供同名 `data/hooks.lua`，或文件在别的脚本根 | 核 script_root 与文件位置；回退是**整文件**生效 |
| 挂点签名对不上 | 按记忆写参数顺序 | 查 `lua-default/data/hooks.lua` 契约注释 |
| 起步金/奖励发了多次 | 没用 dbase 标记 gating | 照 `post_setup` 写法加标记键 |
| DB 表永远建不出来 | 建表语句登记晚于 `prepare_tables` | require 期登记（§5） |
| 子模块挂点没挂上 | 没调 `install(hooks)`，或调用点在实现之前 | 核 `data/hooks.lua` 开头的 require 顺序 |
| 钩子抛错吞了行为 | Lua 报错被引擎记 `LOG_ERROR` 后走兜底 | 看日志修脚本；判空防 nil |

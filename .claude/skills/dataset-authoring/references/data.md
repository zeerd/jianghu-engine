# 钩子与数据文件（data）

> 参考资料：`lua-default/data/hooks.lua`（钩子接口的来源）、
> `lua-sample/data/*.lua`。dataset 以既有实现为准，与代码冲突时以代码为准。

## 1. 检查 dataset

- 钩子参数和返回值以 `lua-default/data/hooks.lua` 的注释为准，每条注释都说明
  调用位置和返回值含义。检索 dataset 的 `data/hooks.lua`，确认本项目已经实现
  哪些钩子。
- 修改某个行为前，先检索是否已有钩子负责该行为；优先修改既有实现，避免重复
  增加入口。
- 检索新的 `data/*.lua` 文件名，确保没有重复。

## 2. 加载顺序与默认实现

- 启动时先查 `script_root`，再查 `default_script_root`。**找到的第一个同名文件
  整体生效，不会把两个文件合并**，见 `lua-default/data/hooks.lua` 文件头注释。
  因此 dataset 提供同名 `data/hooks.lua` 时，会完整替代默认实现。
- **未定义某个钩子不是错误**：C++ 继续执行自身默认逻辑；定义后才按返回值处理。
- 部分全局数据文件可以省略，例如缺少 `chanbanword.lua` 时按空禁词表处理。

## 3. 直接实现与通过 `install` 注册

`data/hooks.lua` 是钩子表的实现文件。可以使用子模块组织代码，参考
`lua-sample/data/hooks.lua` 开头：

```lua
require("data.rank").install(rules)          -- 将称谓查询函数注册到 rules 表
require("data.quest").install(hooks)         -- 将子模块钩子注册到 hooks 表
require("data.box_draw_log")                 -- 纯数据或建表模块只需 require

function hooks.post_setup(me) ... end        -- 直接实现钩子
function hooks.pre_kill_reward(killer, victim, reward) ... end
```

`data/rank.lua` 等子模块导出 `install(t)`，在函数内给 `t.xxx` 赋函数：
`rank` 注册到 `rules`，其他钩子模块通常注册到 `hooks`。钩子接口不变，
`install` 只负责组织代码。

数据文件没有 `create`。文件头注释写明文件名与用途；`require`、`install` 和常量
排在最前面，入口函数（`hooks.lua` 的钩子函数、子模块的 `install`）按调用顺序
紧随其后，局部辅助函数排在入口函数之后或使用前。

## 4. 常用钩子

完整接口见 `lua-default/data/hooks.lua` 注释和 `docs/design/hooks.md`。
下表只列常见入口：

| 钩子 | 调用时机 | 返回值 |
|---|---|---|
| `post_setup(me)` | 属性和气血初始化末尾；NPC 与玩家都会调用，用 `is_user()` 区分 | 无；用 dbase 标记防止重复发放 |
| `post_look(target, observer)` | 观察对象时 | 无，只输出内容 |
| `post_fight(me, victim)` | 每次常规攻击结算后 | 无；可用 `combat_attack*` 追加攻击，注意设置和恢复 `action_flag` |
| `pre_kill_reward(killer, victim, reward)` | 击杀经验封顶后、发放前 | `{reward=N}` 修改发放值；nil 表示按常规处理 |
| `pre_buy(vendor, buyer, goods)` | 成交前 | `{price=N}` 修改价格；nil 表示使用原价 |
| `post_buy(vendor, buyer, goods)` | 成交后 | 无，可补充台词 |
| `pre_talk(npc, me, ask)` | 每次向 NPC 询问时 | `{handled=true}` 表示已处理；nil 表示继续默认流程 |
| `pre_accept_object(npc, me, item)` | 交付物品时 | `{handled=true}` 表示已处理；nil 表示继续默认流程 |
| `pre_hit(actor, target, detail)` | 攻击前检查 | `{reason=文案}` 表示拒绝；nil 表示允许 |
| `pre_attack` / `pre_damage` / `pre_land` / `post_parry` / `post_damage` / `post_attack` | 战斗结算的不同阶段 | pre 根据返回字段修改结果或接管；post 用 `{text=…}` 补充文本，详见接口注释 |

**任务链只使用 `pre_talk`、`pre_accept_object` 两个通用钩子**，引擎没有单独的
「任务」钩子类型。

## 5. 全局数据文件

`data/` 下除 hooks 外，还有按需提供的数据和配置：

| 文件 | 用途 |
|---|---|
| `channel_config.lua` | 扩展频道配置 |
| `chanbanword.lua` | 频道禁词表，可省略 |
| `city_data.lua` | 城市区域配置 |
| `rank.lua` / `exam.lua` / `quest.lua` | 通过 `install(...)` 注册的子模块；`rank` 注册到 `rules`，其余注册到 `hooks` |

- **数据库建表时机**：建表语句必须在 `require` 阶段登记，由启动时的
  `prepare_tables` 统一执行。晚于该阶段登记的表不会被创建，详见
  `lua-sample/data/box_draw_log.lua` 文件头注释。
- 常用数据库函数包括 `db_register_ddl`、`db_execute`、`db_query`，
  写法参照既有模块。

## 6. 排查表

| 症状 | 原因 | 处理 |
|---|---|---|
| 修改 hooks 后不生效 | dataset 未提供同名 `data/hooks.lua`，或文件不在正确的脚本根目录 | 核对 `script_root` 和文件位置；同名文件是整体替代，不会合并 |
| 钩子参数对不上 | 凭记忆编写参数顺序 | 查看 `lua-default/data/hooks.lua` 的接口注释 |
| 初始金钱或奖励重复发放 | 没有使用 dbase 完成标记 | 参照 `post_setup` 添加并检查标记键 |
| 数据库表一直未创建 | 建表语句晚于 `prepare_tables` 才登记 | 改为在 `require` 阶段登记，见 §5 |
| 子模块钩子未注册 | 没有调用 `install(hooks)`，或调用与实现顺序错误 | 检查 `data/hooks.lua` 开头的 `require` 和 `install` 顺序 |
| 钩子报错后行为不符合预期 | Lua 错误被引擎记录为 `LOG_ERROR`，随后执行默认处理 | 根据日志修复脚本，并在使用前检查 nil |

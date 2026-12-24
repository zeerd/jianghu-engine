---
name: quest-triger
description: 给定接任务的 NPC 与数据集，分析该 NPC 的任务流程，生成只含 Triger 部分的 ini 任务自动化脚本。用户说「给这个 NPC 写任务脚本」「生成 Triger 脚本」「扩展这个 ini 任务」「写 X-MUD/叛逆客户端任务自动化脚本」时使用；只生成 Triger 部分，不实现剧情任务链，也不审查任务设计。
---

# 任务脚本 Triger 生成

输入：**接任务的 NPC**（中文名或英文 id）+ **数据集**。
输出：一份 **只写 Triger 部分** 的 `.ini` 脚本，其余节（Setting/PreCmd/Seek/Share 等）留空占位。

生成前必读：`references/triger-syntax.md`（Triger 结构与字段规范）、`references/dataset-guide.md`（数据集查法）。
查命令、表达式、变量函数等客户端全量语法见 `references/client-syntax.md`。
输出骨架参考 `templates/skeleton.ini`。

## 工作流

### 1. 定位接任务的 NPC 脚本

按中文名反查（见 dataset-guide）：

```
grep set_name\("张三  dataset\npc --include=*.lua
```

拿到脚本路径后**通读整个文件**，重点是 `do_talk`、`handle_action`、以及 `askquest`/`report`/`fail` 之类的处理函数，画出任务状态机：

- **怎么接（形态由该 NPC 决定）**：先确定这条分支用菜单项（`add_menu_item(...)`）还是 `/ask`，判据是该 NPC 的**其余分支**摆不摆菜单。菜单型分两步：先由菜单发出入口命令进入话题层（如 `/ask dating`）；NPC 回出任务的问题句后，Msg 匹配这句话、Cmd 写 `!t id,/ask 词`（见 `client-syntax.md` §3.6 第一行）。同一话题层里多个任务的问题句共存，Msg 只能匹配自己那句。直接回话型则再读分支是否读取 `ask`，据此确定带不带话题（判据见 `client-syntax.md` §3.7）；
- **接任务时 NPC 说什么**：`say()`、`tell_object()`、`message()` 里的原文，就是 `KEY=` 和第一条 `Msg=` 的素材；
- **任务目标**：杀谁（`random_npc()` 随机目标或固定表）、送什么（`load("item","xxx")`）、去哪个 `area`（`position_npc()` 返回的房间名）；
- **怎么交**：用 `/report`、`/askquest`、`!Give 物品` 等命令；
- **完成/失败时玩家看到的原文**，用作收尾触发的 `Msg=`。

### 2. 反查目标实体

| 要查什么 | 怎么查 | 用在哪 |
|---|---|---|
| 目标 NPC 英文 id | `grep set_name("张三" npc --include=*.lua`，取第二参数 `zhang san` | `Obj=`、`!t zhang san,/kill` |
| 房间名 | `grep -F 'name = "某某石屋"' room`；确认存在 | `!go 某某石屋` |
| 物品中文名/ID | `grep 某物品 item --include=*.lua` | `!Give 某物品`、`[count(某物品)]` |

随机任务（如斩妖除魔、商人任务）目标不固定，用通配符兜底：`Obj=--;`（Enemys 列表）或 `*妖怪*`。

### 3. 生成 Triger

- **一个任务分支 = 一个 `[TrigerSet_N]`**，N 从 1 连续编号；组内 `[TrigerN_M]` 的 M 从 1 递增。
- `KEY=` 写**接任务那一刻玩家会看到的原文**，变量部分用 `*`，多候选用 `|`。若配合 Seek/`!set` 流程，KEY 也可写 `你设置环境变量：任务 为 X。`（见范例）。
- **状态值用词不用数字**（`开始`、`下一阶段`、`交任务`，不写 `任务 1`/`任务 2`）：KEY 和 Msg 的匹配不按整词边界进行，写 `任务 为 1` 会连带命中 `任务 为 10。`。
- 每个 TrigerSet 的**第一条 Msg 必须包含 KEY 的文字**，对应的命令写启动动作（出发/传送）。
- 典型步骤链：**出发（!go 或 !t xxx,/trans）→ 途经兜底（找不到路径时换交通方式）→ 到达（收到「已经到达X」回显）→ 交互（!t id,/ask、/kill、!Give）→ 完成回执（设置下一状态变量或结束）**。
- 交互和收尾步骤加 `Tlp=1`（沿用范例惯例）；交互步骤的 `Tmr` 取 500~800，走路步骤取 300~400。
- **命令落点**：菜单项形态如何翻译成 Cmd、问话 Cmd 是否带话题（用裸 `/ask` 还是 `/ask 词`）、以及 `!t` 在 `Cmd` 中独占分段，见 `references/client-syntax.md` §3.6、§3.7 与 `references/triger-syntax.md`（Cmd/Obj 对齐段）。
- **战斗链**（细节见 `references/triger-syntax.md`「战斗回执与战斗分区」）：`/kill` 发一次即可，发出后双方进入战斗房自动打完；与 NPC 的交互一律挂在「此次战斗耗时*」这条战斗结束回执之后；含战斗的分区要保留一条该回执，用来重发上一步动作。
- **时序**：挂在到达回显或战斗结束回执上的首条命令 `Tmr ≥ 800`（等客户端完成上报定位和房间 init），其余按上表取值。
- **头注释**：声明启动值、阶段恢复值、终止值三种 `!set`（终止值不匹配任何分区时，脚本整体休眠），恢复值按任务阶段逐个列出，值一律用词不用数字。
- `Cmd` 与 `Obj` 按 `;` **一一对应**，数量必须对齐。

### 4. 输出

1. 按 `templates/skeleton.ini` 组织：`[Setting]` 只保留 `TrigerSetNum`/`TrigerShareNum`（≥ 实际分区数，惯例 100），其余节留空占位注释。
2. **编码必须是 GBK**（客户端按 ANSI 读，UTF-8 会全屏乱码）。用 write 工具写出后转码：

```powershell
$p='任务名.ini'; $t=[IO.File]::ReadAllText($p,[Text.Encoding]::UTF8); [IO.File]::WriteAllText((Join-Path (Split-Path $p) 'tmp.ini'),$t,[Text.Encoding]::GetEncoding(936)); Move-Item -Force (Join-Path (Split-Path $p) 'tmp.ini') $p
```

3. 输出后自查（见下）。

## 自查清单

- [ ] 每个 `[TrigerSet_N]` 都有 `KEY=` 和 `TrigerNum=`（惯例 100）
- [ ] 组内第一条 `Msg` 含 `KEY` 文字；编号连续无跳号
- [ ] 状态值全是词，没有裸数字（`任务 1` 会前缀撞上 `任务 10`）
- [ ] `Cmd` 分号数 == `Obj` 分号数（含末尾分号）
- [ ] `Msg` 中的冒号、括号与服务器实际输出一致；变化的名字/数字已换成 `*`
- [ ] `!go` 的目的地都在数据集中存在（房间脚本 `name = "..."` 精确匹配）；出现 `找不到从此处到*的路径` 的区域改 `/go 门名` 步进
- [ ] `Obj=`/`!t` 后的 id 是 `set_name` 第二参数原文（含空格）
- [ ] 问话 Cmd 与目标分支匹配：菜单型 NPC 的任务分支——Msg 匹配 NPC 的问题句、Cmd 写 `!t id,/ask 词`；直接回话型用裸 `/ask`；带话题的词与 `if ask ==` 路由词或菜单标签逐字一致
- [ ] 到达回显/战斗结束回执上的首条命令 `Tmr ≥ 800`；`!t` 独占 `Cmd` 分段
- [ ] 交互不排在战斗结束回执之前；含战斗的分区有一条结束回执重发上一步
- [ ] 单行 ≤ 512 字符；文件为 GBK 编码
- [ ] 含移动/战斗的分区各自留齐兜底：`找不到从此处到*的路径`、`你的动作还没有完成，不能移动`、`你重新连线进入这个世界`
- [ ] `[Share]` 有重连自愈（`Msg=你重新连线进入这个世界。` → `!set 变量 [变量];`）：跨会话恢复时当前分区自己复活
- [ ] 头注释写了启动/恢复/终止三种 `!set` 值

## 语法速查（详见 references/triger-syntax.md）

- `Msg`：`*` 通配、`|` 多选一、行首 `R` 表示纯正则（`Cmd` 行首 `R` 则不解析 `[变量]`）
- `Cmd` 常用：`!go 地名` / `!t id,/ask [参数]`（无参 = 玩家点「谈话」，带不带话题见 `client-syntax.md` §3.7） / `/kill` / `!Give 物品,数量` / `!if 条件,命令;` / `!has 表达式,命令;` / `!set 变量 值` / `!where` / `@goto(TrigerN_M)`
- 目标对象：`@n` 场景第 n 项、`--` Enemys 列表、`@@` Goods 列表、`#1` 战斗对面第一人、`$ID` 自己
- `Tmr=0` 表示立即执行；`Tlp=1` 标记关键交互步骤

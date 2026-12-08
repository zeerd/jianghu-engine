---
name: dataset-authoring
description: 在游戏数据集（dataset 目录由用户给定，未给时先确认）上编写单个或少量数据集脚本的操作规程。当用户要求新建或修改房间、NPC、物品、状态（condition）、技能（skill）、挂点/数据文件（data）时使用；也适用于「给 dataset 加个房间」「加个商人 NPC」「做个新武器」「加个状态」「改一下 hooks」这类请求。任务链（完整剧情任务）不走本技能，走 quest-authoring。技能先调研 dataset 存量同类脚本选模板、把影响走向的歧义汇总成确认清单交用户拍板，再编码并跑 dataset 验证。
---

# 数据集脚本编写（dataset-authoring）

## 0. 交付目标与输入

把用户的一段需求变成 **dataset** 里能通过完整验证的脚本改动
（新增或修改文件），外加一份改动清单与验证结果。

**输入两项**：

1. **需求**——要写什么（类型 + 用途 + 关键设定）。表述模糊是常态，
   清晰化是技能的事（§2 Step 3）。
2. **dataset 根目录**——用户给定的路径，**是输入不是常量**：用户给了
   就用哪个；没给就先问，不自行假设、不默认指向引擎仓库里的
   `lua-sample`。

**与 quest-authoring 的分工**：本技能管单个/少量脚本
（房间、NPC、物品、状态、技能、挂点）；要搭一条从接任务到发奖的
任务链，转 `quest-authoring` 技能，本技能不重复它的工作流。

**形状与 API 的第一手证据是代码**：引擎侧教材在 `lua-sample/`、
`lua-default/`（各 reference 已给代表文件），dataset 侧以用户 dataset
的存量为准——动手前 grep 同类脚本，与本技能的归纳冲突时以代码为准。

## 1. 类型路由

按用户要写的东西读对应 reference，**只读用得上的那份**：

| 用户要写什么 | 读哪份 |
|---|---|
| 房间、出口、机关、房间摆位 | `references/room.md` |
| NPC（聊天、商人、战斗、师父、巡游） | `references/npc.md` |
| 物品（武器、药品、食物、装备、陈设、容器） | `references/item.md` |
| 状态 condition（毒、醉等持续效果） | `references/condition.md` |
| 技能 skill（武学、绝招、知识类） | `references/skill.md` |
| 挂点 hooks、`data/` 数据文件 | `references/data.md` |
| 任务链（接取→推进→发奖） | **不走本技能**，转 `quest-authoring` |

一次需求跨多类（如「一个带守卫的副本房」= room + npc）→ 按路由各读
各的，落点在同一次改动里对齐。

## 2. 工作流

| Step | 产出 |
|---|---|
| 1 确认输入 | 需求成形；dataset 根目录已拿到（没给先问） |
| 2 调研 dataset | 模板候选 + 可复用模块清单 + 撞名/冲突检查 |
| 3 确认清单 | 用户拍板后的定案（只收影响走向的项） |
| 4 编码落地 | dataset 改动 |
| 5 验证 | 三关全绿 |
| 6 交付说明 | 改动清单 + 验证结果 + 裁定理由 |

Step 1~3 是设计，先于代码；歧义在 Step 3 问完，Step 4 期间不再打断用户。

### Step 2 调研 dataset

每类脚本的调研入口在各 reference 的「调研」一节，套路一致：

- **找同类存量作模板**：grep dataset 的对应目录，挑结构最接近需求的
  一两份读透——新脚本从模板改，不从空白写。
- **查可复用**：公共模块（`require`）、基类/装配模块（`install`）、
  现成模板物——能复用就不重写，理由见各 reference。
- **查撞名与冲突**：文件名 = `base_name`，同名撞索引；room `name`
  全局唯一；新增状态键前缀、`doors` 声明的目标房名都要 grep
  确认存在。

产出：**调研结论表**——模板选哪份、复用哪些、新建/修改哪个文件、
有无冲突。它是确认清单的事实底座。

### Step 3 确认清单

三段式呈现（问题 → 拟议答案 → 依据），**只收影响走向的项**：

1. 需求缺关键信息且没有唯一解（数值量级、用途取向）。
2. 复用 vs 新建有多个同等候选，选哪个改变结果。
3. 命名/落位与 dataset 现状冲突（撞名、目标房不存在），
   拟议改法交用户定。

唯一解的项（模板显而易见、惯例明确）直接定案不进清单。
清单确认完才写代码。

### Step 4 编码落地

- 从模板改，保持 dataset 存量的写法与风格；新脚本的骨架按
  对应 reference 的「骨架」一节。
- 注释只写「这样设计为什么对」（机制、契约、边界、世界设定）；
  测试计划、剧本、覆盖率、文档编号这类依据不进注释。
- 通用硬规则见 §3，各类型的专属坑见对应 reference。

### Step 5 验证

在 **dataset 根目录**（Step 1 拿到的那个路径）下依次过三关
（dataset 自带验证规范文档的，以其为准）：

```powershell
# 1. 格式
Get-ChildItem -Path . -Recurse -Include *.lua | ForEach-Object { stylua $_.FullName }
# 2. 完整验证：stylua + --check-lua 全量 + 房间引用
.\validate.ps1
# 3. 房间引用（validate.ps1 已含，可单独复跑）
powershell -File .\_roomcheck.ps1
```

- `--check-lua` 是**全量**校验，禁止抽样；它是静态底线不是正确性
  判定（已知盲区见 `src/lua/LuaSyntaxChecker.cpp` 文件头）。
- `_roomcheck` 的 UNRESOLVED refs 与 duplicate name collisions 必须为 0。
- dataset 缺 `validate.ps1`（非标准布局）→ 逐项手动跑，跑不了的项
  在交付说明里写清缺什么。

### Step 6 交付说明

短报告：改动/新增文件清单、验证结果、设计裁定（模板为什么选它、
复用/新建怎么定的、数值取哪档）。

## 3. 通用硬规则速览

各 reference 只写类型专属规则，以下是**所有类型共通**的：

- **不 `self:do_xxx()` 调脚本自定义函数**：`self` 是 C++ userdata，
  方法表里只有绑定方法，找不到就静默回退基类（表现为函数调用无反应、
  菜单点了没动静）。同文件用 `local function` 直调，跨文件把函数当值传。
- **状态判定 `~= 0` / `== 0`**：Lua 里 `0` 为真，`if me:query(k)` 恒真；
  字符串判空用 `== ""`。
- **随机数用 `math.random`**（1 基）；全局 `random(n)` 是 0 基且已废弃，
  `lua-default` / `lua-sample` 不许出现（`.claude/rules/lua.instructions.md`）。
- **命名**：Lua 一律 `snake_case`，文件名 = 对象 `base_name`；
  常量 `UPPER_SNAKE`。
- **编码** UTF-8 无 BOM（`.ps1` 例外，见 `AGENTS.md`）；
  单文件 ≤ 500 行、单函数 ≤ 50 行，超了拆文件。
- **回调注册用 `set_inquiry_func("话题", "函数名")`**：`set_inquiry`
  的第二参是字面回答，传函数名会让玩家看到函数名四个字。
- **`send_menu` 前先 `add_menu_item`**；空菜单 = 无输出；
  菜单命令要「点击即生效」写 `"$0动词 $1"`（必须带 `$1`）。
- **不给 workspace 留测试用的错误脚本**；要试就在临时目录用完即删。

## 4. 参考文件

| 文件 | 何时读 |
|---|---|
| `references/room.md` | 写房间前：npcs/doors 声明键、双名、运行期摆位、特殊房型 |
| `references/npc.md` | 写 NPC 前：回调表、询问/菜单、死亡接管、战斗 NPC |
| `references/item.md` | 写物品前：使用链、基类复用、装备槽、防倒卖 |
| `references/condition.md` | 写状态前：脚本契约、拍数语义、挂载/摘除 |
| `references/skill.md` | 写技能前：出招表、准入门槛、知识类、绝招 |
| `references/data.md` | 动 hooks / data 文件前：挂点契约、回退加载、install 模式 |

按 §1 路由取用，不必全读。与代码冲突时以代码为准。

## 5. 交付前自查

- [ ] **输入齐全**：dataset 根目录是用户给的，不是假设的。
- [ ] **模板与复用**：改动基于调研出的存量模板；能复用的公共模块/
  基类没有重写。
- [ ] **撞名检查**：新文件名（`base_name`）、room `name`、
  `doors` 声明的目标房名、状态键前缀都 grep 过，无冲突。
- [ ] **硬规则过筛**：§3 逐条对照本轮改动；类型专属坑对照读过的
  reference。
- [ ] **注释归属**：本轮新增注释只写设计理由，无测试侧依据、
  无迁移痕迹（`self-verification.instructions.md`）。
- [ ] **验证三关**：stylua + `validate.ps1` + `_roomcheck` 全绿，
  `--check-lua` 全量无新增报错。
- [ ] **风格脚本**：本轮动过 C++/Lua 后跑过 `style.ps1`；
  改了 `src/` 另按 unit-test 技能补单测（本技能默认只动 dataset）。

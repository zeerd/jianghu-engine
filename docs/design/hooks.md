# 钩子机制：事件 pre/post 对（hooks）与查询表（rules）

C++ → Lua 的脚本扩展通道按语义分两张全局表：

- **`hooks` 表 — 事件钩子**：每个事件恰一对 `pre_<event>` / `post_<event>`，
  脚本以此介入引擎事件的前后；
- **`rules` 表 — 规则查询**：问句，回答「是什么」，没有事件位置。

`commands` 表（命令分发）与对象方法回调（`handle_action`、房间/物品的 `do_look`、
`create/setup/reset/reload` 生命周期方法，见 `docs/handle_action.md`、
`docs/design/data-reload-contract.md`）是另外两条通道，不属本文。名字相近的
`hooks.post_look` 是全局观察钩子，与对象自身的 `do_look` 渲染方法不同层。

## 核心原则：一个事件，一对钩子

事件 = 引擎做的一件可观测的事（买、看、出手、掉血……）。钩子名 = 位置 + 事件：
`pre_<event>` 在引擎默认逻辑执行**前**征询，`post_<event>` 在默认逻辑执行**后**
通知。名字本身即位置契约——读名字就知道挂点在事件哪一侧，不依赖注释记忆。

### pre 侧契约

- 标准的表态方式：返回 table 并按字段消费——`handled` = 接管（引擎跳过默认逻辑）、
  `reason` = 否决（事件中止并播报文案）、事件特有字段 = 改写（如 `damage`、
  `price`、`reward`）；返回 nil / 非 table = 不表态，走默认逻辑。
- 个别事件的 pre 声明为纯通知（跑世界规则、不决策），其签名注明返回值不消费。
- 尚无用例的空对侧：C++ 调用点先只触发，表态逻辑随该侧首个用例接入。

### post 侧契约

返回值一律忽略，是纯粹的副作用（输出、记账、追加状态）——唯一例外是可以追加战报文案：
有战报可追的事件可声明 `{text=…}` 追加文案（各签名在 `hooks.lua` 标注），
其余字段（尤其 `damage` 写回）一律不消费。post 只在引擎默认逻辑执行
完毕后触发：事件被 pre 否决或接管时 post 不触发——接管意味着引擎侧事件没有发生，
接管支的收尾逻辑写在该 pre 处理器内部。

### 缺席语义

脚本未定义 = 静默合法：C++ 照常执行自身默认逻辑，两侧可独立缺席。需要补全对称性的是
C++ 调用点，而不是脚本的义务——空对侧不给脚本带来任何负担。

### 签名与字段的归属

每个钩子/查询的完整签名（形参、事件特有字段、否决文案的渲染方式）以
`lua-default/data/hooks.lua` 的逐条注释为源头；本文只定词表与契约模式，
不重复字段清单。

## 事件词表

| 事件 | 边界（引擎何时触发两侧） | pre | post |
|---|---|---|---|
| `setup` | 角色初始化流程首尾（属性/气血/分支/体重算完前后） | `pre_setup` | `post_setup` |
| `create` | 对象创建与重初始化首尾 | `pre_create` | `post_create` |
| `look` | 观察输出前后 | `pre_look` | `post_look` |
| `talk` | NPC 对话受理首尾（接管不触发 post；脚本完全自定义 `do_talk` 的 NPC 不经挂点） | `pre_talk` | `post_talk` |
| `accept_object` | NPC 收物判定与接受前后 | `pre_accept_object` | `post_accept_object` |
| `buy` | 收款前 / 交货后 | `pre_buy` | `post_buy` |
| `channel` | 发言受理（权限/频率/身份处理完）前 / 广播完成后 | `pre_channel` | `post_channel` |
| `combine` | 空手组合判定前 / 组合生效后 | `pre_combine` | `post_combine` |
| `sleep` | 入睡准入判定前 / 入睡生效后 | `pre_sleep` | `post_sleep` |
| `cast` | 施法内功前置判定前 / 施法完成后 | `pre_cast` | `post_cast` |
| `receive` | 属性实际变动前后 | `pre_receive` | `post_receive` |
| `join` | 加入战斗筛选判定前 / 入列生效后 | `pre_join` | `post_join` |
| `command` | 命令拦截判定前 / 命令执行后 | `pre_command` | `post_command` |
| `hit` | 出手准入判定前（`CChar::cmd_hit_ob` 唯一收拢处）/ 本次命令出手序列后 | `pre_hit` | `post_hit` |
| `attack` | 单次招式倍率定案前 / 整招收尾后 | `pre_attack` | `post_attack` |
| `parry` | 招架判定前 / 判定落定后（成立与未成立两支统一收尾，`landed` 标志） | `pre_parry` | `post_parry` |
| `land` | 拦截窗口关闭、未被接管时（伤害结算前一刻；接管即命中未落地，post 不触发） | `pre_land` | `post_land` |
| `damage` | 伤害结算（掉血）前 / 掉血生效后 | `pre_damage` | `post_damage` |
| `fight` | 一次 fight 回合（常规出手 + 连击）前后 | `pre_fight` | `post_fight` |
| `kill` | 击杀生效前（守卫反应时机）/ PK 结算落地后（仅 PK 击杀；NPC 击杀的收尾走 `kill_reward`） | `pre_kill` | `post_kill` |
| `kill_settle` | 击杀结算判定（仇敌递减、PK 奖励加倍）前后 | `pre_kill_settle` | `post_kill_settle` |
| `kill_reward` | NPC 击杀经验入账前后 | `pre_kill_reward` | `post_kill_reward` |

表中未标「见审计」的空对侧，是已经建成的 C++ 调用点，脚本还没有对应用例。

## rules 表：查询不是钩子

| 查询 | 答什么 | 消费方 |
|---|---|---|
| `rules.rank(phase, a, b)` | 称谓文本与判定 | C++ 称谓桥 + 数据集 |
| `rules.channel_group(verb, me)` | 频道分组键 / 拒绝文案 | C++ 发言过滤 |
| `rules.max_mp_limit(ob)` | 内力校验上限 | Lua（异常人物判定） |

三者是问句——回答「是什么」，契约是返回答案，没有「事件前后」的位置语义。
把问句混进事件钩子表会让 pre/post 位置约定失效，故独立成表；查询的 phase
参数（如 `rank` 的称谓场景）是答案的场景维度，不是事件位置。

## 静态防线

`--check-lua` 对 hooks 与 rules 各持一份名字白名单：脚本定义了消费面之外的
名字即属违例——那是一段永远不会被调用的实现。白名单与 `src/` 里的调用字面量
由 `tests/unit/test_lua_checker.cpp` 从源码反查、双向对账，任何一侧漂移都会被拦下
（机制细节见 `src/lua/LuaSyntaxChecker.cpp` 头注）。

## 演进规则

- 新增事件 = 词表加一行 + 两侧各一个 C++ 调用点 + 白名单两个名字 + 签名写进
  `hooks.lua`；
- 新增查询 = rules 表加一项 + 白名单一个名字 + 签名写进 `hooks.lua`；
- 钩子名是脚本协议面（脚本按字符串引用）：改名 = 仓内教材与外部数据集同批
  硬切，无双名兼容期。

## 战斗管线挂点的位置裁定（原审计条目，已裁定）

1. **`post_parry` 的写回与位置**：该挂点位于招架判定落定之后
   （未招架支此时已在掉血之后），其 `damage` 覆盖对本次掉血不生效，且在成立支
   会覆盖 `RESULT_PARRY` 哨兵、破坏套装夺兵判定（`WeaponEffect` 按
   `damage == RESULT_PARRY` 识别）。**裁定**：`post_parry` 纯通知 + 通用 `text`
   追加，`damage` 字段删除；原四相位特效钩子的招架成立相位并入
   `post_parry`（`landed` 标志，成立支的 `handled` 本就不被消费）。重开条件：
   数据集出现「招架后改写伤害且作用于掉血」的真实用例——那属于 `pre_damage`
   的领地，不是 post。
2. **`post_damage` 的写回**：掉血已在 post 之前入账，`damage` 写回只影响显示与
   经验侧量、不作用于掉血；`handled` 在该位置本就不被消费（调用方丢弃返回值）。
   **裁定**：`post_damage` 只保留 `text` 追加，`damage`/`handled` 字段删除。
   `pre_land`（原 `parry_missed`）的 `{handled, damage, text}` 契约原样保留——
   接管跳过伤害正合 pre 语义。
3. **`post_talk` 时机**：接管（`handled`）时引擎侧对话未发生 → 不触发；
   引擎标准菜单支、NPC 菜单支、默认回绝支跑完后触发；脚本完全自定义
   `do_talk`（不经 `base_do_talk`）的 NPC 两侧挂点都不经过（与 `pre_talk`
   现状一致）。
4. **`post_hit` / `post_attack` / `post_fight` 三层边界**：
   `post_hit` = `CChar::cmd_hit_ob` 出手动作完成（战斗建立、`begin_fight` 落地）；
   `post_attack` = `CAttack::execute` 整招收尾（武器特效之后，每次招式一次）；
   `post_fight` = `CCombatd::fight` 回合末（常规出手 + 连击链之后）。
5. **`post_kill` 覆盖面**：PK 结算落地时机仅 PK 击杀触发；**裁定** NPC 击杀不进
   `post_kill`（由 `kill_reward` 事件覆盖），`post_kill` 保持纯 PK 收尾。
   重开条件：出现「NPC 击杀也要在击杀事件 post 侧收尾」的用例。

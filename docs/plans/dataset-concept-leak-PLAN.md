# 数据集概念泄漏清剿计划（`s_weapon_` 同类）

> 核查基准：2026-12-11。对照 `C:\jianghu-dataset`（5158 个 lua）与引擎侧
> （`src/`、`lua-default/`、`lua-sample/`、`cli/`、`tests/`）的字符串字面量做全量交集，
> 再逐条读上下文定性。证据行号为核查时快照，**实施时以符号名直查**。
>
> **判定口径（作者裁定）**：引擎交付物 = `src/` + `lua-default/` + `lua-sample/`，
> 三者内部互相引用属引擎自有，**不作为泄漏项**。只有引擎点名**数据集独有**的
> 世界实例、或从数据集的内容命名约定反推语义，才算泄漏。依据
> `docs/design/concepts/jianghu-concept.md` §1——「C++ 核心只提供驱动与规则时机的
> 申报，全部游戏世界由 Lua 数据集写成，并以整文件覆盖压过引擎自带的默认脚本」：
> 引擎可以定义接口词表与数据脚本键，不得点名数据集实例。
>
> 标 `[跨仓]` 的条目需 `C:\jianghu-dataset` 同步改动，落地时两边一并提交。
>
> 本文件是**任务清单，批次收口后整份删除**；`docs/design/`、`.claude/rules/`、
> `AGENTS.md`、剧本头注与任何代码注释都不得引用本计划。

## 实施前需拍板（拟议答案已给，作者点头即按拟议走）

| # | 决策点 | 拟议 |
|---|---|---|
| P1 | 城市守卫 NPC 名从哪读 | 新增 `city_data` 数据脚本键 `guard_npc`（引擎已有 `get_data_array/get_data_map` 专用读取器），读不到就跳过召唤 |
| P2 | 「中毒」由什么申报 | condition 脚本声明字段 `poison = 1`，引擎按字段判；不按状态名子串 |
| P3 | 钥匙认法 | 复用既有 `type` 词表（与 `base=="equip"`、`stype=="vendor"`、`IS_FOOD` 同构），脚本填 `type = "key"`；不新增第二套 `is_key` 字段 |
| P4 | 技能种类词表的归属 | 本轮收敛成一处常量 + 补 `move`；「改由 `data/` 脚本申报」列为后续批次，不混进本轮 |

---

## 批次 A：`src/` 点名数据集实例或其命名约定

- [ ] **A1 `src/cmd/CmdStandardCombat.cpp` 城市守卫召唤点名 `pub_guard`**
  - 核查：`CNpc* guard_npc = load_npc("pub_guard")` 是该名字在全仓库的唯一出现；
    引擎交付物（`src/`、`lua-default/`、`lua-sample/`）都没有 `pub_guard.lua`，
    只有数据集 `npc/pub1/pub_guard.lua`。`load_npc` 创建失败返回 `NULL`
    （`src/npc/NpcMgr.cpp` 的 `load_npc`），下一行 `guard_npc->move(env)` 无判空
    → 数据集不提供守卫即空指针解引用。该分支无单测
    （`tests/unit/test_cmd_standard_combat.cpp` 的 `Kill_CityGuardExempt_RuleVetoes`
    只覆盖 `guard_response` 豁免支）。
  - 设计：守卫的**具体身份**是世界内容；引擎只申报「城市守卫响应」这一个时机
    （`hooks.combat_rule` 的 `guard_response` 已是这个形状）。
  - 动作（P1）：经 `city_data` 读 `guard_npc` 键；**读不到即跳过召唤**，读到也判空
    后再用；召唤失败记 `LOG_ERROR` 不中断命令。
  - [跨仓] 数据集 `data/city_data.lua` 补 `guard_npc = "pub_guard"`。
  - 验收：单测两支——声明了守卫名→召唤成功且 `guard` 挂上；未声明→跳过且进程不崩；
    `run-cppcheck.ps1` 零问题、0 编译警告、`style.ps1` 已跑。

- [ ] **A2b 中毒判据改为状态申报（P2，随 A3 一并落地）**
  - 设计：同 P2——中毒由状态自身申报；不存在的状态名不进引擎。
  - 动作：`sleep` 合同睡入口与 `send_state` 共用同一个查询函数，按状态脚本的
    `poison` 声明字段判「是否中毒」。
  - [跨仓] 数据集 28 个 `*_poison` + `poison_sandu` 补 `poison = 1`
    （`ill_*`、`slumber_drug` 等非毒状态不加）。
  - 验收：挂声明了 `poison` 的状态→拦截且文案为中毒；挂 `drunk`→不拦截。

- [ ] **A3 `src/char/CharState.cpp` 用状态名子串判中毒**
  - 核查：`send_state` 里 `strstr(v[i], "poison")` 命中即置 `poi=1&` 下发客户端。
    这是从**数据集状态命名约定**反推语义，与 `s_weapon_` 前缀判定同形。数据集 55 个
    状态中 28 个叫 `*_poison`，当前约定侥幸成立；测试夹具 `dizzy`、`poison_x` 等
    不含该子串即漏判，内容改名即静默失效。
  - 设计：同 P2。「是否中毒」是状态的属性，不是名字的属性。
  - 动作（P2）：改为读状态脚本的 `poison` 声明字段；A2、A3 共用同一个查询函数
    （一次定下申报面，两处同源）。
  - [跨仓] 与 A2 同一批数据集改动。
  - 验收：单测——声明 `poison` 的状态置 `poi=1`；名字含 `poison` 但未声明的不置；
    名字不含但已声明的置。在 `tests/unit/test_char_state.cpp`（或邻近既有用例）补这三支。

- [ ] **A4 `src/room/Box.cpp` 钥匙硬判 `base_name == "key"`**
  - 核查：`CBox::handle_action` 的 `open` 支遍历背包，按
    `EQUALSTR(key->querystr("base_name"), "key")` 认钥匙，再比 `password`。
    `lua-sample/item/key.lua` 头注自认「Box.cpp 的硬判，故本文件必须名为 key.lua」。
    生产根组合（`script_root` = 数据集、`default_script_root` = `lua-default`）下
    `lua-default` **没有** `key.lua`，只有 `lua-sample` 有——即引擎的这道 C++ 硬判
    在生产里只能由**数据集恰好提供一个叫 `key` 的物品**来满足，内容方一改名，
    所有带锁箱子就再也打不开。数据集 `item/key.lua` 与教材同名纯属巧合，
    两边脚本**都没有 `type` 字段**。
  - 设计：「这是不是钥匙」是物品的类型属性，应由脚本申报，与引擎既有
    `base == "equip"`（`src/lua/LuaObjects.cpp`）、`stype == "vendor"`（同文件
    `create_npc`）、`IS_FOOD` 读 `type == "food"`（`src/lua/LuaItem.inl`）同一套词表。
  - 动作（P3）：改判 `type == "key"`；`password` 配对逻辑不动。
  - [跨仓] 数据集 `item/key.lua` 补 `type = "key"`。
  - 验收：单测——`type="key"` 且 `password` 相等→开锁；`base_name` 叫 `key` 但
    `type` 非 `key`→不开（证明不再按名字判）；`lua-sample/item/key.lua` 头注里
    「必须名为 key.lua」的自认同步删除（改判后该句失实）。

---

## 批次 B：内容词表被 C++ 枚举

- [ ] **B1 技能种类白名单 4 处拷贝，且漏 `move`**
  - 核查：22 项 `valid_types` 两份——`src/cmd/CmdStandardMaster.cpp`
    （`CCmdStandard::enable`）与 `src/lua/LuaSkill.cpp`
    （`CLuaSkill::setup_base_skill`）；7 项空手两份——`CmdStandardMaster.cpp`
    （`prepare` 路径）与 `src/cmd/CmdStandardCombat.cpp`（`cast` 空手支）；另有
    `src/char/CharFight.cpp` 的 5 项空手技击子集。数据集实际用到
    `usage == "move"`（26 个身法技能，如 `skill/high_skill/baituo/chanchu_bufa.lua`
    的 `return (usage == "dodge" or usage == "move")`），**不在 22 项内** →
    `enable move <技能>` 判「没有这个技能种类」，`enable check` 不列，
    `setup_base_skill` 不把它计入 `base_skill`。当前没有只认 `move` 的技能
    （都同时认 `dodge`），尚未暴露为故障。
  - 设计：种类是内容词表，同一名词只许有一处定义；漏项即内容扩展面被静默封死。
  - 动作（P4）：本轮把 22 项 / 7 项 / 5 项各收敛为**一处常量**（新头文件
    `src/skill/SkillKind.h`，命名按 `naming.instructions.md`），4 处引用之；
    22 项补 `move`。`cmd` 侧与 `lua` 侧共用同一常量，杜绝再次漂移。
  - 验收：`enable move <技能>` 通过、`enable check` 列出 `move`；
    `CLuaSkill::setup_base_skill` 的 `base_skill` 含 `move`；单测断言词表唯一且
    含数据集在用的全部 `usage` 种类；grep 确认工程内不再有第二份 `valid_types`。

- [ ] **B2 `type`/`base` 取值的注释与实现互相矛盾**
  - 核查：`src/lua/LuaEngine.cpp` 的 `get_script_type` 头注写「def 为默认值：具体取值
    （如 `"equip"`/`"food"`）由数据集脚本定义」，而实现侧把取值写死在
    `src/lua/LuaItem.inl`（`strcmp(type, "food")` 判 `IS_FOOD`）、
    `src/lua/LuaObjects.cpp`（`base == "equip"`）、`src/lua/LuaNpc.h`
    （`type="vendor"` 选 `CVendor` 基类）。
  - 设计：`type`/`base` 是**引擎定义的词表、脚本负责填写**，方向与注释相反；
    注释把接口词表说成内容自由定义，会误导后续把引擎侧判据当成可有可无。
  - 动作（P3/P4）：改写该头注为「`type`/`base` 词表由引擎定义，脚本按词表填写」；
    A4 落地后把 `equip`/`food`/`vendor`/`key` 收到与 B1 同风格的一处词表常量。
  - 验收：注释与实现同向；grep 无散落的类型字面量比较。

---

## 批次 C：观察项（本轮不动，留档防重复调查）

- [ ] **C1 测试侧的数据集名耦合（随 A~B 对应条目顺带清理，不单独立项）**
  - 核查：`tests/unit/test_carry_object.cpp` 的 mock 工厂注释断言数据集物品事实
    （`yuchandan` food/yaopin、`kuihuazhen` autocombineequip 可堆叠）；
    `test_post_attack.cpp` `xunshou_shu`/`beekeeping`；`test_set_effect.cpp`
    `qiankun_danuoyi`/`douzhuan_xingyi`；`test_setup_human.cpp` `taiji_shengong` 等；
    `cli/tests/*` `taiji_quan`/`kuihua_xinfa`。测试自带夹具、不读数据集，
    属**名字耦合**而非运行依赖。
  - 动作：A~B 落地时，凡断言点被改掉的用例同步改；纯夹具命名的不强迁。

- [ ] **C2 引擎 C++ 与数据集复用的玩家文案（非命名概念，不动）**
  - 核查：`src/` 812 条中文串与数据集比对命中 27 条，均为玩家可见文案复用
    （`src/char/CharFamily.cpp` 背叛师门一句、`src/char/CharLook.cpp`
    「前无古人，后无来者」称号表、`src/cmd/CmdStandardMaster.cpp` 若干读书提示）。
  - 动作：留档，不立项。

---

## 已核查、确认无需动作（留档防重复调查）

- **引擎交付物内部引用**：`lua-default/` 与 `lua-sample/` 是随引擎发行的内容
  （`docs/design/concepts/jianghu-concept.md` §1），其脚本之间、以及 C++ 对它们的
  点名，均属引擎自有。据此本轮不立项的有：
  `lua-default/room/house_rent.lua` 的 `transfer_tie`/`huicheng_juanzhou`、
  `lua-default/skill/basic/throwing.lua` 的 `feng_poison`（测试夹具
  `tests/unit/lua-tests/condition/feng_poison.lua` 因之保留）、
  `lua-default/item/liquid_base.lua` 的 `xx_poison`、
  `lua-default/data/rank.lua` 的 `buddhism`/`stealing`。
- **数据脚本键** `city_data` / `chanbanword` / `channel_config` / `login` / `hooks` /
  `constants` / `prelude` / `emote` / `rank` / `level_exp`：引擎定义接口、内容方填实现，
  属契约而非泄漏（`constants.lua`、`damage_msg.lua` 引擎两根不带，由数据集提供）。
- **引擎自带的房间名** `pk` / `jy` / `rk` / `room_void`：`lua-default/room/*.lua` 自带；
  `fb_registry` 是 C++ 内置 `CFBRegistry`（`src/lua/LuaObjects.cpp` 的 `create_room`
  兜底支）。
- **引擎自带的基础技能名** `query_skill("poison"/"force"/"literate"/"dodge"/"unarmed")`：
  `lua-default/skill/basic/` 全部自带（`axe` `blade` `claw` `club` `cuff` `dagger`
  `dodge` `finger` `force` `hammer` `hand` `leg` `literate` `music` `parry` `poison`
  `staff` `strike` `sword` `throwing` `unarmed` `whip`）。含
  `src/char/CharCombat.cpp` 的 `receive_poison` 里 `query_skill("poison", 1)`。
- **整文件覆盖导致的同名遮蔽**（13 对，含 `lua-default/skill/basic/poison.lua` ↔
  数据集 `skill/high_skill/xingxiu/poison.lua`、`lua-default/npc/monster_yongren.lua` ↔
  `npc/pub3/monster_yongren.lua`、`room/jy`、`room/pk`、`item/key`、`condition/drunk`、
  `condition/snake_poison`、`data/hooks|login|chanbanword|city_data|channel_config`）：
  这是 §1 明文的设计内机制，**不是缺陷**，不立项。
- 引擎两根的 `require(...)`、`load("kind", ...)` 全量可解析，无悬空引用
  （`load("room","house_")` 是前缀动态房，走 `resolve_room_prefix`）。
- `resolve_room_prefix` 的前缀表由脚本扫描动态构建（`CLuaEngine` 的
  `m_room_prefix_map`），无硬编码前缀。
- `cli/src` 的 `shen` / `skills` / `login` 是协议属性与面板名，非数据集概念。
- `lua-default/data/emote.lua` 的 `updated = connie/xiang/...` 是表情数据的作者署名。

## 运行记录

- 2026-12-11：完成全量核查（数据集 5158 脚本 × 引擎侧字面量交集 + 逐条上下文核实，
  另做中文文案比对 812 条、`require`/`load` 悬空扫描、同种类同名遮蔽扫描），
  落盘本计划；未改任何代码。
- 2026-12-11：按作者裁定修订口径——`lua-default/`、`lua-sample/` 属引擎交付物，
  其内容不作为泄漏项。删除原「`lua-default` 点名数据集实例」整批（4 条）、原 D1
  同名遮蔽（设计内整文件覆盖）与 D2 中对应 `lua-default` 行为的两条
  （`test_skill_throwing` 的 `feng_poison`、`test_house` 的 `transfer_tie`）；
  口径写入头部，拍板表收敛为 P1~P4；A4 补强「生产根组合下 `key.lua` 只能来自
  数据集」的跨边界依据。

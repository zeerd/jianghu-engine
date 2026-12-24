# 默认奖励规则（用户未指定奖励时）

## 1. 规则来源和代码位置

本规则归纳自 dataset 中既有剧情任务的完成处理。在 NPC 的 `accept_object` 或
`die` 中检索 `combat_exp`，可以找到同类代码。既有任务主要分为常规主线和
门派级大任务两种奖励规模，见 §3。

既有任务都在交付或击杀时直接计算奖励，没有供剧情任务共用的奖励模块；
`quest\quest_rewards.lua` 是商人任务专用。新任务也直接把公式写在完成处理里。
同一任务有多个完成分支时，可在该文件内提取 `local function`，不要新建跨任务
公共模块。

## 2. 公式

```lua
-- 经验：k = 奖励倍率（见 §3）
local exp = math.floor(who:query("age") * who:query("level") * k)
if exp < 3000 then
    exp = 2000 + random(3000)      -- random(n) 取 0..n-1，即保底 2000~4999
end

-- 声望随经验增加；负声望玩家得到负值，沿用既有任务的处理
local repute = random(math.floor(exp / 2)) + exp
if who:query("repute") < 0 then
    repute = -repute
end

who:add("combat_exp", exp)
who:add("repute", repute)
who:update_me()
```

## 3. 奖励倍率 k

用户或剧本已经指定奖励时按指定执行，只有未指定时才使用下表：

| 任务规模 | k | 依据 |
|---|---|---|
| 常规支线 / 日常挂接 | 0.87～1.5 | 既有常规任务的取值范围 |
| 重要剧情主线 | 2～5 | 介于常规任务和门派大任务之间 |
| 门派级大任务 | 约 10 | 既有门派大任务的取值 |

无法判断时取 1.5。同一任务只使用一个 k，将其写成完成处理中的常量，
并用一句注释说明任务规模判断，不写测试或文档依据。

## 4. 门派弟子的额外奖励

既有任务会在完成时检查门派，给本门弟子额外宝物：

```lua
if who:querystr("family/family_name") ~= "<相关门派>" then
    who:add("combat_exp", exp)
    -- 常规播报
else
    local bot = load("item", "<宝物 base_name>")
    if bot then
        bot:move(who)
        -- 或限时宝物：bot:set("owner", who:id(1)); bot:set("time", 24)
    end
    who:add("combat_exp", exp)
    -- 门派专属播报（宝物名入句）
end
```

- 优先使用 dataset 中已有的 item。可按门派检索该派 NPC 发放过的物品作为候选，
  不要仅为奖励随意新建物品；确需新宝物时，计入少量新增内容的预算并说明理由。
- 用户只说「给件宝物」但未点名时，从候选中选择，或提供通用消耗品；
  最终选择写入交付说明。

## 5. 完成播报

完成消息要写明**具体事件和确切数值**。事件句说明玩家完成了什么，主语是玩家，
不写开发用任务名，也不把反派的行动当作主句。数值单独成句：

```lua
-- 场景可见
message("vision", string.format("$HIR$N获得了%d的任务经验奖励，同时获得了%d点的江湖声望。", exp, repute), who)
-- 全服：先事件、后数值，完成时刻各一条，别连发
do_channel(self, nil, "chat", string.format("$HIC%s弟子%s(%s)$HIY<事件句>。$COM", who:querystr("family/family_name"), who:name(1), who:id(1)))
do_channel(self, nil, "chat", string.format("$HIC%s获得$HIY%d$HIC点的任务经验奖励，同时获得了%d点的江湖声望。$COM", who:name(1), exp, repute))
-- 门派级成就再加一条 sys 简报
do_channel(self, nil, "sys", string.format("%s(%s)<事件句>。", who:name(1), who:id(1)))
```

事件句和数值句使用固定措辞，便于玩家识别，也可作为任务推进消息的匹配文本，
见 `script-model.md` §4。

## 6. 接取间隔与防重复领奖

接取间隔必须由用户确认；未指定时默认建议每岁一次。实现时要同时保证：
同一次完成不能重复领奖，距上次完成未达到间隔时不能再次接取。

### 方案 A：每岁一次（默认建议）

```lua
-- 完成时：持久保存完成时的 age 和完成标记
who:set("<前缀>/jq", who:query("age"))
who:set("<前缀>/done", 1)

-- 接任务时检查
if who:query("<前缀>/jq") == who:query("age") then
    return "你今年已经做过这件事了。"
end
```

- 记录 `age`（岁）而不是日期，避免跨天误判或重登后重置，与既有任务一致。

### 方案 B：每天 / 每 X 分钟

使用秒级时间戳 `current_time()`：

```lua
-- 完成时
who:set("<前缀>/last", current_time())

-- 接任务时：INTERVAL 为秒数（86400 = 一天，1800 = 30 分钟）
local INTERVAL = 86400
local last = who:query("<前缀>/last")
if last ~= 0 and current_time() - last < INTERVAL then
    local left = INTERVAL - (current_time() - last)
    return string.format("这事还得再等%d分钟才能接。", (left + 59) // 60)
end
```

### 方案 C：一次性

完成标记同时用于阻止再次接取：完成时持久写入 `<前缀>/done`，接任务时检查
`who:query("<前缀>/done") ~= 0`，已完成则拒绝。

### 通用要求

- 任务进行中的状态使用 `"T"` 临时状态；完成时的 `age`、时间戳和完成标记必须
  持久保存。
- 放弃任务时，`who:del("<前缀>")` 会清除整棵状态子树。如果接取间隔记录也在该
  前缀下，会被一并清除；不希望放弃任务后重置间隔的键要放在该子树之外，
  例如独立的 `jq_last`，并在交付说明或确认记录中说明。
- 接取方案、具体间隔和选择理由写入交付说明。

## 7. 可选：接入门派日常

任务由门派派单（`npc\class\zushi.lua`）时，完成处理中推进日常步骤：

```lua
if who:query("daily/family/task/daily/step") == <本任务 step> then
    who:set("daily/family/task/daily/step", <step + 2>)
end
```

`step % 10 == 2` 时的经验和门派贡献由派单方统一发放。接入时只修改 `step`，
不要在任务完成处理中重复发放日常奖励。用户或剧本未提门派日常时不要接入。

## 8. 自查

- [ ] 经验保底、声望公式、负声望取负都已实现，k 有明确的选择理由。
- [ ] 接取间隔与用户确认一致，接取检查和完成记录使用同一组状态键。
- [ ] 完成记录持久保存，重复交付或重复击杀不会再次发奖。
- [ ] 播报包含事件句和确切数值，事件句主语是玩家；门派级成就按需增加 sys
      简报，不重复刷屏。
- [ ] 额外宝物来自既有 item；确需新建时已计入预算并说明理由。
- [ ] 奖励公式直接写在完成处理中，或提取为本文件 `local function`，没有新建
      跨任务公共模块。

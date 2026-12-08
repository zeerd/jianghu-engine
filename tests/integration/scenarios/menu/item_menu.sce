# item_menu.sce — 背包可用物与地面上的物：菜单要「使用」、要「拾起」
#
# 覆盖：
#   · DOWNOBJECT 的 f=（可使用）与 g=（可拾取）标志下发；
#   · 客户端对象菜单的两个分支——背包支（观察/丢弃/使用…）与地面支（只有拾起）；
#   · 菜单命令的目标解析：`use` 过了房间标志之后才 `get_self_object`，target
#     错了静默无回执、本段必超时——这正是 book_menu.sce 不选中「研读」时
#     补不上的那一段（山脚 no_fight 在解析目标之前就回错，验不出目标对不对）。
#
# 判定：
#   · 内容断言用 `menuitem` / `nomenuitem`，一次开菜单连断「有 / 无」；
#   · 「使用」选中后的回执是 `do_use` 的 notify_fail（满血不需用药，
#     「你现在不需要用回春丹。」）——私发文案确定，且**不消耗**该物品，
#     同一件东西随后还能走 drop → 地面菜单 → 拾起；
#   · 落地断言两层：`wait text 你向青云山山脚里丢下…` 是 message_vision
#     本人版，`wait object 回春丹` 是状态（真从背包进了房间）；
#   · 拾起回执带发起者名字、房间版播报——只有本道会往山脚丢回春丹再捡回来，
#     播报只由本道触发；最后重开菜单断「用回背包了」，回执不等于状态（§9.4①）。
#
# 前置：provision/menu_supplies.sce 已买入 1 粒回春丹（只买 1 粒的理由见该片段
#   头注——买 2 粒会堆叠，drop 之后背包仍有同名物，/t 背包优先会解析回背包）。

# --- 背包物品菜单：可用物出「使用」，不该出「研读 / 装备」 ---
cmd /t hui chun dan
cmd .menu
wait menu timeout=10000
assert menuitem 使用回春丹 timeout=10000
assert menuitem 观察回春丹 timeout=10000
assert nomenuitem 研读 timeout=10000
assert nomenuitem 装备 timeout=10000

clear
menu 使用
wait text 你现在不需要用回春丹 timeout=10000

# --- 地面物品菜单：没进背包就只有「拾起」 ---
# 目标复位后重新定向（§8.5）：drop 之后同一个 id 已从背包移到房间，
# /t 的背包优先解析此刻才落到房间那条
clear
cmd /t hui chun dan
cmd /drop
wait text 你向青云山山脚里丢下数量1的回春丹 timeout=10000
# 状态复核：真落到房间了（`object` 只查房间对象，背包里有它时不成立）
wait object 回春丹 timeout=10000

cmd .menu
wait menu timeout=10000
assert menuitem 拾起回春丹 timeout=10000
assert nomenuitem 观察 timeout=10000
assert nomenuitem 使用 timeout=10000

clear
menu 拾起
wait text 拾起数量1的回春丹 timeout=10000

# 状态复核：回背包了——重开菜单应是「使用」而不是「拾起」
cmd .menu
wait menu timeout=10000
assert menuitem 使用回春丹 timeout=10000
assert nomenuitem 拾起 timeout=10000
cmd /t 0

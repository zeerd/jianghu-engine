# equip_menu.sce — 可装备物：菜单出「装备」，戴上后换成「卸下」
#
# 覆盖：
#   · DOWNOBJECT 的 w=（可装备）与 RTNITEM 的 E=（此刻戴在哪个槽位）两个字段
#     在菜单里的分工——前者决定「能不能戴」，后者决定「戴没戴」；
#   · `open_object_menu` 的装备支按实际槽位二选一：没戴只出「装备」、
#     戴着只出「卸下」，两个同时在场就是拼装写错了；
#   · 菜单命令的目标解析：`wield` 过了忙碌检查之后才 `get_self_object`，
#     target 错了静默无回执、`wait wield` 必超时。
#
# 判定（两层，缺一层都算没测到位，同 mountain_foot/wield_sword.sce 的口径）：
#   · 装备回执「抽出一柄」只说明动作发生了——回执里没有任何槽位信息；
#   · `wait wield 铁剑 右手` 断物品真落进右手槽（wield_position 由 CLI 侧
#     inventory 的 wield 字段判，不靠文本猜）。
#
# 前置：provision/menu_supplies.sce 已买入铁剑；本段全程在山脚不挪窝。
# ⚠ 目标复位：命令都靠 /t 定向，块末 /t 0（§8.5）。

cmd /t sample_sword_basic
cmd .menu
wait menu timeout=10000
assert menuitem 装备铁剑 timeout=10000
assert nomenuitem 卸下 timeout=10000
assert nomenuitem 研读 timeout=10000

clear
menu 装备
wait text 抽出一柄 timeout=10000
wait wield 铁剑 右手 timeout=15000

# 戴上之后重开：槽位非 0，菜单换成「卸下」
cmd .menu
wait menu timeout=10000
assert menuitem 卸下铁剑 timeout=10000
assert nomenuitem 装备 timeout=10000
cmd /t 0

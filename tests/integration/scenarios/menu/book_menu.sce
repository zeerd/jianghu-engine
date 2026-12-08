# book_menu.sce — 背包里的书：对象菜单要有「研读」，并真读进去
#
# 覆盖：
#   · DOWNOBJECT 的 bk= 标志下发（`CItem::get_info` 按 querymap("skill") 补的
#     ——书带不上这个标志，菜单就少「研读」一项，本段必红）；
#   · 客户端按标志拼菜单的书分支（`GameState::open_object_menu` 的 can_study 支）；
#   · 菜单项选中后回灌 `CCmdStandard::study` 的**真实读入分支**。
#
# 为什么在半山腰：`study` 在解析目标**之前**先查房间的 no_study / no_fight——
#   山脚 no_fight=1，那里点「研读」只会回「安全区内禁止练功。」，那是房间特性，
#   证明不了书被读了。半山腰两个标志都没有，study 才一路走到研读回执；这条路径
#   的现成佐证是 learn_basic.sce 的 `你要读什么？`——它就落在房间检查之后。
#
# 真读进去的三道前置，本片自己解决、不借别道产物：
#   · 拜师（`common/apprentice.sce`，排在本片之前）——`learn` 要求 is_apprentice_of，
#     且 attempt_apprentice 的入门礼给 combat_exp +50000，越过秘籍 exp_required 1000；
#   · `/learn literate`——`query_skill("literate",1)` 为 0 直接回「你是个文盲」，
#     到不了研读分支；
#   · 等不忙——请教回执先发、STATE 随命令末发出，sleep 500 跳过在途再收 not_busy
#     （design §7.1 的双分支姿势）；漏了这步 study 撞上 is_busy() 只回「你现在正
#     忙着呢。」，照样读不进去。
#
# 判定：内容断言用 `menuitem` / `nomenuitem`——只读不发，一次开菜单连断「有 / 无」；
#   「研读」选中后的回执是 tell_object 私发的「你研读有关基本内功的技巧，似乎有点
#   心得。」，同房各道读各自的书也串不进来。房间版「<名>正专心地研读<物>。」有
#   同行账号、按 §9.4② 该锚定到人名，本片不取它作判据。
#
# 前置：lane_menu.sce 已在**山脚**跑完 menu_supplies / item_menu / equip_menu，
#   并 include common/apprentice.sce——本片起点在半山腰，身上已有内功秘籍。

cmd /t qing yun zi
clear
cmd /learn literate
wait text 进步了 timeout=10000
sleep 500
wait not_busy timeout=10000

cmd /t sample_book_force
cmd .menu
wait menu timeout=10000
assert menuitem 研读内功秘籍 timeout=10000
assert menuitem 观察内功秘籍 timeout=10000
assert nomenuitem 使用 timeout=10000
assert nomenuitem 装备 timeout=10000

clear
menu 研读
wait text 你研读有关基本内功的技巧，似乎有点心得 timeout=10000
cmd /t 0

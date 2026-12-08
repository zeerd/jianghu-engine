# lane_menu.sce — L12 道：对象菜单
#
# 职责：断言客户端按服务端**能力标志**拼出来的对象菜单——书的菜单有「研读」、
#   可用药的菜单有「使用」、可装备的菜单有「装备→戴上后换卸下」、地上的东西只有
#   「拾起」——并各选中一项把命令发回服务端，钉住菜单命令的路由：`use` / `wield`
#   验目标解析，`study` 在半山腰验真读入（山脚 no_fight=1 会在解析目标之前就回错，
#   验不出书有没有被读，理由见 book_menu.sce 头注）。
#
# 为什么单独一条道（并行隔离）：
#   · 菜单是**客户端本地状态**：`.menu` 一开，`menuitem` / `nomenuitem` 读到的
#     就是那一刻的全部菜单项。别的账号发来的服务器菜单（组队邀请、`look` 箱子
#     的内容菜单、NPC 询问菜单）会写进同一份菜单状态——挂进任何既有道，都会
#     让「有 / 无」断言读到该道自己的菜单而红或假绿；
#   · 采购（内功秘籍 / 回春丹 / 铁剑）与各道同走山脚商人，本道自购自用，
#     不碰 design §2.4 钉给唯一道的稀缺资源（山脚木箱、锁箱铜钥匙、穿戴四件、
#     重伤山贼、副本等）；拜师与半山腰都是各道共用的公共面，本道只做只读断言；
#   · 按 design §2.5「新增场景默认不得进当轮关键路径道」（L2/L3 贴地）：本道
#     只有采购 + 拜师 + 三段菜单，远短于当轮关键路径，开独立道取并行最长、
#     不改墙钟。
#
# 判定纪律（§9.4）：
#   · 内容断言用 `menuitem` / `nomenuitem`——只读不发，一次开菜单连断多条
#     「有 / 无」，只断「有」看不出拼装规则有没有写过头；
#   · 路由断言用 `menu <文本>` 真发命令：回执取私发（notify_fail /
#     tell_object）或本人版（message_vision 的「你…」），房间版播报只在
#     「只由本道触发」时用（item_menu 那段的丢弃方只有本道）。
#
# 段序（顺序即执行序，改段就要同步改这里的理由）：
#   · item_menu / equip_menu 钉在**山脚**：item_menu 的落地断言写死了
#     「你向青云山山脚里丢下…」，必须在 common/apprentice 之前——后者一开跑
#     就 /go 半山腰，回山脚要多走一个来回；
#   · common/apprentice 夹在中间：它自带 `wait room 青云山山脚` 起步条件，且一并
#     解决 book_menu 的两件前置——把人带到半山腰、入门礼给 combat_exp；
#   · book_menu 收尾在半山腰，随后道内不再挪窝。
#
# 不挂 common/quit.sce——与 L2~L11 同例：quit 触发全量落库、会把服务端工作线程
#   停顿数秒，本道没有必须收口的理由，跑完即止。

include common/login.sce
include provision/menu_supplies.sce
# 山脚两段：顺序不可挪到 common/apprentice 之后（理由见上「段序」）
include menu/item_menu.sce
include menu/equip_menu.sce
# 拜师一趟解决半山腰 + 师徒关系 + 入门礼历练（book_menu 的三道前置之二）
include common/apprentice.sce
include menu/book_menu.sce

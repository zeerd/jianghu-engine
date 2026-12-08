# menu_supplies.sce — L12（对象菜单道）在山脚商人的补给采购
#
# 三件商品各喂一条菜单分支，采购量按本道所需核算、合计不超库存
# （design §2.4「商人库存按各道所需采购」）：
#   内功秘籍（商品 3）1 本 —— book_menu.sce 断「研读」；库存 5，L2 已占 1
#   回春丹  （商品 6）1 粒 —— item_menu.sce 断「使用」后**再丢到地上**断
#                             「拾起」——同一件东西走完背包 → 地面 → 背包，
#                             落地后背包必须没有它，/t 的背包优先解析才落到
#                             房间那条；故只买 1 粒（买 2 粒会堆叠，drop 之后
#                             背包仍有同名物，地面菜单断言读不到）；库存 200
#   铁剑    （商品 1）1 柄 —— equip_menu.sce 断「装备→卸下」；库存 10，L1/L2 各占 1
#
# 判定：每买必等成交回执——只发 /buy 不看回执等于没测。成交回执是
#   message_vision 的本人版「你从杂货老板那里买下了…」，山脚多账号并行采购
#   时不会被别人的成交串满足。
#
# 商品号是商人的位置序（carry_good 顺序即 1..N），新商品只能**追加在末尾**，
# 插队会让所有已写死的 /buy <n> 全部错位。

# 刚落地（登录只确认 GOTOROOM 已处理，房间对象是另一条报文、可能晚一拍）：
# 先等本片段要用的商人到齐再定向
wait object 杂货老板
cmd /t huo ji

clear
cmd /buy 3
wait text 你从杂货老板那里买下了数量1的内功秘籍 timeout=10000

clear
cmd /buy 6
wait text 你从杂货老板那里买下了数量1的回春丹 timeout=10000

clear
cmd /buy 1
wait text 你从杂货老板那里买下了数量1的铁剑 timeout=10000

wait item 内功秘籍 timeout=10000
wait item 回春丹 timeout=10000
wait item 铁剑 timeout=10000

# 逐发成交已证明买入链路；命令回执与 STATE 分两段到达，sleep 500 跳过在途
# 间隙再收 not_busy，下面的菜单选中才不会被 is_busy() 拒（§8.1 的双分支姿势）
sleep 500
wait not_busy timeout=10000
cmd /t 0

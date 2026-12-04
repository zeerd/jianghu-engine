# shared_base.sce — 共享模块（require 缓存）语义：闭包重载 + reload all 全量换新
#
# 起始房间脚本 require 共享模块 room/e2e_reload_common，消费方在 chunk 顶层
# 把模块表捕获成局部量——换新必须「清 package.loaded + 重跑消费方」两步
# （机制见 docs/design/lua-hot-reload.md）。链上进入本片段时：common 文件 a、
# 缓存甲、共甲，房间文件 b（房景乙）。四段各钉一头：
#   段 1 自动闭包·正向：改模块文件 → 心跳闭包 → 消费方换新（共乙、缓存=乙）；
#   段 2 手动单发：/reload <模块名> 走同一闭包，回执如实；
#   段 3 reload all 判别段（原剧本跳变断言归位）：回切甲后**不等自动、紧接
#       reload all**——主序（心跳 5s 拍点远慢于毫秒级命令）下甲跳变由
#       reload all 完成；心跳抢先时由闭包完成、断言等价成立，两序皆立无竞态。
#       段末显式 wait 自动广播钉掉「reload all 后心跳对文件甲的补判变」
#       （基线乙→甲必播一次），两序下它都先于段末 look 被等到，段 4 的
#       clear 必然落在其后，段 4 的 wait 不会被陈旧同名广播提前满足；
#   段 4 自动闭包·反向兼收尾：回切乙等自动（共乙），收尾状态 common 文件 b、
#       共乙——noop 片段的头注依赖此状态。
# clear 在 filecopy 之前，理由同 auto_npc.sce。

# ---- 段 1：自动闭包（改模块 → 消费方重跑换新）----
clear
filecopy $fixtures/b/room/e2e_reload_common.lua $scripts/room/e2e_reload_common.lua
wait text 自动重载完成：e2e_reload_common timeout=20000

cmd /t 0
clear
cmd /look
wait text 【共乙】 timeout=10000
wait text 缓存=乙 timeout=10000
wait text 【房景乙】 timeout=10000

# ---- 段 2：手动单发（回执如实；文件未动，无心跳扰动）----
clear
cmd /reload e2e_reload_common
wait text Lua 脚本已重载。 timeout=10000

# ---- 段 3：reload all 全量换新（乙→甲跳变 + 全成功回执）----
clear
filecopy $fixtures/a/room/e2e_reload_common.lua $scripts/room/e2e_reload_common.lua
cmd /reload all
wait text 所有 Lua 脚本已重载。 timeout=10000
# 段 3 心跳补判变的广播（文件甲 vs 基线乙，两序必来一次）：等到它，段末
# clear 才能确定晚于它，段 4 的同名 wait 才干净
wait text 自动重载完成：e2e_reload_common timeout=20000

cmd /t 0
clear
cmd /look
wait text 【共甲】 timeout=10000
wait text 缓存=甲 timeout=10000
wait text 【房景乙】 timeout=10000

# ---- 段 4：自动闭包（反向，兼 noop 依赖的收尾状态）----
clear
filecopy $fixtures/b/room/e2e_reload_common.lua $scripts/room/e2e_reload_common.lua
wait text 自动重载完成：e2e_reload_common timeout=20000

cmd /t 0
clear
cmd /look
wait text 【共乙】 timeout=10000
wait text 缓存=乙 timeout=10000

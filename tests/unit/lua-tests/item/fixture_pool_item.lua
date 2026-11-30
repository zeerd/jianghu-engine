-- fixture_pool_item.lua 测试专用：池类物品契约（与数据集 sword_1 同形）
--
-- create(self, flag) 按 flag（池下标，1 基）决定显示名与持久化的 index；
-- flag 缺省/越界回退第一把。热重载链路必须携带实例既有的 index，否则
-- 整池重掷、物品身份被静默改写。
local pool = {
    { "池剑一", "pool jian yi" },
    { "池剑二", "pool jian er" },
    { "池剑三", "pool jian san" },
}

return {
    type = "item",

    create = function(self, flag)
        local lvl = 1
        if flag and flag >= 1 and flag <= #pool then
            lvl = flag
        end
        local it = pool[lvl]
        self:set_name(it[1], it[2])
        self:set("index", lvl)
    end,
}

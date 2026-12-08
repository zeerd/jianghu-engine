-- sample_stronghold.lua  黑风寨大厅（副本房间）
-- 示例副本房间：展示副本房间的简单实现

return {
    type = "fbroom",
    name = "黑风寨大厅",

    npcs = {
        {
            -- 添加副本管理员
            name = "sample_fb_manager",
            setup = function(self)
                self:set_name("黑风寨小头目", "xiao tou mu")
                self:set("title", "副本管理员")
            end,
        },
    },

    -- 副本门：退回庭院。第三个参数是庭院一侧的出口名（来路出口）。
    doors = {
        { "庭院大门", "黑风寨庭院", "聚义大厅" },
    },

    create = function(self)
        self:set_name("黑风寨大厅")
        self:set("no_renwu", 1)
        self:set(
            "long",
            "这是黑风寨的大厅，四周挂满了刀枪剑戟。几个山贼正在大厅里巡逻。"
        )
    end,

    init = function(self, me)
        if not me:is_user() then
            return
        end

        tell_object(me, "$HIR你进入了黑风寨大厅！")

        -- 刷出战斗NPC
        if self:query("spawned") == 0 then
            -- 刷出3个小喽啰
            for i = 1, 3 do
                self:add_object("npc", "sample_bandit_low")
            end
            -- 刷出1个大当家
            self:add_object("npc", "sample_bandit_boss")
            self:set("spawned", 1)
        end
    end,
}

-- sample_mountain_mid.lua  青云山半山腰
-- 示例房间：展示声明键 npcs / doors 的写法——NPC 与出口在表里声明，
-- create 只留房间属性等命令式部分。
-- 使用 require 引入房间公共模块，复用 do_look 逻辑

local common = require("room.sample_room_common")

return {
    type = "room",
    name = "青云山半山腰",

    npcs = {
        "sample_master",
        "sample_wooden_dummy",
        "sample_iron_dummy",
        {
            -- 重伤山贼：路边一击即死的残血靶，空白模板 blank_npc 就地捏人
            name = "blank_npc",
            setup = function(self)
                self:set("eff_hp", 1)
                self:set("hp", 1)
                self:set_name("重伤山贼", "zhong shang shan zei")
                self:set("long", "一个重伤倒地的山贼，气若游丝，已经无力再战。")
                self:set("level", 1)
                self:set("combat_exp", 3)
            end,
        },
    },

    -- 出口四元组：门id, 目标房, 目标房回程门 [, 方向]（后两参可缺省）。
    -- 门的四个名字见 sample_mountain_foot.lua 的出口列表注释
    doors = {
        { "青云山山脚", "青云山山脚", "青云山半山腰" },
        { "青云山山顶", "青云山山顶", "青云山半山腰" },
    },

    create = function(self)
        self:set_name("青云山半山腰")
        self:set(
            "long",
            "这里是青云山的半山腰，云雾缭绕，风景宜人。一位隐世高手在此隐居，据说可以传授武功。路边有几间草棚可供旅人临时休息，另立着一个供人练功的木人，墙角还戳着一具铁铸的演武桩。"
        )
        self:set("valid_startroom", 1)
        self:set("sleep_room", 1)
    end,

    do_look = function(self, me)
        return common.do_look(self, me)
    end,
}

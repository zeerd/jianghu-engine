-- sample_tea_stall.lua  山脚茶棚
-- 示例房间：展示 resource/water（fill 装水）与 call_out_room 逗留计时
return {
    type = "room",
    name = "山脚茶棚",

    create = function(self)
        self:set_name("山脚茶棚")

        -- 支持 fill 命令的关键：标记此房间有水源
        self:set("resource/water", 1)
        self:set("resource/water_name", "清茶")
        self:set("resource/water_type", "tea")
        -- 茶棚是营业场所，装一壶茶收 10 文茶钱（fee>0 时 liquid_base.do_fill
        -- 从客人的钱庄存款扣费，分文没有的客人装不了水）
        self:set("resource/fee", 10)

        -- 连接回山脚
        self:add_object("door", "青云山山脚", "青云山山脚", "山脚茶棚")

        self:set(
            "long",
            "路边搭着一个简陋的茶棚，几根竹竿撑起一片油布，下面摆着两张条凳和一张矮桌。"
                .. "炉上的水壶正咕嘟作响，空气中弥漫着淡淡的茶香。"
        )
    end,

    do_look = function(self, me)
        self:say(self:querystr("long"), me)
        self:say("这里可以给容器装水（fill <容器ID>）。", me)
        self:send_menu(me)
        return 1
    end,

    -- 逗留事件：进棚的客人坐下歇脚，呆满 10 拍老板才给续茶。登记用
    -- call_out_room：到点前客人离开茶棚（换房间、被移走都算），这次歇脚
    -- 即作废——作废发生在离开那一刻，回来也不会接续旧计时。
    init = function(self, me)
        if not me:is_user() then
            return
        end
        tell_object(me, "你在茶棚坐下歇脚。")
        me:call_out_room("tea_linger", 10)
    end,

    -- 延迟函数写在发起 call_out 的脚本里；到点时 self = 玩家
    tea_linger = function(self)
        tell_object(self, "歇够了脚，老板给你续上一碗热茶。")
    end,
}

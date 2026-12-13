-- babu_ganchan.lua  八步赶蝉
-- 公共轻功，可激发到 dodge 槽：不问师承，需基本轻功打底。
-- 轻功身法，讲究提气疾行，步履轻快。

return {
    usages = { "dodge" },

    create = function(self)
        self:set_name("八步赶蝉")
    end,

    -- 躲闪播报：三条文案按身法境界递进，随机取一条
    query_dodge_msg = function(self, me)
        local msgs = {
            "但是$n深吸一口气，沉肩提膝，运起八步赶蝉。",
            "但是$n脚下生风，身形轻盈地掠出数丈。",
            "但是$n身影飘忽，化作一道残影，瞬息千里。",
        }
        return msgs[math.random(3)]
    end,

    valid_learn = function(self, me)
        if me:query_skill("dodge", 1) < 10 then
            return notify_fail("你的基本轻功火候不够，还练不了八步赶蝉。")
        end
        return 1
    end,

    practice_skill = function(self, me)
        if me:query("hp") < 5 then
            return notify_fail("你现在体力不支，练不了轻功。")
        end
        me:receive_damage("hp", 5)
        return 1
    end,
}

-- str_bonus_sample.lua  声明 str 加成的测试夹具
-- 技能等级是否计入 str 加成由脚本的 str_bonus 表字段申报：本夹具刻意
-- 不在引擎旧有的取大清单里，用于锚定「问声明、不查清单」。
return {
    str_bonus = true,

    create = function(self)
        self:set_name("夹具加成技能")
    end,
}

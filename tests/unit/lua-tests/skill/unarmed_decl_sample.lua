-- unarmed_decl_sample.lua  声明空手种类的测试夹具
-- 种类是否算空手由脚本的 unarmed 表字段申报：本夹具刻意不在引擎旧有的
-- 空手种类清单里，用于锚定「问声明、不查清单」。
return {
    unarmed = true,

    create = function(self)
        self:set_name("夹具空手种类")
    end,
}

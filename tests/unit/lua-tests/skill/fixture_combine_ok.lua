-- fixture_combine_ok.lua  组合判定夹具：valid_combine 恒放行
-- 供 prepare 的 can_prepare_combine 前后对照：钩子缺席（回落 valid_combine
-- → 放行）与钩子返回 false（覆盖 valid_combine → 否决）必须可区分。
return {
    create = function(self)
        self:set_name("组合放行夹具")
    end,

    valid_combine = function(self, combo)
        -- 引擎按整数读取返回值（lua_tointeger），布尔会被折成 0
        return 1
    end,
}

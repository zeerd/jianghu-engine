-- poison（测试夹具：申报了 poison 字段的中毒状态）

return {
    poison = true,

    update_condition = function(self, me, duration)
        if duration < 1 then
            return 0
        end
        duration = duration - 1
        return CND_CONTINUE, duration
    end,
}

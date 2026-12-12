-- toxin（测试夹具：申报了 poison 字段但名字不含 poison 的状态——
-- 「是否中毒」按申报字段判定、不按状态名子串的正例）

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

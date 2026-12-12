-- poison_x（测试夹具：名字含 poison 但未申报 poison 字段——
-- 「是否中毒」按申报字段判定、不按状态名子串的反例）

return {
    update_condition = function(self, me, duration)
        if duration < 1 then
            return 0
        end
        duration = duration - 1
        return CND_CONTINUE, duration
    end,
}

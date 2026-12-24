-- command/sysstats.lua — 查看引擎自身资源监控（巫师工具）。
--
-- 用法：
--   sysstats          最近 1 小时
--   sysstats 12h      最近 12 小时
--   sysstats 24h      最近 24 小时
--
-- 每次返回 30 个等宽时间桶；表格每行对应一个桶，数值为桶内平均值，
-- 空桶（尚无样本）以 - 表示。数据来自绑定 system_stats(span)。
local M = {}

local VALID_SPANS = { ["1h"] = true, ["12h"] = true, ["24h"] = true }

local function fmt_bucket(bucket)
    local clock = os.date("%H:%M", bucket.start_time)
    if bucket.n == 0 then
        return string.format("%s  %6s  %7s  %7s  %7s  %7s  %4d", clock, "-", "-", "-", "-", "-", 0)
    end
    return string.format(
        "%s  %6.2f  %7.2f  %7.2f  %7.2f  %7.2f  %4d",
        clock,
        bucket.cpu_pct,
        bucket.mem_bytes / 1048576,
        bucket.priv_bytes / 1048576,
        bucket.sent_bps / 1024,
        bucket.recv_bps / 1024,
        bucket.n
    )
end

function M.sysstats(me, target, arg)
    if not me:is_wizard() then
        return notify_fail("你没有权限这样做。")
    end

    local span = (arg or ""):match("^%s*(.-)%s*$")
    if span == "" then
        span = "1h"
    end
    if not VALID_SPANS[span] then
        return notify_fail("用法：sysstats [1h|12h|24h]")
    end

    local buckets = system_stats(span)
    tell_object(
        me,
        string.format(
            "系统资源监控（最近 %s，30 个时间桶，CPU%% / 内存MB / 私有MB / 发送KB/s / 接收KB/s / 样本）",
            span
        )
    )
    tell_object(me, "  时间     CPU  内存MB  私有MB  发KB/s  收KB/s  样本")
    for _, bucket in ipairs(buckets) do
        tell_object(me, fmt_bucket(bucket))
    end
    return 1
end

return M

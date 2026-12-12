-- command/into.lua — 进入目标容器（玩家背包、箱子等）
--
-- 容器一旦成为自己的环境，其内容物即落入目标解析范围（get_room_char、
-- present 都在环境容器里找），操作者由此就地选中并处理他人随身物，不必先
-- 搜身取出。容器内没有出口（客户端只在房间里收 ADDDOOR），出去用 goto 飞走。
--
-- 权限自检：命令分发到本层时 C++ 三张命令表已查过一遍，巫师门槛由命令自己
-- 把（70 = 观察他人随身物、搜身同档）。

local M = {}

local WIZ_GRANT = 70

function M.into(me, target, arg)
    if me:query("grant") < WIZ_GRANT then
        return notify_fail("你没有权限这样做。")
    end

    local env = me:environment()
    local container
    if env then
        container = env:present("object_id", target)
    end
    if not container then
        return notify_fail("你要进入谁的身上？")
    end

    -- 巫阶闸只对「别人」成立：自己跟自己比无意义，自移交给 move 拒
    if
        container:object_id() ~= me:object_id()
        and container:is_living()
        and me:query("grant") <= container:query("grant")
    then
        return notify_fail("你的巫师等级必须比对方高，才能进入对方身上。")
    end

    -- 进入是视角切换而非搬运货物：move 的负重闸防的是物品超载与复制，对
    -- 「人进容器」不适用，故进出期间临时放开目标的 infinity，进出各还原。
    local had_infinity = container:query("infinity") ~= 0
    if not had_infinity then
        container:set("infinity", 1)
    end
    local ok = me:move(container)
    if not had_infinity then
        container:del("infinity")
    end
    if not ok then
        return notify_fail("你进不去。")
    end

    -- 被进入者的房间视图不显示自己背包里的活人，必须点名告知
    if container:is_user() then
        tell_object(container, string.format("%s钻进了你的背包。", me:name()))
    end

    return 1
end

return M

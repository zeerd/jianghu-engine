-- module_api.lua: module surface for the module-field check (defense 9).
local M = {}

function M.ping() end

M.pong = function() end

local function hidden() end

-- 返回一张子表：调用结果是它自己，不是 M 这张模块表
function M.make()
    local child = {}
    function child.child_ping() end
    return child
end

return M

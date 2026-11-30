-- scope_local_visible_ok.lua: 声明作用域之内的局部读必须照常放行。
local function inner()
    local scoped_ok = 1
    return scoped_ok + 1
end

return { inner = inner }

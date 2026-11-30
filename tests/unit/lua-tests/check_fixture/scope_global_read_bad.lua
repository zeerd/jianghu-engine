-- scope_global_read_bad.lua: 局部只在其声明所在块内可见。内层声明泄漏到
-- 全文件，会把外层这个必然取到 nil 的全局读一起放走。
local function inner()
    local scoped_tmp = 1
    return scoped_tmp
end

scoped_tmp()

return { inner = inner }

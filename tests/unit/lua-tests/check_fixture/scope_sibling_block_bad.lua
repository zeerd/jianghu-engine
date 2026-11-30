-- scope_sibling_block_bad.lua: 兄弟块之间互相看不见——深度相同不等于同一
-- 块，只比块深会把这个全局读当成局部放走。
flag_a = true
flag_b = true

if flag_a then
    local sibling_name = 1
end

if flag_b then
    sibling_name()
end

return { ok = true }

-- self_field_method_ok.lua: holder.self 里的 self 是 holder 的字段，与引擎
-- 压入的 self 毫无关系；按普通接收者口径（任一脚本已定义）判。
local holder = {}
holder.self = {}
other_tbl = {}
function other_tbl.zz_probe_method() end

holder.self:zz_probe_method()

return { ok = true }

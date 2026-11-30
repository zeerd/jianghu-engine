-- load_key_dynamic_ok.lua: name 不是字面量时静态无从解析，不该报失败。
local dynamic_name = "zzz_no_such_room_anywhere"
load("room", dynamic_name)

return { ok = true }

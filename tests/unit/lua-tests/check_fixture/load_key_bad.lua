-- load_key_bad.lua: 数据键解析不到实体脚本，运行期装载落空。
load("room", "zzz_no_such_room_anywhere")

return { ok = true }

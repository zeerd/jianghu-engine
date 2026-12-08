-- t_decl_nocreate.lua  契约测试夹具：无 create 钩子的声明键房间
--
-- 声明键不依赖 create 存在：脚本只声明 npcs / doors 时照样展开，
-- create 缺位仍由 C++ 基类兜底。

return {
    type = "room",
    name = "无 create 声明键房",

    npcs = { "t_fixture_npc" },
    doors = { { "t_decl_nc_a", "t_decl_room_b" } },
}

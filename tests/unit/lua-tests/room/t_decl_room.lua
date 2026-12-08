-- t_decl_room.lua  契约测试夹具：房间声明键 npcs / doors
--
-- 供 tests/unit/test_room_decl.cpp 验证 CLuaRoomT::create() 的声明键消费：
-- 裸串条目、表条目（opts + setup）、空 name 缺省载体、畸形条目跳过、
-- doors 四元组（后两参可缺省）。畸形条目排在合法条目之前，跳过不中断后续。
-- 文件位于 lua-tests，走游戏数据加载。

return {
    type = "room",
    name = "声明键测试房",

    npcs = {
        "t_fixture_npc",
        {
            name = "blank_npc",
            opts = { x = 5, y = 6, ex = 7, ey = 8, dir = 2, active = 1 },
            setup = function(self)
                self:set("decl_setup_ran", 1)
            end,
        },
        {
            -- 空 name：缺省载体 blank_npc，纯 setup 捏人
            setup = function(self)
                self:set("decl_default_ran", 1)
            end,
        },
        12345, -- 畸形：条目非字符串/表
        { name = 999 }, -- 畸形：name 非字符串
        { name = "t_fixture_npc", setup = "not_a_function" }, -- 畸形：setup 非函数
        { name = "" }, -- 畸形：空 name（不等于缺省载体）
        { name = "t_quiet_npc" }, -- 表条目缺 setup：只加载，不回调
        {
            -- setup 抛错：记日志、NPC 已建，后续条目照常
            name = "animal_littlebee",
            setup = function(self)
                error("decl boom")
            end,
        },
    },

    doors = {
        { "t_decl_door_c" }, -- 畸形：不足两参
        { "t_decl_door_a", "t_decl_room_b", "t_decl_room_a" },
        { "t_decl_door_b", "t_decl_room_c", "t_decl_room_b", "east" },
    },

    create = function(self)
        self:set("decl_created", 1)
    end,
}

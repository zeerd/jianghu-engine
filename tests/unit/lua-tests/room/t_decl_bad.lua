-- t_decl_bad.lua  契约测试夹具：声明键与门条目的畸形形态
--
-- npcs 不是表、门条目不是表、门字段不是串：逐条跳过并记日志，
-- 合法门条目照常落 m_door_list，房间创建不中断。
-- 文件位于 lua-tests，走游戏数据加载。

return {
    type = "room",
    name = "畸形声明测试房",

    npcs = "not_a_list",

    doors = {
        "just_a_string", -- 畸形：条目非表
        { "t_decl_bad_a", 123 }, -- 畸形：字段非串
        { "t_decl_bad_b", "t_decl_bad_room" }, -- 合法：畸形不中断
    },
}

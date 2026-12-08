-- t_rebuild_room.lua  契约测试夹具：reload / update 按 doors 声明重建出口
--
-- 供 tests/unit/test_room_decl.cpp 验证 rebuild_room_doors：声明 doors 的
-- 房间以声明为出口全集——create 里命令式加的门不在声明内，重建后消失；
-- 声明本身改动后（脚本改写重载）删掉的门消失、新增的门落地。
-- 文件位于 lua-tests，走游戏数据加载。

return {
    type = "room",
    name = "出口重建测试房",

    doors = {
        { "t_rb_a", "t_rb_room_b", "t_rb_room_a" },
        { "t_rb_b", "t_rb_room_c", "t_rb_room_b", "east" },
    },

    create = function(self)
        self:set("rb_created", 1)
        -- 命令式出口：不属声明全集，重建后应消失
        self:add_object("door", "t_rb_cmd", "t_rb_room_cmd", "t_rb_room_x")
    end,
}

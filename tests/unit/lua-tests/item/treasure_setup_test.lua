-- treasure_setup_test.lua  测试夹具：create 写默认属性，setup 在 create 后读回存档覆盖
return {
    type = "treasure",
    base = "equip",
    save_table = "t_treasure",
    save_key = "unique_id",

    create = function(self, flag)
        self:set_name("新生成宝刀")
        self:set("攻击", 10)
        self:set("value", 1)
    end,

    setup = function(self)
        local unique_id = self:querystr("unique_id")
        if self:load_from_local() == 0 then
            return
        end

        if self:querystr("unique_id") == "" then
            self:set("unique_id", unique_id)
        end
        self:set("save_table", "t_treasure")
        self:set("save_key", "unique_id")
        self:set("can_save", 1)
        self:del("equipped")
        self:del("owner")
    end,
}

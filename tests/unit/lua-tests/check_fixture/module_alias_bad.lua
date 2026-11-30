-- module_alias_bad.lua: alias forwarding must keep the binding trackable.
-- local aliased = api is the same table, so a call through it must still be
-- checked against the module's export surface.
local api = require("check_fixture.module_api")
local aliased = api

aliased.gone()

return { ok = true }

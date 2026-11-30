-- module_alias_ok.lua: calling an exported field through an alias must pass.
local api = require("check_fixture.module_api")
local aliased = api

aliased.ping()

return { ok = true }

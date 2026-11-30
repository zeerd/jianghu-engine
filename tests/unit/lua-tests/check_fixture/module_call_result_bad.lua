-- module_call_result_bad.lua: the call result must not be mistaken for the
-- module, while the source binding itself stays tracked. child_ping is
-- declared here so only the module-binding question is under test.
local holder = {}
function holder.child_ping() end

local api = require("check_fixture.module_api")
local child = api.make()

child.child_ping()
api.gone()

return { ok = true }

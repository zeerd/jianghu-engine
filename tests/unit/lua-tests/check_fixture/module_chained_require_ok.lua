-- module_chained_require_ok.lua: `require("m").f()` yields the field, not the
-- module table; binding the local to m would check the wrong export surface.
-- child_ping is declared here so only that binding question is under test.
local holder = {}
function holder.child_ping() end

local child = require("check_fixture.module_api").make()

child.child_ping()

return { ok = true }

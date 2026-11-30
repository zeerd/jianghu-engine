-- module_call_result_ok.lua: `local child = api.make()` binds the call
-- result, not the module table, so field calls on it are outside defense 9.
-- child_ping is declared here too: single-file mode only scans this file, so
-- the loose "defined by any script" rule would otherwise be unsatisfiable and
-- the module-binding question would not be the only thing under test.
local holder = {}
function holder.child_ping() end

local api = require("check_fixture.module_api")
local child = api.make()

child.child_ping()

return { ok = true }

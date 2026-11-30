-- fixture_smoke_body_boom.lua: 模块体执行期抛错。静态防线只能证明名字在
-- 某个集合里存在，体内的运行期错误只有真执行才现形。
local boom = nil
boom()

return { ok = true }

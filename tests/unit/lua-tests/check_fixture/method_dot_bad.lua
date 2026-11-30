-- method_dot_bad.lua: x:foo() 与 x.foo() 落在同一张表上，点调用不得把
-- 冒号调用会拦下的拼写错误放行。
dot_recv = {}
dot_recv.no_such_method_anywhere()

return { ok = true }

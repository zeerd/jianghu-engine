-- method_dot_ok.lua: 点调用到已定义的方法必须通过。
dot_recv_ok = {}
function dot_recv_ok.ping() end

dot_recv_ok.ping()

return { ok = true }

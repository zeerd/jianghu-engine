/**
 * @file ExceptionGuard.h
 * @brief C++ 异常隔离：长驻循环的逐项兜底与异常文本提取。
 *
 * 隔离的层次：单项故障由 guard_scope 就地吞掉并记录，不中断本轮、不外溢到
 * 线程入口；进程级兜底由 CreateDump 的 terminate 处理承担。C++ 异常不跨越
 * Lua 栈帧（Lua 以 C 编译、错误走 longjmp，异常穿过会绕过 pcall 的调用簿记），
 * 绑定边界另由 LuaBind 的注册包装拦截。
 */
#pragma once

#include <functional>

// 执行 fn，捕获其中逃逸的全部 C++ 异常并记录 context 与异常文本。
// 返回 true 表示 fn 正常完成，false 表示捕获到异常。
// context 用于日志定位出故障的调用点。
bool guard_scope(const char* context, const std::function<void()>& fn);

// 在 catch 块内调用：返回当前异常的描述文本，std::exception 取 what()，
// 其余类型返回 "unknown exception"。返回值指向线程局部缓冲，下一次调用即
// 覆盖——取用后立即消费，不跨调用保存。
const char* current_what();

// 在 catch 块内调用：把 context 与当前异常文本合成一行 ERROR 日志。
// 吞异常的 catch 块统一走它，日志里才说得出到底抛了什么——固定文案只说
// "unknown"，排查时等于没有现场。context 是事发位置（函数名或
// "类::方法"），由调用点给出，不取 __func__（那会记成本函数）。
void log_current_exception(const char* context);

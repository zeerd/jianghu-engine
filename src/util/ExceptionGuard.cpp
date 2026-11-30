/**
 * @file ExceptionGuard.cpp
 * @brief C++ 异常隔离与异常文本提取的实现。
 */

#include "ExceptionGuard.h"

#include <stdio.h>

#include <exception>

#include "Logger.h"

bool guard_scope(const char* context, const std::function<void()>& fn)
{
    try {
        fn();
        return true;
    } catch (const std::exception& e) {
        LOG_ERROR("exception in %s: %s", context ? context : "(null)",
                  e.what());
    } catch (...) {
        LOG_ERROR("unknown exception in %s", context ? context : "(null)");
    }
    return false;
}

const char* current_what()
{
    // 异常文本可能很长，缓冲截断即可——日志行本身有长度上限
    static thread_local char buf[512];

    std::exception_ptr pending = std::current_exception();
    if (!pending) {
        snprintf(buf, sizeof(buf), "no active exception");
        return buf;
    }

    try {
        std::rethrow_exception(pending);
    } catch (const std::exception& e) {
        snprintf(buf, sizeof(buf), "%s", e.what());
    } catch (...) {
        snprintf(buf, sizeof(buf), "unknown exception");
    }
    return buf;
}

void log_current_exception(const char* context)
{
    // 不走 LOG_ERROR 宏：宏会把 __func__（本函数）缀在前面，事发位置
    // 已由 context 给出，再缀一层只会让每一行都长得一样
    log_message(LOG_LVL_ERROR, "%s: %s", context ? context : "(null)",
                current_what());
}

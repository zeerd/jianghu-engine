/**
 * @file CrashReport.cpp
 * @brief 崩溃现场自包含文本格式化。
 *
 * 全程只写调用方提供的缓冲区，不分配堆内存、不取锁——报告要在堆可能已
 * 损坏的崩溃现场生成，任何分配都可能让报告本身成为第二个异常。
 */
#include "CrashReport.h"

#include <stdarg.h>
#include <stdio.h>

namespace {

// 追加格式化文本到缓冲区，返回新的写入位置。
// 超出容量时按 snprintf 语义截断并停在末尾，调用方据此判断是否已满。
size_t append_fmt(char* buf, size_t cap, size_t pos, const char* fmt, ...)
{
    if (pos >= cap) return pos;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + pos, cap - pos, fmt, ap);
    va_end(ap);
    if (n < 0) return pos;
    size_t wrote = static_cast<size_t>(n);
    return (wrote >= cap - pos) ? cap - 1 : pos + wrote;
}

// 访问方式的人类可读形；未识别的值退回十进制，避免掩盖未知编码
const char* access_kind_name(uint32_t access)
{
    switch (access) {
        case 0:
            return "read";
        case 1:
            return "write";
        case 8:
            return "execute";
        default:
            break;
    }
    return nullptr;
}

// 头部：时间、进程/线程、异常码与地址、访问违规细节
size_t format_header(const CrashReport& r, char* buf, size_t cap, size_t pos)
{
    pos = append_fmt(buf, cap, pos, "=== CRASH REPORT ===\n");
    pos = append_fmt(buf, cap, pos, "Time: %s\n", r.timestamp);
    pos = append_fmt(buf, cap, pos, "PID: %lu  TID: %lu\n",
                     static_cast<unsigned long>(r.process_id),
                     static_cast<unsigned long>(r.thread_id));

    // 无异常记录（直接采集当前线程）时不输出异常行，避免谎报一个异常
    if (r.exception_code != 0) {
        const char* name = crash_exception_code_name(r.exception_code);
        if (name) {
            pos = append_fmt(
                buf, cap, pos, "Exception: 0x%08lX (%s) at 0x%016llX\n",
                static_cast<unsigned long>(r.exception_code), name,
                static_cast<unsigned long long>(r.exception_address));
        }
        else {
            pos = append_fmt(
                buf, cap, pos, "Exception: 0x%08lX at 0x%016llX\n",
                static_cast<unsigned long>(r.exception_code),
                static_cast<unsigned long long>(r.exception_address));
        }
    }

    if (r.exception_code == 0xC0000005u) {
        const char* kind = access_kind_name(r.fault_access);
        if (kind) {
            pos = append_fmt(buf, cap, pos, "Fault: %s of 0x%016llX\n", kind,
                             static_cast<unsigned long long>(r.fault_address));
        }
        else {
            pos = append_fmt(buf, cap, pos, "Fault: access(%lu) of 0x%016llX\n",
                             static_cast<unsigned long>(r.fault_access),
                             static_cast<unsigned long long>(r.fault_address));
        }
    }
    return pos;
}

// 模块清单：地址归属与版本核对的依据，报告不依赖符号也能定位的关键
size_t format_modules(const CrashReport& r, char* buf, size_t cap, size_t pos)
{
    pos = append_fmt(buf, cap, pos, "\n--- Modules (%d) ---\n", r.module_count);
    for (int i = 0; i < r.module_count; i++) {
        const CrashModule& m = r.modules[i];
        pos = append_fmt(buf, cap, pos,
                         "[%3d] 0x%016llX +0x%08llX ts=0x%08lX %.*s\n", i,
                         static_cast<unsigned long long>(m.base),
                         static_cast<unsigned long long>(m.size),
                         static_cast<unsigned long>(m.timestamp),
                         CRASH_PATH_MAX - 1, m.path);
    }
    return pos;
}

// 栈帧：先给不依赖符号的 "模块名+偏移"，符号与源码行随后附上
size_t format_frames(const CrashReport& r, char* buf, size_t cap, size_t pos)
{
    pos = append_fmt(buf, cap, pos, "\n--- Call Stack (%d frames) ---\n",
                     r.frame_count);
    for (int i = 0; i < r.frame_count; i++) {
        const CrashFrame& f = r.frames[i];
        pos                 = append_fmt(buf, cap, pos, "#%02d 0x%016llX  ", i,
                                         static_cast<unsigned long long>(f.pc));

        if (f.module_index >= 0 && f.module_index < r.module_count) {
            const char* path = r.modules[f.module_index].path;
            const char* base = path;
            for (const char* p = path; *p; p++) {
                if (*p == '\\' || *p == '/') base = p + 1;
            }
            pos = append_fmt(buf, cap, pos, "%.*s+0x%llX", CRASH_PATH_MAX - 1,
                             base,
                             static_cast<unsigned long long>(
                                 f.pc - r.modules[f.module_index].base));
        }
        else {
            pos = append_fmt(buf, cap, pos, "<no module>");
        }

        if (f.symbol[0]) {
            pos = append_fmt(buf, cap, pos, "  %.*s+0x%llX",
                             CRASH_SYMBOL_MAX - 1, f.symbol,
                             static_cast<unsigned long long>(f.symbol_offset));
        }
        if (f.source[0]) {
            pos = append_fmt(buf, cap, pos, "  (%.*s:%lu)",
                             CRASH_SOURCE_MAX - 1, f.source,
                             static_cast<unsigned long>(f.line));
        }
        pos = append_fmt(buf, cap, pos, "\n");
    }
    return pos;
}

size_t format_registers(const CrashReport& r, char* buf, size_t cap, size_t pos)
{
    pos = append_fmt(buf, cap, pos, "\n--- Registers (%d) ---\n",
                     r.register_count);
    // 字段宽 4：最长寄存器名 3 字符（R10-R15），补齐后与 "= " 对齐
    for (int i = 0; i < r.register_count; i++) {
        pos = append_fmt(buf, cap, pos, "%-4s = 0x%016llX\n",
                         r.registers[i].name,
                         static_cast<unsigned long long>(r.registers[i].value));
    }
    return pos;
}

}  // namespace

const char* crash_exception_code_name(uint32_t code)
{
    switch (code) {
        case 0xC0000005u:
            return "ACCESS_VIOLATION";
        case 0xC00000FDu:
            return "STACK_OVERFLOW";
        case 0xC0000094u:
            return "INTEGER_DIVIDE_BY_ZERO";
        case 0xC0000095u:
            return "INTEGER_OVERFLOW";
        case 0xC000008Cu:
            return "ARRAY_BOUNDS_EXCEEDED";
        case 0xC000008Eu:
            return "FLOAT_DIVIDE_BY_ZERO";
        case 0xC0000090u:
            return "FLOAT_INVALID_OPERATION";
        case 0xC0000091u:
            return "FLOAT_OVERFLOW";
        case 0xC0000093u:
            return "FLOAT_UNDERFLOW";
        case 0xC0000409u:
            return "STACK_BUFFER_OVERRUN";
        case 0xC0000374u:
            return "HEAP_CORRUPTION";
        case 0xC000013Au:
            return "CONTROL_C_EXIT";
        case 0x80000003u:
            return "BREAKPOINT";
        case 0x80000004u:
            return "SINGLE_STEP";
        case 0xE06D7363u:
            return "CPP_EXCEPTION";
        default:
            break;
    }
    return nullptr;
}

size_t crash_format_report(const CrashReport& report, char* buf, size_t cap)
{
    if (buf == nullptr || cap == 0) return 0;

    size_t pos = format_header(report, buf, cap, 0);
    pos        = format_modules(report, buf, cap, pos);
    pos        = format_frames(report, buf, cap, pos);
    pos        = format_registers(report, buf, cap, pos);
    return pos;
}

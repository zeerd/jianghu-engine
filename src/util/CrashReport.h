/**
 * @file CrashReport.h
 * @brief 崩溃现场结构化数据与自包含文本格式化。
 *
 * 报告的自包含性来自模块清单：基址 + 大小界定地址归属，PE 时间戳标识
 * 二进制版本，路径给出映像位置。凭这三样，"模块名 + 偏移" 在没有符号
 * 文件时也足以离线还原崩溃位置；符号名与源码行只是增强项，缺失时报告
 * 仍然可读。
 */
#pragma once

#include <cstddef>
#include <cstdint>

// 各段容量上限。报告整体落在静态缓冲上，采集与格式化都不碰堆。
constexpr int CRASH_MAX_MODULES   = 128;
constexpr int CRASH_MAX_FRAMES    = 48;
constexpr int CRASH_MAX_REGISTERS = 20;
constexpr int CRASH_PATH_MAX      = 260;
constexpr int CRASH_SYMBOL_MAX    = 256;
constexpr int CRASH_SOURCE_MAX    = 260;
constexpr int CRASH_TIME_MAX      = 32;
// 单份报告文本的字节上限：模块 128 行 + 栈 48 行 + 寄存器 20 行 + 头尾
constexpr size_t CRASH_REPORT_MAX = 64 * 1024;

// 已加载模块。基址与大小界定地址归属，时间戳用于确认崩溃时的二进制版本。
struct CrashModule {
    uint64_t base;
    uint64_t size;
    uint32_t timestamp;  // PE TimeDateStamp，读取失败时为 0
    char path[CRASH_PATH_MAX];
};

// 调用栈一帧。地址归属模块后输出 "模块名+偏移"，该形式不依赖符号即可用。
struct CrashFrame {
    uint64_t pc;
    int module_index;               // 所属模块下标；-1 = 不在任何已知模块内
    char symbol[CRASH_SYMBOL_MAX];  // 空 = 无符号
    uint64_t symbol_offset;         // 距符号起点的字节偏移
    char source[CRASH_SOURCE_MAX];  // 空 = 无源码位置
    uint32_t line;
};

// 寄存器一行。name 指向字符串字面量，由调用方保证存活。
struct CrashRegister {
    const char* name;
    uint64_t value;
};

// 崩溃现场全量数据。容量达数十 KB，调用方用静态存储，勿放栈上。
struct CrashReport {
    uint32_t exception_code;
    uint64_t exception_address;  // 异常指令地址
    uint32_t thread_id;
    uint32_t process_id;
    char timestamp[CRASH_TIME_MAX];

    // 访问违规的补充信息：被访问的数据地址与访问方式。
    // 非访问违规（exception_code != 0xC0000005）时 fault_access 为 0。
    uint64_t fault_address;
    uint32_t fault_access;  // 0 = 读，1 = 写，8 = 执行

    int module_count;
    CrashModule modules[CRASH_MAX_MODULES];

    int frame_count;
    CrashFrame frames[CRASH_MAX_FRAMES];

    int register_count;
    CrashRegister registers[CRASH_MAX_REGISTERS];
};

// 把崩溃现场格式化为自包含文本，写入调用方缓冲区并保证 NUL 结尾。
// 返回写入字节数（不含结尾 NUL）；cap 为 0 时返回 0 且不写缓冲区。
size_t crash_format_report(const CrashReport& report, char* buf, size_t cap);

// 异常码的人类可读名；未收录的码返回 nullptr，调用方退回十六进制输出。
const char* crash_exception_code_name(uint32_t code);

// test_crash_report.cpp — 崩溃报告的自包含文本格式化
//
// 构建与运行：.\run-unit-tests.ps1 （仓库根）
//
// 守护契约：
//   1. 报告自带模块清单（基址/大小/PE 时间戳/路径）——没有符号文件时，
//      "模块名+偏移" 仍能定位崩溃点，这是文本报告的独立价值
//   2. 符号与源码行是增强项：缺失时报告照常可读，不出现半截残缺行
//   3. 访问违规额外输出被访问地址与读/写/执行方式
//   4. 未收录的异常码退回十六进制输出，不谎报名称
#include "pch.h"
#include <stdio.h>
#include <string.h>
#include <memory>
#include <string>
#include <vector>
#include "CrashReport.h"

namespace {

// 造一份最小可用的报告：一个模块、一帧
void build_minimal(CrashReport& r)
{
    memset(&r, 0, sizeof(r));
    r.exception_code    = 0xC0000005u;
    r.exception_address = 0x00007FF6ABCDEF00ULL;
    r.thread_id         = 42;
    r.process_id        = 1001;
    snprintf(r.timestamp, CRASH_TIME_MAX, "2026-11-30 20:15:33");
    r.fault_address = 0x0000000000000000ULL;
    r.fault_access  = 0;

    r.module_count         = 1;
    r.modules[0].base      = 0x00007FF6AB000000ULL;
    r.modules[0].size      = 0x00123000ULL;
    r.modules[0].timestamp = 0x654321ABu;
    snprintf(r.modules[0].path, CRASH_PATH_MAX, "C:\\game\\jianghu.exe");

    r.frame_count            = 1;
    r.frames[0].pc           = 0x00007FF6ABCDEF00ULL;
    r.frames[0].module_index = 0;
    r.register_count         = 1;
    r.registers[0].name      = "Rip";
    r.registers[0].value     = 0x00007FF6ABCDEF00ULL;
}

std::string format(const CrashReport& r)
{
    std::vector<char> buf(CRASH_REPORT_MAX);
    size_t n = crash_format_report(r, buf.data(), buf.size());
    return std::string(buf.data(), n);
}

}  // namespace

TEST(CrashReportFormat, ReportCarriesModuleListForOfflineAnalysis)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    std::string out = format(*r);

    // 模块清单四要素齐全：基址、大小、时间戳、路径
    EXPECT_NE(out.find("0x00007FF6AB000000"), std::string::npos);
    EXPECT_NE(out.find("+0x00123000"), std::string::npos);
    EXPECT_NE(out.find("ts=0x654321AB"), std::string::npos);
    EXPECT_NE(out.find("C:\\game\\jianghu.exe"), std::string::npos);
}

TEST(CrashReportFormat, FrameShowsModuleOffsetWithoutNeedingSymbol)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    // 故意不填 symbol/source —— 符号缺失是常态，报告必须照样可读
    std::string out = format(*r);

    // 偏移 = pc - base = 0xABCDEF00 - 0xAB000000 = 0xCDEF00
    EXPECT_NE(out.find("jianghu.exe+0xCDEF00"), std::string::npos);
    // 无符号时不得出现空括号或半截行
    EXPECT_EQ(out.find("()+"), std::string::npos);
    EXPECT_EQ(out.find("()"), std::string::npos);
}

TEST(CrashReportFormat, SymbolAndSourceAppendAfterModuleOffset)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    snprintf(r->frames[0].symbol, CRASH_SYMBOL_MAX, "on_tick");
    r->frames[0].symbol_offset = 0x40;
    snprintf(r->frames[0].source, CRASH_SOURCE_MAX, "HeartBeat.cpp");
    r->frames[0].line = 123;
    std::string out   = format(*r);

    EXPECT_NE(out.find("jianghu.exe+0xCDEF00  on_tick+0x40"),
              std::string::npos);
    EXPECT_NE(out.find("(HeartBeat.cpp:123)"), std::string::npos);
}

TEST(CrashReportFormat, FrameOutsideAnyModuleIsMarkedNotLost)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    r->frames[0].module_index = -1;  // 地址不在任何已加载模块内
    std::string out           = format(*r);

    EXPECT_NE(out.find("<no module>"), std::string::npos);
    // 仍然保留原始地址，现场不丢
    EXPECT_NE(out.find("0x00007FF6ABCDEF00"), std::string::npos);
}

TEST(CrashReportFormat, AccessViolationReportsFaultAddressAndKind)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    r->fault_access  = 1;  // 写
    r->fault_address = 0x0000000000DEAD00ULL;
    std::string out  = format(*r);

    EXPECT_NE(out.find("Fault: write of 0x0000000000DEAD00"),
              std::string::npos);
    EXPECT_NE(out.find("ACCESS_VIOLATION"), std::string::npos);
}

TEST(CrashReportFormat, NonAccessViolationOmitsFaultLine)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    r->exception_code = 0xC00000FDu;  // STACK_OVERFLOW
    std::string out   = format(*r);

    EXPECT_EQ(out.find("Fault:"), std::string::npos);
    EXPECT_NE(out.find("STACK_OVERFLOW"), std::string::npos);
}

TEST(CrashReportFormat, UnknownExceptionCodeFallsBackToHex)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    r->exception_code = 0xDEADBEEFu;
    std::string out   = format(*r);

    EXPECT_EQ(crash_exception_code_name(0xDEADBEEFu), nullptr);
    EXPECT_NE(out.find("0xDEADBEEF"), std::string::npos);
    // 不得凭空捏造一个名字
    EXPECT_EQ(out.find("(0xDEADBEEF)"), std::string::npos);
}

TEST(CrashReportFormat, ZeroCapacityWritesNothingAndReturnsZero)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    char sentinel[4] = {'x', 'x', 'x', 'x'};

    EXPECT_EQ(crash_format_report(*r, nullptr, 100), 0u);
    EXPECT_EQ(crash_format_report(*r, sentinel, 0), 0u);
    EXPECT_EQ(sentinel[0], 'x');
}

TEST(CrashReportFormat, TruncatedBufferStaysNulTerminated)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    char buf[64];

    size_t n = crash_format_report(*r, buf, sizeof(buf));
    EXPECT_LT(n, sizeof(buf));
    // 追加式写入在截断处必须收口，否则下游 strlen 会越界
    EXPECT_EQ(buf[n], '\0');
}

TEST(CrashReportFormat, KnownExceptionCodesMapToReadableNames)
{
    // 异常码 → 名称是报告的可读性契约，逐个钉住
    EXPECT_STREQ(crash_exception_code_name(0xC0000005u), "ACCESS_VIOLATION");
    EXPECT_STREQ(crash_exception_code_name(0xC00000FDu), "STACK_OVERFLOW");
    EXPECT_STREQ(crash_exception_code_name(0xC0000094u),
                 "INTEGER_DIVIDE_BY_ZERO");
    EXPECT_STREQ(crash_exception_code_name(0xC0000095u), "INTEGER_OVERFLOW");
    EXPECT_STREQ(crash_exception_code_name(0xC000008Cu),
                 "ARRAY_BOUNDS_EXCEEDED");
    EXPECT_STREQ(crash_exception_code_name(0xC000008Eu),
                 "FLOAT_DIVIDE_BY_ZERO");
    EXPECT_STREQ(crash_exception_code_name(0xC0000090u),
                 "FLOAT_INVALID_OPERATION");
    EXPECT_STREQ(crash_exception_code_name(0xC0000091u), "FLOAT_OVERFLOW");
    EXPECT_STREQ(crash_exception_code_name(0xC0000093u), "FLOAT_UNDERFLOW");
    EXPECT_STREQ(crash_exception_code_name(0xC0000409u),
                 "STACK_BUFFER_OVERRUN");
    EXPECT_STREQ(crash_exception_code_name(0xC0000374u), "HEAP_CORRUPTION");
    EXPECT_STREQ(crash_exception_code_name(0xC000013Au), "CONTROL_C_EXIT");
    EXPECT_STREQ(crash_exception_code_name(0x80000003u), "BREAKPOINT");
    EXPECT_STREQ(crash_exception_code_name(0x80000004u), "SINGLE_STEP");
    EXPECT_STREQ(crash_exception_code_name(0xE06D7363u), "CPP_EXCEPTION");
}

TEST(CrashReportFormat, ExceptionCodeOutsideTableReturnsNull)
{
    EXPECT_EQ(crash_exception_code_name(0xC0000005u + 1), nullptr);
    EXPECT_EQ(crash_exception_code_name(0x00000000u), nullptr);
    EXPECT_EQ(crash_exception_code_name(0xFFFFFFFFu), nullptr);
}

TEST(CrashReportFormat, ZeroExceptionCodeOmitsExceptionLine)
{
    // 无异常记录的采集（直接抓当前线程）不得谎报一个异常
    auto r = std::make_unique<CrashReport>();
    memset(r.get(), 0, sizeof(*r));
    snprintf(r->timestamp, CRASH_TIME_MAX, "2026-11-30 20:15:33");
    std::string out = format(*r);

    EXPECT_EQ(out.find("Exception:"), std::string::npos);
    EXPECT_EQ(out.find("Fault:"), std::string::npos);
    // 头部其余部分照常输出
    EXPECT_NE(out.find("=== CRASH REPORT ==="), std::string::npos);
    EXPECT_NE(out.find("Time: 2026-11-30 20:15:33"), std::string::npos);
}

TEST(CrashReportFormat, RegistersAreListedWithRawValues)
{
    auto r = std::make_unique<CrashReport>();
    build_minimal(*r);
    std::string out = format(*r);

    EXPECT_NE(out.find("--- Registers (1) ---"), std::string::npos);
    EXPECT_NE(out.find("Rip  = 0x00007FF6ABCDEF00"), std::string::npos);
}

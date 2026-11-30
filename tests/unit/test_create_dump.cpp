// test_create_dump.cpp — terminate 兜底的现场报告
//
// 构建与运行：.\run-unit-tests.ps1 （仓库根）
//
// 守护契约：
//   1. declar_dump_file 必须装上 std::set_terminate——C++ 未捕获异常走
//      terminate → abort，abort 不进 SEH 的 SetUnhandledExceptionFilter，
//      漏装这一道，异常面就没有任何现场可查
//   2. terminate 路径没有 _EXCEPTION_POINTERS，报告靠 RtlCaptureContext
//      采当前线程，产出必须仍是自包含文本报告
//   3. handler 本体（写报告 + abort）不直接测：abort 会带走测试进程，
//      其行为由 write_terminate_report 的返回值与产物覆盖
#include "pch.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <windows.h>

#include <exception>

#include "CreateDump.h"
#include "CrashLog.h"

namespace {

class CreateDumpTest : public ::testing::Test {
protected:
    std::string m_tempDir;

    void SetUp() override
    {
        char tmp[MAX_PATH];
        DWORD n = GetTempPathA(MAX_PATH, tmp);
        ASSERT_GT(n, 0u);
        m_tempDir = std::string(tmp) + "create_dump_test";
        CreateDirectoryA(m_tempDir.c_str(), NULL);
    }

    void TearDown() override
    {
        WIN32_FIND_DATAA data;
        HANDLE h = FindFirstFileA((m_tempDir + "\\*.*").c_str(), &data);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                DeleteFileA((m_tempDir + '\\' + data.cFileName).c_str());
            } while (FindNextFileA(h, &data));
            FindClose(h);
        }
        RemoveDirectoryA(m_tempDir.c_str());
    }

    std::string path_in(const char* name) const
    {
        return m_tempDir + "\\" + name;
    }

    static std::string read_all(const std::string& path)
    {
        FILE* fp = fopen(path.c_str(), "rb");
        if (!fp) return "";
        std::string out;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) out.append(buf, n);
        fclose(fp);
        return out;
    }
};

}  // namespace

// 装载：声明 dump 之后 terminate 必须已接管
TEST_F(CreateDumpTest, DeclarDumpFileInstallsTerminateHandler)
{
    // 装载前：默认 handler（测试进程尚未接管）
    // 装载后：必须换成我们的——handler 不返回，落完报告即 abort
    CCreateDump::instance()->declar_dump_file("unit_terminate_probe");
    EXPECT_NE(std::get_terminate(), nullptr)
        << "declar_dump_file 必须装上 terminate 兜底，否则未捕获异常"
           "直接 abort，异常面没有任何现场";
}

// terminate 路径的报告：无异常指针，仍要产出自包含文本报告
TEST_F(CreateDumpTest, TerminateReportWritesSelfContainedFile)
{
    const std::string target = path_in("terminate.log");

    EXPECT_TRUE(CCreateDump::write_terminate_report(target.c_str()))
        << "无异常指针时必须走 RtlCaptureContext 采当前线程并成功写出";

    const std::string body = read_all(target);
    ASSERT_FALSE(body.empty()) << "报告文件必须落地且非空";

    // 报告头是首行——离线分析靠它确认拿到的是崩溃报告而非空文件
    const std::string first_line = body.substr(0, body.find('\n'));
    EXPECT_EQ(first_line, "=== CRASH REPORT ===")
        << "首行必须是报告头，否则无法与普通日志区分";
    EXPECT_NE(body.find("--- Modules"), std::string::npos)
        << "报告必须带模块清单，否则地址无法归属到二进制";
    EXPECT_NE(body.find("--- Call Stack"), std::string::npos)
        << "报告必须带栈帧，否则看不出 terminate 的来路";
}

// 路径校验：空路径不得假装成功，否则 handler 会以为现场已落地
TEST_F(CreateDumpTest, TerminateReportRejectsBadPath)
{
    EXPECT_FALSE(CCreateDump::write_terminate_report(NULL));
    EXPECT_FALSE(CCreateDump::write_terminate_report(""));
    EXPECT_FALSE(
        CCreateDump::write_terminate_report("Z:\\no\\such\\dir\\x.log"));
}

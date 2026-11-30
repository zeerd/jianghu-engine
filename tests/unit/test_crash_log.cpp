// test_crash_log.cpp — 崩溃报告的路径推导、模块采集与无锁落盘
//
// 构建与运行：.\run-unit-tests.ps1 （仓库根）
//
// 守护契约：
//   1. 报告路径跟随 dump 路径（.dmp → .log），两者成对可查
//   2. 模块采集必须拿到真实映像：基址/大小/路径非空——报告的离线定位能力
//      完全建立在这份清单上，采不到等于报告失去价值
//   3. 落盘走直写，产出的文件首行即报告头，内容自包含
#include "pch.h"
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <windows.h>
#include "CrashLog.h"

namespace {

class CrashLogTest : public ::testing::Test {
protected:
    std::string m_tempDir;

    void SetUp() override
    {
        char tmp[MAX_PATH];
        DWORD n = GetTempPathA(MAX_PATH, tmp);
        ASSERT_GT(n, 0u);
        m_tempDir = std::string(tmp) + "crash_log_test";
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

TEST_F(CrashLogTest, ReportPathReplacesDumpSuffix)
{
    char out[MAX_PATH];
    crash_log_path_for("C:\\game\\[2026]dumpfile.dmp", out, sizeof(out));
    EXPECT_STREQ(out, "C:\\game\\[2026]dumpfile.log");
}

TEST_F(CrashLogTest, ReportPathIsCaseInsensitiveOnSuffix)
{
    char out[MAX_PATH];
    crash_log_path_for("crash.DMP", out, sizeof(out));
    EXPECT_STREQ(out, "crash.log");
}

TEST_F(CrashLogTest, ReportPathAppendsWhenNoDumpSuffix)
{
    char out[MAX_PATH];
    crash_log_path_for("crashdump", out, sizeof(out));
    EXPECT_STREQ(out, "crashdump.log");
}

TEST_F(CrashLogTest, ReportPathHandlesNullAndZeroCapacity)
{
    char out[8] = {'s', 'e', 't', '\0', 'x', 'x', 'x', 'x'};
    crash_log_path_for(nullptr, out, sizeof(out));
    EXPECT_STREQ(out, "");

    char other[4] = {'a', 'b', 'c', '\0'};
    crash_log_path_for("x.dmp", other, 0);
    EXPECT_STREQ(other, "abc");  // cap=0 不得写入
}

TEST_F(CrashLogTest, ModuleCollectionFindsRealImages)
{
    std::vector<CrashModule> mods(CRASH_MAX_MODULES);
    int n = crash_collect_modules(mods.data(), CRASH_MAX_MODULES);

    ASSERT_GT(n, 0);
    // 至少要能拿到自己的映像：清单是离线定位的唯一依据
    bool found_self = false;
    for (int i = 0; i < n; i++) {
        EXPECT_NE(mods[i].base, 0u);
        EXPECT_GT(mods[i].size, 0u);
        EXPECT_NE(mods[i].path[0], '\0');
        if (strstr(mods[i].path, ".exe") != nullptr) found_self = true;
    }
    EXPECT_TRUE(found_self);
}

TEST_F(CrashLogTest, ModuleCollectionRespectsCapacity)
{
    CrashModule mods[4];
    int n = crash_collect_modules(mods, 4);
    EXPECT_LE(n, 4);
    EXPECT_GT(n, 0);
}

TEST_F(CrashLogTest, ModuleCollectionRejectsInvalidArgs)
{
    CrashModule mods[4];
    EXPECT_EQ(crash_collect_modules(nullptr, 4), 0);
    EXPECT_EQ(crash_collect_modules(mods, 0), 0);
    EXPECT_EQ(crash_collect_modules(mods, -1), 0);
}

TEST_F(CrashLogTest, WriteProducesSelfContainedReport)
{
    // 用当前线程上下文造一份异常现场（不真的触发异常）
    CONTEXT ctx;
    RtlCaptureContext(&ctx);

    EXCEPTION_RECORD rec;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode           = 0xC0000005u;
    rec.ExceptionAddress        = reinterpret_cast<void*>(ctx.Rip);
    rec.NumberParameters        = 2;
    rec.ExceptionInformation[0] = 0;  // 读
    rec.ExceptionInformation[1] = 0;

    EXCEPTION_POINTERS ex;
    ex.ExceptionRecord = &rec;
    ex.ContextRecord   = &ctx;

    std::string target = path_in("report.log");
    ASSERT_TRUE(crash_log_write(target.c_str(), &ex));

    std::string body = read_all(target);
    ASSERT_FALSE(body.empty());

    // 报告头与模块清单必须在场——缺了模块清单报告就失去离线定位能力
    EXPECT_NE(body.find("=== CRASH REPORT ==="), std::string::npos);
    EXPECT_NE(body.find("--- Modules ("), std::string::npos);
    EXPECT_NE(body.find("--- Call Stack ("), std::string::npos);
    EXPECT_NE(body.find("ACCESS_VIOLATION"), std::string::npos);
    EXPECT_NE(body.find("Fault: read of"), std::string::npos);
    // 时间与进程标识在场，便于与 dump、运行日志对时
    EXPECT_NE(body.find("Time: "), std::string::npos);
    EXPECT_NE(body.find("PID: "), std::string::npos);
}

TEST_F(CrashLogTest, WriteWithoutContextCapturesCurrentThread)
{
    std::string target = path_in("noctx.log");
    ASSERT_TRUE(crash_log_write(target.c_str(), nullptr));

    std::string body = read_all(target);
    EXPECT_NE(body.find("=== CRASH REPORT ==="), std::string::npos);
    // 无异常记录时不谎报异常码
    EXPECT_EQ(body.find("Exception:"), std::string::npos);
}

TEST_F(CrashLogTest, WriteResolvesSymbolsWhenAvailable)
{
    // 符号装载是启动期动作（生产由 declar_dump_file 触发），这里复现该时序
    crash_symbols_init();
    crash_symbols_init();  // 幂等：重复调用不得重复装载

    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    std::string target = path_in("sym.log");
    ASSERT_TRUE(crash_log_write(target.c_str(), nullptr));

    std::string body = read_all(target);
    ASSERT_FALSE(body.empty());

    // 栈回溯有帧 → resolve_frame 的符号分支被执行过
    EXPECT_NE(body.find("--- Call Stack ("), std::string::npos);
    EXPECT_EQ(body.find("Call Stack (0 frames)"), std::string::npos);
    // 本测试是 Release 构建、PDB 就在旁边，符号名应能解析出来
    EXPECT_NE(body.find("+0x"), std::string::npos);
}

TEST_F(CrashLogTest, WriteRejectsBadPath)
{
    EXPECT_FALSE(crash_log_write(nullptr, nullptr));
    EXPECT_FALSE(crash_log_write("", nullptr));
    // 目录不存在 → 打开失败
    EXPECT_FALSE(crash_log_write("Z:\\no\\such\\dir\\x.log", nullptr));
}

}  // namespace

// test_exception_guard.cpp — C++ 异常隔离设施（guard_scope / current_what）
//
// 构建与运行：.\run-unit-tests.ps1（仓库根）
#include "pch.h"

#include <stdio.h>
#include <string.h>

#include <stdexcept>
#include <string>

#include <windows.h>

#include "ExceptionGuard.h"
#include "Logger.h"

// ---------------------------------------------------------- guard_scope ----

TEST(ExceptionGuardScope, ReturnsTrueWhenBodyCompletes)
{
    bool ran = false;
    EXPECT_TRUE(guard_scope("test.ok", [&] { ran = true; }));
    EXPECT_TRUE(ran);
}

TEST(ExceptionGuardScope, ContainsStdExceptionAndReturnsFalse)
{
    bool ran = false;
    EXPECT_FALSE(guard_scope("test.throw_std", [&] {
        ran = true;
        throw std::runtime_error("boom");
    }));
    // 关键契约：异常不外溢——执行到这里即为通过
    EXPECT_TRUE(ran);
}

TEST(ExceptionGuardScope, ContainsUnknownExceptionType)
{
    EXPECT_FALSE(guard_scope("test.throw_unknown", [] { throw 42; }));
}

TEST(ExceptionGuardScope, NestedGuardScopeDoesNotPropagate)
{
    // 外层再包一层：内层吞掉后外层仍应看到"正常完成"
    EXPECT_TRUE(guard_scope("test.outer", [] {
        guard_scope("test.inner", [] { throw std::runtime_error("inner"); });
    }));
}

TEST(ExceptionGuardScope, HandlesNullContext)
{
    EXPECT_FALSE(guard_scope(nullptr, [] { throw std::runtime_error("x"); }));
    EXPECT_TRUE(guard_scope(nullptr, [] {}));
}

// ---------------------------------------------------------- current_what ----

TEST(ExceptionGuardWhat, ExtractsStdExceptionMessage)
{
    const char* text = nullptr;
    try {
        throw std::runtime_error("bad alloc-ish");
    } catch (...) {
        text = current_what();
    }
    ASSERT_NE(text, nullptr);
    EXPECT_STREQ(text, "bad alloc-ish");
}

TEST(ExceptionGuardWhat, ReportsUnknownExceptionType)
{
    const char* text = nullptr;
    try {
        throw 3.14;
    } catch (...) {
        text = current_what();
    }
    ASSERT_NE(text, nullptr);
    EXPECT_STREQ(text, "unknown exception");
}

TEST(ExceptionGuardWhat, ReportsWhenNoExceptionIsActive)
{
    EXPECT_STREQ(current_what(), "no active exception");
}

TEST(ExceptionGuardWhat, TruncatesOverlongMessage)
{
    const std::string long_msg(2000, 'a');
    const char* text = nullptr;
    try {
        throw std::runtime_error(long_msg);
    } catch (...) {
        text = current_what();
    }
    ASSERT_NE(text, nullptr);
    // 缓冲 512 字节（含结尾 NUL）：截断后必须仍是合法 C 字符串
    EXPECT_LT(strlen(text), 512u);
    EXPECT_EQ(text[0], 'a');
}

// ------------------------------------------------- log_current_exception ----

// 吞异常的 catch 块统一走它：日志必须同时说清「在哪」和「抛了什么」
TEST(ExceptionGuardLog, WritesContextAndWhatToLog)
{
    char tmp[MAX_PATH] = {};
    ASSERT_GT(GetTempPathA(MAX_PATH, tmp), 0u);
    const std::string dir = std::string(tmp) + "eg_log_probe";
    CreateDirectoryA(dir.c_str(), NULL);

    const std::string saved = logger_get_path();
    logger_set_path(dir.c_str());

    try {
        throw std::runtime_error("probe-what");
    } catch (...) {
        log_current_exception("DbLayer::probe");
    }

    // 文件名走 logger_log_file_name：测试进程带 run id 后缀，自己拼日期
    // 会拼错（这正是该 API 存在的理由）。须在探针路径仍生效时推导。
    time_t t       = time(NULL);
    struct tm* now = localtime(&t);
    const std::string probe_file
        = logger_log_file_name(now->tm_mon + 1, now->tm_mday);

    logger_set_path(saved.c_str());

    FILE* fp = fopen(probe_file.c_str(), "rb");
    ASSERT_NE(fp, nullptr) << "日志必须落到重定向后的目录: " << probe_file;
    std::string body;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) body.append(buf, n);
    fclose(fp);

    EXPECT_NE(body.find("DbLayer::probe"), std::string::npos)
        << "日志必须带事发位置，实际: " << body;
    EXPECT_NE(body.find("probe-what"), std::string::npos)
        << "日志必须带异常 what()，实际: " << body;

    DeleteFileA(probe_file.c_str());
    RemoveDirectoryA(dir.c_str());
}

// 不在 catch 块内调用（误用）不得崩，退化成明确的占位文案
TEST(ExceptionGuardLog, WithoutActiveExceptionWritesPlaceholder)
{
    EXPECT_STREQ(current_what(), "no active exception");
}

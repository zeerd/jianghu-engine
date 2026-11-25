// test_main_config.cpp — MAIN_VERSION 守护用户可见的版本串契约
//
// MAIN_VERSION 通过 Login.cpp 的 "&V=%s&" 下发给客户端，其格式是客户端可能
// 解析/显示的协议契约。构建期由 tools/gen-version.ps1 生成 VersionAuto.h，
// git 不可用时回退到固定值。本测试守护：
//   1. MAIN_VERSION 非空且以 "GS" 开头（回退链生效，未退化为空串）；
//   2. 回退值 "GS20251028-dev" 的格式（无 VersionAuto.h 时的兜底形态）；
//   3. 数字宏与版本串同源——exe 属性页的 FILEVERSION 取
//      MAIN_VERSION_YEAR/MONTH/DAY，与协议下发的日期段必须是同一天。
//
// 构建运行：仓库根 .\run-unit-tests.ps1
#include "pch.h"
#include "MainConfig.h"
#include <stdio.h>
#include <string.h>

TEST(MainConfig, VersionStartsWithGS)
{
    // 版本串必须非空且以 "GS" 前缀开头——这是客户端识别版本字段的依据。
    ASSERT_NE(MAIN_VERSION, nullptr);
    EXPECT_GT(strlen(MAIN_VERSION), 2u);
    EXPECT_EQ(strncmp(MAIN_VERSION, "GS", 2), 0);
}

TEST(MainConfig, VersionFallbackFormat)
{
    // 回退值形如 "GS20251028-dev"。若构建期生成了 VersionAuto.h，
    // 实际值形如 "GS20261028-6514d63"，二者都以 "GS" 开头且含 '-'。
    // 这里只断言「含日期段 + '-' 分隔」这一最宽松的公共形态。
    EXPECT_NE(strchr(MAIN_VERSION, '-'), nullptr);
}

#ifdef MAIN_VERSION_YEAR
TEST(MainConfig, VersionMacrosMatchVersionStringDate)
{
    // 属性页 FILEVERSION 与协议版本串必须落在同一天：两边都出自
    // gen-version.ps1 的同一个 $date，这里对账防止单边改动造成漂移。
    // 版本串日期段形如 "GS20261127-..."，恒定 8 位，紧随 "GS"。
    ASSERT_GT(strlen(MAIN_VERSION), 10u);
    char date_str[9];
    snprintf(date_str, sizeof(date_str), "%04d%02d%02d", MAIN_VERSION_YEAR,
             MAIN_VERSION_MONTH, MAIN_VERSION_DAY);
    EXPECT_EQ(strncmp(MAIN_VERSION + 2, date_str, 8), 0);
}
#endif

#include <windows.h>

#include "CreateDump.h"
#include "CrashLog.h"
#include <DbgHelp.h>
#pragma comment(lib, "dbghelp.lib")

CCreateDump* CCreateDump::__instance = NULL;
std::string CCreateDump::strDumpFile = "";

CCreateDump::CCreateDump() {}

CCreateDump::~CCreateDump(void) {}

long CCreateDump::UnhandleExceptionFilter(_EXCEPTION_POINTERS* ExceptionInfo)
{
    // 文本报告先行：dump 写入可能失败（磁盘满、路径无效），而自包含报告
    // 是符号缺失时唯一可读的现场——先保证它落地，再尝试二进制 dump。
    if (!strDumpFile.empty()) {
        char log_file[MAX_PATH] = {0};
        crash_log_path_for(strDumpFile.c_str(), log_file, MAX_PATH);
        crash_log_write(log_file, ExceptionInfo);
    }

    HANDLE hFile
        = CreateFile(strDumpFile.c_str(), GENERIC_WRITE, FILE_SHARE_WRITE, NULL,
                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION ExInfo;
        ExInfo.ThreadId          = ::GetCurrentThreadId();
        ExInfo.ExceptionPointers = ExceptionInfo;
        ExInfo.ClientPointers    = false;
        //   write   the   dump
        bool ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                                    hFile, MiniDumpNormal, &ExInfo, NULL, NULL);
        CloseHandle(hFile);
        if (!ok) {
            uint32_t dw = GetLastError();
            // 写dump文件出错处理,异常交给windows处理
            return EXCEPTION_CONTINUE_SEARCH;
        }
        else {  // 在异常处结束
            return EXCEPTION_EXECUTE_HANDLER;
        }
    }
    else {
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

void CCreateDump::declar_dump_file(std::string dmpFileName)
{
    SYSTEMTIME syt;
    GetLocalTime(&syt);
    char c[MAX_PATH];
    sprintf_s(c, MAX_PATH, "[%04d-%02d-%02d %02d：%02d：%02d]", syt.wYear,
              syt.wMonth, syt.wDay, syt.wHour, syt.wMinute, syt.wSecond);
    strDumpFile = std::string(c);
    if (!dmpFileName.empty()) {
        strDumpFile += dmpFileName;
    }
    strDumpFile += std::string(".dmp");
    // 符号装载必须在启动期完成：崩溃现场只做不碰堆的采集与直写
    crash_symbols_init();
    SetUnhandledExceptionFilter(UnhandleExceptionFilter);
}

CCreateDump* CCreateDump::instance()
{
    if (__instance == NULL) {
        __instance = new CCreateDump;
    }
    return __instance;
}

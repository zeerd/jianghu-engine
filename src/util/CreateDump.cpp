#include <windows.h>

#include "CreateDump.h"
#include "CrashLog.h"
#include <DbgHelp.h>
#include <cstdlib>
#include <exception>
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
            (void)GetLastError();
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

bool CCreateDump::write_terminate_report(const char* report_path)
{
    if (report_path == NULL || report_path[0] == '\0') return false;

    // terminate 时刻没有 _EXCEPTION_POINTERS，传空指针让 CrashLog 走
    // RtlCaptureContext 采集当前线程——此时栈仍停在 terminate 的来路，
    // 栈帧指向抛出点，正是要保留的现场
    return crash_log_write(report_path, NULL);
}

// std::set_terminate 的处理函数：先落报告，再 abort。
// handler 不得返回——返回会让 terminate 认为 handler 已处理，转而直接
// 终止进程，报告就来不及写了。
void CCreateDump::on_terminate()
{
    if (!strDumpFile.empty()) {
        char log_file[MAX_PATH] = {0};
        crash_log_path_for(strDumpFile.c_str(), log_file, MAX_PATH);
        write_terminate_report(log_file);
    }
    abort();
}

void CCreateDump::declar_dump_file(const std::string& dmpFileName)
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
    // C++ 未捕获异常走 terminate → abort，abort 不进上面的 SEH filter；
    // 两道防线并存：SEH 接硬件异常与崩溃，terminate 接异常面
    std::set_terminate(on_terminate);
}

CCreateDump* CCreateDump::instance()
{
    if (__instance == NULL) {
        __instance = new CCreateDump;
    }
    return __instance;
}

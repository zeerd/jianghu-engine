/**
 * @file CreateDump.h
 * @brief Windows 异常 Dump 文件生成器。
 */
#pragma once
#include <string>
using namespace std;
class CCreateDump {
public:
    CCreateDump();
    ~CCreateDump(void);
    static CCreateDump* instance();
    static long __stdcall UnhandleExceptionFilter(
        _EXCEPTION_POINTERS* ExceptionInfo);
    // 声明Dump文件，异常时会自动生成。会自动加入.dmp文件名后缀
    static void declar_dump_file(const std::string& dmpFileName = "");

    // 把当前线程现场写成文本报告（terminate 路径没有异常指针，采集当前
    // 线程上下文）。返回是否成功写出。
    static bool write_terminate_report(const char* report_path);

private:
    // std::set_terminate 的处理函数：落报告后 abort，不返回
    static void on_terminate();

    static std::string strDumpFile;
    static CCreateDump* __instance;
};

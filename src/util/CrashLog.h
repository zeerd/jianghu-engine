/**
 * @file CrashLog.h
 * @brief 崩溃现场采集与无锁落盘。
 *
 * 与 .dmp 并行产出一份自包含文本报告：模块清单给出地址归属与二进制版本，
 * 栈帧给出 "模块名+偏移"，符号与源码行作为增强项附在其后。符号文件缺失
 * 时报告仍可读——这正是文本报告相对 dump 的独立价值。
 *
 * 写入走 CreateFile/WriteFile 直写，不经日志系统：崩溃时日志的互斥锁可能
 * 正被本线程或他线程持有，走常规日志会把现场变成死锁。
 */
#pragma once

#include "CrashReport.h"

struct _EXCEPTION_POINTERS;

// 符号子系统预初始化。符号装载会分配内存、取内部锁，只能在启动期做；
// 崩溃现场只做不碰堆的采集与直写。失败不致命，报告退化为纯模块偏移。
// 幂等，重复调用为无操作。
void crash_symbols_init();

// 崩溃报告路径：dump 路径的 .dmp 后缀换成 .log，无后缀时追加 .log
void crash_log_path_for(const char* dump_path, char* out, size_t cap);

// 把异常现场采集为报告并写入 path。ex 为空时只采集当前线程上下文。
// 返回是否成功写出（文件打开或写入失败为 false）。
bool crash_log_write(const char* path, const _EXCEPTION_POINTERS* ex);

// 采集当前进程已加载模块，返回写入条数（最多 cap 条）。
int crash_collect_modules(CrashModule* out, int cap);

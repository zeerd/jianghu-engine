/**
 * @file CrashLog.cpp
 * @brief 崩溃现场采集与无锁落盘。
 *
 * 风险分层：符号加载（SymInitialize/SymLoadModule）这类会分配内存、取内部
 * 锁的高风险动作放在启动期 crash_symbols_init 里做；崩溃现场只保留不碰
 * 堆、不取锁的采集与直写。符号没初始化成功时帧退化为纯 "模块名+偏移"，
 * 报告照常可读。
 */
#include <windows.h>
#include <tlhelp32.h>

#include "CrashLog.h"

#include <dbghelp.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "dbghelp.lib")

namespace {

// 符号子系统是否已初始化（启动期一次，崩溃期只读）
bool s_symbols_ready = false;

// PE TimeDateStamp：标识映像版本，符号缺失时用它核对二进制是否同一份
uint32_t pe_timestamp(const uint8_t* base)
{
    if (base == nullptr) return 0;
    const IMAGE_DOS_HEADER* dos
        = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    const IMAGE_NT_HEADERS* nt
        = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    return nt->FileHeader.TimeDateStamp;
}

// 地址归属模块下标；不在任何模块内返回 -1
int find_module(const CrashModule* mods, int count, uint64_t addr)
{
    for (int i = 0; i < count; i++) {
        if (addr >= mods[i].base && addr < mods[i].base + mods[i].size)
            return i;
    }
    return -1;
}

// 符号与源码行：可用则填，不可用则留空（报告不依赖它们）
void resolve_frame(CrashFrame& frame)
{
    if (!s_symbols_ready) return;

    char sym_buf[sizeof(SYMBOL_INFO) + CRASH_SYMBOL_MAX];
    SYMBOL_INFO* sym  = reinterpret_cast<SYMBOL_INFO*>(sym_buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen   = CRASH_SYMBOL_MAX;
    DWORD64 disp      = 0;
    if (SymFromAddr(GetCurrentProcess(), frame.pc, &disp, sym)) {
        snprintf(frame.symbol, CRASH_SYMBOL_MAX, "%s", sym->Name);
        frame.symbol_offset = disp;
    }

    IMAGEHLP_LINE64 line;
    memset(&line, 0, sizeof(line));
    line.SizeOfStruct = sizeof(line);
    DWORD line_disp   = 0;
    if (SymGetLineFromAddr64(GetCurrentProcess(), frame.pc, &line_disp,
                             &line)) {
        const char* file = line.FileName ? line.FileName : "";
        const char* base = file;
        for (const char* p = file; *p; p++) {
            if (*p == '\\' || *p == '/') base = p + 1;
        }
        snprintf(frame.source, CRASH_SOURCE_MAX, "%s", base);
        frame.line = static_cast<uint32_t>(line.LineNumber);
    }
}

// 栈回溯：从异常现场的 CONTEXT 起，逐帧上溯并标注模块归属
int collect_frames(const CONTEXT* ctx, CrashFrame* out, int cap,
                   const CrashModule* mods, int mod_count)
{
    if (ctx == nullptr || out == nullptr || cap <= 0) return 0;

    STACKFRAME64 sf;
    memset(&sf, 0, sizeof(sf));
    sf.AddrPC.Offset    = ctx->Rip;
    sf.AddrPC.Mode      = AddrModeFlat;
    sf.AddrFrame.Offset = ctx->Rbp;
    sf.AddrFrame.Mode   = AddrModeFlat;
    sf.AddrStack.Offset = ctx->Rsp;
    sf.AddrStack.Mode   = AddrModeFlat;

    int n = 0;
    // StackWalk64 的 lpContext 形参为非 const PVOID，实际只读不写
    CONTEXT* walk_ctx = const_cast<CONTEXT*>(ctx);
    while (n < cap) {
        BOOL ok = StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(),
                              GetCurrentThread(), &sf, walk_ctx, nullptr,
                              SymFunctionTableAccess64, SymGetModuleBase64,
                              nullptr);
        if (!ok || sf.AddrPC.Offset == 0) break;

        CrashFrame& f = out[n];
        memset(&f, 0, sizeof(f));
        f.pc           = sf.AddrPC.Offset;
        f.module_index = find_module(mods, mod_count, f.pc);
        resolve_frame(f);
        n++;
    }
    return n;
}

int add_register(CrashRegister* out, int n, int cap, const char* name,
                 uint64_t value)
{
    if (n >= cap) return n;
    out[n].name  = name;
    out[n].value = value;
    return n + 1;
}

// 关键通用寄存器：现场重建的第一手材料，不依赖符号即可读
int collect_registers(const CONTEXT* ctx, CrashRegister* out, int cap)
{
    if (ctx == nullptr || out == nullptr || cap <= 0) return 0;
    int n = 0;
    n     = add_register(out, n, cap, "Rip", ctx->Rip);
    n     = add_register(out, n, cap, "Rsp", ctx->Rsp);
    n     = add_register(out, n, cap, "Rbp", ctx->Rbp);
    n     = add_register(out, n, cap, "Rax", ctx->Rax);
    n     = add_register(out, n, cap, "Rbx", ctx->Rbx);
    n     = add_register(out, n, cap, "Rcx", ctx->Rcx);
    n     = add_register(out, n, cap, "Rdx", ctx->Rdx);
    n     = add_register(out, n, cap, "Rsi", ctx->Rsi);
    n     = add_register(out, n, cap, "Rdi", ctx->Rdi);
    n     = add_register(out, n, cap, "R8", ctx->R8);
    n     = add_register(out, n, cap, "R9", ctx->R9);
    n     = add_register(out, n, cap, "R10", ctx->R10);
    n     = add_register(out, n, cap, "R11", ctx->R11);
    n     = add_register(out, n, cap, "R12", ctx->R12);
    n     = add_register(out, n, cap, "R13", ctx->R13);
    n     = add_register(out, n, cap, "R14", ctx->R14);
    return add_register(out, n, cap, "R15", ctx->R15);
}

// 报告头：时间、进程/线程、异常码与访问违规细节
void fill_header(CrashReport& r, const _EXCEPTION_POINTERS* ex)
{
    memset(&r, 0, sizeof(r));
    r.process_id = GetCurrentProcessId();
    r.thread_id  = GetCurrentThreadId();

    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(r.timestamp, CRASH_TIME_MAX, "%04d-%02d-%02d %02d:%02d:%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    if (ex == nullptr || ex->ExceptionRecord == nullptr) return;
    const EXCEPTION_RECORD* rec = ex->ExceptionRecord;
    r.exception_code            = rec->ExceptionCode;
    r.exception_address
        = reinterpret_cast<uint64_t>(const_cast<void*>(rec->ExceptionAddress));
    if (rec->ExceptionCode == 0xC0000005u && rec->NumberParameters >= 2) {
        r.fault_access  = static_cast<uint32_t>(rec->ExceptionInformation[0]);
        r.fault_address = rec->ExceptionInformation[1];
    }
}

// 直写文件：不经日志系统，避免崩溃时日志锁造成的二次死锁
bool write_all(const char* path, const char* text, size_t len)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t off = 0;
    while (off < len) {
        DWORD chunk = static_cast<DWORD>((len - off) > 0x100000 ? 0x100000
                                                                : (len - off));
        DWORD wrote = 0;
        if (!WriteFile(h, text + off, chunk, &wrote, nullptr) || wrote == 0) {
            CloseHandle(h);
            return false;
        }
        off += wrote;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    return true;
}

}  // namespace

void crash_symbols_init()
{
    if (s_symbols_ready) return;
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    // fInvadeProcess=TRUE 让符号引擎枚举并装载全部模块，后续 SymFromAddr
    // 才能解析本进程地址；失败不致命，报告退化为纯模块偏移形式。
    s_symbols_ready
        = SymInitialize(GetCurrentProcess(), nullptr, TRUE) ? true : false;
}

void crash_log_path_for(const char* dump_path, char* out, size_t cap)
{
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    if (dump_path == nullptr) return;

    size_t len      = strlen(dump_path);
    const char* ext = ".dmp";
    size_t ext_len  = strlen(ext);
    bool has_ext
        = len >= ext_len && _stricmp(dump_path + len - ext_len, ext) == 0;

    if (has_ext) {
        snprintf(out, cap, "%.*s.log", static_cast<int>(len - ext_len),
                 dump_path);
    }
    else {
        snprintf(out, cap, "%s.log", dump_path);
    }
}

int crash_collect_modules(CrashModule* out, int cap)
{
    if (out == nullptr || cap <= 0) return 0;

    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32 me;
    memset(&me, 0, sizeof(me));
    me.dwSize = sizeof(me);

    int n = 0;
    if (Module32First(snap, &me)) {
        do {
            if (n >= cap) break;
            CrashModule& m = out[n];
            m.base         = reinterpret_cast<uint64_t>(me.modBaseAddr);
            m.size         = static_cast<uint64_t>(me.modBaseSize);
            m.timestamp    = pe_timestamp(me.modBaseAddr);
            snprintf(m.path, CRASH_PATH_MAX, "%s", me.szExePath);
            n++;
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return n;
}

bool crash_log_write(const char* path, const _EXCEPTION_POINTERS* ex)
{
    if (path == nullptr || path[0] == '\0') return false;

    // 静态存储：报告达数十 KB，且崩溃时栈本身可能已逼近极限
    static CrashReport s_report;
    static char s_text[CRASH_REPORT_MAX];

    fill_header(s_report, ex);
    s_report.module_count
        = crash_collect_modules(s_report.modules, CRASH_MAX_MODULES);

    CONTEXT ctx;
    if (ex != nullptr && ex->ContextRecord != nullptr) {
        ctx = *ex->ContextRecord;
    }
    else {
        RtlCaptureContext(&ctx);
    }

    s_report.frame_count
        = collect_frames(&ctx, s_report.frames, CRASH_MAX_FRAMES,
                         s_report.modules, s_report.module_count);
    s_report.register_count
        = collect_registers(&ctx, s_report.registers, CRASH_MAX_REGISTERS);

    size_t len = crash_format_report(s_report, s_text, sizeof(s_text));
    return write_all(path, s_text, len);
}

// CrashHandler.cpp — see CrashHandler.h.
#include "CrashHandler.h"

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <vector>

#include "../file_util.h"
#include "../version.h"
#include "Logger.h"

namespace CrashHandler {
namespace {

constexpr DWORD kCodeAbort = 0xE0000001;       // CRT abort / std::terminate
constexpr DWORD kCodeInvalidParam = 0xE0000002;
constexpr DWORD kCodePureCall = 0xE0000003;
constexpr int kKeepDumps = 5;

std::wstring g_dumpDir;
std::atomic<bool> g_writeDumps{true};
std::atomic<bool> g_inHandler{false};

void PruneDumps() {
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((g_dumpDir + L"crash-*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do names.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end());
    for (size_t i = 0; i + kKeepDumps < names.size(); ++i) DeleteFileW((g_dumpDir + names[i]).c_str());
}

std::wstring ModuleOf(void* address, uintptr_t* offset) {
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)address, &mod) && mod) {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(mod, path, MAX_PATH);
        *offset = (uintptr_t)address - (uintptr_t)mod;
        const wchar_t* name = wcsrchr(path, L'\\');
        return name ? name + 1 : path;
    }
    *offset = (uintptr_t)address;
    return L"?";
}

LONG WINAPI Filter(EXCEPTION_POINTERS* info) {
    if (g_inHandler.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;  // crashed while handling a crash
    const DWORD code = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0;
    void* addr = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress : nullptr;
    uintptr_t offset = 0;
    const std::wstring module = ModuleOf(addr, &offset);
    Log::Writef(Log::Level::Error, L"CRASH: exception 0x%08lX at %s+0x%llX (thread %lu), version %s",
                code, module.c_str(), (unsigned long long)offset, GetCurrentThreadId(), DI_VERSION_WSTRING);

    if (g_writeDumps && !g_dumpDir.empty()) {
        using DumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                     PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
        HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto dump = dbghelp ? (DumpFn)GetProcAddress(dbghelp, "MiniDumpWriteDump") : nullptr;
        if (dump) {
            const std::wstring path = g_dumpDir + L"crash-" + FileUtil::Timestamp() + L".dmp";
            HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), info, FALSE};
                // Stacks, thread info and module list only: no heap, so little user data.
                const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
                const BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f, type, info ? &mei : nullptr, nullptr, nullptr);
                CloseHandle(f);
                if (ok) {
                    Log::Writef(Log::Level::Error, L"CRASH: minidump written to %s", path.c_str());
                    PruneDumps();
                } else {
                    DeleteFileW(path.c_str());
                }
            }
        }
    }
    Log::Flush();
    return EXCEPTION_EXECUTE_HANDLER;  // terminate without the Windows Error Reporting dialog
}

void RaiseCustom(DWORD code) {
    RaiseException(code, EXCEPTION_NONCONTINUABLE, 0, nullptr);
}

void __cdecl OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    RaiseCustom(kCodeInvalidParam);
}
void __cdecl OnPureCall() { RaiseCustom(kCodePureCall); }
void OnTerminate() { RaiseCustom(kCodeAbort); }
void OnAbortSignal(int) { RaiseCustom(kCodeAbort); }

}  // namespace

void Install(const std::wstring& dumpDir, bool writeDumps) {
    g_dumpDir = dumpDir;
    if (!g_dumpDir.empty() && g_dumpDir.back() != L'\\') g_dumpDir += L'\\';
    FileUtil::EnsureDirectory(g_dumpDir);
    g_writeDumps = writeDumps;
    SetUnhandledExceptionFilter(Filter);
    _set_invalid_parameter_handler(OnInvalidParameter);
    _set_purecall_handler(OnPureCall);
    std::set_terminate(OnTerminate);
    signal(SIGABRT, OnAbortSignal);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
}

void SetWriteDumps(bool writeDumps) { g_writeDumps = writeDumps; }

int CountDumpsSince(unsigned long long since) {
    int n = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((g_dumpDir + L"crash-*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        const unsigned long long t = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        if (t > since) ++n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

}  // namespace CrashHandler

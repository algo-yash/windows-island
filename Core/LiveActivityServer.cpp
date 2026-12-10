// LiveActivityServer.cpp — see LiveActivityServer.h.
#include "LiveActivityServer.h"

#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <thread>
#include <vector>

#include "../app_shim.h"
#include "LiveActivityProtocol.h"

#pragma comment(lib, "advapi32.lib")

namespace LiveActivityServer {
namespace {

std::thread g_thread;
HANDLE g_stop = nullptr;
std::atomic<bool> g_running{false};

double NowSeconds() {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

// DACL: generic all for the current user and SYSTEM only; protected (no inheritance).
bool MakeSecurity(SECURITY_ATTRIBUTES* sa, PSECURITY_DESCRIPTOR* sd) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    std::vector<BYTE> buf(512);
    DWORD len = 0;
    BOOL ok = GetTokenInformation(token, TokenUser, buf.data(), (DWORD)buf.size(), &len);
    CloseHandle(token);
    if (!ok) return false;
    LPWSTR sidString = nullptr;
    if (!ConvertSidToStringSidW(((TOKEN_USER*)buf.data())->User.Sid, &sidString)) return false;
    std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(sidString) + L")(A;;GA;;;SY)";
    LocalFree(sidString);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, sd, nullptr)) return false;
    sa->nLength = sizeof(*sa);
    sa->lpSecurityDescriptor = *sd;
    sa->bInheritHandle = FALSE;
    return true;
}

// Waits for an overlapped operation; false if stopped or failed.
bool WaitIo(HANDLE pipe, OVERLAPPED* ov, DWORD* bytes, DWORD timeoutMs, bool* timedOut, const std::function<void()>& tick) {
    *timedOut = false;
    HANDLE events[2] = {g_stop, ov->hEvent};
    for (;;) {
        DWORD w = WaitForMultipleObjects(2, events, FALSE, 1000);
        if (w == WAIT_OBJECT_0) {
            CancelIoEx(pipe, ov);
            GetOverlappedResult(pipe, ov, bytes, TRUE);
            return false;
        }
        if (w == WAIT_OBJECT_0 + 1) return GetOverlappedResult(pipe, ov, bytes, FALSE) != FALSE || GetLastError() == ERROR_MORE_DATA;
        tick();
        if (timeoutMs != INFINITE) {
            if (timeoutMs <= 1000) {
                CancelIoEx(pipe, ov);
                GetOverlappedResult(pipe, ov, bytes, TRUE);
                *timedOut = true;
                return false;
            }
            timeoutMs -= 1000;
        }
    }
}

void Serve(Activities::ActivityManager* engine, std::function<void()> onChange) {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!MakeSecurity(&sa, &sd)) {
        App_Log(L"Live Activities: could not build the pipe security descriptor (error %lu); not started.", GetLastError());
        g_running = false;
        return;
    }
    const std::wstring name = PipeName();
    HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                   (DWORD)LiveActivities::kMaxMessageBytes, (DWORD)LiveActivities::kMaxMessageBytes, 0, &sa);
    LocalFree(sd);
    if (pipe == INVALID_HANDLE_VALUE) {
        App_Log(L"Live Activities: could not create the pipe (error %lu); not started.", GetLastError());
        g_running = false;
        return;
    }
    App_Log(L"Live Activities: listening on the local pipe.");
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    // Redraw once a second while timed external activities exist, so expiry shows.
    auto tick = [&] {
        for (const auto& a : engine->All()) {
            if (a.origin == Activities::Origin::Posted && a.expiresAt > 0) {
                engine->Ranked(NowSeconds());  // purges expired
                onChange();
                return;
            }
        }
    };

    while (WaitForSingleObject(g_stop, 0) == WAIT_TIMEOUT) {
        ResetEvent(ov.hEvent);
        DWORD bytes = 0;
        bool timedOut = false;
        if (!ConnectNamedPipe(pipe, &ov)) {
            const DWORD e = GetLastError();
            if (e == ERROR_IO_PENDING) {
                if (!WaitIo(pipe, &ov, &bytes, INFINITE, &timedOut, tick)) break;  // stopping
            } else if (e != ERROR_PIPE_CONNECTED) {
                Sleep(200);
                DisconnectNamedPipe(pipe);
                continue;
            }
        }
        ULONG clientPid = 0;
        GetNamedPipeClientProcessId(pipe, &clientPid);
        App_Log(L"Live Activities: client connected (pid %lu).", clientPid);

        // Rate limit: 20 requests per rolling second.
        double windowStart = NowSeconds();
        int inWindow = 0;
        std::vector<char> buf(LiveActivities::kMaxMessageBytes + 1);
        for (;;) {
            ResetEvent(ov.hEvent);
            bytes = 0;
            BOOL rd = ReadFile(pipe, buf.data(), (DWORD)buf.size(), &bytes, &ov);
            DWORD e = rd ? 0 : GetLastError();
            if (!rd && e == ERROR_IO_PENDING) {
                // Idle clients are dropped after 60 s so one stuck client cannot block others.
                if (!WaitIo(pipe, &ov, &bytes, 60000, &timedOut, tick)) break;
                e = GetOverlappedResult(pipe, &ov, &bytes, FALSE) ? 0 : GetLastError();
            }
            std::string response;
            bool changed = false;
            if (e == ERROR_MORE_DATA || bytes > LiveActivities::kMaxMessageBytes) {
                // Drain the rest of the oversized message, then reject it.
                while (e == ERROR_MORE_DATA) {
                    ResetEvent(ov.hEvent);
                    rd = ReadFile(pipe, buf.data(), (DWORD)buf.size(), &bytes, &ov);
                    e = rd ? 0 : GetLastError();
                    if (e == ERROR_IO_PENDING) e = GetOverlappedResult(pipe, &ov, &bytes, TRUE) ? 0 : GetLastError();
                }
                response = "{\"ok\":false,\"error\":\"message too large\"}";
            } else if (e != 0) {
                break;  // client went away
            } else {
                const double now = NowSeconds();
                if (now - windowStart >= 1.0) {
                    windowStart = now;
                    inWindow = 0;
                }
                if (++inWindow > 20) {
                    response = "{\"ok\":false,\"error\":\"rate limit: at most 20 requests per second\"}";
                } else {
                    response = LiveActivities::HandleMessage(std::string(buf.data(), bytes), *engine, now, &changed);
                }
            }
            ResetEvent(ov.hEvent);
            DWORD written = 0;
            if (!WriteFile(pipe, response.data(), (DWORD)response.size(), &written, &ov)) {
                if (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(pipe, &ov, &written, TRUE)) break;
            }
            if (changed) onChange();
        }
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);  // the same instance is reused: the name is never released
    }
    CloseHandle(ov.hEvent);
    CloseHandle(pipe);
    g_running = false;
}

}  // namespace

std::wstring PipeName() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return L"\\\\.\\pipe\\DynamicIslandForWindows.LiveActivities." + std::to_wstring(session);
}

bool Start(Activities::ActivityManager* engine, std::function<void()> onChange) {
    if (g_running) return true;
    if (!g_stop) g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ResetEvent(g_stop);
    LiveActivities::RegisterDefaultPriorities(*engine);
    g_running = true;
    g_thread = std::thread(Serve, engine, std::move(onChange));
    // Give the thread a moment to create the pipe so callers can connect right away.
    for (int i = 0; i < 50 && g_running; ++i) {
        if (WaitNamedPipeW(PipeName().c_str(), 0) || GetLastError() == ERROR_SEM_TIMEOUT) break;
        Sleep(10);
    }
    return g_running;
}

void Stop() {
    if (g_stop) SetEvent(g_stop);
    if (g_thread.joinable()) g_thread.join();
    g_running = false;
}

bool IsRunning() { return g_running; }

}  // namespace LiveActivityServer

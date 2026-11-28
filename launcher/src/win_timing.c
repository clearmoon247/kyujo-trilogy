/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * win_timing.c - precise timing on Windows for the whole program (the menu and the three games run in it).
 *
 * The games pace themselves by short timed waits: a video field is 16.7 ms, the sound is made in pieces of a few milliseconds. Windows' sleeps
 * and timed waits end on the system timer's tick, which is 15.6 ms unless a program asks for 1 ms, and Windows 11 ignores that request for a
 * program whose window is hidden or minimised unless the program opts out. So the program asks for the 1 ms tick and opts out, once at start.
 *
 * Pokemon Stadium 2's video timer (N64ModernRuntime's ultramodern::sleep_until, which on Windows is Sleep() of whole milliseconds) is replaced
 * here by a sleep on a high-resolution waitable timer that ends within some tens of microseconds of its time (the link wraps the function:
 * -Wl,--wrap, see CMakeLists.txt). Pokemon Stadium 0 and Pokemon Stadium get their precise waits from win_compat.h.
 */
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <tlhelp32.h>
#include <io.h>

/* Development (Windows): TRILOGY_DUMP_FILE=<file>. When that file appears, every thread of the program is stopped for a moment and its call
 * stack written to stderr (the game's log) as offsets in the program, which tools/trap_stack.py turns into names; the file is then removed.
 * For a game that freezes: create the file while it is frozen. */
static void dump_write(const char *text)                   /* straight to the log's file handle: no C library lock a stopped thread might hold */
{
    DWORD done;
    HANDLE out = (HANDLE)_get_osfhandle(2);
    if (out != INVALID_HANDLE_VALUE) WriteFile(out, text, (DWORD)strlen(text), &done, NULL);
}

static void dump_thread(DWORD tid, char *base)
{
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    CONTEXT ctx;
    char line[1400];
    size_t n = 0;
    int i;
    if (!h) return;
    if (SuspendThread(h) == (DWORD)-1) { CloseHandle(h); return; }
    memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL;
    line[0] = 0;
    if (GetThreadContext(h, &ctx)) {
        n += (size_t)wsprintfA(line + n, "dump: thread %lu:", (unsigned long)tid);
        for (i = 0; i < 48 && ctx.Rip && n < sizeof line - 40; i++) {
            DWORD64 image = 0, establisher = 0;
            PVOID handler_data = NULL;
            PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(ctx.Rip, &image, NULL);
            unsigned long long off = (unsigned long long)((char *)ctx.Rip - base);
            if ((char *)ctx.Rip >= base && off < 0x40000000ull) n += (size_t)wsprintfA(line + n, " %lx", (unsigned long)off);
            else n += (size_t)wsprintfA(line + n, " [%lx%08lx]", (unsigned long)(ctx.Rip >> 32), (unsigned long)(ctx.Rip & 0xFFFFFFFFu));
            if (!fe) { ctx.Rip = *(DWORD64 *)ctx.Rsp; ctx.Rsp += 8; continue; }                /* a leaf function: the return address is on top */
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx.Rip, fe, &ctx, &handler_data, &establisher, NULL);
        }
        lstrcatA(line, "\n");
    }
    ResumeThread(h);
    CloseHandle(h);
    dump_write(line);
}

static DWORD WINAPI dump_watch(LPVOID file)
{
    char *base = (char *)GetModuleHandleA(NULL);
    for (;;) {
        Sleep(500);
        if (GetFileAttributesA((const char *)file) == INVALID_FILE_ATTRIBUTES) continue;
        {
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 te;
            dump_write("dump: the program's threads (offsets in the program; [..] = outside it)\n");
            te.dwSize = sizeof te;
            if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
                do {
                    if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != GetCurrentThreadId()) dump_thread(te.th32ThreadID, base);
                    te.dwSize = sizeof te;
                } while (Thread32Next(snap, &te));
            }
            if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
            DeleteFileA((const char *)file);
        }
    }
    return 0;
}

void trilogy_win_timing_init(void)
{
    {
        const char *f = getenv("TRILOGY_DUMP_FILE");
        if (f && *f) CreateThread(NULL, 0, dump_watch, (LPVOID)f, 0, NULL);
    }
    PROCESS_POWER_THROTTLING_STATE st;
    st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    st.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    st.StateMask = 0;                                          /* keep the timer resolution this program asks for, visible or not */
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof st);
    timeBeginPeriod(1);
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static long long realtime_ns(void)                             /* the clock of std::chrono::system_clock: 100 ns units since 1601 -> ns since 1970 */
{
    FILETIME ft;
    ULARGE_INTEGER u;
    GetSystemTimePreciseAsFileTime(&ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (long long)(u.QuadPart - 116444736000000000ULL) * 100;
}

static long long qpc_ns(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (long long)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}

/* void ultramodern::sleep_until(const std::chrono::high_resolution_clock::time_point &) - libstdc++'s high_resolution_clock is system_clock,
 * its time_point one 64-bit count of nanoseconds since 1970. */
void trilogy_sleep_until(const long long *time_point)
    __asm__("__wrap__ZN11ultramodern11sleep_untilERKNSt6chrono10time_pointINS0_3_V212system_clockENS0_8durationIxSt5ratioILx1ELx1000000000EEEEEE");
void trilogy_sleep_until(const long long *time_point)
{
    static __thread HANDLE timer;
    static __thread int tried;
    long long left = *time_point - realtime_ns(), end;
    if (left <= 0) return;
    if (left > 1000000000LL) left = 1000000000LL;              /* the clock was set back: wait no longer than a second (the caller re-checks) */
    end = qpc_ns() + left;
    if (left > 600000) {                                       /* the bulk asleep, up to half a millisecond before the end */
        if (!tried) { tried = 1; timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS); }
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -((left - 500000) / 100);
            if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, INFINITE);
        } else if (left > 2000000) Sleep((DWORD)(left / 1000000) - 1);
    }
    while (qpc_ns() < end) { if (!SwitchToThread()) YieldProcessor(); }
}
#endif

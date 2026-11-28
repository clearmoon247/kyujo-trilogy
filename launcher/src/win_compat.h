/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * win_compat.h - the few POSIX calls the sandboxed shell of Pokemon Stadium 0 and Pokemon Stadium uses that MinGW-w64 lacks, for the trilogy's
 * Windows program (the shell is written for Linux, Android and the Switch). Included before every file of the shell (-include).
 * The program also sets _fmode to binary at start-up, so that open() and fopen() never translate line ends in game files.
 */
#ifndef TRILOGY_WIN_COMPAT_H
#define TRILOGY_WIN_COMPAT_H
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sched.h>
#include <string.h>
#include <stdint.h>
#include <sys/types.h>
#include <windows.h>

#define mkdir(path, mode) _mkdir(path)
#define fsync(fd) _commit(fd)

/* reads/writes at an offset without moving the file position (as POSIX pread/pwrite), through an OVERLAPPED offset */
static inline ssize_t trilogy_prw(int fd, void *buf, size_t n, int64_t off, int write)
{
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    OVERLAPPED ov;
    DWORD done = 0;
    BOOL ok;
    if (h == INVALID_HANDLE_VALUE) return -1;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)((uint64_t)off & 0xFFFFFFFFu);
    ov.OffsetHigh = (DWORD)((uint64_t)off >> 32);
    ok = write ? WriteFile(h, buf, (DWORD)n, &done, &ov) : ReadFile(h, buf, (DWORD)n, &done, &ov);
    if (!ok && GetLastError() != ERROR_HANDLE_EOF) return -1;
    return (ssize_t)done;
}
#define pread(fd, buf, n, off) trilogy_prw((fd), (void *)(buf), (n), (int64_t)(off), 0)
#define pwrite(fd, buf, n, off) trilogy_prw((fd), (void *)(buf), (n), (int64_t)(off), 1)

/* Waits as precise as on Linux. MinGW's (winpthreads) are not:
 *  - nanosleep gives sub-millisecond requests no real wait and rounds longer ones to the system timer's ticks, so the shell's short waits (20 us
 *    while it hands the core's lock to another thread, 50 us while the event loop waits to push input, the game's own short sleeps) did not
 *    behave: the Game Boy Tower ran at 10 pictures a second instead of 60 on the owner's laptop (0.6.0);
 *  - pthread_cond_timedwait reads its deadline as wall-clock time and ignores the monotonic clock the shell gives its condition variables
 *    (pthread_condattr_setclock), so every timed wait returned at once: the game's timer thread never slept and took and dropped the core's lock
 *    in a tight loop, and the game's sound (timed by those waits) had about eight times as many clicks as on Linux (0.7.0).
 * Both now sleep on a high-resolution waitable timer (Windows 10 1803 and later; otherwise Sleep), which keeps its time whatever the system
 * timer's tick is, and spin the last fraction. A timed condition wait sleeps in steps of at most 1 ms and returns as soon as the condition was
 * signalled (a counter that the shell's signal and broadcast calls bump) or the deadline has passed; the shell's callers re-check their state
 * after every wake, as a condition wait requires. */
#include <errno.h>
#include <time.h>
#include <pthread.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
static inline long long trilogy_mono_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);                                 /* winpthreads: QueryPerformanceCounter */
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}
static inline void trilogy_hires_sleep(long long ns)
{
    static __thread HANDLE timer;
    static __thread int timer_tried;
    if (!timer_tried) {
        timer_tried = 1;
        timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(ns / 100);                                     /* relative, in 100 ns units */
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) { WaitForSingleObject(timer, INFINITE); return; }
    }
    if (ns >= 2000000) Sleep((DWORD)(ns / 1000000) - 1); else SwitchToThread();
}
static inline int trilogy_nanosleep(const struct timespec *req, struct timespec *rem)
{
    long long ns = (long long)req->tv_sec * 1000000000LL + req->tv_nsec, end = trilogy_mono_ns() + ns;
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    if (ns <= 0) { SwitchToThread(); return 0; }
    if (ns > 600000) trilogy_hires_sleep(ns - 500000);                   /* the bulk asleep, up to half a millisecond before the end */
    while (trilogy_mono_ns() < end) { if (!SwitchToThread()) YieldProcessor(); }
    return 0;
}
#define nanosleep(req, rem) trilogy_nanosleep((req), (rem))

static volatile LONG trilogy_cv_gen;                                    /* bumped by every signal and broadcast (core_host.c holds them all) */
/* The threads in a timed wait, each with an event that a signal sets, so a signal ends the wait at once (0.7.1 slept up to 1 ms before it saw a
 * signal: the Game Boy Tower's tens of thousands of cartridge transfers, each re-arming the game's timer, made "Loading..." last through the
 * whole Game Boy intro in Pokemon Stadium). */
#define TRILOGY_WAITERS 64
static HANDLE trilogy_waiter_ev[TRILOGY_WAITERS];
static SRWLOCK trilogy_waiter_lock = SRWLOCK_INIT;
static inline void trilogy_wake_waiters(void)
{
    int i;
    AcquireSRWLockShared(&trilogy_waiter_lock);
    for (i = 0; i < TRILOGY_WAITERS; i++) if (trilogy_waiter_ev[i]) SetEvent(trilogy_waiter_ev[i]);
    ReleaseSRWLockShared(&trilogy_waiter_lock);
}
static inline int trilogy_cond_signal(pthread_cond_t *c) { InterlockedIncrement(&trilogy_cv_gen); trilogy_wake_waiters(); return pthread_cond_signal(c); }
static inline int trilogy_cond_broadcast(pthread_cond_t *c) { InterlockedIncrement(&trilogy_cv_gen); trilogy_wake_waiters(); return pthread_cond_broadcast(c); }
/* `abs` is on the monotonic clock: the shell's only timed wait (core_host.c) makes its condition variables with that clock. */
static inline int trilogy_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *abs)
{
    static __thread HANDLE ev, timer;
    static __thread int ready;
    long long deadline = (long long)abs->tv_sec * 1000000000LL + abs->tv_nsec;
    LONG gen0 = trilogy_cv_gen;                                         /* read with the mutex held: a signal for a change made under it comes later */
    int rc = ETIMEDOUT, slot = -1, i;
    (void)c;
    if (!ready) {
        ready = 1;
        ev = CreateEventW(NULL, FALSE, FALSE, NULL);
        timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    if (ev) {
        AcquireSRWLockExclusive(&trilogy_waiter_lock);
        for (i = 0; i < TRILOGY_WAITERS && slot < 0; i++) if (!trilogy_waiter_ev[i]) { trilogy_waiter_ev[i] = ev; slot = i; }
        ReleaseSRWLockExclusive(&trilogy_waiter_lock);
        ResetEvent(ev);
    }
    pthread_mutex_unlock(m);
    for (;;) {
        long long left = deadline - trilogy_mono_ns();
        if (trilogy_cv_gen != gen0) { rc = 0; break; }
        if (left <= 0) break;
        if (left > 300000 && slot >= 0 && timer) {                      /* asleep until 0.2 ms before the deadline, or until a signal */
            LARGE_INTEGER due;
            HANDLE both[2];
            due.QuadPart = -((left - 200000) / 100);
            both[0] = ev; both[1] = timer;
            if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForMultipleObjects(2, both, FALSE, INFINITE);
            else SwitchToThread();
        } else if (left > 1200000) trilogy_hires_sleep(left - 200000 > 1000000 ? 1000000 : left - 200000);
        else if (!SwitchToThread()) YieldProcessor();
    }
    if (slot >= 0) {
        AcquireSRWLockExclusive(&trilogy_waiter_lock);
        trilogy_waiter_ev[slot] = NULL;
        ReleaseSRWLockExclusive(&trilogy_waiter_lock);
    }
    pthread_mutex_lock(m);
    return rc;
}
#define pthread_cond_signal(c) trilogy_cond_signal(c)
#define pthread_cond_broadcast(c) trilogy_cond_broadcast(c)
#define pthread_cond_timedwait(c, m, t) trilogy_cond_timedwait((c), (m), (t))

/* Where a trap happened. The sandbox leaves a trapped game thread with longjmp (wasm_rt_trap; nothing else in the shell uses it), after which
 * only "Out-of-bounds access" is known. So the stack is written to the log first: the program's offsets of the calls, which the program's
 * symbol table (kept beside the build: build/trilogy-windows) turns into the game's function names (0.7.1: Stadium 0 trapped in a
 * tournament's Pokemon selection on the owner's PC, not reproduced here). */
#include <setjmp.h>
#include <stdio.h>
__attribute__((noreturn)) static inline void trilogy_longjmp(jmp_buf buf, int val)
{
    void *frames[62];
    USHORT n = RtlCaptureStackBackTrace(0, 62, frames, NULL), i;
    char *base = (char *)GetModuleHandleA(NULL);
    fprintf(stderr, "core: trap: stack (offsets in the program):");
    for (i = 0; i < n; i++) fprintf(stderr, " %llx", (unsigned long long)((char *)frames[i] - base));
    fprintf(stderr, "\n");
    fflush(stderr);
    (longjmp)(buf, val);
}
#define longjmp(buf, val) trilogy_longjmp((buf), (val))
#endif
#endif

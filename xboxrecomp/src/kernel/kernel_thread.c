/*
 * kernel_thread.c - Xbox Threading Subsystem
 *
 * Implements Xbox thread creation, termination, delays, and priority
 * management using Win32 threading APIs.
 *
 * Xbox threading model:
 *   - PsCreateSystemThreadEx creates kernel-mode threads (→ CreateThread)
 *   - Thread start routines are __stdcall with a single PVOID context
 *   - Time intervals use NT 100-nanosecond units (negative = relative)
 *   - Thread priorities use NT KPRIORITY increments
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "xbox_memory_layout.h"   /* XBOX_WORKER_STACK_* + worker-stack decls */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Thread Start Wrapper
 *
 * Xbox start routines are __stdcall void(*)(PVOID), but Win32 CreateThread
 * expects DWORD WINAPI (*)(LPVOID). We wrap the Xbox routine to bridge
 * the calling convention and return type.
 * ============================================================================ */

typedef struct _XBOX_THREAD_START_INFO {
    PXBOX_SYSTEM_ROUTINE StartRoutine;
    PVOID                StartContext;
} XBOX_THREAD_START_INFO;

static DWORD WINAPI xbox_thread_wrapper(LPVOID lpParameter)
{
    XBOX_THREAD_START_INFO info = *(XBOX_THREAD_START_INFO*)lpParameter;

    /* Free the start info before calling the routine - the routine may
     * never return (calling PsTerminateSystemThread instead) */
    HeapFree(GetProcessHeap(), 0, lpParameter);

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD, "Thread %u starting at %p",
        GetCurrentThreadId(), info.StartRoutine);

    info.StartRoutine(info.StartContext);

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD, "Thread %u returned normally",
        GetCurrentThreadId());

    return 0;
}

/* ============================================================================
 * PsCreateSystemThreadEx
 *
 * Xbox signature:
 *   PsCreateSystemThreadEx(
 *     OUT PHANDLE ThreadHandle,
 *     IN ULONG ThreadExtraSize,      // extra bytes in thread object (ignored)
 *     IN ULONG KernelStackSize,      // stack size (0 = default)
 *     IN ULONG TlsDataSize,          // TLS data size (Xbox-specific, ignored)
 *     OUT PULONG ThreadId,           // optional thread ID
 *     IN PVOID StartContext1,        // context passed to StartRoutine
 *     IN PVOID StartContext2,        // alternate context (unused by game code)
 *     IN BOOLEAN CreateSuspended,
 *     IN BOOLEAN DebugStack,         // debug stack (ignored)
 *     IN PXBOX_SYSTEM_ROUTINE StartRoutine
 *   )
 *
 * Maps to: CreateThread with a wrapper for calling convention adaptation.
 * ============================================================================ */

NTSTATUS __stdcall xbox_PsCreateSystemThreadEx(
    PHANDLE ThreadHandle,
    ULONG ThreadExtraSize,
    ULONG KernelStackSize,
    ULONG TlsDataSize,
    PULONG ThreadId,
    PVOID StartContext1,
    PVOID StartContext2,
    BOOLEAN CreateSuspended,
    BOOLEAN DebugStack,
    PXBOX_SYSTEM_ROUTINE StartRoutine)
{
    XBOX_THREAD_START_INFO* info;
    HANDLE hThread;
    DWORD dwThreadId;
    DWORD dwCreationFlags;

    (void)ThreadExtraSize;
    (void)TlsDataSize;
    (void)StartContext2;
    (void)DebugStack;

    if (!ThreadHandle || !StartRoutine)
        return STATUS_INVALID_PARAMETER;

    /* Allocate start info - freed by the wrapper thread */
    info = (XBOX_THREAD_START_INFO*)HeapAlloc(GetProcessHeap(), 0, sizeof(XBOX_THREAD_START_INFO));
    if (!info)
        return STATUS_NO_MEMORY;

    info->StartRoutine = StartRoutine;
    info->StartContext = StartContext1;

    dwCreationFlags = CreateSuspended ? CREATE_SUSPENDED : 0;

    /* Use default stack size if 0 (Xbox default is 64KB) */
    if (KernelStackSize == 0)
        KernelStackSize = 65536;

    /* Not pinned to the guest core (xbox_GuestThreadPin): this thunk-table
     * path is for native-call titles, and the bridge titles that showed the
     * need go through bridge_PsCreateSystemThreadEx. */
    hThread = CreateThread(NULL, KernelStackSize, xbox_thread_wrapper, info,
                           dwCreationFlags, &dwThreadId);
    if (!hThread) {
        HeapFree(GetProcessHeap(), 0, info);
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_THREAD,
            "PsCreateSystemThreadEx: CreateThread failed (error %u)", GetLastError());
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    *ThreadHandle = hThread;
    if (ThreadId)
        *ThreadId = dwThreadId;

    xbox_log(XBOX_LOG_INFO, XBOX_LOG_THREAD,
        "PsCreateSystemThreadEx: created thread %u (handle=%p, routine=%p, suspended=%d)",
        dwThreadId, hThread, StartRoutine, CreateSuspended);

    return STATUS_SUCCESS;
}

/* ============================================================================
 * PsTerminateSystemThread
 *
 * Terminates the calling thread. On Xbox this is the standard way for
 * system threads to exit. Maps directly to ExitThread.
 * ============================================================================ */

NTSTATUS __stdcall xbox_PsTerminateSystemThread(NTSTATUS ExitStatus)
{
    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD,
        "PsTerminateSystemThread: thread %u exiting with status 0x%08X",
        GetCurrentThreadId(), ExitStatus);

    ExitThread((DWORD)ExitStatus);

    /* ExitThread never returns, but the compiler needs this */
    return STATUS_SUCCESS;
}

/* c94: STE_SLEEP_STATS=1 -> every 5 s per thread with >=20 sleeps: "[SLEEP] tid n req_avg slept_avg max_req hist" (requested ms vs QPC-measured time actually slept). Logging only. */
typedef struct { DWORD tid; unsigned n, mx, h[7]; double req, slept; LONGLONG t0; } ste_sleep_stat_t;
static ste_sleep_stat_t g_ste_sl[8];
static int ste_sleep_stats_on(void) { static int i = -1; if (i < 0) { const char *e = getenv("STE_SLEEP_STATS"); i = (e && *e && *e != '0'); } return i; }
static void ste_sleep_record(DWORD ms, double slept_ms)
{
    static LARGE_INTEGER fq; LARGE_INTEGER now; DWORD tid = GetCurrentThreadId(); int i, f = -1; ste_sleep_stat_t *s;
    if (!fq.QuadPart) QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&now);
    for (i = 0; i < 8; ++i) { if (g_ste_sl[i].tid == tid) { f = i; break; } if (!g_ste_sl[i].tid && f < 0) f = i; }
    if (f < 0) return; s = &g_ste_sl[f]; if (!s->tid) { s->tid = tid; s->t0 = now.QuadPart; }
    s->n++; s->req += ms; s->slept += slept_ms; if (ms > s->mx) s->mx = ms;
    s->h[ms == 0 ? 0 : ms < 5 ? 1 : ms < 10 ? 2 : ms < 16 ? 3 : ms < 25 ? 4 : ms < 40 ? 5 : 6]++;
    if (now.QuadPart - s->t0 >= 5 * fq.QuadPart) {
        if (s->n >= 20) { fprintf(stderr, "[SLEEP] tid=%lu n=%u req_avg=%.2f slept_avg=%.2f max_req=%u hist[0,1-4,5-9,10-15,16-24,25-39,40+]=%u,%u,%u,%u,%u,%u,%u\n", (unsigned long)tid, s->n, s->req / s->n, s->slept / s->n, s->mx, s->h[0], s->h[1], s->h[2], s->h[3], s->h[4], s->h[5], s->h[6]); fflush(stderr); }
        { DWORD keep = s->tid; memset(s, 0, sizeof *s); s->tid = keep; s->t0 = now.QuadPart; }
    }
}
/* ============================================================================
 * KeDelayExecutionThread
 *
 * Delays the current thread. The interval uses NT 100-nanosecond units:
 *   - Negative values = relative delay (most common)
 *   - Positive values = absolute time (rare)
 *   - Zero = yield
 *
 * Maps to: SleepEx (for alertable waits) or Sleep
 * ============================================================================ */

NTSTATUS __stdcall xbox_KeDelayExecutionThread(
    KPROCESSOR_MODE WaitMode,
    BOOLEAN Alertable,
    PLARGE_INTEGER Interval)
{
    DWORD ms;

    (void)WaitMode;

    if (!Interval)
        return STATUS_INVALID_PARAMETER;

    if (Interval->QuadPart == 0) {
        /* Zero interval = yield the thread's time slice */
        SwitchToThread();
        return STATUS_SUCCESS;
    }

    if (Interval->QuadPart < 0) {
        /* Negative = relative time in 100ns units. Convert to milliseconds. */
        LONGLONG relative_100ns = -Interval->QuadPart;
        ms = (DWORD)(relative_100ns / 10000);
        /* Ensure at least 1ms for very short intervals */
        if (ms == 0 && relative_100ns > 0)
            ms = 1;
    } else {
        /* Positive = absolute time. Calculate relative delay from now. */
        LARGE_INTEGER now;
        GetSystemTimeAsFileTime((LPFILETIME)&now);
        LONGLONG diff = Interval->QuadPart - now.QuadPart;
        if (diff <= 0)
            return STATUS_SUCCESS; /* Already past */
        ms = (DWORD)(diff / 10000);
    }

    {
        LARGE_INTEGER q0, q1, qf; int st = ste_sleep_stats_on(); if (st) QueryPerformanceCounter(&q0);
        if (Alertable) {
            DWORD result = SleepEx(ms, TRUE);
            if (result == WAIT_IO_COMPLETION)
                return STATUS_ALERTED;
        } else {
            Sleep(ms);
        }
        if (st) { QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&qf); ste_sleep_record(ms, (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)qf.QuadPart); }
    }

    return STATUS_SUCCESS;
}

/* ============================================================================
 * Thread Priority
 *
 * Xbox uses NT KPRIORITY base priority increments relative to the process.
 * We map these to Win32 thread priority levels.
 * ============================================================================ */

/*
 * Map Xbox priority increment to Win32 priority level.
 * Xbox base priorities typically range from -2 to +2 for game threads.
 */
static int xbox_priority_to_win32(LONG increment)
{
    if (increment <= -15)       return THREAD_PRIORITY_IDLE;
    else if (increment <= -2)   return THREAD_PRIORITY_LOWEST;
    else if (increment == -1)   return THREAD_PRIORITY_BELOW_NORMAL;
    else if (increment == 0)    return THREAD_PRIORITY_NORMAL;
    else if (increment == 1)    return THREAD_PRIORITY_ABOVE_NORMAL;
    else if (increment <= 2)    return THREAD_PRIORITY_HIGHEST;
    else                        return THREAD_PRIORITY_TIME_CRITICAL;
}

static LONG win32_priority_to_xbox(int priority)
{
    switch (priority) {
        case THREAD_PRIORITY_IDLE:          return -15;
        case THREAD_PRIORITY_LOWEST:        return -2;
        case THREAD_PRIORITY_BELOW_NORMAL:  return -1;
        case THREAD_PRIORITY_NORMAL:        return 0;
        case THREAD_PRIORITY_ABOVE_NORMAL:  return 1;
        case THREAD_PRIORITY_HIGHEST:       return 2;
        case THREAD_PRIORITY_TIME_CRITICAL: return 15;
        default:                            return 0;
    }
}

/* Thread is the *resolved host handle* for the guest thread object, not the
 * object itself: the Xbox API takes a PKTHREAD, and the bridge turns it into a
 * handle (thobj_handle_from_object) before calling here, because a KTHREAD
 * address is not something the host can act on. NULL when it did not resolve,
 * which the shim answers with a normal priority rather than a fault. */
LONG __stdcall xbox_KeSetBasePriorityThread(PVOID Thread, LONG Increment)
{
    HANDLE hThread = (HANDLE)Thread;
    LONG previous;

    /* Get previous priority before setting new one */
    int prev_win32 = GetThreadPriority(hThread);
    previous = win32_priority_to_xbox(prev_win32);

    int new_win32 = xbox_priority_to_win32(Increment);
    SetThreadPriority(hThread, new_win32);

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD,
        "KeSetBasePriorityThread: thread=%p, increment=%d (win32=%d), prev=%d",
        Thread, Increment, new_win32, previous);

    return previous;
}

/* Thread as in xbox_KeSetBasePriorityThread: already a host handle. */
LONG __stdcall xbox_KeQueryBasePriorityThread(PVOID Thread)
{
    HANDLE hThread = (HANDLE)Thread;
    int win32_priority = GetThreadPriority(hThread);
    return win32_priority_to_xbox(win32_priority);
}

/* ============================================================================
 * KeAlertThread
 *
 * Sends an alert to a thread, which can wake it from an alertable wait.
 * On Xbox, this sets the alerted flag on the thread object.
 * We approximate this with QueueUserAPC using a no-op APC routine.
 * ============================================================================ */

static VOID CALLBACK xbox_alert_apc(ULONG_PTR dwParam)
{
    (void)dwParam;
    /* No-op - the purpose is just to wake the thread from alertable wait */
}

NTSTATUS __stdcall xbox_KeAlertThread(PVOID Thread, KPROCESSOR_MODE AlertMode)
{
    HANDLE hThread = (HANDLE)Thread;

    (void)AlertMode;

    if (!QueueUserAPC(xbox_alert_apc, hThread, 0)) {
        xbox_log(XBOX_LOG_WARN, XBOX_LOG_THREAD,
            "KeAlertThread: QueueUserAPC failed (error %u)", GetLastError());
        return STATUS_UNSUCCESSFUL;
    }

    return STATUS_SUCCESS;
}

/* ============================================================================
 * NtYieldExecution
 *
 * Yields the current thread's remaining time slice.
 * Maps directly to SwitchToThread.
 * ============================================================================ */

NTSTATUS __stdcall xbox_NtYieldExecution(void)
{
    SwitchToThread();
    return STATUS_SUCCESS;
}

/* ============================================================================
 * NtDuplicateObject
 *
 * Duplicates a kernel handle. On Xbox this is simpler than Win32 since
 * there's only one process. Maps to DuplicateHandle within the same process.
 * ============================================================================ */

NTSTATUS __stdcall xbox_NtDuplicateObject(
    HANDLE SourceHandle,
    PHANDLE TargetHandle,
    ULONG Options)
{
    HANDLE hProcess = GetCurrentProcess();
    DWORD dwOptions = 0;

    if (!TargetHandle)
        return STATUS_INVALID_PARAMETER;

    /* Xbox DUPLICATE_CLOSE_SOURCE = 0x1, same as Win32 */
    if (Options & 0x1)
        dwOptions |= DUPLICATE_CLOSE_SOURCE;
    /* Xbox DUPLICATE_SAME_ACCESS = 0x2, same as Win32 */
    if (Options & 0x2)
        dwOptions |= DUPLICATE_SAME_ACCESS;

    if (!DuplicateHandle(hProcess, SourceHandle, hProcess, TargetHandle,
                         0, FALSE, dwOptions)) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_THREAD,
            "NtDuplicateObject: DuplicateHandle failed (error %u)", GetLastError());
        return STATUS_UNSUCCESSFUL;
    }

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD,
        "NtDuplicateObject: source=%p → target=%p (options=0x%X)",
        SourceHandle, *TargetHandle, Options);

    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtSuspendThread(
    HANDLE ThreadHandle,
    PULONG PreviousSuspendCount)
{
    DWORD prev;

    /*
     * SuspendThread returns the previous suspend count, or (DWORD)-1 on
     * failure. The Xbox call reports that count through an out-parameter, so
     * the two are not interchangeable: -1 must become an error status rather
     * than a suspend count of 0xFFFFFFFF.
     */
    prev = SuspendThread(ThreadHandle);
    if (prev == (DWORD)-1) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_THREAD,
            "NtSuspendThread: SuspendThread failed (error %u)", GetLastError());
        return STATUS_UNSUCCESSFUL;
    }

    if (PreviousSuspendCount)
        *PreviousSuspendCount = (ULONG)prev;

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD,
        "NtSuspendThread: thread=%p previous_count=%u", ThreadHandle, prev);

    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtResumeThread(
    HANDLE ThreadHandle,
    PULONG PreviousSuspendCount)
{
    DWORD prev;

    /* Mirror of NtSuspendThread: (DWORD)-1 is failure, not a count. */
    prev = ResumeThread(ThreadHandle);
    if (prev == (DWORD)-1) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_THREAD,
            "NtResumeThread: ResumeThread failed (error %u)", GetLastError());
        return STATUS_UNSUCCESSFUL;
    }

    if (PreviousSuspendCount)
        *PreviousSuspendCount = (ULONG)prev;

    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD,
        "NtResumeThread: thread=%p previous_count=%u", ThreadHandle, prev);

    return STATUS_SUCCESS;
}


/* ================================================================
 * Worker stack slices + game-thread tracking (host-tick-driven titles)
 * ================================================================
 *
 * Ported from the Burnout 3 fork as the runtimes reunite. A host-driven title
 * returns from its entry after spawning an init thread and expects the host's
 * own thread to drive the per-frame tick; to call recompiled code from there it
 * needs a guest stack, which a worker slice provides. Additive: a default-model
 * title never calls any of this, so it is inert for Halo, Crimson Skies, etc.
 * See docs/technical/burnout3-reunification.md and XBOX_WORKER_STACK_* in
 * xbox_memory_layout.h.
 */

/* The game's own thread, kept so a wedged boot can be inspected from the host
 * watchdog. Set when a title's game thread is spawned; NULL under the default
 * inline model, where there is no separate thread to sample. */
static HANDLE g_game_thread = NULL;

void  xbox_set_game_thread(void *h) { g_game_thread = (HANDLE)h; }
void *xbox_thread_debug_handle(void) { return (void *)g_game_thread; }

/* One bit per worker stack slice. Interlocked because a host-driven title can
 * allocate a slice from the host thread while recompiled code allocates one for
 * a spawned worker, so the allocator itself must be thread-safe. */
static volatile LONG g_worker_stack_used[XBOX_WORKER_STACK_COUNT];

int xbox_worker_stack_alloc(void)
{
    int i;
    for (i = 0; i < XBOX_WORKER_STACK_COUNT; i++) {
        /* Slices carve the main stack region, which shrinks for large images
         * (xbox_memory_layout.h): hand out only the ones that fit in it. */
        if ((uint32_t)(i + 1) * XBOX_WORKER_STACK_SIZE > XBOX_STACK_SIZE)
            break;
        if (InterlockedCompareExchange(&g_worker_stack_used[i], 1, 0) == 0) {
            extern void xbox_guard_page_add(uint32_t, const char *);
            xbox_guard_page_add(XBOX_WORKER_STACK_BASE + XBOX_WORKER_STACK_SIZE * i, "worker slice low page");
            return i;
        }
    }
    return -1;  /* all slices in use */
}

void xbox_worker_stack_free(int slot)
{
    if (slot >= 0 && slot < XBOX_WORKER_STACK_COUNT) {
        extern void xbox_guard_page_remove(uint32_t);
        xbox_guard_page_remove(XBOX_WORKER_STACK_BASE + XBOX_WORKER_STACK_SIZE * slot);
    }
    if (slot >= 0 && slot < XBOX_WORKER_STACK_COUNT)
        InterlockedExchange(&g_worker_stack_used[slot], 0);
}

/* ============================================================================
 * One host core for the title's threads
 *
 * The console has one CPU, and titles lean on it: two threads of equal
 * priority only interleave at a quantum boundary or a wait, so a short
 * read-modify-write on a shared global never sees the other thread's half.
 * A title's level load can spawn a loader thread that, with the main
 * thread, adds entries to one global pool with "slot = count; fill; count =
 * slot + 1". On two host cores the two loops run at the same time and lose
 * each other's entries. Pinning every guest thread to one core gives the
 * console's interleaving back: the host still preempts at its tick, but
 * inside a window of a few instructions that is as rare as it was on the
 * hardware.
 *
 * Pinned: the main guest thread and every PsCreateSystemThreadEx worker,
 * the threads the title schedules. Not pinned: the kernel timer thread,
 * which runs the title's DPCs and timer routines, and the device models'
 * threads (APU, OHCI, nv2a), which deliver ISRs while the one-CPU gate is
 * free. They do run lifted code, but they stand in for interrupts, which
 * on the console ran between any two instructions of the thread they
 * interrupted; the gate already orders them against guest code at
 * DISPATCH_LEVEL, and putting them on the guest core would queue a DPC
 * behind a main thread spinning in its frame wait. The GPU and the audio
 * keep their cores for the same reason.
 *
 * Opt-in, like the one-CPU gate it was made beside: RECOMP_GUEST_CPUS=one
 * pins to the lowest core the process may use, =<n> picks the core (cpu 0
 * takes most of the IRQ work on Linux). Unset or =all, the title's threads
 * go wherever the host scheduler puts them, as before.
 */
DWORD_PTR xbox_GuestCpuMask(void)
{
    const char *mode = getenv("RECOMP_GUEST_CPUS");
    DWORD_PTR proc = 0, sys = 0;

    if (!mode || !*mode || !strcmp(mode, "all"))
        return 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys) || !proc)
        return 0;
    if (*mode >= '0' && *mode <= '9') {
        long n = strtol(mode, NULL, 10);
        if (n >= 0 && n < (long)(8 * sizeof proc) && (proc & ((DWORD_PTR)1 << n)))
            return (DWORD_PTR)1 << n;
        fprintf(stderr, "  [KERNEL] RECOMP_GUEST_CPUS=%s: not a core the process"
                        " may use (mask %#lx); taking the lowest\n", mode,
                (unsigned long)proc);
    }
    /* The lowest core the process may use: fixed, so every thread lands
     * on the same one whatever core it was created from. */
    return proc & (DWORD_PTR)(-(intptr_t)proc);
}

void xbox_GuestThreadPin(const char *role)
{
    static int announced, failed;
    DWORD_PTR mask = xbox_GuestCpuMask();
    int core = 0;

    if (!mask)
        return;
    while (!((mask >> core) & 1))
        core++;
    if (!SetThreadAffinityMask(GetCurrentThread(), mask)) {
        if (!failed) {
            failed = 1;
            fprintf(stderr, "  [KERNEL] guest threads: this host sets no thread"
                            " affinity; the title's threads stay on every core\n");
            fflush(stderr);
        }
        return;
    }
    if (!announced) {
        announced = 1;
        fprintf(stderr, "  [KERNEL] guest threads on one host core (cpu %d),"
                        " as on the console (RECOMP_GUEST_CPUS=%s)\n",
                core, getenv("RECOMP_GUEST_CPUS"));
        fflush(stderr);
    }
    xbox_log(XBOX_LOG_DEBUG, XBOX_LOG_THREAD, "guest thread %s on cpu %d",
             role ? role : "?", core);
}

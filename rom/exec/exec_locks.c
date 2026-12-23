/*
    Copyright (C) 2017, The AROS Development Team. All rights reserved.
*/

/*
    Desc:

        Exposes a Public resource on smp systems that allows user space code
        to create (spin) locks, and exposes locking on exec Lists.

        e.g. LDDemon uses this to lock access to the system lists
        when scanning devices/libraries etc - since are not allowed
        to directly call the kernel locking functions or access the exec locks.

    Lang: english
*/

#define _GNU_SOURCE     /* AxRT: pthread_getattr_np() for the Forbid() diagnostics */
#include <aros/config.h>

#include <asm/cpu.h>
#include <aros/atomic.h>
#include <aros/types/spinlock_s.h>
#include <proto/exec.h>
#include <stdlib.h>
#include "exec_intern.h"
#include "exec_sanitizer.h"
#include "exec_util.h"

#undef Allocate
#define Allocate(a, b) malloc(b)

#define SPINLOCK_INITIALIZED    (0xF00F0001)
#define SPINLOCK_INITIALIZING   (0xF00F0002)

void __spinlock_init(spinlock_t *lock, APTR base)
{
    D(bug("[Kernel] %s(0x%p)\n", __func__, lock));

    lock->lock = SPINLOCK_UNLOCKED;
    lock->s_Owner = NULL;
    lock->initialized = SPINLOCK_INITIALIZED;

    return;
}

APTR __spinlock_lock(spinlock_t *lock, APTR failhook, ULONG mode, APTR base)
{
    if (__builtin_expect(!!(lock->initialized != SPINLOCK_INITIALIZED), 0))
    {
        /* Handle non-initialized spinlocks. This can happen when message port was not created via
           CreateMsgPort but the old-style client-side allocation and initialization on stack. The
           spinlock "space" can then contain random data which can cause __spinlock_lock to never
           complete. Two threads can get here for the same lock at once: one claims the
           initialisation, the other waits for it instead of resetting a lock that is held. */
        unsigned int seen = __atomic_load_n(&lock->initialized, __ATOMIC_ACQUIRE);

        if (seen != SPINLOCK_INITIALIZING && seen != SPINLOCK_INITIALIZED &&
            __atomic_compare_exchange_n(&lock->initialized, &seen, SPINLOCK_INITIALIZING,
                                        FALSE, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            lock->lock = SPINLOCK_UNLOCKED;
            lock->s_Owner = NULL;
            __atomic_store_n(&lock->initialized, SPINLOCK_INITIALIZED, __ATOMIC_RELEASE);
        }
        else
        {
            while (__atomic_load_n(&lock->initialized, __ATOMIC_ACQUIRE) != SPINLOCK_INITIALIZED)
                asm volatile("pause");
        }
    }

    if (mode == SPINLOCK_MODE_WRITE)
    {
        ULONG tmp;
        struct Task *me = NULL;
        /* BYTE old_pri = 0;
        UBYTE priority_changed = 0; */
        me = GET_THIS_TASK;
        /*
        Check if lock->lock equals to SPINLOCK_UNLOCKED. If yes, it will be atomicaly replaced by SPINLOCKF_WRITE and function
        returns 1. Otherwise it copies value of lock->lock into tmp and returns 0.
        */
        while (!compare_and_exchange_long((ULONG*)&lock->lock, SPINLOCK_UNLOCKED, SPINLOCKF_WRITE, &tmp))
        {
            struct Task *t = lock->s_Owner;
            // Tell CPU we are spinning
            asm volatile("pause");

            // Call failhook if there is any
            if (failhook)
            {
               D(bug("[Kernel] %s: lock-held ... calling fail hook @ 0x%p ...\n", __func__, failhook);)
                CALLHOOKPKT(failhook, (APTR)lock, 0);
            }
            D(bug("[Kernel] %s: my name is %s\n", __func__, Kernel_13_KrnIsSuper() ? "--supervisor code--" : me->tc_Node.ln_Name));
            D(bug("[Kernel] %s: spinning on held lock (val=%08x, s_Owner=%p)...\n", __func__, tmp, t));
            if (me && t && (me->tc_Node.ln_Pri > t->tc_Node.ln_Pri))
            {
                D(bug("[Kernel] %s: spinlock owner (%s) has pri %d, lowering ours...\n", __func__, t ? (t->tc_Node.ln_Name) : "--supervisor--", t ? t->tc_Node.ln_Pri : 999));
                // If lock is spinning and the owner of lock has lower priority than ours, we need to reduce
                // tasks priority too, otherwise it might happen that waiting task spins forever
                /* priority_changed = 1; */
                /* old_pri = SetTaskPri(me, t->tc_Node.ln_Pri); FIXME: SetTaskPri not implemented*/
            }
        };
        lock->s_Owner = me;
        /* if (priority_changed)
            SetTaskPri(me, old_pri); */
    }
    else
    {
        /*
        Check if upper 8 bits of lock->lock are all 0, which means spinlock is not in UPDATING state and it is not
        in the WRITE state. If we manage to obtain it, we set the UPDATING flag. Until we release UPDATING state
        we are free to do whatever we want with the spinlock
        */
        while (!compare_and_exchange_byte((UBYTE*)&lock->block[3], 0, SPINLOCKF_UPDATING >> 24, NULL))
        {
            // Tell CPU we are spinning
            asm volatile("pause");

            // Call fail hook if available
            if (failhook)
            {
                D(bug("[Kernel] %s: write-locked .. calling fail hook @ 0x%p ...\n", __func__, failhook);)
                CALLHOOKPKT(failhook, (APTR)lock, 0);
            }
            D(bug("[Kernel] %s: spinning on write lock ...\n", __func__);)
        };

        /*
        At this point we have the spinlock in UPDATING state. So, update readcount field (no worry with atomic add,
        spinlock is for our exclusive use here), and then release it just by setting updating flag to 0
        */
        lock->slock.readcount++;
#if defined(AROS_NO_ATOMIC_OPERATIONS)
        lock->slock.updating = 0;
#else
        __AROS_ATOMIC_AND_L(lock->lock, ~SPINLOCKF_UPDATING);
#endif
    }

    D(bug("[Kernel] %s: lock = %08x\n", __func__, lock->lock));

    axrt_san_acquire(lock);
    return lock;
}

void __spinlock_unlock(spinlock_t *lock, APTR base)
{
    D(bug("[Kernel] %s(0x%p)\n", __func__, lock));

    axrt_san_release(lock);
    lock->s_Owner = NULL;
    /*
    use cmpxchg - expect SPINLOCKF_WRITE and replace it with 0 (unlocking the spinlock), if that succeeded, the lock
    was in WRITE mode and is now free. If that was not the case, continue with unlocking READ mode spinlock
    */
    if (!compare_and_exchange_long((ULONG*)&lock->lock, SPINLOCKF_WRITE, 0, NULL))
    {
        /*
        Unlocking READ mode spinlock means we need to put it into UDPATING state, decrement counter and unlock from
        UPDATING state.
        */
        while (!compare_and_exchange_byte((UBYTE*)&lock->block[3], 0, SPINLOCKF_UPDATING >> 24, NULL))
        {
            // Tell CPU we are spinning
            asm volatile("pause");
        }

        // Just in case someone tries to unlock already unlocked stuff
        if (lock->slock.readcount != 0)
        {
            lock->slock.readcount--;
        }
#if defined(AROS_NO_ATOMIC_OPERATIONS)
        lock->slock.updating = 0;
#else
        __AROS_ATOMIC_AND_L(lock->lock, ~SPINLOCKF_UPDATING);
#endif
    }

    D(bug("[Kernel] %s: lock = %08x\n", __func__, lock->lock));

    return;
}

/* AxRT: a read lock for the start watchdog (exec_watchdog.c), which must not
   wait for a list that a stuck task holds: it gives up after about a million
   tries. Release it with __spinlock_unlock(). */
BOOL Exec_SpinTryRead(spinlock_t *lock)
{
    ULONG spins = 1000000;

    if (__atomic_load_n(&lock->initialized, __ATOMIC_ACQUIRE) != SPINLOCK_INITIALIZED)
        return FALSE;
    while (!compare_and_exchange_byte((UBYTE*)&lock->block[3], 0, SPINLOCKF_UPDATING >> 24, NULL))
    {
        if (--spins == 0)
            return FALSE;
        asm volatile("pause");
    }
    lock->slock.readcount++;
#if defined(AROS_NO_ATOMIC_OPERATIONS)
    lock->slock.updating = 0;
#else
    __AROS_ATOMIC_AND_L(lock->lock, ~SPINLOCKF_UPDATING);
#endif
    axrt_san_acquire(lock);
    return TRUE;
}

#if defined(__AROSEXEC_SMP__)

#define DEBUG 0

#include <aros/debug.h>
#include <proto/exec.h>

#include "exec_debug.h"
#include "exec_intern.h"
#include "exec_locks.h"

int ExecLock__InternObtainSystemLock(struct List *systemList, ULONG mode, ULONG flags)
{
    spinlock_t *sysListLock = NULL;
    D(char *name = "??");

    if (systemList)
    {
        if (&SysBase->ResourceList == systemList) {
            D(name="ResourceList");
            sysListLock = &PrivExecBase(SysBase)->ResourceListSpinLock;
        }
        else if (&SysBase->DeviceList == systemList) {
            D(name="DeviceList");
            sysListLock = &PrivExecBase(SysBase)->DeviceListSpinLock;
        }
        else if (&SysBase->IntrList == systemList) {
            D(name="IntrList");
            sysListLock = &PrivExecBase(SysBase)->IntrListSpinLock;
        }
        else if (&SysBase->LibList == systemList) {
            D(name="LibList");
            sysListLock = &PrivExecBase(SysBase)->LibListSpinLock;
        }
        else if (&SysBase->PortList == systemList) {
            D(name="PortList");
            sysListLock = &PrivExecBase(SysBase)->PortListSpinLock;
        }
        else if (&SysBase->SemaphoreList == systemList) {
            D(name="SemaphoreList");
            sysListLock = &PrivExecBase(SysBase)->SemListSpinLock;
        }
        else if (&SysBase->MemList == systemList) {
            D(name="MemList");
            sysListLock = &PrivExecBase(SysBase)->MemListSpinLock;
        }
        else if (&SysBase->TaskReady == systemList) {
            D(name="TaskReady");
            sysListLock = &PrivExecBase(SysBase)->TaskReadySpinLock;
        }
        else if (&SysBase->TaskWait == systemList) {
            D(name="TaskWait");
            sysListLock = &PrivExecBase(SysBase)->TaskWaitSpinLock;
        }
        else if (&PrivExecBase(SysBase)->TaskRunning == systemList) {
            D(name="TaskRunning");
            sysListLock = &PrivExecBase(SysBase)->TaskRunningSpinLock;
        }
        else if (&PrivExecBase(SysBase)->TaskSpinning == systemList) {
            D(name="TaskSpinning");
            sysListLock = &PrivExecBase(SysBase)->TaskSpinningLock;
        }
    }
    D(bug("[Exec:Lock] %s(), List='%s' (%p), mode=%s, flags=%d\n", __func__, name, systemList, mode == SPINLOCK_MODE_WRITE ? "write":"read", flags));
    if (sysListLock)
    {
        if (flags & LOCKF_DISABLE)
            Disable();
        if (flags & LOCKF_FORBID)
            Forbid();

        EXEC_SPINLOCK_LOCK(sysListLock, NULL, mode);

        return TRUE;
    }
    return FALSE;
}

void ExecLock__InternReleaseSystemLock(struct List *systemList, ULONG flags)
{
    spinlock_t *sysListLock = NULL;
    D(char *name = "??");

    if (systemList)
    {
        if (&SysBase->ResourceList == systemList) {
            D(name="ResourceList");
            sysListLock = &PrivExecBase(SysBase)->ResourceListSpinLock;
        }
        else if (&SysBase->DeviceList == systemList) {
            D(name="DeviceList");
            sysListLock = &PrivExecBase(SysBase)->DeviceListSpinLock;
        }
        else if (&SysBase->IntrList == systemList) {
            D(name="IntrList");
            sysListLock = &PrivExecBase(SysBase)->IntrListSpinLock;
        }
        else if (&SysBase->LibList == systemList) {
            D(name="LibList");
            sysListLock = &PrivExecBase(SysBase)->LibListSpinLock;
        }
        else if (&SysBase->PortList == systemList) {
            D(name="PortList");
            sysListLock = &PrivExecBase(SysBase)->PortListSpinLock;
        }
        else if (&SysBase->SemaphoreList == systemList) {
            D(name="SemaphoreList");
            sysListLock = &PrivExecBase(SysBase)->SemListSpinLock;
        }
        else if (&SysBase->MemList == systemList) {
            D(name="MemList");
            sysListLock = &PrivExecBase(SysBase)->MemListSpinLock;
        }
        else if (&SysBase->TaskReady == systemList) {
            D(name="TaskReady");
            sysListLock = &PrivExecBase(SysBase)->TaskReadySpinLock;
        }
        else if (&SysBase->TaskWait == systemList) {
            D(name="TaskWait");
            sysListLock = &PrivExecBase(SysBase)->TaskWaitSpinLock;
        }
        else if (&PrivExecBase(SysBase)->TaskRunning == systemList) {
            D(name="TaskRunning");
            sysListLock = &PrivExecBase(SysBase)->TaskRunningSpinLock;
        }
        else if (&PrivExecBase(SysBase)->TaskSpinning == systemList) {
            D(name="TaskSpinning");
            sysListLock = &PrivExecBase(SysBase)->TaskSpinningLock;
        }
    }
    D(bug("[Exec:Lock] %s(), list='%s' (%p), flags=%d\n", __func__, name, systemList, flags));
    if (sysListLock)
    {
        EXEC_SPINLOCK_UNLOCK(sysListLock);

        if (flags & LOCKF_FORBID)
            Permit();
        if (flags & LOCKF_DISABLE)
            Enable();
    }
}

/* Locking mechanism for userspace */
void * ExecLock__AllocLock()
{
    spinlock_t *publicLock;

    D(bug("[Exec:Lock] %s()\n", __func__));

    if ((publicLock = (spinlock_t *)AllocMem(sizeof(spinlock_t), MEMF_ANY | MEMF_CLEAR)) != NULL)
    {
        EXEC_SPINLOCK_INIT(publicLock);
    }
    return publicLock;
}

int ExecLock__ObtainLock(void * lock, ULONG mode, ULONG flags)
{
    D(bug("[Exec:Lock] %s()\n", __func__));

    if (lock)
    {
        if (flags & LOCKF_DISABLE)
            Disable();
        if (flags & LOCKF_FORBID)
            Forbid();

        EXEC_SPINLOCK_LOCK(lock, NULL, mode);
        return TRUE;
    }
    return FALSE;
}

void ExecLock__ReleaseLock(void *lock, ULONG flags)
{
    D(bug("[Exec:Lock] %s()\n", __func__));

    if (lock)
    {
        EXEC_SPINLOCK_UNLOCK(lock);
        
        if (flags & LOCKF_FORBID)
            Permit();
        if (flags & LOCKF_DISABLE)
            Enable();
    }
}

void ExecLock__FreeLock(void *lock)
{
    D(bug("[Exec:Lock] %s()\n", __func__));

    if (lock)
    {
        FreeMem(lock, sizeof(spinlock_t));
    }
}

AROS_LH3 (int, ObtainSystemLock,
    AROS_LHA(struct List *, systemList, A0),
    AROS_LHA(ULONG, mode, D0),
    AROS_LHA(ULONG, flags, D1),
    struct ExecLockBase *, ExecLockBase, 1, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    return ExecLock__InternObtainSystemLock(systemList, mode, flags);

    AROS_LIBFUNC_EXIT
}

AROS_LH2 (void, ReleaseSystemLock,
    AROS_LHA(struct List *, systemList, A0),
    AROS_LHA(ULONG, flags, D1),
    struct ExecLockBase *, ExecLockBase, 2, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    ExecLock__InternReleaseSystemLock(systemList, flags);

    AROS_LIBFUNC_EXIT
}

AROS_LH0 (APTR, AllocLock,
    struct ExecLockBase *, ExecLockBase, 3, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    return ExecLock__AllocLock();

    AROS_LIBFUNC_EXIT
}

AROS_LH1 (void, FreeLock,
    AROS_LHA(APTR, lock, A0),
    struct ExecLockBase *, ExecLockBase, 4, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    ExecLock__FreeLock(lock);

    AROS_LIBFUNC_EXIT
}

AROS_LH3 (int, ObtainLock,
    AROS_LHA(APTR, lock, A0),
    AROS_LHA(ULONG, mode, D0),
    AROS_LHA(ULONG, flags, D1),
    struct ExecLockBase *, ExecLockBase, 5, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    return ExecLock__ObtainLock(lock, mode, flags);

    AROS_LIBFUNC_EXIT
}

AROS_LH2 (void, ReleaseLock,
    AROS_LHA(APTR, lock, A0),
    AROS_LHA(ULONG, flags, D1),
    struct ExecLockBase *, ExecLockBase, 6, ExecLock
)
{
    AROS_LIBFUNC_INIT

    D(bug("[Exec:Lock] %s()\n", __func__));

    ExecLock__ReleaseLock(lock, flags);

    AROS_LIBFUNC_EXIT
}

const APTR ExecLock__FuncTable[]=
{
    &AROS_SLIB_ENTRY(ObtainSystemLock,ExecLock,1),
    &AROS_SLIB_ENTRY(ReleaseSystemLock,ExecLock,2),
    &AROS_SLIB_ENTRY(AllocLock,ExecLock,3),
    &AROS_SLIB_ENTRY(FreeLock,ExecLock,4),
    &AROS_SLIB_ENTRY(ObtainLock,ExecLock,5),
    &AROS_SLIB_ENTRY(ReleaseLock,ExecLock,6),
    (void *)-1
};


APTR ExecLock__PrepareBase(struct MemHeader *mh)
{
    APTR ExecLockResBase;
    struct ExecLockBase *ExecLockBase;

    D(bug("[Exec:Lock] %s()\n", __func__));

    ExecLockResBase = Allocate(mh, sizeof(struct ExecLockBase) + sizeof(ExecLock__FuncTable));
    ExecLockBase = (struct ExecLockBase *)((IPTR)ExecLockResBase + sizeof(ExecLock__FuncTable));

    MakeFunctions(ExecLockBase, ExecLock__FuncTable, NULL);

    ExecLockBase->el_Node.ln_Name = "execlock.resource";
    ExecLockBase->el_Node.ln_Type = NT_RESOURCE;
    /* Allocate() does not clear; AddResource() sorts by priority */
    ExecLockBase->el_Node.ln_Pri = 0;
    ExecLockBase->ObtainSystemLock = ExecLock__InternObtainSystemLock;
    ExecLockBase->ReleaseSystemLock = ExecLock__InternReleaseSystemLock;
    ExecLockBase->AllocLock = ExecLock__AllocLock;
    ExecLockBase->FreeLock = ExecLock__FreeLock;
    ExecLockBase->ObtainLock = ExecLock__ObtainLock;
    ExecLockBase->ReleaseLock = ExecLock__ReleaseLock;

    AddResource(ExecLockBase);

    return ExecLockBase;
}

#endif

/*
 * AxRT: Forbid()/Permit() as one global, recursive lock.
 *
 * Every task is a thread here, so an empty Forbid() lets all other tasks run
 * in parallel with the "forbidden" section. The lock restores the AmigaOS
 * guarantee between sections that both call Forbid(). The nest count is per
 * thread (-1: not forbidden), so it also works for threads without a Task.
 * Wait() releases the lock while it really blocks and takes it back after
 * dropping iet_SignalMutex (Signal() may be called with the lock held and
 * takes that mutex), see wait.c. A task that ends in Forbid() releases it in
 * RemTask(). Disable()/Enable() do not use it: exec lists are protected by
 * spinlocks and the lock would make PutMsg() from the X11 task wait for any
 * Forbid() holder.
 *
 * Waiters queue by ln_Pri of their task (threads without a Task count as 0),
 * first come first within one priority, and Permit() hands the lock to the
 * first of them. On AmigaOS the scheduler picks the highest priority ready
 * task after Permit(); the queue keeps that order. The priority is read when
 * the waiter queues.
 *
 * AXRT_FORBID_DIAG=<ms> in the environment reports holds and waits longer
 * than <ms> milliseconds, Permit() without Forbid() and waits longer than
 * 5 seconds, each with the address that called the outermost Forbid() (or
 * Permit()) and the one above it, as module(+offset) for addr2line. A
 * backtrace would stop at the library stub, which has no unwind information.
 */
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <execinfo.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "etask.h"

#define FORBID_DIAG_LEVELS 8

struct forbid_waiter;

static pthread_mutex_t forbid_qlock = PTHREAD_MUTEX_INITIALIZER;  /* guards the two below */
static BOOL forbid_held;
static struct forbid_waiter *forbid_waiters;   /* queue, see forbid_take() */
static __thread LONG forbid_nest = -1;
static __thread APTR forbid_caller[FORBID_DIAG_LEVELS];
static __thread APTR forbid_caller_up;         /* the one above forbid_caller[0] */
static __thread IPTR forbid_stack_top;
static __thread UQUAD forbid_since;
static volatile LONG forbid_diag_ms = -2;      /* -2: not read yet, -1: off */
static volatile APTR forbid_holder_caller;
static volatile APTR forbid_holder_caller_up;
static volatile APTR forbid_holder_task;
static volatile LONG forbid_holder_tid;        /* for the start watchdog */
static __thread LONG forbid_tid;                /* Linux id of this thread, 0: not read yet */

static LONG forbid_thread_id(void)
{
    if (!forbid_tid)
        forbid_tid = (LONG)syscall(SYS_gettid);
    return forbid_tid;
}

static UQUAD forbid_now_us(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (UQUAD)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static LONG forbid_diag(void)
{
    LONG ms = forbid_diag_ms;

    if (ms == -2)
    {
        char *v = getenv("AXRT_FORBID_DIAG");

        ms = (v && *v) ? atoi(v) : -1;
        if (ms < -1)
            ms = -1;
        forbid_diag_ms = ms;
    }
    return ms;
}

static void forbid_print_caller(APTR caller, APTR up)
{
    void *where[2] = {caller, up};

    if (where[0])
    {
        fputs("  called from ", stderr);
        fflush(stderr);
        backtrace_symbols_fd(&where[0], 1, 2);
    }
    if (where[1])
    {
        fputs("  above that  ", stderr);
        fflush(stderr);
        backtrace_symbols_fd(&where[1], 1, 2);
    }
}

/*
 * The caller of a library function and, for the diagnostics, the code above
 * it. stubframe is the frame of the LVO stub (AXRT_LVO_FRAME()). The caller's
 * own frame pointer counts only when it lies higher up the current thread's
 * stack: code built without frame pointers may keep anything in %rbp.
 */
static APTR forbid_callers(APTR stubframe, APTR *up)
{
    void **fp = stubframe, **next;

    *up = NULL;
    if (!fp)
        return NULL;
    if (forbid_diag() >= 0)
    {
        if (!forbid_stack_top)
        {
            pthread_attr_t attr;
            void *addr;
            size_t size;

            if (pthread_getattr_np(pthread_self(), &attr) == 0)
            {
                if (pthread_attr_getstack(&attr, &addr, &size) == 0)
                    forbid_stack_top = (IPTR)addr + size;
                pthread_attr_destroy(&attr);
            }
        }
        next = fp[0];
        if (next > fp && ((IPTR)next & 7) == 0 && (IPTR)(next + 2) <= forbid_stack_top &&
            (IPTR)next - (IPTR)fp < (1 << 20))
            *up = next[1];
    }
    return fp[1];
}

static const char *forbid_taskname(void)
{
    struct Task *t = GET_THIS_TASK;

    return (t && t->tc_Node.ln_Name) ? t->tc_Node.ln_Name : "(no task)";
}

/* One waiter per host thread. Only the outermost Forbid() queues. */
struct forbid_waiter
{
    struct forbid_waiter *next;
    struct Task *task;          /* for the start watchdog */
    LONG tid;
    LONG pri;
    BOOL granted;
    pthread_cond_t cond;
};

static void forbid_report_stuck(void)
{
    fprintf(stderr, "[Forbid] %s waits > 5 s; holder task %p (%s)\n",
            forbid_taskname(), forbid_holder_task,
            forbid_holder_task && ((struct Task *)forbid_holder_task)->tc_Node.ln_Name ?
            ((struct Task *)forbid_holder_task)->tc_Node.ln_Name : "?");
    forbid_print_caller(forbid_holder_caller, forbid_holder_caller_up);
}

static void forbid_take(APTR caller)
{
    LONG ms = forbid_diag();

    pthread_mutex_lock(&forbid_qlock);
    if (!forbid_held)
    {
        forbid_held = TRUE;
        pthread_mutex_unlock(&forbid_qlock);
    }
    else
    {
        struct Task *me_task = GET_THIS_TASK;
        /* Permit() on another thread signals this condition. Keep it
           outside stack space reused by the caller after hand-off. */
        static __thread struct forbid_waiter me = { .cond = PTHREAD_COND_INITIALIZER };
        struct forbid_waiter **pos;
        UQUAD start = 0, waited;
        BOOL reported = FALSE;

        /* Highest ln_Pri first, first come first within one priority */
        me.pri = me_task ? me_task->tc_Node.ln_Pri : 0;
        me.task = me_task;
        me.tid = forbid_thread_id();
        me.granted = FALSE;
        for (pos = &forbid_waiters; *pos && (*pos)->pri >= me.pri; pos = &(*pos)->next)
            ;
        me.next = *pos;
        *pos = &me;

        if (ms >= 0)
            start = forbid_now_us();
        while (!me.granted)
        {
            if (ms < 0)
                pthread_cond_wait(&me.cond, &forbid_qlock);
            else
            {
                struct timespec until;

                clock_gettime(CLOCK_REALTIME, &until);
                until.tv_sec += 1;
                pthread_cond_timedwait(&me.cond, &forbid_qlock, &until);
                if (!me.granted && !reported && forbid_now_us() - start >= 5000000)
                {
                    /* Still queued, so the node stays valid without the lock */
                    pthread_mutex_unlock(&forbid_qlock);
                    forbid_report_stuck();
                    pthread_mutex_lock(&forbid_qlock);
                    reported = TRUE;
                }
            }
        }
        pthread_mutex_unlock(&forbid_qlock);

        if (ms >= 0)
        {
            waited = forbid_now_us() - start;
            if (waited >= (UQUAD)ms * 1000)
            {
                fprintf(stderr, "[Forbid] %s waited %llu us\n",
                        forbid_taskname(), (unsigned long long)waited);
                forbid_print_caller(caller, forbid_caller_up);
            }
        }
    }

    forbid_holder_caller = caller;
    forbid_holder_caller_up = forbid_caller_up;
    forbid_holder_task = GET_THIS_TASK;
    forbid_holder_tid = forbid_thread_id();
    if (ms >= 0)
        forbid_since = forbid_now_us();
}

static void forbid_give(void)
{
    LONG ms = forbid_diag_ms;
    struct forbid_waiter *next;

    if (ms >= 0)
    {
        UQUAD held = forbid_now_us() - forbid_since;

        if (held >= (UQUAD)ms * 1000)
        {
            fprintf(stderr, "[Forbid] %s held %llu us\n",
                    forbid_taskname(), (unsigned long long)held);
            forbid_print_caller(forbid_caller[0], forbid_caller_up);
        }
    }
    forbid_holder_caller = NULL;
    forbid_holder_caller_up = NULL;
    forbid_holder_task = NULL;
    forbid_holder_tid = 0;

    /* Signal under forbid_qlock. Once the waiter sees granted it can
       reuse the node for another acquisition or leave the thread. */
    pthread_mutex_lock(&forbid_qlock);
    if ((next = forbid_waiters))
    {
        forbid_waiters = next->next;
        next->granted = TRUE;
        pthread_cond_signal(&next->cond);
    }
    else
        forbid_held = FALSE;
    pthread_mutex_unlock(&forbid_qlock);
}

void __axrt_forbid_enter(APTR stubframe)
{
    APTR up, caller = forbid_callers(stubframe, &up);

    if (forbid_nest < 0)
    {
        forbid_caller_up = up;
        forbid_take(caller);
    }
    forbid_nest++;
    if (forbid_nest < FORBID_DIAG_LEVELS)
        forbid_caller[forbid_nest] = caller;
}

void __axrt_forbid_leave(APTR stubframe)
{
    if (forbid_nest < 0)
    {
        if (forbid_diag() >= 0)
        {
            APTR up, caller = forbid_callers(stubframe, &up);

            fprintf(stderr, "[Forbid] %s: Permit() without Forbid()\n", forbid_taskname());
            forbid_print_caller(caller, up);
        }
        return;
    }
    if (--forbid_nest < 0)
        forbid_give();
}

/* Wait(): drop every level before blocking; returns what to restore */
LONG __axrt_forbid_suspend(void)
{
    LONG nest = forbid_nest;

    if (nest >= 0)
    {
        forbid_nest = -1;
        forbid_give();
    }
    return nest;
}

void __axrt_forbid_resume(LONG nest)
{
    if (nest >= 0)
    {
        forbid_take(forbid_caller[0]);
        forbid_nest = nest;
    }
}

LONG __axrt_forbid_level(void)
{
    return forbid_nest;
}

/*
 * The holder of the lock and its queue for the start watchdog
 * (exec_watchdog.c), copied with forbid_qlock held. A waiter cannot leave
 * forbid_take() without it, so its task stays and its name is copied. The
 * holder may be a task in RemTask(), which frees its ETask and hands the task
 * to the housekeeper before it gives the lock back: only its address and
 * thread id are kept. FALSE when forbid_qlock stays busy for a second.
 */
BOOL __axrt_forbid_state(struct AxrtForbidState *st)
{
    struct timespec until;
    struct forbid_waiter *w;

    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 1;
    if (pthread_mutex_timedlock(&forbid_qlock, &until) != 0)
        return FALSE;

    st->held = forbid_held;
    st->holder.task = forbid_held ? forbid_holder_task : NULL;
    st->holder.tid = forbid_held ? forbid_holder_tid : 0;
    st->holder.name[0] = 0;
    st->caller = forbid_held ? forbid_holder_caller : NULL;
    st->caller_up = forbid_held ? forbid_holder_caller_up : NULL;
    st->waiters = 0;
    for (w = forbid_waiters; w; w = w->next)
    {
        if (st->waiters < AXRT_FORBID_WAITERS)
            Exec_WatchdogTaskId(&st->waiter[st->waiters], w->task, w->tid);
        st->waiters++;
    }
    pthread_mutex_unlock(&forbid_qlock);
    return TRUE;
}

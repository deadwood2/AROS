/*
    Copyright (C) 1995-2017, The AROS Development Team. All rights reserved.

    Desc: Semaphore internal handling
*/

#define DEBUG 0

#include <aros/atomic.h>
#include <aros/debug.h>
#include <proto/exec.h>

#include "exec_util.h"
#include "semaphores.h"
#include "exec_sanitizer.h"
#include "etask.h"

#include <pthread.h>
pthread_mutex_t semmutex = PTHREAD_MUTEX_INITIALIZER;

VOID __sem_global_lock()
{
    pthread_mutex_lock(&semmutex);
}
VOID __sem_global_unlock()
{
    pthread_mutex_unlock(&semmutex);
}

BOOL CheckSemaphore(struct SignalSemaphore *sigSem, struct TraceLocation *caller, struct ExecBase *SysBase)
{
    /* TODO: Introduce AlertContext for this */

    if (KernelBase && KrnIsSuper())
    {
        /* FindTask() is called only here, for speedup */
        struct Task *ThisTask = GET_THIS_TASK;

        kprintf("%s called in supervisor mode!!!\n"
                "sem = 0x%p task = 0x%p (%s)\n\n", caller->function, sigSem, ThisTask, ThisTask->tc_Node.ln_Name);
        Exec_ExtAlert(ACPU_PrivErr & ~AT_DeadEnd, __builtin_return_address(0), CALLER_FRAME, 0, NULL, SysBase);

        return FALSE;
    }

    /* Some m68k programs initialize semaphores manually, without setting up ln_Type */
#if !defined(__mc68000__) || DEBUG
    if ((sigSem->ss_Link.ln_Type != NT_SIGNALSEM) || (sigSem->ss_WaitQueue.mlh_Tail != NULL))
    {
        struct Task *ThisTask = GET_THIS_TASK;

        kprintf("%s called on a not initialized semaphore!!!\n"
                "sem = 0x%p task = 0x%p (%s)\n\n", caller->function, sigSem, ThisTask, ThisTask->tc_Node.ln_Name);
        Exec_ExtAlert(AN_SemCorrupt, __builtin_return_address(0), CALLER_FRAME, 0, NULL, SysBase);

        return FALSE;
    }
#endif

    return TRUE;
}

void InternalObtainSemaphore(struct SignalSemaphore *sigSem, struct Task *owner, struct TraceLocation *caller, struct ExecBase *SysBase)
{
    struct Task *ThisTask = GET_THIS_TASK;

    /*
     * If there's no ThisTask, the function is called from within memory
     * allocator in exec's pre-init code. We are already single-threaded,
     * just return. :)
     */
    if (!ThisTask)
        return;

    /*
     * Freeing memory during RemTask(NULL). We are already single-threaded by
     * Forbid(), and waiting isn't possible because task context is being deallocated.
     */
    if (ThisTask->tc_State == TS_REMOVED)
        return;

    if (!CheckSemaphore(sigSem, caller, SysBase))
        return;  /* A crude attempt to recover... */

    /*
     * Arbitrate for the semaphore structure.
     * TODO: SMP-aware versions of this code likely need to use spinlocks here
     */
    __sem_global_lock();

    /* AxRT: how the tools see this lock (exec_sanitizer.h) */
    BOOL shared = (owner == NULL && sigSem->ss_Owner != ThisTask);

    /*
     * ss_QueueCount == -1 indicates that the semaphore is
     * free, so we increment this straight away. If it then
     * equals 0, then we are the first to allocate this semaphore.
     */
    sigSem->ss_QueueCount++;

    if (sigSem->ss_QueueCount == 0)
    {
        /* We now own the semaphore. This is quick. */
        sigSem->ss_Owner = owner;
        sigSem->ss_NestCount++;
    }
    /*
     * The semaphore is in use.
     * It could be either shared (ss_Owner == NULL) or it could already be exclusively owned
     * by this task (ss_Owner == ThisTask).
     * Exclusive or shared mode of this function is determined by 'owner' parameter.
     * Actually it's pointer to a task which is allowed to share the lock with us.
     * If it's equal to 'ThisTask', we are locking the semaphore in exclusive mode. If it's NULL,
     * we are locking in shared mode. This helps to optimize code against speed, and remove
     * extra comparisons.
     */
    else if ((sigSem->ss_Owner == ThisTask) || (sigSem->ss_Owner == owner))
    {
        /* Yes, just increase the nesting count */
        sigSem->ss_NestCount++;
    }
    /* Else, some other task owns it. We have to set a waiting request here. */
    else
    {
        /*
         * We need a node to mark our semaphore request. Lets use some
         * stack memory.
         */
        struct SemaphoreRequest sr;
        sr.sr_Waiter = ThisTask;

        if (owner == NULL)
            sr.sr_Waiter = (struct Task *)((IPTR)(sr.sr_Waiter) | SM_SHARED);

        /*
         * Have to clear the signal to make sure that we don't
         * return immediately. We then add the SemReq to the
         * waiters list of the semaphore. We were the last to
         * request, so we must be the last to get the semaphore.
        */

        /* This must be atomic! */
        AROS_ATOMIC_AND(ThisTask->tc_SigRecvd, ~SIGF_SINGLE);

        AddTail((struct List *)&sigSem->ss_WaitQueue, (struct Node *)&sr);

        /*
         * Finally, we simply wait, ReleaseSemaphore() will fill in
         * who owns the semaphore. It unlinks our request and clears its
         * mln_Succ under the lock before it signals. A SIGF_SINGLE can
         * also arrive from something else (a reply to a PA_SIGNAL port
         * using SIGB_SINGLE that WaitIO()/WaitPort() never consumed), so
         * one Wait() is not enough: a waiter that returned without the
         * grant would run unprotected with its stack request still queued.
         */
        __sem_global_unlock();
        axrt_san_sem_pre_lock(sigSem, shared, FALSE);
        /* AxRT: what the start watchdog reports (exec_watchdog.c) */
        __atomic_store_n(&GetIntETask(ThisTask)->iet_WaitSem, sigSem, __ATOMIC_RELAXED);
        for (;;)
        {
            BOOL granted;

            Wait(SIGF_SINGLE);
            __sem_global_lock();
            granted = (sr.sr_Link.mln_Succ == NULL);
            __sem_global_unlock();
            if (granted)
                break;
        }
        __atomic_store_n(&GetIntETask(ThisTask)->iet_WaitSem, NULL, __ATOMIC_RELAXED);
        axrt_san_sem_post_lock(sigSem, shared, FALSE, FALSE, TRUE);
        return;
    }

    /* All Done! */
    {
        BOOL outermost = !(sigSem->ss_Owner == ThisTask && sigSem->ss_NestCount > 1);

        __sem_global_unlock();
        axrt_san_sem_pre_lock(sigSem, shared, FALSE);
        axrt_san_sem_post_lock(sigSem, shared, FALSE, FALSE, outermost);
    }
}

ULONG InternalAttemptSemaphore(struct SignalSemaphore *sigSem, struct Task *owner, struct TraceLocation *caller, struct ExecBase *SysBase)
{
    struct Task *ThisTask = GET_THIS_TASK;
    ULONG retval = TRUE;

    if (!CheckSemaphore(sigSem, caller, SysBase))
        return FALSE;  /* A crude attempt to recover... */

    BOOL shared, outermost;

    /*
     * Arbitrate for the semaphore structure.
     * TODO: SMP-aware versions of this code likely need to use spinlocks here
     */
    __sem_global_lock();

    /* AxRT: how the tools see this lock (exec_sanitizer.h) */
    shared = (owner == NULL && sigSem->ss_Owner != ThisTask);

    /* Increment the queue count */
    sigSem->ss_QueueCount++;

    if (sigSem->ss_QueueCount == 0)
    {
        /* The semaphore wasn't owned. We can now own it */
        sigSem->ss_Owner = owner;
        sigSem->ss_NestCount++;
    }
    else if ((sigSem->ss_Owner == ThisTask) || (sigSem->ss_Owner == owner))
    {
        /* The semaphore was owned by this task, or is shared, just increase the nest count */
        sigSem->ss_NestCount++;
    }
    else
    {
        /* We can't get ownership, just return it. */
        sigSem->ss_QueueCount--;
        retval = FALSE;
    }

    /* All done. */
    outermost = !(sigSem->ss_Owner == ThisTask && sigSem->ss_NestCount > 1);
    __sem_global_unlock();
    axrt_san_sem_pre_lock(sigSem, shared, TRUE);
    axrt_san_sem_post_lock(sigSem, shared, TRUE, !retval, outermost);

    return retval;
}

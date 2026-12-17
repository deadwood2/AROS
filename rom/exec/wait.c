/*
    Copyright (C) 1995-2017, The AROS Development Team. All rights reserved.

    Desc: Wait for some signal.
*/

#define DEBUG 0
#include <aros/debug.h>

#include <exec/execbase.h>
#include <aros/libcall.h>
#include <proto/exec.h>

#include "exec_intern.h"
#if defined(__AROSEXEC_SMP__)
#include "etask.h"
#include "exec_util.h"
#endif

#include <aros/atomic.h>
#include "exec_locks.h"

/*****************************************************************************

    NAME */

        AROS_LH1(ULONG, Wait,

/*  SYNOPSIS */
        AROS_LHA(ULONG, signalSet, D0),

/*  LOCATION */
        struct ExecBase *, SysBase, 53, Exec)

/*  FUNCTION
        Wait until some signals are sent to the current task. If any signal
        of the specified set is already set when entering this function it
        returns immediately. Since almost any event in the OS can send a
        signal to your task if you specify it to do so signals are a very
        powerful mechanism.

    INPUTS
        signalSet - The set of signals to wait for.

    RESULT
        The set of active signals.

    NOTES
        Naturally it's not allowed to wait in supervisor mode.

        Calling Wait() breaks an active Disable() or Forbid().

    EXAMPLE

    BUGS

    SEE ALSO
        Signal(), SetSignal(), AllocSignal(), FreeSignal()

    INTERNALS

    HISTORY

******************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct Task *thisTask = GET_THIS_TASK;
    ULONG rcvd;

    D(bug("[Exec] Wait(%08lX)\n", signalSet);)
    struct IntETask *etask = GetIntETask(thisTask);
    /* Only tasks started by NewAddTask() are kept on TaskRunning */
    BOOL tracked = etask->iet_Running;
    /* Wait() breaks Forbid(): the lock is dropped only if we really block */
    BOOL suspended = FALSE;
    LONG forbidnest = -1;
    pthread_mutex_lock(&etask->iet_SignalMutex);

    /* If at least one of the signals is already set do not wait. */
    while (!(thisTask->tc_SigRecvd & signalSet))
    {
        /* Set the wait signal mask */
        thisTask->tc_SigWait = signalSet;

        D(bug("[Exec] Wait: Moving '%s' @ 0x%p to Task Wait queue\n", thisTask->tc_Node.ln_Name, thisTask);)
        D(bug("[Exec] Wait: Task state = %08x\n", thisTask->tc_State);)

        /*
            Clear TDNestCnt (because Switch() will not care about it),
            but memorize it first. IDNestCnt is handled by Switch().
            */
        thisTask->tc_TDNestCnt = TDNESTCOUNT_GET;
        D(bug("[Exec] Wait: Task TDNestCount = %d\n", thisTask->tc_TDNestCnt);)
        TDNESTCOUNT_SET(-1);

        if (tracked)
            Exec_RunningRemove(thisTask, SysBase);
        thisTask->tc_State = TS_WAIT;

        EXEC_LOCK_LIST_WRITE(&SysBase->TaskWait);
        Enqueue(&SysBase->TaskWait, &thisTask->tc_Node);
        EXEC_UNLOCK_LIST(&SysBase->TaskWait);

        /*
            pthread_cond_wait() can return without a Signal(). Only Signal()
            moves us off TaskWait (under iet_SignalMutex, which we hold
            again here), so keep waiting while we are still TS_WAIT;
            removing the node here would unlink it from TaskWait under the
            TaskReady lock.
        */
        if (!suspended)
        {
            forbidnest = __axrt_forbid_suspend();
            suspended = TRUE;
        }
        do
            pthread_cond_wait(&etask->iet_SignalCond, &etask->iet_SignalMutex);
        while (thisTask->tc_State == TS_WAIT);

        /* Signal moved us to TS_READY, now moving to TS_RUN */
        EXEC_LOCK_LIST_WRITE(&SysBase->TaskReady);
        Remove(&thisTask->tc_Node);
        EXEC_UNLOCK_LIST(&SysBase->TaskReady);
        thisTask->tc_State = TS_RUN;
        if (tracked)
            Exec_RunningAdd(thisTask, SysBase);

        /*
            OK. Somebody awakened us. This means that either the
            signals are there or it's just a finished task exception.
            Test again to be sure (see above).
        */
        D(bug("[Exec] Wait: Awoken...\n");)

        /* Restore TDNestCnt. */
        TDNESTCOUNT_SET(thisTask->tc_TDNestCnt);
    }
    /* Get active signals. */
    rcvd = (thisTask->tc_SigRecvd & signalSet);

    /* And clear them. */
#if defined(__AROSEXEC_SMP__)
    __AROS_ATOMIC_AND_L(thisTask->tc_SigRecvd, ~signalSet);
#else
    thisTask->tc_SigRecvd &= ~signalSet;
#endif
    pthread_mutex_unlock(&etask->iet_SignalMutex);

    /* Forbid() again, outside iet_SignalMutex (lock order: Forbid lock first) */
    if (suspended)
        __axrt_forbid_resume(forbidnest);

    /* All done. */
    return rcvd;

    AROS_LIBFUNC_EXIT
}


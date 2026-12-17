/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: AxRT: task priorities as nice values of the task threads.
*/

/*
 * A task with ln_Pri below 0 runs its thread at a nice value higher than
 * the one the process started with, one step per priority level, at most
 * 19. Priority 0 and above keep the start value: an ordinary Linux user can
 * not go below it. Coming back from a higher nice value also needs
 * RLIMIT_NICE (the kernel checks every decrease against it), so the mapping
 * is on only when that limit lets a thread return to the start value, if
 * need be after raising the soft limit to the hard one, or for root when a
 * trial shows it may (CAP_SYS_NICE, which a container may not grant).
 * Otherwise a priority set back to 0 would leave the thread lowered for
 * good. Without the mapping ln_Pri still orders the waiters of the Forbid()
 * lock (exec_locks.c).
 */
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <exec/tasks.h>
#include <proto/exec.h>
#include "etask.h"
#include "exec_intern.h"
#include "exec_util.h"

static int hostpri_state;   /* 0: not checked yet, 1: on, -1: off */
static int hostpri_base;    /* nice value of the process at start */

/* In a thread of its own (it inherits the nice value): can it come back? */
static void *hostpri_try(void *arg)
{
    int base = *(int *)arg;
    pid_t tid = (pid_t)syscall(SYS_gettid);

    if (setpriority(PRIO_PROCESS, tid, base + 1) != 0)
        return NULL;
    return setpriority(PRIO_PROCESS, tid, base) == 0 ? (void *)1 : NULL;
}

static BOOL hostpri_enabled(void)
{
    int state = __atomic_load_n(&hostpri_state, __ATOMIC_ACQUIRE);

    if (state == 0)
    {
        /* The first call comes from the bootstrap thread (exec init) */
        struct rlimit rl;
        int base = getpriority(PRIO_PROCESS, 0);
        rlim_t need = 20 - base;

        state = -1;
        if (geteuid() == 0)
        {
            pthread_t t;
            void *ok = NULL;

            if (base < 19 && pthread_create(&t, NULL, hostpri_try, &base) == 0)
                pthread_join(t, &ok);
            if (ok)
                state = 1;
        }
        else if (getrlimit(RLIMIT_NICE, &rl) == 0)
        {
            if (rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur < need &&
                (rl.rlim_max == RLIM_INFINITY || rl.rlim_max >= need))
            {
                rl.rlim_cur = need;
                if (setrlimit(RLIMIT_NICE, &rl) != 0)
                    getrlimit(RLIMIT_NICE, &rl);
            }
            if (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur >= need)
                state = 1;
        }
        hostpri_base = base;
        __atomic_store_n(&hostpri_state, state, __ATOMIC_RELEASE);
    }
    return state > 0;
}

/* Called with iet_SignalMutex held, so the last ln_Pri wins */
static void hostpri_apply(struct IntETask *et, LONG pri)
{
    int nice;

    if (!et->iet_Tid || !hostpri_enabled())
        return;
    nice = hostpri_base + (pri < 0 ? (pri < -19 ? 19 : -pri) : 0);
    if (nice > 19)
        nice = 19;
    setpriority(PRIO_PROCESS, et->iet_Tid, nice);
}

/* The calling thread now runs task: note its thread id, apply ln_Pri */
void Exec_BindThread(struct Task *task)
{
    struct IntETask *et = GetIntETask(task);

    if (!et)
        return;
    pthread_mutex_lock(&et->iet_SignalMutex);
    et->iet_Tid = (LONG)syscall(SYS_gettid);
    hostpri_apply(et, task->tc_Node.ln_Pri);
    pthread_mutex_unlock(&et->iet_SignalMutex);
}

/* SetTaskPri() changed ln_Pri */
void Exec_TaskPriChanged(struct Task *task)
{
    struct IntETask *et = GetIntETask(task);

    if (!et)
        return;
    pthread_mutex_lock(&et->iet_SignalMutex);
    hostpri_apply(et, task->tc_Node.ln_Pri);
    pthread_mutex_unlock(&et->iet_SignalMutex);
}

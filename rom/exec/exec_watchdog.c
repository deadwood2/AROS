/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: AxRT: the exec part of the start watchdog.
*/

/*
 * libaxrt (rt_startup.c) reports a program that has not reached its own
 * code AXRT_START_WATCHDOG milliseconds after it started. This part adds
 * what only exec knows: the resident module InitCode() is starting, the
 * holder of the Forbid() lock and its queue, and the tasks on the task lists
 * with the signals they wait for and the semaphore they wait to obtain.
 *
 * A stuck task may hold any lock, so nothing here waits for one: the
 * Forbid() state comes from __axrt_forbid_state(), and a task list is read
 * only when its spinlock comes free within a short spin. The report names a
 * list it could not read. Tasks are copied while their list is locked (a
 * task cannot leave it then) and printed after the lock is released; the
 * holder of the Forbid() lock and the owner of a semaphore get their names
 * from these copies. Only a task on TaskWait is still inside Wait(), so only
 * there is the semaphore it waits for certain to exist.
 */
#include <exec/resident.h>
#include <exec/semaphores.h>
#include <proto/exec.h>
#include <stdio.h>
#include <time.h>

#include "etask.h"
#include "exec_intern.h"
#include "exec_util.h"

typedef void axrt_out_fn(const char *line);
typedef void axrt_where_fn(char *buf, int size, const void *addr);

#define WATCHDOG_TASKS 128

struct watchdog_task
{
    struct AxrtTaskId id;
    BYTE pri;
    UBYTE state;
    ULONG sigwait, sigrecvd;
    struct SignalSemaphore *sem;    /* it waits to obtain; NULL: none */
    struct Task *sem_owner;
    WORD sem_nest;
};

static struct Resident *watchdog_resident;
static UQUAD watchdog_resident_ms;
/* The report runs once, in the watchdog thread; the copies stay off its stack */
static struct watchdog_task watchdog_tasks[WATCHDOG_TASKS];
static struct AxrtForbidState watchdog_forbid;
static char watchdog_line[512];

static UQUAD watchdog_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (UQUAD)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* InitCode(): res is being initialised, NULL once InitResident() returned */
void Exec_WatchdogResident(struct Resident *res)
{
    if (res)
        __atomic_store_n(&watchdog_resident_ms, watchdog_now_ms(), __ATOMIC_RELAXED);
    __atomic_store_n(&watchdog_resident, res, __ATOMIC_RELEASE);
}

/* Names go to logs as ASCII: other bytes (Latin-1 in some task names) as ? */
static void watchdog_copy(char *to, int size, const char *from)
{
    int i = 0;

    if (from)
        for (; i < size - 1 && from[i]; i++)
            to[i] = (from[i] >= 0x20 && from[i] < 0x7f) ? from[i] : '?';
    to[i] = 0;
}

/* The caller keeps task from going away; tid 0: the one exec knows */
void Exec_WatchdogTaskId(struct AxrtTaskId *id, struct Task *task, LONG tid)
{
    struct IntETask *et = task ? GetIntETask(task) : NULL;

    id->task = task;
    id->tid = tid ? tid : (et ? et->iet_Tid : 0);
    watchdog_copy(id->name, sizeof(id->name), task ? task->tc_Node.ln_Name : NULL);
}

/* '"name" (thread 123)', 'thread 123 (no task)' and the like */
static const char *watchdog_who(char *buf, int size, const struct AxrtTaskId *id)
{
    if (id->task)
        snprintf(buf, size, "\"%s\" (thread %ld)", id->name, (long)id->tid);
    else
        snprintf(buf, size, "thread %ld (no task)", (long)id->tid);
    return buf;
}

/* addr as module+offset when it lies in a loaded file, else as a number */
static const char *watchdog_where(char *buf, int size, const void *addr, axrt_where_fn *where)
{
    buf[0] = 0;
    if (addr && where)
        where(buf, size, addr);
    if (!buf[0])
        snprintf(buf, size, "%p", addr);
    return buf;
}

/* A task named by the copies of the task lists; one on no list (the
   bootstrap task, a task in RemTask()) by its address only */
static const char *watchdog_named(char *buf, int size, APTR task, LONG tid, int ntasks)
{
    int i;

    for (i = 0; task && i < ntasks; i++)
        if (watchdog_tasks[i].id.task == task)
            return watchdog_who(buf, size, &watchdog_tasks[i].id);
    if (!task)
        snprintf(buf, size, "thread %ld (no task)", (long)tid);
    else if (tid)
        snprintf(buf, size, "task %p (thread %ld), on no task list", task, (long)tid);
    else
        snprintf(buf, size, "task %p, on no task list", task);
    return buf;
}

static const char *watchdog_state(UBYTE state)
{
    static const char *const names[] =
    {
        "invalid", "added", "running", "ready", "waiting", "in exception",
        "removed", "tombstoned", "spinning"
    };

    return state < sizeof(names) / sizeof(names[0]) ? names[state] : "?";
}

static void watchdog_forbid_report(int ntasks, axrt_out_fn *out, axrt_where_fn *where)
{
    char who[96], at[160], up[160];
    ULONG i;

    if (!__axrt_forbid_state(&watchdog_forbid))
    {
        out("exec: Forbid(): state not read, its queue lock stays busy");
        return;
    }
    if (!watchdog_forbid.held)
    {
        out("exec: Forbid(): free");
        return;
    }
    snprintf(watchdog_line, sizeof(watchdog_line),
             "exec: Forbid(): held by %s, called from %s, above that %s",
             watchdog_named(who, sizeof(who), watchdog_forbid.holder.task, watchdog_forbid.holder.tid, ntasks),
             watchdog_where(at, sizeof(at), watchdog_forbid.caller, where),
             watchdog_where(up, sizeof(up), watchdog_forbid.caller_up, where));
    out(watchdog_line);
    for (i = 0; i < watchdog_forbid.waiters && i < AXRT_FORBID_WAITERS; i++)
    {
        snprintf(watchdog_line, sizeof(watchdog_line), "exec: Forbid(): waiting: %s",
                 watchdog_who(who, sizeof(who), &watchdog_forbid.waiter[i]));
        out(watchdog_line);
    }
    if (watchdog_forbid.waiters > AXRT_FORBID_WAITERS)
    {
        snprintf(watchdog_line, sizeof(watchdog_line), "exec: Forbid(): and %lu more waiting",
                 (unsigned long)(watchdog_forbid.waiters - AXRT_FORBID_WAITERS));
        out(watchdog_line);
    }
}

/* Copies the tasks of list from *n on; FALSE when its lock stays busy */
static BOOL watchdog_copy_list(struct List *list, spinlock_t *lock, BOOL waiting, int *n, ULONG *more)
{
    struct Task *t;

    if (!Exec_SpinTryRead(lock))
        return FALSE;
    ForeachNode(list, t)
    {
        struct watchdog_task *w;
        struct IntETask *et = GetIntETask(t);

        if (*n == WATCHDOG_TASKS)
        {
            (*more)++;
            continue;
        }
        w = &watchdog_tasks[*n];
        Exec_WatchdogTaskId(&w->id, t, 0);
        w->pri = t->tc_Node.ln_Pri;
        w->state = t->tc_State;
        w->sigwait = t->tc_SigWait;
        w->sigrecvd = t->tc_SigRecvd;
        w->sem = (waiting && et) ? __atomic_load_n(&et->iet_WaitSem, __ATOMIC_RELAXED) : NULL;
        w->sem_owner = w->sem ? w->sem->ss_Owner : NULL;
        w->sem_nest = w->sem ? w->sem->ss_NestCount : 0;
        (*n)++;
    }
    __spinlock_unlock(lock, NULL);
    return TRUE;
}

static void watchdog_task_line(const struct watchdog_task *w, int ntasks, axrt_where_fn *where)
{
    char who[80], sem[160], owner[96];
    int len;

    len = snprintf(watchdog_line, sizeof(watchdog_line), "  %s priority %d %s",
                   watchdog_who(who, sizeof(who), &w->id), w->pri, watchdog_state(w->state));
    if (len >= (int)sizeof(watchdog_line))
        len = sizeof(watchdog_line) - 1;
    if (w->sem)
    {
        if (w->sem_owner)
            watchdog_named(owner, sizeof(owner), w->sem_owner, 0, ntasks);
        else
            snprintf(owner, sizeof(owner), "%s", w->sem_nest ? "shared owners" : "nobody");
        snprintf(watchdog_line + len, sizeof(watchdog_line) - len,
                 ", for semaphore %s held by %s",
                 watchdog_where(sem, sizeof(sem), w->sem, where), owner);
    }
    else if (w->state == TS_WAIT)
        snprintf(watchdog_line + len, sizeof(watchdog_line) - len,
                 ", for signals 0x%08lx (received 0x%08lx)",
                 (unsigned long)w->sigwait, (unsigned long)w->sigrecvd);
}

/*
 * Called by libaxrt with lines it prints (out) and a function naming the
 * module of an address (where). booting: the bootstrap thread has not ended,
 * so the resident InitCode() started last is the one it is in.
 */
__attribute__((visibility("default"))) void __axrt_exec_report(struct ExecBase *SysBase, int booting,
                                                               axrt_out_fn *out, axrt_where_fn *where)
{
    static const char *const list_names[] = { "running", "ready", "waiting" };
    struct List *lists[3] =
    {
        &PrivExecBase(SysBase)->TaskRunning, &SysBase->TaskReady, &SysBase->TaskWait
    };
    spinlock_t *locks[3] =
    {
        &PrivExecBase(SysBase)->TaskRunningSpinLock,
        &PrivExecBase(SysBase)->TaskReadySpinLock,
        &PrivExecBase(SysBase)->TaskWaitSpinLock
    };
    int first[4], n = 0, l, i;
    BOOL read[3];
    ULONG more = 0;

    /* Between two residents the bootstrap loads modules; libaxrt names them */
    if (booting)
    {
        struct Resident *res = __atomic_load_n(&watchdog_resident, __ATOMIC_ACQUIRE);

        if (res)
        {
            /* exec has no floating point (general registers only) */
            UQUAD ms = watchdog_now_ms() - __atomic_load_n(&watchdog_resident_ms, __ATOMIC_RELAXED);

            snprintf(watchdog_line, sizeof(watchdog_line),
                     "exec: InitCode(): in %s (priority %d) for %llu.%llu s", res->rt_Name ? (const char *)res->rt_Name : "?",
                     res->rt_Pri, (unsigned long long)(ms / 1000), (unsigned long long)(ms % 1000 / 100));
            out(watchdog_line);
        }
    }

    for (l = 0; l < 3; l++)
    {
        first[l] = n;
        read[l] = watchdog_copy_list(lists[l], locks[l], l == 2, &n, &more);
    }
    first[3] = n;

    watchdog_forbid_report(n, out, where);
    for (l = 0; l < 3; l++)
    {
        if (!read[l])
            snprintf(watchdog_line, sizeof(watchdog_line), "exec: %s tasks: not read, the list stays locked",
                     list_names[l]);
        else
            snprintf(watchdog_line, sizeof(watchdog_line), "exec: %s tasks: %d", list_names[l],
                     first[l + 1] - first[l]);
        out(watchdog_line);
        for (i = first[l]; i < first[l + 1]; i++)
        {
            watchdog_task_line(&watchdog_tasks[i], n, where);
            out(watchdog_line);
        }
    }
    if (more)
    {
        snprintf(watchdog_line, sizeof(watchdog_line), "exec: %lu more tasks not listed", (unsigned long)more);
        out(watchdog_line);
    }
}

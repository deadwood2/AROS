#ifndef _EXEC_UTIL_H
#define _EXEC_UTIL_H

/*
    Copyright © 1995-2017, The AROS Development Team. All rights reserved.
    $Id$

    Desc: Utility functions for exec.
    Lang: english
*/

#include <aros/config.h>

#include <aros/asmcall.h>
#include <exec/types.h>
#include <utility/tagitem.h>
#include <proto/arossupport.h>

#include <stdarg.h>

#include "exec_intern.h"

/* PC and FP registers for various CPUs */
#ifdef __i386__
#define PC eip
#define FP ebp
#endif

#ifdef __x86_64__
#define PC rip
#define FP rbp
#endif

#ifdef __mc68000__
#define PC pc
#ifdef CONFIG_GCC_FP_A6
#define FP a[6]
#else
#define FP a[5]
#define CALLER_FRAME NULL
#endif
#endif

#ifdef __powerpc__
#define PC ip
#define FP gpr[1]
#endif

#ifdef __arm__
#define PC pc
#define FP r[11]
#define CALLER_FRAME NULL
#endif

#ifdef __riscv
#define PC pc
#define FP x[4]
#define CALLER_FRAME NULL
#endif


#ifndef PC
#error unsupported CPU type
#endif

/* Newer gcc gives an error for calling __builtin_frame_address with non 0 arg */
/* FIXME: Find a way to get caller's frame, until then it's disabled for now */
#if __GNUC__ > 4 || (__GNUC__ == 4 && (__GNUC_MINOR__ > 6 ))
#define CALLER_FRAME NULL
#endif

#ifndef CALLER_FRAME
#define CALLER_FRAME __builtin_frame_address(1)
#endif

#ifndef EXEC_TASKS_H
struct Task;
#endif
#ifndef EXEC_LISTS_H
struct List;
#endif
#ifndef ETASK_H
struct IntETask;
#endif

struct TraceLocation
{
    const char *function;
    APTR	caller;
    APTR	stack;
};

#define CURRENT_LOCATION(name) {name, __builtin_return_address(0), CALLER_FRAME}

/*
    Prototypes
*/
BOOL PrepareContext(struct Task *task, APTR entryPoint, APTR fallBack,
                    const struct TagItem *tagList, struct ExecBase *SysBase);

BOOL Exec_InitETask(struct Task *task, struct Task *parent, struct ExecBase *SysBase);
void Exec_CleanupETask(struct Task *task, struct ExecBase *SysBase);
void Exec_ExpungeETask(struct ETask *et, struct ExecBase *SysBase);
BOOL Exec_ExpandTS(struct Task *task, struct ExecBase *SysBase);
struct ETask *Exec_FindChild(ULONG id, struct ExecBase *SysBase);
struct IntETask *FindETask(struct List *, ULONG id, struct ExecBase *SysBase);

BOOL Exec_CheckTask(struct Task *task, struct ExecBase *SysBase);

STRPTR Alert_AddString(STRPTR dest, CONST_STRPTR src);
STRPTR Alert_GetTitle(ULONG alertNum);
STRPTR Alert_GetString(ULONG alertnum, STRPTR buf);
STRPTR FormatAlert(char *buffer, ULONG alertNum, struct Task *task, APTR location, UBYTE type, struct ExecBase *SysBase);
STRPTR FormatTask(STRPTR buffer, const char *text, struct Task *, struct ExecBase *SysBase);
STRPTR FormatLocation(STRPTR buf, const char *text, APTR location, struct ExecBase *SysBase);

void FormatAlertExtra(char *buffer, APTR stack, UBYTE type, APTR data, struct ExecBase *SysBase);
char *FormatCPUContext(char *buffer, struct ExceptionContext *ctx, struct ExecBase *SysBase);
APTR UnwindFrame(APTR fp, APTR *caller);

void Exec_ExtAlert(ULONG alertNum, APTR location, APTR stack, UBYTE type, APTR data, struct ExecBase *SysBase);
ULONG Exec_UserAlert(ULONG alertNum, struct ExecBase *SysBase);
void Exec_SystemAlert(ULONG alertNum, APTR location, APTR stack, UBYTE type, APTR data, struct ExecBase *SysBase);
void Exec_DoResetCallbacks(struct IntExecBase *SysBase, UBYTE action);

APTR InternalRawDoFmt(CONST_STRPTR FormatString, APTR DataStream, VOID_FUNC PutChProc,
		      APTR PutChData, va_list VaListStream);

IPTR *InternalFindResident(const UBYTE *name, IPTR *list);

void FastPutMsg(struct MsgPort *port, struct Message *message, struct ExecBase *SysBase);
void InternalPutMsg(struct MsgPort *port, struct Message *message, struct ExecBase *SysBase);
void InternalPutMsgType(struct MsgPort *port, struct Message *message, UBYTE type, struct ExecBase *SysBase);
void Exec_RunningAdd(struct Task *task, struct ExecBase *SysBase);
/* AxRT: task priority as the nice value of its thread (exec_hostpri.c) */
void Exec_BindThread(struct Task *task);
void Exec_TaskPriChanged(struct Task *task);
void Exec_RunningRemove(struct Task *task, struct ExecBase *SysBase);
/* AxRT: once a message is on its port the owner may run on, consume it, end
   and free its ETask while the sender is still in Signal(). A sender pins
   the task before the message becomes visible and unpins it after the
   signal; RemTask() waits for the pins before the ETask goes. */
void Exec_PinTask(struct Task *task);
void Exec_UnpinTask(struct Task *task);
void Exec_WaitTaskUnpinned(struct Task *task);
/* Global Forbid() lock, exec_locks.c */
/* Frame of the LVO stub that called the current library function, for the
   Forbid() diagnostics. The stub does push %rbp; mov %rsp,%rbp; call, so with
   frame pointers (always on for runtimelinux, see configure.in) the frame
   above ours is the stub's; its second word is the return address into the
   caller. */
#define AXRT_LVO_FRAME() (*(void **)__builtin_frame_address(0))
void __axrt_forbid_enter(APTR stubframe);
void __axrt_forbid_leave(APTR stubframe);
LONG __axrt_forbid_suspend(void);
void __axrt_forbid_resume(LONG nest);
LONG __axrt_forbid_level(void);

/* AxRT: the start watchdog of libaxrt (rt_startup.c), exec_watchdog.c. A
   task as the report names it: name and Linux thread id copied while the
   task cannot go away. */
struct Resident;
struct AxrtTaskId
{
    APTR task;
    LONG tid;               /* 0: not known */
    char name[40];
};
#define AXRT_FORBID_WAITERS 16
struct AxrtForbidState
{
    BOOL held;
    struct AxrtTaskId holder;   /* task and tid only, see __axrt_forbid_state() */
    APTR caller, caller_up; /* the outermost Forbid() of the holder */
    ULONG waiters;          /* tasks queued for the lock, the first ones below */
    struct AxrtTaskId waiter[AXRT_FORBID_WAITERS];
};
void Exec_WatchdogResident(struct Resident *res);
void Exec_WatchdogTaskId(struct AxrtTaskId *id, struct Task *task, LONG tid);
BOOL Exec_SpinTryRead(spinlock_t *lock);
BOOL __axrt_forbid_state(struct AxrtForbidState *st);

LONG AllocTaskSignal(struct Task *ThisTask, LONG signalNum, struct ExecBase *SysBase);

static inline void InitMsgPort(struct MsgPort *ret)
{
    /* Set port to type 'signalling' */
    ret->mp_Flags = PA_SIGNAL;
    /* Set port to type MsgPort */
    ret->mp_Node.ln_Type = NT_MSGPORT;
#if defined(__AROSEXEC_SMP__)
    EXEC_SPINLOCK_INIT((spinlock_t *)&ret->mp_Private);
#endif
    /* Clear the list of messages */
    NEWLIST(&ret->mp_MsgList);
}

/* Pseudo-functions, including SysBase for nicer calling */
#define FindChild(i)	    Exec_FindChild(i,SysBase)
#define FindETask(l,i)	    Exec_FindETask(l,i,SysBase)
#define InitETask(t,p)	    Exec_InitETask(t,p,SysBase)
#define CleanupETask(t)     Exec_CleanupETask(t,SysBase)
#define ExpungeETask(e)	    Exec_ExpungeETask(e,SysBase)

#endif /* _EXEC_UTIL_H */

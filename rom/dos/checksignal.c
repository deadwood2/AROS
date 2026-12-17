/*
    Copyright (C) 1995-2007, The AROS Development Team. All rights reserved.

    Desc: Checks for signals in a mask.
*/
#include <exec/tasks.h>
#include <proto/exec.h>
#include "dos_intern.h"

/*****************************************************************************

    NAME */
#include <proto/dos.h>

        AROS_LH1(LONG, CheckSignal,

/*  SYNOPSIS */
        AROS_LHA(LONG, mask, D1),

/*  LOCATION */
        struct DosLibrary *, DOSBase, 132, Dos)

/*  FUNCTION
        Checks the current task to see if any of the signals specified in
        the mask have been set. The mask of all signals which were set is
        returned. The signals specified in the mask will be cleared.

    INPUTS
        mask - The signal mask to check.

    RESULT
        The mask of all signals which were set.

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    LONG rcvd;

    /*
     * Get the active signals in mask and clear them. AxRT: Signal() sets
     * bits from other threads at the same time, under the task's signal
     * mutex; Disable() does not keep them out, and a plain read-modify-write
     * here could drop a signal outside mask. SetSignal() does it under that
     * mutex.
     */
    rcvd = SetSignal(0, mask) & mask;

    return rcvd;

    AROS_LIBFUNC_EXIT
} /* CheckSignal */

/*
    Copyright (C) 1995-2013, The AROS Development Team. All rights reserved.

    Desc: Free memory allocated by AllocPooled().
*/

#include <aros/libcall.h>
#include <exec/memory.h>
#include <exec/memheaderext.h>
#include <proto/exec.h>

#include "exec_intern.h"
#include "exec_util.h"
#include "memory.h"

/*****************************************************************************

    NAME */

        AROS_LH3(void,FreePooled,

/*  SYNOPSIS */
        AROS_LHA(APTR, poolHeader,A0),
        AROS_LHA(APTR, memory,    A1),
        AROS_LHA(IPTR, memSize,   D0),

/* LOCATION */
        struct ExecBase *, SysBase, 119, Exec)

/*  FUNCTION
        Free memory that was allocated out of a private memory pool by
        AllocPooled().

    INPUTS
        poolHeader - Handle of the memory pool
        memory       - Pointer to the memory
        memSize    - Size of the memory chunk

    RESULT

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO
        CreatePool(), DeletePool(), AllocPooled()

    INTERNALS

******************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct Pool *pool = &((struct ProtectedPool *)poolHeader)->pool;
    struct PoolBlock *block;

    /* If there is nothing to free do nothing. */
    if(!memSize || !memory)
        return;

    /* Take the block out of the pool's list (see AllocPooled()) */
    block = (struct PoolBlock *)memory - 1;
    EXEC_SPINLOCK_LOCK(&pool->BlockLock, NULL, SPINLOCK_MODE_WRITE);
    REMOVE((struct Node *)&block->Node);
    EXEC_SPINLOCK_UNLOCK(&pool->BlockLock);
    nommu_FreeMem(block, block->Size + sizeof(struct PoolBlock), NULL, SysBase);

    AROS_LIBFUNC_EXIT
} /* FreePooled */

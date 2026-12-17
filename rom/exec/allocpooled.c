/*
    Copyright (C) 1995-2013, The AROS Development Team. All rights reserved.

    Desc: Allocate memory in a pool.
*/

#include <aros/libcall.h>

#include "exec_intern.h"
#include "exec_util.h"
#include "memory.h"

#include "exec_debug.h"
#ifndef DEBUG_AllocPooled
#   define DEBUG_AllocPooled 0
#endif
#undef DEBUG
#if DEBUG_AllocPooled
#   define DEBUG 1
#endif
#include <aros/debug.h>
#undef kprintf



/*****************************************************************************

    NAME */
#include <exec/memory.h>
#include <exec/memheaderext.h>
#include <proto/exec.h>

        AROS_LH2(APTR, AllocPooled,

/*  SYNOPSIS */
        AROS_LHA(APTR,  poolHeader, A0),
        AROS_LHA(IPTR,  memSize,    D0),

/*  LOCATION */
        struct ExecBase *, SysBase, 118, Exec)

/*  FUNCTION
        Allocate memory out of a private memory pool. The memory must be
        freed with FreePooled(), or by deallocating the entire pool with
        DeletePool().

    INPUTS
        poolHeader - Handle of the memory pool
        memSize    - Number of bytes you want to get

    RESULT
        A pointer to the number of bytes you wanted or NULL if the memory
        couldn't be allocated

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO
        CreatePool(), DeletePool(), FreePooled()

    INTERNALS

******************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct Pool *pool = &((struct ProtectedPool *)poolHeader)->pool;
    struct PoolBlock *block;

    /* 0-sized allocation results in returning NULL (API guarantee) */
    if(!memSize)
        return NULL;

    /* A block of its own, linked into the pool so that DeletePool() frees it */
    block = nommu_AllocMem(memSize + sizeof(struct PoolBlock), pool->Requirements, NULL, SysBase);
    if (!block)
        return NULL;
    block->Size = memSize;
    EXEC_SPINLOCK_LOCK(&pool->BlockLock, NULL, SPINLOCK_MODE_WRITE);
    ADDTAIL((struct List *)&pool->BlockList, (struct Node *)&block->Node);
    EXEC_SPINLOCK_UNLOCK(&pool->BlockLock);

    return block + 1;

    AROS_LIBFUNC_EXIT
    
} /* AllocPooled */


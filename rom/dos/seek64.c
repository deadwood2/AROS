/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: Change the current read/write position in a file, 64-bit.
*/
#include <proto/exec.h>
#include "dos_intern.h"

/*****************************************************************************

    NAME */
#include <proto/dos.h>

        AROS_LH3(QUAD, Seek64,

/*  SYNOPSIS */
        AROS_LHA(BPTR, file,     D1),
        AROS_LHA(QUAD, position, D2),
        AROS_LHA(LONG, mode,     D3),

/*  LOCATION */
        struct DosLibrary *, DOSBase, 178, Dos)

/*  FUNCTION
        Like Seek(), with 64-bit positions, so files larger than 2 GiB can
        be positioned anywhere.

    INPUTS
        file     - filehandle
        position - relative offset in bytes (positive, negative or 0).
        mode     - Where to count from. Either OFFSET_BEGINNING,
                   OFFSET_CURRENT or OFFSET_END.

    RESULT
        Absolute position in bytes before the call or -1 if an error
        happened. IoErr() gives additional information in that case.

    NOTES
        The file system has to support ACTION_GET_FILE_POSITION64 and
        ACTION_CHANGE_FILE_POSITION64 (AmigaOS 4 packets).

    SEE ALSO
        Seek(), SetFileSize64()

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct FileHandle *fh = (struct FileHandle *)BADDR(file);
    QUAD offset = 0, old;
    SIPTR err = 0;

    if (fh == NULL) {
        SetIoErr(ERROR_INVALID_LOCK);
        return -1;
    }

    /* Same buffer handling as Seek() */
    if (fh->fh_Flags & FHF_WRITE)
        InternalFlush(fh, DOSBase);
    else
    {
        if (fh->fh_Pos < fh->fh_End && mode == OFFSET_CURRENT)
            offset = (QUAD)(fh->fh_Pos - fh->fh_End);
        fh->fh_Pos = fh->fh_End = 0;
    }

    old = dopacket1(DOSBase, &err, fh->fh_Type, ACTION_GET_FILE_POSITION64, fh->fh_Arg1);
    if (old == -1)
    {
        SetIoErr(err);
        return -1;
    }

    /* Append mode: only report the position */
    if (fh->fh_Flags & FHF_APPEND)
        return old;

    if (!dopacket3(DOSBase, &err, fh->fh_Type, ACTION_CHANGE_FILE_POSITION64, fh->fh_Arg1, position + offset, mode))
    {
        SetIoErr(err);
        return -1;
    }

    return old + offset;

    AROS_LIBFUNC_EXIT
} /* Seek64 */

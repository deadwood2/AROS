/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: Change the size of a file, 64-bit.
*/
#include <proto/exec.h>
#include "dos_intern.h"

/*****************************************************************************

    NAME */
#include <proto/dos.h>

        AROS_LH3(QUAD, SetFileSize64,

/*  SYNOPSIS */
        AROS_LHA(BPTR, file,   D1),
        AROS_LHA(QUAD, offset, D2),
        AROS_LHA(LONG, mode,   D3),

/*  LOCATION */
        struct DosLibrary *, DOSBase, 179, Dos)

/*  FUNCTION
        Like SetFileSize(), with 64-bit sizes.

    INPUTS
        file   - filehandle
        offset - relative size
        mode   - OFFSET_BEGINNING, OFFSET_CURRENT or OFFSET_END

    RESULT
        New size of the file or -1 in case of an error. IoErr() gives
        additional information in that case.

    NOTES
        The file system has to support ACTION_CHANGE_FILE_SIZE64 and
        ACTION_GET_FILE_SIZE64 (AmigaOS 4 packets).

    SEE ALSO
        SetFileSize(), Seek64()

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct FileHandle *fh = (struct FileHandle *)BADDR(file);
    SIPTR err = 0;
    QUAD size;

    if (fh == NULL) {
        SetIoErr(ERROR_INVALID_LOCK);
        return -1;
    }

    if (!dopacket3(DOSBase, &err, fh->fh_Type, ACTION_CHANGE_FILE_SIZE64, fh->fh_Arg1, offset, mode))
    {
        SetIoErr(err);
        return -1;
    }

    size = dopacket1(DOSBase, &err, fh->fh_Type, ACTION_GET_FILE_SIZE64, fh->fh_Arg1);
    if (size == -1)
        SetIoErr(err);
    return size;

    AROS_LIBFUNC_EXIT
} /* SetFileSize64 */

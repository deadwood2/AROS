/*
    Copyright (C) 1995-2001, The AROS Development Team. All rights reserved.

    Desc:
*/
#include <exec/types.h>
#include <aros/libcall.h>
#include "intern.h"
#include "utf8compare.h"

/*****************************************************************************

    NAME */
#include <proto/utility.h>

        AROS_LH2(LONG, Stricmp,

/*  SYNOPSIS */
        AROS_LHA(CONST_STRPTR, string1, A0),
        AROS_LHA(CONST_STRPTR, string2, A1),

/*  LOCATION */
        struct UtilityBase *, UtilityBase, 27, Utility)

/*  FUNCTION
        Compares two strings treating lower and upper case characters
        as identical.

    INPUTS
        string1, string2 - The strings to compare.

    RESULT
        <0  if string1 <  string2
        ==0 if string1 == string2
        >0  if string1 >  string2

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

    HISTORY

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    /* AxRT: UTF-8 characters, see utf8compare.c */
    return utf8_compare(string1, string2, -1);

    AROS_LIBFUNC_EXIT
} /* Stricmp */

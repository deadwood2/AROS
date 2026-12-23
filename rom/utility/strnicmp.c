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

        AROS_LH3(LONG, Strnicmp,

/*  SYNOPSIS */
        AROS_LHA(CONST_STRPTR, string1, A0),
        AROS_LHA(CONST_STRPTR, string2, A1),
        AROS_LHA(LONG,   length,  D0),

/*  LOCATION */
        struct UtilityBase *, UtilityBase, 28, Utility)

/*  FUNCTION
        Compares two strings treating lower and upper case characters
        as identical up to a given maximum number of characters.

    INPUTS
        string1, string2 - The strings to compare.
        length           - maximum number of characters to compare.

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

    /* 0 characters are always identical */
    if(length <= 0)
        return 0;

    /* AxRT: UTF-8 characters within length bytes, see utf8compare.c */
    return utf8_compare(string1, string2, length);

    AROS_LIBFUNC_EXIT
} /* Strnicmp */

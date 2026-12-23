/*
    Copyright (C) 2019-2020, The AROS Development Team. All rights reserved.
*/

#define _GNU_SOURCE
#include <dlfcn.h>
#include "internal.h"
#include "libc_funcs.h"

__attribute__((visibility("default"))) FILE * fopen64 (const char * restrict path, const char * restrict mode)
{
    FILE *_return = NULL;
    char lpathname[1024];

    /* A host library constructor (e.g. libselinux) can open a file before
       the runtime has initialized its jump tables or DOS path handling. */
    if (!__libcfuncs.fopen64)
    {
        FILE *(*host_open)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen64");
        return host_open ? host_open(path, mode) : NULL;
    }

    __shims_amiga2host(__func__, path, lpathname);

    _return = __libcfuncs.fopen64(lpathname, mode);

    return _return;
}

__attribute__((visibility("default"))) FILE * fopen (const char * restrict path, const char * restrict mode)
{
    return fopen64(path, mode);
}


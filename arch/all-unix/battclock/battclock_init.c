/*
    Copyright (C) 1995-2014, The AROS Development Team. All rights reserved.
*/

#include <aros/debug.h>
#include <aros/libcall.h>
#include <aros/symbolsets.h>
#include <proto/exec.h>
#include <proto/hostlib.h>

#include <time.h>

#include "battclock_intern.h"

#ifdef HOST_OS_linux
#ifndef HOST_OS_android
#define LIBC_NAME "libc.so.6"
#endif
#endif

#ifdef HOST_OS_darwin
#define LIBC_NAME "libSystem.dylib"
#endif

#ifndef LIBC_NAME
#define LIBC_NAME "libc.so"
#endif

static const char *Symbols[] = {
    "time",
    "localtime",
    NULL
};

APTR BattClockHostLib;
struct BattclockInterface *BattClockSysIFace;

/* auto init */
static int BattClock_Init(struct BattClockBase *BattClockBase)
{
    APTR HostLibBase;
    ULONG r;

    HostLibBase = OpenResource("hostlib.resource");
    D(bug("[battclock] HostLibBase = 0x%08lX\n", HostLibBase));

    if (HostLibBase)
    {
        BattClockHostLib = HostLib_Open(LIBC_NAME, NULL);
        if (BattClockHostLib)
        {
            BattClockSysIFace = (struct BattclockInterface *)HostLib_GetInterface(BattClockHostLib, Symbols, &r);
            D(bug("[battclock] SysIFace = 0x%08lX, unresolved: %u\n", BattClockSysIFace, r));

            if (BattClockSysIFace)
            {
                if (!r)
                    return 1;
                HostLib_DropInterface((APTR)BattClockSysIFace);
            }
            HostLib_Close(BattClockHostLib, NULL);
        }
    }
    return 0;
}

ADD2INITLIB(BattClock_Init, 0)

/*
    Copyright  1995-2010, The AROS Development Team. All rights reserved.

    Desc: Internal data structures for battclock.resource and HIDD
*/

#ifndef BATTCLOCK_INTERN_H
#define BATTCLOCK_INTERN_H

#include <time.h>

#include <exec/libraries.h>

struct BattclockInterface
{
    time_t (*time)(time_t *t);
    struct tm *(*localtime)(const time_t *timep);
};

struct BattClockBase
{
    struct Library bb_LibNode;
};

/*
 * Not in the base: the module's start code is built with the generic
 * rom/battclock/battclock_intern.h and allocates only struct Library, so
 * fields here would lie past the allocated base.
 */
extern APTR BattClockHostLib;
extern struct BattclockInterface *BattClockSysIFace;

#endif //BATTCLOCK_INTERN_H

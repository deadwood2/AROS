/*
    Copyright (C) 1995-2011, The AROS Development Team. All rights reserved.

    Desc: Initialisation for the locale.library.
*/

#include <aros/debug.h>

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <aros/symbolsets.h>
#include <exec/semaphores.h>

#include <proto/exec.h>

#include "locale_intern.h"
#include LC_LIBDEFS_FILE

/* This global variable is needed for LocRawDoFmt */
struct LocaleBase *globallocalebase = NULL;

AROS_MAKE_ALIAS(globallocalebase, LocaleBase);

#if defined(__linux__) && defined(__x86_64__)
/*
 * AxRT runs as a native Linux process, so the host C library is at hand.
 * Its own names are used through asm labels because the AROS headers
 * declare time functions with other types.
 */
struct axrt_host_tm
{
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
    long tm_gmtoff;             /* seconds east of UTC */
    const char *tm_zone;
};
extern long axrt_host_time(long *t) __asm__("time");
extern struct axrt_host_tm *axrt_host_localtime_r(const long *t, struct axrt_host_tm *tm) __asm__("localtime_r");
#endif

/*
 * loc_GMTOffset counts minutes west of GMT. The default locale, which
 * programs get until Locale preferences are loaded, takes the host's
 * current offset, so programs that convert UTC times (xadmaster, for
 * example) show the same local time as the file system. Preferences keep
 * the offset they set, 0 (GMT) included: InitLocale() copies it unchanged.
 */
static LONG DefaultGMTOffset(LONG fallback)
{
#if defined(__linux__) && defined(__x86_64__)
    long now = axrt_host_time(0);
    struct axrt_host_tm tm;

    if (axrt_host_localtime_r(&now, &tm))
        return -(LONG)(tm.tm_gmtoff / 60);
#endif
    return fallback;
}

static int Init(LIBBASETYPEPTR LIBBASE)
{
    /* A few internal functions need to access a global LocaleBase pointer,
       because they're used to patch dos.library functions, and thus don't
       directly get a LocaleBase pointer. Someday, with TLS, this will go away. */
    globallocalebase = (struct LocaleBase *)LIBBASE;

    /* perform static initialisation */
    InitSemaphore(&((struct IntLocaleBase *)LIBBASE)->lb_LocaleLock);
    InitSemaphore(&((struct IntLocaleBase *)LIBBASE)->lb_CatalogLock);

    NEWLIST(&((struct IntLocaleBase *)LIBBASE)->lb_CatalogList);

    if ((IntLB(LIBBASE)->lb_DefaultLocale = AllocMem(sizeof(struct IntLocale), MEMF_CLEAR | MEMF_ANY)) != NULL)
    {
        /* Copy the defaults to our new structure */
        CopyMem(&defLocale, IntLB(LIBBASE)->lb_DefaultLocale, sizeof(struct Locale));
        IntLB(LIBBASE)->lb_DefaultLocale->il_Locale.loc_GMTOffset =
            DefaultGMTOffset(IntLB(LIBBASE)->lb_DefaultLocale->il_Locale.loc_GMTOffset);

        /* Set lb_CurrentLocale *BEFORE* SetLocaleLanguage */
        IntLB(LIBBASE)->lb_CurrentLocale = IntLB(LIBBASE)->lb_DefaultLocale;

        /* Setup the languages - will not fail here. */
        SetLocaleLanguage(IntLB(LIBBASE)->lb_DefaultLocale, (struct LocaleBase *)LIBBASE);

        IntLB(LIBBASE)->lb_DefaultLocale->il_Count = 0;
        InstallPatches();

        return TRUE;
    }

    return FALSE;
}

ADD2INITLIB(Init, 0);

/*
    Copyright (C) 1995-2015, The AROS Development Team. All rights reserved.
*/

#define UNIX2003_SUFFIX
#define INODE64_SUFFIX

#ifdef HOST_LONG_ALIGNED
#pragma pack(4)
#endif

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>

#pragma pack()

#include <aros/debug.h>
#include <aros/symbolsets.h>
#include <dos/dosasl.h>
#include <utility/date.h>
#include <proto/exec.h>
#include <proto/hostlib.h>
#include <proto/oop.h>
#include <proto/utility.h>

#include "emul_intern.h"
#include "emul_unix.h"

#define NO_CASE_SENSITIVITY

#ifdef DEBUG_INTERFACE
#define DUMP_INTERFACE                                  \
{                                                       \
    int i;                                              \
    APTR *iface = (APTR *)emulbase->pdata.SysIFace;     \
                                                        \
    for (i = 0; libcSymbols[i]; i++)                    \
        bug("%s\t\t0x%p\n", libcSymbols[i], iface[i]);  \
}
#else
#define DUMP_INTERFACE
#endif

static const char *libcSymbols[] =
{
    "open" UNIX2003_SUFFIX,
    "close" UNIX2003_SUFFIX,
    "closedir" UNIX2003_SUFFIX,
    "opendir" UNIX2003_SUFFIX,
    "readdir" INODE64_SUFFIX,
    "rewinddir" UNIX2003_SUFFIX,
    "read" UNIX2003_SUFFIX,
    "write" UNIX2003_SUFFIX,
    "lseek",
    "ftruncate",
    "mkdir",
    "rmdir",
    "unlink",
    "link",
    "symlink",
    "readlink",
    "rename",
    "chmod" UNIX2003_SUFFIX,
    "isatty",
    "statfs",
    "utime",
    "localtime",
    "mktime" UNIX2003_SUFFIX,
    "getcwd",
    "getenv",
    "poll" UNIX2003_SUFFIX,
#if defined(HOST_OS_linux) && defined(_STAT_VER)
    "__xstat",
    "__lxstat",
    "__fxstat",
#else
    "stat" INODE64_SUFFIX,
    "lstat" INODE64_SUFFIX,
    "fstat" INODE64_SUFFIX,
#endif
#ifndef HOST_OS_android
    "seekdir" UNIX2003_SUFFIX,
    "telldir" UNIX2003_SUFFIX,
    "getpwent",
    "endpwent",
#endif
#ifdef HOST_OS_linux
    "__errno_location",
#else
#ifdef HOST_OS_android
    "__errno",
#else
    "__error",
#endif
#endif
    NULL
};

/*********************************************************************************************/

static inline struct filehandle *CreateStdHandle(int fd)
{
    struct filehandle *fh;

    fh = AllocMem(sizeof(struct filehandle), MEMF_PUBLIC|MEMF_CLEAR);
    if (fh)
    {
        fh->type = FHD_FILE|FHD_STDIO;
        fh->fd   = (void *)(IPTR)fd;
    }

    return fh;
}

static int host_startup(struct emulbase *emulbase)
{
    ULONG r = 0;

    OOPBase = OpenLibrary("oop.library", 0);
    if (!OOPBase)
        return FALSE;

    UtilityBase = OpenLibrary("utility.library", 0);
    D(bug("[EmulHandler] UtilityBase = %p\n", UtilityBase));
    if (!UtilityBase)
        return FALSE;

    emulbase->pdata.em_UnixIOBase = (struct UnixIOBase *)OpenLibrary("unixio.hidd", 43);
    if (!emulbase->pdata.em_UnixIOBase)
        return FALSE;

    emulbase->pdata.unixio = OOP_NewObject(NULL, CLID_Hidd_UnixIO, NULL);
    if (!emulbase->pdata.unixio)
        return FALSE;

    emulbase->pdata.SysIFace = (struct LibCInterface *)HostLib_GetInterface(emulbase->pdata.em_UnixIOBase->uio_LibcHandle, libcSymbols, &r);
    if (!emulbase->pdata.SysIFace)
    {
        D(bug("[EmulHandler] Unable to get host-side library interface!\n"));
        CloseLibrary(UtilityBase);
        return FALSE;
    }

    D(bug("[EmulHandler] %lu unresolved symbols\n", r));
    DUMP_INTERFACE
    if (r)
    {
        CloseLibrary(UtilityBase);
        return FALSE;
    }

    /* Create handles for emergency console */
    emulbase->eb_stdin  = CreateStdHandle(STDIN_FILENO);
    emulbase->eb_stdout = CreateStdHandle(STDOUT_FILENO);
    emulbase->eb_stderr = CreateStdHandle(STDERR_FILENO);

    return TRUE;
}

ADD2INITLIB(host_startup, 0);

static int host_cleanup(struct emulbase *emulbase)
{
    D(bug("[EmulHandler] Expunge\n"));

    if (emulbase->pdata.SysIFace)
        HostLib_DropInterface((APTR *)emulbase->pdata.SysIFace);

    /* UnixIO v42 object is a singletone, we don't need to dispose it */

    CloseLibrary(OOPBase);
    CloseLibrary(&emulbase->pdata.em_UnixIOBase->uio_Library);
    CloseLibrary(UtilityBase);

    return TRUE;
}

ADD2EXPUNGELIB(host_cleanup, 0);
 

#ifdef AXRT_INOTIFY
/*
 * Host change notification for ACTION_ADD_NOTIFY (see emul_handler.c). AxRT
 * runs as a native Linux process, so inotify is called directly. A reader
 * task sleeps in EmulNotify_Read(), which returns 0 every half second so the
 * task can notice that the handler wants it to quit.
 */
#include <sys/inotify.h>
#include <sys/stat.h>
#include <poll.h>
#include <string.h>

#define EMUL_NOTIFY_MASK (IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | \
                          IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF)

int EmulNotify_Init(void)
{
    return inotify_init1(IN_CLOEXEC);
}

int EmulNotify_AddWatch(int fd, const char *hostpath)
{
    return inotify_add_watch(fd, hostpath, EMUL_NOTIFY_MASK);
}

/*
 * The parent of a watched directory. A directory that a process still has
 * open (a lock of this handler is an open directory) gets IN_DELETE_SELF
 * only after the last close, but its parent hears the deletion at once.
 * IN_MASK_ADD keeps the events of a watch the parent may have of its own.
 */
int EmulNotify_AddParentWatch(int fd, const char *hostpath)
{
    return inotify_add_watch(fd, hostpath, IN_DELETE | IN_MOVED_FROM | IN_MASK_ADD);
}

void EmulNotify_RmWatch(int fd, int wd)
{
    inotify_rm_watch(fd, wd);
}

int EmulNotify_Read(int fd, struct emul_nevent *events, int max)
{
    char buf[EMUL_NOTIFY_BATCH * sizeof(struct inotify_event)] __attribute__((aligned(__alignof__(struct inotify_event))));
    struct pollfd pfd = { fd, POLLIN, 0 };
    ssize_t len, pos;
    int n = 0, r;

    /* Even events without names take a whole header. Leave any further
       events in the kernel queue for the next read. */
    if (max <= 0)
        return -1;
    if (max > EMUL_NOTIFY_BATCH)
        max = EMUL_NOTIFY_BATCH;

    r = poll(&pfd, 1, 500);
    if (r == 0 || (r < 0 && errno == EINTR))
        return 0;
    if (r < 0)
        return -1;

    do
        len = read(fd, buf, max * sizeof(struct inotify_event));
    while (len < 0 && errno == EINTR);
    if (len <= 0)
        return -1;

    for (pos = 0; pos < len; )
    {
        struct inotify_event *ev = (struct inotify_event *)(buf + pos);

        if (!(ev->mask & IN_IGNORED))
        {
            events[n].wd = ev->wd;
            events[n].dir = (ev->len == 0);
            events[n].name[0] = 0;
            if (ev->len)
            {
                strncpy(events[n].name, ev->name, sizeof(events[n].name) - 1);
                events[n].name[sizeof(events[n].name) - 1] = 0;
            }
            n++;
        }
        pos += sizeof(struct inotify_event) + ev->len;
    }
    return n;
}

void EmulNotify_Close(int fd)
{
    close(fd);
}

int EmulNotify_IsDir(const char *hostpath)
{
    struct stat st;

    return stat(hostpath, &st) == 0 && S_ISDIR(st.st_mode);
}
#endif

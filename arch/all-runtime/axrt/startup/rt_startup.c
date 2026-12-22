/*
    Copyright (C) 2019-2022, The AROS Development Team. All rights reserved.
*/

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <dos/hostnames.h>

#include <sys/stat.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <dlfcn.h>
#define __USE_GNU
#include <pthread.h>
#include <libgen.h>
#include <pwd.h>
#include <limits.h>

#include "rt_version.h"
#include "rt_startup.h"
#include "rt_watchdog.h"
#include "shimsinit.h"
#include "shimsbase.h"

int main_Decoration();
int main_IPrefs();

/*
 * RAM: is a directory in the host's memory, shared by the user's AxRT
 * programs and visible to Linux programs: /dev/shm/axrt-ram-<uid>, or the
 * directory in AXRT_RAM_DIR. /dev/shm is shared by all users, so the runtime
 * takes only a real directory (not a link) of this user with mode 0700, in a
 * directory others cannot change (or with the sticky bit); otherwise RAM:
 * stays the private ram-handler of the program.
 * AXRT_RAM_MOUNT holds the directory while RAM: is on it, unset otherwise:
 * emul-handler mounts it at start-up, and programs that hand files of RAM:
 * to Linux programs find their host paths. Every start sets it anew.
 */
#define RAM_HANDLER         "L/ram-handler"
#define ENV_AXRT_RAM_DIR    "AXRT_RAM_DIR"
#define ENV_AXRT_RAM_MOUNT  "AXRT_RAM_MOUNT"
#define RAM_DIR_MAX         200 /* "RAM Disk:" and the path fit the BSTR of the DOS node */

static char ram_dir[RAM_DIR_MAX];

static CONST_STRPTR Kickstart [] =
{
        "boot/runtimelinux/Libs/exec.library", /* EXEC MUST BE AT INDEX 0 */
        "Libs/aros.library",
        "Libs/utility.library",
        "Libs/oop.library",
        "Devs/Drivers/hiddclass.hidd",
        "Devs/Drivers/gfx.hidd",
        "Libs/graphics.library",
        "Libs/cybergraphics.library",
        "Libs/layers.library",
        "Libs/keymap.library",
        "Libs/intuition.library",
        "Libs/dos.library",
        "Devs/lddemon.resource",
        "boot/runtimelinux/Libs/expansion.library",
        "Devs/dosboot.resource",
        "Devs/Drivers/x11gfx.hidd",
        "boot/runtimelinux/Devs/hostlib.resource",
        "boot/runtimelinux/Devs/battclock.resource",
        "Devs/Drivers/inputclass.hidd",
        "Devs/Drivers/mouse.hidd",
        "Devs/Drivers/keyboard.hidd",
        "Devs/FileSystem.resource",
        "boot/runtimelinux/L/emul-handler",
        "boot/runtimelinux/Devs/Drivers/unixio.hidd",
        "boot/runtimelinux/Devs/timer.device",
        "Devs/input.device",
        "Devs/keyboard.device",
        "Devs/gameport.device",
        RAM_HANDLER,
        "boot/runtimelinux/Libs/debug.library",
        "Devs/console.device",
        "L/con-handler",
        NULL
};

static void __Abort()
{
    printf("<<ERROR>>: Aborting...\n");
    exit(100);
}

#define ENV_AXRT_ROOT   "AXRT_ROOT"

/* The Resident of a kickstart module, which is loaded for it; when the
   module does not load (the dynamic loader can refuse it, for example one
   that asks for an executable stack on glibc 2.41) or has no
   __get_resident, the reason goes to stderr and the program ends */
static struct Resident *LoadResident(CONST_STRPTR path)
{
    void *(*__get_resident)();
    void *__so_handle;
    const char *error;

    __so_handle = dlopen(path, RTLD_LAZY);
    if (__so_handle == NULL)
    {
        error = dlerror();
        fprintf(stderr, "<<ERROR>>: Failed to load kickstart module %s: %s\n", path, error ? error : "unknown error");
        __Abort();
    }
    dlerror();
    __get_resident = (void *(*)())dlsym(__so_handle, "__get_resident");
    error = dlerror();
    if (error != NULL || __get_resident == NULL)
    {
        fprintf(stderr, "<<ERROR>>: Failed to get Resident from module %s: %s\n", path,
            error ? error : "__get_resident is NULL");
        __Abort();
    }

    return (struct Resident *)(__get_resident)();
}

static ULONG Kickstart_Count = (sizeof(Kickstart)/sizeof(Kickstart[0]));

static void _sort(struct Resident **RomTag, ULONG num)
{
    LONG i;
    BOOL sorted;
    do
    {
        sorted = TRUE;

        for (i = 0; i < num - 1; i++)
        {
            if (RomTag[i]->rt_Pri < RomTag[i+1]->rt_Pri)
            {
                struct Resident *tmp;

                tmp = RomTag[i+1];
                RomTag[i+1] = RomTag[i];
                RomTag[i] = tmp;

                sorted = FALSE;
            }
        }
    } while (!sorted);
}

static struct ExecBase * EarlyExecInit()
{
    STRPTR root = getenv(ENV_AXRT_ROOT);
    TEXT path[512] = { 0 };

    if (root) strncat(path, root, strlen(root));
    strncat(path, Kickstart[0], strlen(Kickstart[0]));

    rt_watchdog_module(Kickstart[0]);
    struct Resident *Exec_resident = LoadResident(path);
    rt_watchdog_module(NULL);

    struct ExecBase *sysbase = AROS_UFC3(struct ExecBase *, Exec_resident->rt_Init,
                AROS_UFCA(struct MemHeader *, NULL, D0),
                AROS_UFCA(struct TagItem *, NULL, A0),
                AROS_UFCA(struct ExecBase *, NULL, A6));

    rt_watchdog_exec(path, sysbase);
    return sysbase;
}

static void InitKickstart(struct ExecBase *SysBase)
{
    LONG i = 0, n = 0;
    struct Resident ** resList = AllocMem(sizeof(struct Resident *) * Kickstart_Count, MEMF_PUBLIC | MEMF_CLEAR);
    STRPTR root = getenv(ENV_AXRT_ROOT);

    for (; Kickstart[i] != NULL; i++)
    {
        TEXT path[512] = { 0 };

        /* emul-handler mounts RAM: on the shared directory */
        if (ram_dir[0] && !strcmp(Kickstart[i], RAM_HANDLER))
            continue;

        if (root) strncat(path, root, strlen(root));
        strncat(path, Kickstart[i], strlen(Kickstart[i]));

        rt_watchdog_module(Kickstart[i]);
        resList[n++] = LoadResident(path);
    }
    rt_watchdog_module(NULL);
    resList[n] = NULL;

    _sort(resList, n);
    SysBase->ResModules = resList;

    InitCode(RTF_SINGLETASK, 0);
    InitCode(RTF_COLDSTART, 0);
}

static struct ExecBase * local_SysBase = NULL;

APTR __get_sysbase()
{
    return local_SysBase;
}

static VOID * InitRuntime(VOID *ptr)
{
    /* Two pass initialization of exec.library */
    (void)ptr;
    local_SysBase = EarlyExecInit();
    InitKickstart(local_SysBase);
    asm("int3"); /* Should never reach this point as Exec bootstrap RemTasks itself */
    return NULL;
}

struct ARPSMsg
{
    struct Message  arps_Msg;
    VOID            (*arps_Target)(APTR, APTR);
    STRPTR          arps_ArgStr;
    LONG            arps_ArgSize;

    /* Private fields */

    /* ENTER */
    int     (*arps_RunProgramSets)(STRPTR, LONG, struct ExecBase *);
    STRPTR  arps_CurrentDir;
    STRPTR  arps_ProgramName;
    STRPTR  arps_ProgramDir;

    /* EXIT */
    LONG    arps_ExitCode;
    BOOL    arps_ProgramExited;
};

static VOID RunProgram(APTR sysbase, APTR _m)
{
    /* This trampoline is executed by "AxRuntime Program" process */
    struct ARPSMsg *msg;

    /* This library was never properly loaded by Exec. Do manual initialization */
    SysBase = (struct ExecBase *)sysbase;
    if (!set_open_libraries()) asm("int3");

    /* Retrieve message */
    msg = (struct ARPSMsg *)_m;

    /*
     * FIXME: Maybe these should be passed to CreateNewProc instead of being
     * set manually here?
     */
    /* Set CurrentDir/HomeDir for process */
    BPTR currdir = Lock(msg->arps_CurrentDir, SHARED_LOCK);
    CurrentDir(currdir);
    BPTR progdir = Lock(msg->arps_ProgramDir, SHARED_LOCK);
    SetProgramDir(progdir);

    /* Set correct Task name */
    struct Task *me = FindTask(NULL);
    LONG size = strlen(msg->arps_ProgramName);
    me->tc_Node.ln_Name = AllocMem(size + 1, MEMF_PUBLIC);
    CopyMem(msg->arps_ProgramName, me->tc_Node.ln_Name, size);
    me->tc_Node.ln_Name[size] = '\0';
    // FIXME: this does not change linux-side name!!!

    rt_watchdog_phase(RT_START_SETUP);
    main_IPrefs();
    main_Decoration();

    /* Make sure Workbench screen is opened. Some programs expect a screen to be opened */
    UnlockPubScreen(NULL, LockPubScreen(NULL));

    /* Run program specific Package-Startup script */
    BPTR pckgs = Open("PROGDIR:S/Package-Startup", MODE_OLDFILE);
    if (pckgs)
        SystemTags(NULL, SYS_ScriptInput, (IPTR) pckgs, TAG_END);

    rt_watchdog_phase(RT_START_DONE);
    msg->arps_ExitCode = msg->arps_RunProgramSets(msg->arps_ArgStr, msg->arps_ArgSize, SysBase);

    msg->arps_ProgramExited = TRUE;
}

/* "ROOT:" and an absolute host path, its ':' as U+F03A (<dos/hostnames.h>),
   then tail; malloc() */
static char *root_path(const char *host, const char *tail)
{
    size_t size = sizeof("ROOT:") + HostNameAmigaLength(host + 1) + strlen(tail);
    char *path = malloc(size);

    if (path)
    {
        strcpy(path, "ROOT:");
        HostNameToAmiga(path + 5, size - 5, host + 1);
        strcat(path, tail);
    }
    return path;
}

__attribute__((visibility("default"))) int __kick_start(int __version, __kick_start_arg_t *arg)
{
    /* This thread is not a Process/Task. Restrictions apply. */
    pthread_t execbootstrap;

    /* Reports a start that does not reach the program, rt_watchdog.c */
    rt_watchdog_arm();
    pthread_create(&execbootstrap, NULL, &InitRuntime, NULL);
    pthread_setname_np(execbootstrap, "Exec bootstrap");

    pthread_join(execbootstrap, NULL);
    /* At this point Exec is up and running. DOS is waiting for booting. */
    rt_watchdog_phase(RT_START_DOS);

    char _t[PATH_MAX];
    STRPTR _p = NULL;
    int ret = 0;
    const useconds_t DELAY = 100000;

    /* Initialize internals of shims. Needs dos.library available. */
    __shims_init_internals();

#define SysBase local_SysBase
    /* Sequence:
     *  DOS boot sequence creates "AxRuntime Program" Process (ARPP)
     *  ARPP creates public port
     *  This thread sends pointer to RunProgram to the port
     *  ARPP executes RunProgram()
     *  This thread waits for finishing of execution and returns control to caller
     */
    struct MsgPort *startup = NULL;
    while((startup = FindPort("ARPS")) == NULL)
        usleep(DELAY);

    struct ARPSMsg msg = {0};
    msg.arps_Msg.mn_Length      = sizeof(struct ARPSMsg);
    msg.arps_Msg.mn_ReplyPort   = NULL;
    msg.arps_Target             = RunProgram;
    msg.arps_RunProgramSets     = arg->axrtentry;

    /* Current directory */
    getcwd(_t, PATH_MAX);
    msg.arps_CurrentDir         = root_path(_t, "/");
    printf("<<INFO>>: CURRENT_DIR : %s\n", msg.arps_CurrentDir);

    /* Program directory and executable name */
    ret = readlink("/proc/self/exe", _t, PATH_MAX);
    _t[ret] = 0;
    msg.arps_ProgramDir         = root_path(_t, "");
    _p = strrchr(msg.arps_ProgramDir, '/');
    *(_p + 1) = 0;
    printf("<<INFO>>: PROGRAM DIR : %s\n", msg.arps_ProgramDir);

    _p = strrchr(_t, '/');
    msg.arps_ProgramName        = calloc(strlen(_p) + 1, 1);
    strcat(msg.arps_ProgramName, _p + 1);
    printf("<<INFO>>: PROGRAM NAME: %s\n", msg.arps_ProgramName);

    /* Program arguments */
    msg.arps_ArgSize = 1; /* No arguments is string "\n" and size of 1 */
    for (int i = 1; i < arg->argc; i++) /* skip first argument => program name */
        msg.arps_ArgSize += strlen(arg->argv[i]) + 1;

    msg.arps_ArgStr = calloc(msg.arps_ArgSize + 1, 1);
    for (int i = 1; i < arg->argc; i++)
    {
        strcat(msg.arps_ArgStr, arg->argv[i]);
        strcat(msg.arps_ArgStr, " ");
    }
    strcat(msg.arps_ArgStr, "\n");

    /* Done, send message */
    PutMsg(startup, (struct Message *)&msg);
#undef SysBase

    while(!msg.arps_ProgramExited)
        usleep(DELAY);

    /* Free allocated strings in ARPSMsg */
    free(msg.arps_CurrentDir);
    free(msg.arps_ProgramDir);
    free(msg.arps_ProgramName);
    free(msg.arps_ArgStr);

    printf("<<INFO>>: Exiting...\n");
    return msg.arps_ExitCode;
}

static void check_install_usersys(const char *runtimeroot, const char *usersys)
{
    struct stat s;
    int err = stat(usersys, &s);

    /* If does not exist, copy it from runtime root */
    if ((err == -1) || (!S_ISDIR(s.st_mode)))
    {
        char command[1024];
        strcpy(command, "cp -r ");
        strcat(command, runtimeroot);
        strcat(command, "/UserSYS/ ");
        strcat(command, usersys);

        printf("<<INFO>>: Installing USERSYS at %s\n", usersys);

        system(command);
    }
}

/* Fills ram_dir with the RAM: directory when it is safe to share, see RAM_HANDLER */
static void check_ram_dir(void)
{
    const char *env = getenv(ENV_AXRT_RAM_DIR);
    const char *why = NULL;
    char dir[RAM_DIR_MAX];
    struct stat st;
    int fd;
    size_t len;

    ram_dir[0] = 0;
    if (env && env[0])
        snprintf(dir, sizeof(dir), "%s", env);
    else
        snprintf(dir, sizeof(dir), "/dev/shm/axrt-ram-%u", (unsigned)getuid());
    len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/')
        dir[--len] = 0;

    if (dir[0] != '/' || (env && strlen(env) >= sizeof(dir)))
        why = "not an absolute path of up to 199 characters";
    else if (strchr(dir, '~'))
        why = "a path with ~"; /* emul-handler reads ~ as a home directory */
    else
    {
        /* The parent may not let others swap the directory after the checks:
           not writable by others, or with the sticky bit (/dev/shm, /tmp) */
        char parent[RAM_DIR_MAX];
        char *slash;

        strcpy(parent, dir);
        slash = strrchr(parent, '/');
        slash[slash == parent ? 1 : 0] = 0;
        if (stat(parent, &st) == -1)
            why = strerror(errno);
        else if ((st.st_mode & S_IWOTH) && !(st.st_mode & S_ISVTX))
            why = "in a directory others may change";
    }

    if (!why)
    {
        if (mkdir(dir, 0700) == 0)
        {
            /* A umask may have taken bits of the owner from the new directory */
            fchmodat(AT_FDCWD, dir, 0700, AT_SYMLINK_NOFOLLOW);
        }
        else if (errno != EEXIST)
            why = strerror(errno);
    }

    if (!why)
    {
        /* The last part must not be a link; the checks look at what was opened */
        fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd == -1)
            why = (errno == ELOOP || errno == ENOTDIR) ? "not a directory" : strerror(errno);
        else
        {
            if (fstat(fd, &st) == -1)
                why = strerror(errno);
            else if (st.st_uid != getuid())
                why = "owned by another user";
            else if ((st.st_mode & 07777) != 0700)
                why = "permissions other than 0700";
            close(fd);
        }
    }

    if (why)
    {
        printf("<<WARNING>>: RAM: not on %s (%s), it stays private to this program\n", dir, why);
        unsetenv(ENV_AXRT_RAM_MOUNT);
        return;
    }
    strcpy(ram_dir, dir);
    setenv(ENV_AXRT_RAM_MOUNT, ram_dir, 1);
}

static void check_runtimeroot(const char *runtimeroot)
{
    int notfound = 1;
    char tmp[1024];
    struct stat s;
    int err = stat(runtimeroot, &s);
    if ((err == 0) && (S_ISDIR(s.st_mode)))
    {
        strcpy(tmp, runtimeroot);
        strcat(tmp, Kickstart[0]);
        err = stat(tmp, &s);
        if ((err == 0) && (S_ISREG(s.st_mode)))
            notfound = 0;
    }

    if (notfound)
    {
        printf("<<ERROR>>: Runtime not found at %s\n", runtimeroot);
        __Abort();
    }
}

__attribute__((visibility("default"))) void __set_runtime_env(int __version, __set_runtime_env_arg_t *arg)
{
    /* Paths needs to end with "/" */
    char *RUNTIME_ROOT = NULL, *AXRTSYS = NULL, *USERSYS = NULL, *USERHOME;

    struct passwd *pw;
    const int _size = 512;
    char tstbuff[_size];
    char __usersys[_size];

    /* Init jumptables as early as possible */
    __shims_init_jumptables();

    RUNTIME_ROOT    = malloc(_size);

    printf("<<INFO>>: AxRT %d.%d\n", RT_GET_VERSION(RT_VER), RT_GET_REVISION(RT_VER));

    /* First priority, local sub-directories */
    getcwd(tstbuff, _size);
    strcat(tstbuff, "/AXRTSYS/");

    struct stat s;
    int err = stat(tstbuff, &s);

    if ((err == -1) || (!S_ISDIR(s.st_mode)))
    {
        /* Second priority, absolute */
        char *t;
        char buff[_size];

        printf("<<INFO>>: Using absolute paths.\n");

        t = getenv(ENV_AXRT_ROOT);

        if (t)
        {
            printf("<<INFO>>: "ENV_AXRT_ROOT" environment variable set\n");

            strcpy(buff, t);
            int i = strlen(buff);
            if (buff[i-1] == '/') buff[i-1] = 0;
        }
        else
        {
            sprintf(buff, "/usr/lib/x86_64-linux-gnu/axrt/%d.0", RT_ABI);
        }

        strcpy(RUNTIME_ROOT, buff);
        strcat(RUNTIME_ROOT, "/");

        /* ~/SYS/ */
        /* TODO: location of USERSYS should be configurable, via ~/.config/AxRT/ files */
        pw = getpwuid(getuid());
        strcpy(__usersys, pw->pw_dir);
        strcat(__usersys, "/SYS/");
    }
    else
    {
        char buff[_size];

        /* Paths are relative to executable directory */
        printf("<<INFO>>: Using relative paths.\n");

        getcwd(buff, _size);
        strcpy(RUNTIME_ROOT, buff);
        strcat(RUNTIME_ROOT, "/AXRTSYS/");
        strcpy(__usersys, buff);
        strcat(__usersys, "/USERSYS/");
    }

    AXRTSYS = root_path(RUNTIME_ROOT, "");
    USERSYS = root_path(__usersys, "");

    /* Get users's home directory */

    pw = getpwuid(getuid());
    USERHOME = root_path(pw->pw_dir, "/");


    /* Summary */
    printf("<<INFO>>: RUNTIME_ROOT: %s\n", RUNTIME_ROOT);
    printf("<<INFO>>: AXRTSYS     : %s\n", AXRTSYS);
    printf("<<INFO>>: USERSYS     : %s\n", USERSYS);
    printf("<<INFO>>: USERHOME    : %s\n", USERHOME);

    /* Check if runtime is installed at selected RUNTIME_ROOT */
    check_runtimeroot(RUNTIME_ROOT);

    /* Check & Install USERSYS */
    check_install_usersys(RUNTIME_ROOT, __usersys);

    /* Shared RAM: */
    check_ram_dir();
    printf("<<INFO>>: RAM DISK    : %s\n", ram_dir[0] ? ram_dir : "private");

    setenv(ENV_AXRT_ROOT, RUNTIME_ROOT, 1);
    setenv("AXRTSYS", AXRTSYS, 1);
    setenv("USERSYS", USERSYS, 1);
    setenv("USERHOME", USERHOME, 1);

    SB.sb_EnhPathMode = FALSE;

    if (RT_GET_STARTUP(__version) > 5)
    {
        SB.sb_EnhPathMode = arg->enhpathmode == 1 ? TRUE : FALSE;
    }
}

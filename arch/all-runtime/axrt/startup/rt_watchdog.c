/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: AxRT: the start watchdog.
*/

/*
 * A program that has not reached its own code AXRT_START_WATCHDOG
 * milliseconds after __kick_start() (default 60000; 0 turns the watchdog
 * off) gets a report on stderr and in $XDG_STATE_HOME/axrt/start-<program>.txt
 * ($HOME/.local/state when XDG_STATE_HOME is not set): how far the start has
 * come, what exec knows (exec_watchdog.c) and every thread of the process
 * with its state, the kernel function it sleeps in, its system call and the
 * code addresses on its stack. The program goes on: a slow start (Valgrind)
 * still reaches its code, and a hung one stays for a debugger.
 *
 * The report runs in a thread of its own while the other threads may hold
 * any lock, so it takes none that it could wait for: no malloc() (a thread
 * may hold an arena), no stdio streams, no dladdr() (it takes the loader
 * lock, which a thread in dlopen() holds), only system calls on static
 * buffers. Modules come from /proc/self/maps, stack words through
 * process_vm_readv(), which fails instead of faulting.
 *
 * A stack is read from the stack pointer of the thread's system call. The
 * runtime is built with frame pointers: the lowest pair of words that looks
 * like a frame record (a frame pointer further up the stack, then an address
 * in code) starts a walk up the chain. Without such a chain the first words
 * that point into code are listed. Both are guesses: an old value on the
 * stack can look like a frame.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include "rt_watchdog.h"

#define ENV_AXRT_START_WATCHDOG "AXRT_START_WATCHDOG"
#define WD_DEFAULT_MS           60000
#define WD_MAPS                 4096
#define WD_STACK_WORDS          8192    /* 64 KiB from the stack pointer up */
#define WD_FRAMES               24
#define WD_LINE                 (PATH_MAX + 512)

typedef void wd_out_fn(const char *line);
typedef void wd_where_fn(char *buf, int size, const void *addr);
typedef void wd_exec_report_fn(struct ExecBase *sysbase, int booting, wd_out_fn *out, wd_where_fn *where);

struct wd_map
{
    uintptr_t start, end, offset;
    const char *path;   /* in wd_maps_text; "" for anonymous memory */
    char code;          /* executable */
    char named;         /* the report named it */
};

static pthread_mutex_t wd_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wd_cond;
static int wd_phase;                    /* enum rt_start_phase, under wd_lock */
static long wd_ms;                      /* set before any other thread starts */
static struct timespec wd_start;
static wd_exec_report_fn *wd_exec_report;
static struct ExecBase *wd_sysbase;
static const char *wd_module;           /* the kickstart module being loaded */
static char wd_program[NAME_MAX + 1];
static char wd_file[PATH_MAX];

/* Used by the report only, which runs once */
static int wd_fd = -1;
static char wd_maps_text[1 << 19];
static struct wd_map wd_maps[WD_MAPS];
static int wd_nmaps;
static uintptr_t wd_stack[WD_STACK_WORDS];
static char wd_buf[WD_LINE];

static void wd_write(int fd, const char *text, size_t len)
{
    while (len > 0)
    {
        ssize_t n = write(fd, text, len);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        text += n;
        len -= n;
    }
}

/* A line of the report, to stderr and the report file */
static void wd_line(const char *prefix, const char *text)
{
    size_t plen = strlen(prefix), len = strlen(text);

    if (len > sizeof(wd_buf) - plen - 1)
        len = sizeof(wd_buf) - plen - 1;
    memcpy(wd_buf, prefix, plen);
    memcpy(wd_buf + plen, text, len);
    wd_buf[plen + len] = '\n';
    wd_write(2, wd_buf, plen + len + 1);
    if (wd_fd >= 0)
        wd_write(wd_fd, wd_buf, plen + len + 1);
}

static void wd_body(const char *text)
{
    wd_line("  ", text);
}

/* Small /proc files; the text without a final newline, "" when unreadable.
   Bytes outside printable ASCII (Latin-1 in some task names) become ?, so
   the logs stay text. */
static void wd_read(const char *path, char *buf, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = 0, r, i;

    if (fd >= 0)
    {
        while ((size_t)n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) > 0)
            n += r;
        close(fd);
    }
    buf[n] = 0;
    if (n > 0 && buf[n - 1] == '\n')
        buf[--n] = 0;
    for (i = 0; i < n; i++)
        if (buf[i] < 0x20 || buf[i] >= 0x7f)
            buf[i] = '?';
}

static char *wd_skip(char *p, int spaces)
{
    while (*p && (*p == ' ') == spaces)
        p++;
    return p;
}

static void wd_load_maps(void)
{
    size_t len = 0;
    ssize_t r;
    char *line, *next, *p;
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);

    wd_nmaps = 0;
    if (fd < 0)
        return;
    while (len < sizeof(wd_maps_text) - 1 &&
           (r = read(fd, wd_maps_text + len, sizeof(wd_maps_text) - 1 - len)) > 0)
        len += r;
    close(fd);
    wd_maps_text[len] = 0;

    /* start-end perms offset dev inode [path]; a cut last line is left out */
    for (line = wd_maps_text; wd_nmaps < WD_MAPS && (next = strchr(line, '\n')); line = next + 1)
    {
        struct wd_map *m = &wd_maps[wd_nmaps];

        *next = 0;
        m->start = strtoull(line, &p, 16);
        if (*p != '-')
            continue;
        m->end = strtoull(p + 1, &p, 16);
        p = wd_skip(p, 1);
        if (strlen(p) < 5)
            continue;
        m->code = p[2] == 'x';
        m->offset = strtoull(p + 5, &p, 16);
        p = wd_skip(wd_skip(wd_skip(wd_skip(p, 1), 0), 1), 0);   /* device, inode */
        m->path = wd_skip(p, 1);
        m->named = 0;
        wd_nmaps++;
    }
}

/* The kernel lists the mappings in address order */
static struct wd_map *wd_find(uintptr_t addr)
{
    int lo = 0, hi = wd_nmaps - 1;

    while (lo <= hi)
    {
        int mid = lo + (hi - lo) / 2;

        if (addr < wd_maps[mid].start)
            hi = mid - 1;
        else if (addr >= wd_maps[mid].end)
            lo = mid + 1;
        else
            return &wd_maps[mid];
    }
    return NULL;
}

static int wd_code(uintptr_t addr)
{
    struct wd_map *m = wd_find(addr);

    return m && m->code;
}

static const char *wd_base(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

/* addr as module+offset (a file offset, for addr2line), "" outside files */
static void wd_where(char *buf, int size, const void *addr)
{
    struct wd_map *m = wd_find((uintptr_t)addr);

    buf[0] = 0;
    if (m && m->path[0] == '/')
    {
        m->named = 1;
        snprintf(buf, size, "%s+0x%lx", wd_base(m->path),
                 (unsigned long)((uintptr_t)addr - m->start + m->offset));
    }
}

/* Appends addr, named when it lies in a module, to line */
static void wd_append(char *line, size_t size, uintptr_t addr)
{
    char where[256];
    size_t len = strlen(line);

    wd_where(where, sizeof(where), (const void *)addr);
    if (len + 1 >= size)
        return;
    if (where[0])
        snprintf(line + len, size - len, " %s", where);
    else
        snprintf(line + len, size - len, " 0x%lx", (unsigned long)addr);
}

/* The code addresses on the stack of a thread from sp up, see the top */
static void wd_stack_line(uintptr_t sp, uintptr_t pc)
{
    static char line[WD_LINE];
    struct wd_map *m = wd_find(sp);
    struct iovec local, remote;
    uintptr_t frames[WD_FRAMES];
    size_t words, i;
    ssize_t got;
    int count = 0, chain = 0, k;

    if (!m || (sp & 7))
        return;
    local.iov_base = wd_stack;
    local.iov_len = sizeof(wd_stack);
    if (local.iov_len > m->end - sp)
        local.iov_len = m->end - sp;
    remote.iov_base = (void *)sp;
    remote.iov_len = local.iov_len;
    got = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    if (got <= 0)
        return;
    words = got / sizeof(uintptr_t);

#define WD_ON_STACK(v) ((v) >= sp && (v) < sp + words * sizeof(uintptr_t) && !((v) & 7))
    for (i = 0; i + 1 < words && !chain; i++)
    {
        uintptr_t fp = sp + i * sizeof(uintptr_t);

        if (wd_stack[i] <= fp || !WD_ON_STACK(wd_stack[i]) || !wd_code(wd_stack[i + 1]))
            continue;
        for (count = 0; count < WD_FRAMES;)
        {
            size_t at = (fp - sp) / sizeof(uintptr_t);
            uintptr_t next;

            if (at + 1 >= words || !wd_code(wd_stack[at + 1]))
                break;
            frames[count++] = wd_stack[at + 1];
            next = wd_stack[at];
            if (next <= fp || !WD_ON_STACK(next))
                break;
            fp = next;
        }
        chain = count >= 2;
    }
#undef WD_ON_STACK
    if (!chain)
        for (count = 0, i = 0; i < words && count < 12; i++)
            if (wd_code(wd_stack[i]))
                frames[count++] = wd_stack[i];

    snprintf(line, sizeof(line), "      %s:", chain ? "stack (frame chain)" : "code addresses on the stack");
    if (pc)
        wd_append(line, sizeof(line), pc);
    for (k = 0; k < count; k++)
        wd_append(line, sizeof(line), frames[k]);
    wd_line("", line);
}

static const char *wd_syscall_name(long nr)
{
    switch (nr)
    {
    case SYS_read:              return "read";
    case SYS_poll:              return "poll";
    case SYS_ppoll:             return "ppoll";
    case SYS_select:            return "select";
    case SYS_pselect6:          return "pselect6";
    case SYS_nanosleep:         return "nanosleep";
    case SYS_clock_nanosleep:   return "clock_nanosleep";
    case SYS_futex:             return "futex";
    case SYS_epoll_wait:        return "epoll_wait";
    case SYS_epoll_pwait:       return "epoll_pwait";
    case SYS_recvmsg:           return "recvmsg";
    case SYS_wait4:             return "wait4";
    default:                    return NULL;
    }
}

static void wd_thread(long tid, long self)
{
    char path[64], comm[32], statline[512], wchan[64], sys[256], what[64];
    static char line[WD_LINE];
    char *p, state = '?';
    uintptr_t sp = 0, pc = 0;

    snprintf(path, sizeof(path), "/proc/self/task/%ld/comm", tid);
    wd_read(path, comm, sizeof(comm));
    snprintf(path, sizeof(path), "/proc/self/task/%ld/stat", tid);
    wd_read(path, statline, sizeof(statline));
    if ((p = strrchr(statline, ')')) && p[1] == ' ' && p[2])
        state = p[2];
    snprintf(path, sizeof(path), "/proc/self/task/%ld/wchan", tid);
    wd_read(path, wchan, sizeof(wchan));
    snprintf(path, sizeof(path), "/proc/self/task/%ld/syscall", tid);
    wd_read(path, sys, sizeof(sys));

    /* "nr args... sp pc", "-1 sp pc" outside a system call, or "running" */
    if (sys[0] && strcmp(sys, "running") != 0)
    {
        char *last = strrchr(sys, ' '), *before;
        long nr = strtol(sys, NULL, 10);
        const char *name = wd_syscall_name(nr);

        if (last)
        {
            pc = strtoull(last + 1, NULL, 16);
            *last = 0;
            if ((before = strrchr(sys, ' ')))
                sp = strtoull(before + 1, NULL, 16);
        }
        if (nr < 0)
            snprintf(what, sizeof(what), "not in a system call");
        else if (name)
            snprintf(what, sizeof(what), "in %s()", name);
        else
            snprintf(what, sizeof(what), "in system call %ld", nr);
    }
    else
        snprintf(what, sizeof(what), "%s", sys[0] ? "running" : "state unknown");

    snprintf(line, sizeof(line), "thread %ld \"%s\" %c, %s, kernel %s%s", tid, comm, state, what,
             wchan[0] && strcmp(wchan, "0") ? wchan : "-", tid == self ? " (this report)" : "");
    wd_line("    ", line);
    if (tid != self && sp)
        wd_stack_line(sp, pc);
}

static void wd_threads(void)
{
    static char dents[8192];
    long self = syscall(SYS_gettid);
    int fd = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    ssize_t n, off;

    if (fd < 0)
    {
        wd_body("threads: /proc/self/task not readable");
        return;
    }
    wd_body("threads:");
    while ((n = getdents64(fd, dents, sizeof(dents))) > 0)
        for (off = 0; off < n; off += ((struct dirent64 *)(dents + off))->d_reclen)
        {
            const char *name = ((struct dirent64 *)(dents + off))->d_name;

            if (name[0] >= '0' && name[0] <= '9')
                wd_thread(strtol(name, NULL, 10), self);
        }
    close(fd);
}

/* The files of the modules the report named, for addr2line */
static void wd_modules(void)
{
    static char line[PATH_MAX + 64];
    int i, j;

    for (i = 0; i < wd_nmaps; i++)
    {
        if (!wd_maps[i].named)
            continue;
        for (j = 0; j < i; j++)
            if (wd_maps[j].named && !strcmp(wd_maps[j].path, wd_maps[i].path))
                break;
        if (j < i)
            continue;
        snprintf(line, sizeof(line), "module %s: %s", wd_base(wd_maps[i].path), wd_maps[i].path);
        wd_body(line);
    }
}

/* mkdir -p of the directory of wd_file, then the file itself */
static int wd_open_file(void)
{
    char dir[PATH_MAX];
    char *p;

    if (!wd_file[0])
        return -1;
    strcpy(dir, wd_file);
    for (p = dir + 1; (p = strchr(p, '/')); p++)
    {
        *p = 0;
        mkdir(dir, 0700);
        *p = '/';
    }
    return open(wd_file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
}

static void wd_report(int phase)
{
    static const char *const phases[] =
    {
        "?",
        "the Exec bootstrap thread starts the system modules",
        "the system modules are up; the DOS boot has not started the program process yet",
        "the program process prepares the program (IPrefs, decoration, Workbench screen, Package-Startup)",
        "the program runs"
    };
    wd_exec_report_fn *exec_report = __atomic_load_n(&wd_exec_report, __ATOMIC_ACQUIRE);
    struct ExecBase *sysbase = __atomic_load_n(&wd_sysbase, __ATOMIC_ACQUIRE);
    static char line[WD_LINE];
    const char *module;
    struct timespec now;
    long waited;
    int file_error = 0;

    clock_gettime(CLOCK_MONOTONIC, &now);
    waited = (now.tv_sec - wd_start.tv_sec) * 1000 + (now.tv_nsec - wd_start.tv_nsec) / 1000000;
    wd_fd = wd_open_file();
    if (wd_fd < 0)
        file_error = errno;
    wd_load_maps();

    snprintf(line, sizeof(line), "<<WARNING>>: AxRT start watchdog: %s (pid %ld) has not started after %ld ms",
             wd_program, (long)getpid(), waited);
    wd_line("", line);
    snprintf(line, sizeof(line), "phase: %s", phases[phase >= RT_START_BOOT && phase <= RT_START_DONE ? phase : 0]);
    wd_body(line);
    if (phase == RT_START_BOOT && (module = __atomic_load_n(&wd_module, __ATOMIC_ACQUIRE)))
    {
        snprintf(line, sizeof(line), "loading the kickstart module %s", module);
        wd_body(line);
    }
    if (exec_report && sysbase)
        exec_report(sysbase, phase == RT_START_BOOT, wd_body, wd_where);
    else
        wd_body("exec: not running yet");
    wd_threads();
    wd_modules();
    snprintf(line, sizeof(line), "%s=<ms> sets the wait (now %ld), 0 turns the watchdog off",
             ENV_AXRT_START_WATCHDOG, wd_ms);
    wd_body(line);
    if (wd_fd >= 0)
        snprintf(line, sizeof(line), "<<WARNING>>: AxRT start watchdog: end of report, also in %s", wd_file);
    else if (wd_file[0])
        snprintf(line, sizeof(line), "<<WARNING>>: AxRT start watchdog: end of report, not saved in %s: %s",
                 wd_file, strerrordesc_np(file_error) ? strerrordesc_np(file_error) : "error");
    else
        snprintf(line, sizeof(line), "<<WARNING>>: AxRT start watchdog: end of report");
    wd_line("", line);
    if (wd_fd >= 0)
        close(wd_fd);
    wd_fd = -1;
}

static void *wd_main(void *arg)
{
    struct timespec until = wd_start;
    int phase, rc = 0;

    (void)arg;
    until.tv_sec += wd_ms / 1000;
    until.tv_nsec += (wd_ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L)
    {
        until.tv_sec++;
        until.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&wd_lock);
    while (wd_phase != RT_START_DONE && rc != ETIMEDOUT)
        rc = pthread_cond_timedwait(&wd_cond, &wd_lock, &until);
    phase = wd_phase;
    pthread_mutex_unlock(&wd_lock);
    if (phase != RT_START_DONE)
        wd_report(phase);
    return NULL;
}

/* At the start of __kick_start(), before the runtime has other threads */
void rt_watchdog_arm(void)
{
    const char *value = getenv(ENV_AXRT_START_WATCHDOG);
    const char *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    char exe[PATH_MAX];
    ssize_t len;
    pthread_condattr_t attr;
    pthread_t thread;
    sigset_t all, old;
    int n = -1;

    wd_ms = WD_DEFAULT_MS;
    if (value && *value)
    {
        char *end;
        long ms = strtol(value, &end, 10);

        if (*end == 0 && ms >= 0)
            wd_ms = ms;
        else
            printf("<<WARNING>>: %s=%s is not a number of milliseconds, the start watchdog waits %d ms\n",
                   ENV_AXRT_START_WATCHDOG, value, WD_DEFAULT_MS);
    }
    if (wd_ms == 0)
        return;

    len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    exe[len > 0 ? len : 0] = 0;
    snprintf(wd_program, sizeof(wd_program), "%s", exe[0] ? wd_base(exe) : "program");
    if (state && state[0] == '/')
        n = snprintf(wd_file, sizeof(wd_file), "%s/axrt/start-%s.txt", state, wd_program);
    else if (home && home[0] == '/')
        n = snprintf(wd_file, sizeof(wd_file), "%s/.local/state/axrt/start-%s.txt", home, wd_program);
    if (n < 0 || n >= (int)sizeof(wd_file))
        wd_file[0] = 0;

    clock_gettime(CLOCK_MONOTONIC, &wd_start);
    wd_phase = RT_START_BOOT;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&wd_cond, &attr);
    pthread_condattr_destroy(&attr);

    /* Signals for the process go to the other threads */
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    if (pthread_create(&thread, NULL, wd_main, NULL) == 0)
    {
        pthread_setname_np(thread, "AxRT watchdog");
        pthread_detach(thread);
    }
    else
        wd_ms = 0;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

void rt_watchdog_phase(enum rt_start_phase phase)
{
    if (wd_ms == 0)
        return;
    pthread_mutex_lock(&wd_lock);
    wd_phase = phase;
    if (phase == RT_START_DONE)
        pthread_cond_signal(&wd_cond);
    pthread_mutex_unlock(&wd_lock);
}

/* The Exec bootstrap thread loads the kickstart module name (a string that
   stays), NULL when it has loaded them */
void rt_watchdog_module(const char *name)
{
    __atomic_store_n(&wd_module, name, __ATOMIC_RELEASE);
}

/* exec.library at path is up: its part of the report (exec_watchdog.c) */
void rt_watchdog_exec(const char *path, struct ExecBase *sysbase)
{
    wd_exec_report_fn *report;
    void *handle;

    if (wd_ms == 0 || !(handle = dlopen(path, RTLD_LAZY | RTLD_NOLOAD)))
        return;
    report = (wd_exec_report_fn *)dlsym(handle, "__axrt_exec_report");
    dlclose(handle);
    __atomic_store_n(&wd_sysbase, sysbase, __ATOMIC_RELAXED);
    __atomic_store_n(&wd_exec_report, report, __ATOMIC_RELEASE);
}

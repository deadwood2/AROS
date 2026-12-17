/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: AxRT: exec synchronisation for ThreadSanitizer and Valgrind.
*/

#ifndef EXEC_SANITIZER_H
#define EXEC_SANITIZER_H

/*
 * ThreadSanitizer and Valgrind (Helgrind, DRD) cannot see two kinds of exec
 * synchronisation: spinlocks are atomic instructions in code built without
 * instrumentation, and a SignalSemaphore is a queue next to a pthread mutex
 * that is never held while the semaphore is. These hooks describe them: a
 * spinlock as an acquire/release pair, a semaphore as a reader/writer lock
 * that nests for its owner. Without the tools they cost the test of a weak
 * symbol and, when valgrind.h was there at build time, the few instructions
 * of a Valgrind client request.
 */

/* Defined only when libtsan is loaded (LD_PRELOAD) */
void __tsan_acquire(void *addr) __attribute__((weak));
void __tsan_release(void *addr) __attribute__((weak));
void __tsan_mutex_create(void *addr, unsigned flags) __attribute__((weak));
void __tsan_mutex_pre_lock(void *addr, unsigned flags) __attribute__((weak));
void __tsan_mutex_post_lock(void *addr, unsigned flags, int recursion) __attribute__((weak));
int __tsan_mutex_pre_unlock(void *addr, unsigned flags) __attribute__((weak));
void __tsan_mutex_post_unlock(void *addr, unsigned flags) __attribute__((weak));

/* Flags of sanitizer/tsan_interface.h */
#define AXRT_TSAN_WRITE_REENTRANT   (1 << 1)
#define AXRT_TSAN_READ_REENTRANT    (1 << 2)
#define AXRT_TSAN_READ_LOCK         (1 << 3)
#define AXRT_TSAN_TRY_LOCK          (1 << 4)
#define AXRT_TSAN_TRY_LOCK_FAILED   (1 << 5)
#define AXRT_TSAN_NOT_STATIC        (1 << 8)
#define AXRT_TSAN_SEM               (AXRT_TSAN_WRITE_REENTRANT | AXRT_TSAN_READ_REENTRANT | AXRT_TSAN_NOT_STATIC)

#if defined(__has_include)
#if __has_include(<valgrind/helgrind.h>)
#include <valgrind/helgrind.h>
#define AXRT_HELGRIND 1
#endif
#endif

static inline void axrt_san_acquire(void *addr)
{
    if (__tsan_acquire)
        __tsan_acquire(addr);
#ifdef AXRT_HELGRIND
    ANNOTATE_HAPPENS_AFTER(addr);
#endif
}

static inline void axrt_san_release(void *addr)
{
#ifdef AXRT_HELGRIND
    ANNOTATE_HAPPENS_BEFORE(addr);
#endif
    if (__tsan_release)
        __tsan_release(addr);
}

static inline void axrt_san_sem_create(void *sem)
{
    if (__tsan_mutex_create)
        __tsan_mutex_create(sem, AXRT_TSAN_SEM);
#ifdef AXRT_HELGRIND
    ANNOTATE_RWLOCK_CREATE(sem);
#endif
}

/* Before a lock attempt that may wait (or a try) */
static inline void axrt_san_sem_pre_lock(void *sem, BOOL shared, BOOL try)
{
    if (__tsan_mutex_pre_lock)
        __tsan_mutex_pre_lock(sem, AXRT_TSAN_SEM | (shared ? AXRT_TSAN_READ_LOCK : 0) | (try ? AXRT_TSAN_TRY_LOCK : 0));
}

/* After it: outermost is FALSE for a nested lock by the exclusive owner */
static inline void axrt_san_sem_post_lock(void *sem, BOOL shared, BOOL try, BOOL failed, BOOL outermost)
{
    if (__tsan_mutex_post_lock)
        __tsan_mutex_post_lock(sem, AXRT_TSAN_SEM | (shared ? AXRT_TSAN_READ_LOCK : 0) |
                               (try ? AXRT_TSAN_TRY_LOCK : 0) | (failed ? AXRT_TSAN_TRY_LOCK_FAILED : 0), 0);
#ifdef AXRT_HELGRIND
    if (!failed && (shared || outermost))
        ANNOTATE_RWLOCK_ACQUIRED(sem, !shared);
#endif
#ifndef AXRT_HELGRIND
    (void)outermost;
#endif
}

static inline void axrt_san_sem_unlock(void *sem, BOOL shared, BOOL outermost)
{
    if (__tsan_mutex_pre_unlock)
        __tsan_mutex_pre_unlock(sem, AXRT_TSAN_SEM | (shared ? AXRT_TSAN_READ_LOCK : 0));
    if (__tsan_mutex_post_unlock)
        __tsan_mutex_post_unlock(sem, AXRT_TSAN_SEM | (shared ? AXRT_TSAN_READ_LOCK : 0));
#ifdef AXRT_HELGRIND
    if (shared || outermost)
        ANNOTATE_RWLOCK_RELEASED(sem, !shared);
#endif
#ifndef AXRT_HELGRIND
    (void)outermost;
#endif
}

#endif /* EXEC_SANITIZER_H */

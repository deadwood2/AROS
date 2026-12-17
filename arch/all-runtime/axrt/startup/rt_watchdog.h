/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: AxRT: the start watchdog, rt_watchdog.c
*/

#ifndef RT_WATCHDOG_H
#define RT_WATCHDOG_H

struct ExecBase;

/* How far the start of a program has come */
enum rt_start_phase
{
    RT_START_BOOT = 1,  /* the Exec bootstrap thread starts the modules */
    RT_START_DOS,       /* waiting for the program process of the DOS boot */
    RT_START_SETUP,     /* the program process prepares the program */
    RT_START_DONE       /* the program runs its own code */
};

void rt_watchdog_arm(void);
void rt_watchdog_phase(enum rt_start_phase phase);
void rt_watchdog_module(const char *name);
void rt_watchdog_exec(const char *path, struct ExecBase *sysbase);

#endif /* RT_WATCHDOG_H */

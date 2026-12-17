/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.
*/

#ifndef X11_HOTKEYS_H
#define X11_HOTKEYS_H

/*
 * Global hotkeys: commodities.library sends the hotkeys of its active
 * brokers to this public port of the x11 task, which grabs them on the X
 * root window (arch/all-hosted/hidd/x11/x11_hotkeys.c). Without the port
 * (no X11) nothing is sent.
 */

#include <exec/ports.h>

#define AXRT_HOTKEY_PORT "AxRT X11 hotkeys"

/* A key that a filter of an active broker takes: rawkey code and the
   qualifiers of the event, as commodities' MatchIX() accepts them */
struct HostHotkey
{
    UWORD Code;
    UWORD Qualifier;
};

/* The whole set, replacing the previous one; one AllocVec() block that the
   x11 task frees */
struct HostHotkeyMsg
{
    struct Message    Msg;
    ULONG             Count;
    struct HostHotkey Keys[];
};

#endif

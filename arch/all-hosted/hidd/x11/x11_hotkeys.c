/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: X11 hidd. Commodity hotkeys while another X11 program has the focus.
*/

/*
 * X11 gives a program only the keys pressed in its own windows, while on
 * the Amiga a commodity hotkey works whatever window is active.
 * commodities.library sends the hotkeys of its active brokers (rawkey code
 * and qualifiers) to the public port AXRT_HOTKEY_PORT of this task. The task
 * grabs each of them on the root window, with every combination of NumLock
 * and ScrollLock, which the hotkeys do not care about. With the focus in
 * another program the grabbed key comes here as an event for the root
 * window; the task gives it to input.device (IND_WRITEEVENT), where
 * commodities finds it like a key pressed in one of our windows. With the
 * focus in one of our windows X delivers the key to it as usual
 * (owner_events).
 *
 * Keys go from X keycodes to rawkeys the way the keyboard driver translates
 * them (xkey2hidd()), and qualifier bits to X modifier masks through the
 * keycodes of the qualifier keys in the modifier mapping. A hotkey whose
 * qualifiers have no X modifier, or that another X client has grabbed
 * already, is left out. AltGr (ISO_Level3_Shift), which the keyboard driver
 * gives as right Alt for the third level of a key, is no qualifier here: a
 * grab with it would take the letters it types in other programs.
 */

#include "x11_debug.h"

#include <proto/exec.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <exec/memory.h>

#include <X11/keysym.h>

#include <string.h>

#include "x11_types.h"
#include "x11.h"
#include "x11_hostlib.h"
#include "../../../all-runtime/hidd/x11/x11_hotkeys.h"
#include "../../../../rom/devs/keyboard/abstractkeycodes.h"

WORD xkey2hidd(XKeyEvent *xk, struct x11_staticdata *xsd);

#define MAX_GRABS   1024
#define IO_SLOTS    8

/* X_GrabKey, see X11/Xproto.h */
#define X_GRABKEY_REQUEST   33

struct Grab
{
    KeyCode         keycode;
    unsigned int    mods;       /* without the lock variants */
};

static struct MsgPort *hotkey_port;
static struct HostHotkeyMsg *hotkeys;      /* the set to grab */
static Window root;

static WORD rawkey[256];                   /* by X keycode, -1: none */
static unsigned int qualmask[8];           /* X mask of qualifier bit i (rawkey 0x60 + i) */
static unsigned int lockmask[4];           /* NumLock, ScrollLock combinations */
static int locks;

static struct Grab grabs[MAX_GRABS];
static int ngrabs;
static unsigned int grab_lockmask[4];      /* lock combinations the grabs were made with */
static int grab_locks;

static struct MsgPort *io_port;
static struct IOStdReq *io[IO_SLOTS];
static struct InputEvent io_event[IO_SLOTS];
static BOOL io_busy[IO_SLOTS], io_open;

static KeyCode release_keycode;
static Time release_time;

/* Set by MyErrorHandler() (x11_init.c) when an XGrabKey() fails */
volatile int x11hotkeys_trap_armed;
volatile int x11hotkeys_trap_failed;

int x11hotkeys_error(Display *display, XErrorEvent *ev)
{
    if (!__atomic_load_n(&x11hotkeys_trap_armed, __ATOMIC_ACQUIRE) || ev->request_code != X_GRABKEY_REQUEST ||
            ev->error_code != BadAccess)
        return 0;
    __atomic_store_n(&x11hotkeys_trap_failed, 1, __ATOMIC_RELEASE);
    return 1;
}

/****************************************************************************************/

ULONG x11hotkeys_init(struct x11_staticdata *xsd)
{
    ULONG sigs = 0;

    LOCK_X11
    root = XCALL(XRootWindow, xsd->display, XCALL(XDefaultScreen, xsd->display));
    UNLOCK_X11

    if ((hotkey_port = CreateMsgPort()))
    {
        hotkey_port->mp_Node.ln_Name = AXRT_HOTKEY_PORT;
        hotkey_port->mp_Node.ln_Pri = 0;
        AddPort(hotkey_port);
        sigs |= 1L << hotkey_port->mp_SigBit;
    }
    if ((io_port = CreateMsgPort()))
        sigs |= 1L << io_port->mp_SigBit;

    return sigs;
}

/* The rawkey of X keycode kc as the keyboard driver gives it, -1 for AltGr */
static WORD hotkey_rawkey(struct x11_staticdata *xsd, XKeyEvent *ev, int kc)
{
    KeySym ks;

    LOCK_X11
    ks = XCALL(XkbKeycodeToKeysym, xsd->display, kc, 0, 0);
    UNLOCK_X11
    if (ks == XK_ISO_Level3_Shift)
        return -1;
    ev->keycode = kc;
    ev->state = 0;
    return xkey2hidd(ev, xsd);
}

/* Rawkeys of the X keycodes and the X masks of the qualifiers and locks */
static VOID read_keyboard(struct x11_staticdata *xsd)
{
    XModifierKeymap *map;
    XKeyEvent ev;
    KeyCode numlock, scrolllock;
    unsigned int num = 0, scroll = 0;
    int min = 8, max = 255, kc, m, k;

    memset(&ev, 0, sizeof(ev));
    ev.type = KeyPress;
    ev.display = xsd->display;

    LOCK_X11
    XCALL(XDisplayKeycodes, xsd->display, &min, &max);
    UNLOCK_X11

    for (kc = 0; kc < 256; kc++)
        rawkey[kc] = kc < min || kc > max ? -1 : hotkey_rawkey(xsd, &ev, kc);

    memset(qualmask, 0, sizeof(qualmask));
    LOCK_X11
    numlock = XCALL(XKeysymToKeycode, xsd->display, XK_Num_Lock);
    scrolllock = XCALL(XKeysymToKeycode, xsd->display, XK_Scroll_Lock);
    if ((map = XCALL(XGetModifierMapping, xsd->display)))
    {
        for (m = 0; m < 8; m++)
        {
            for (k = 0; k < map->max_keypermod; k++)
            {
                KeyCode code = map->modifiermap[m * map->max_keypermod + k];

                if (!code)
                    continue;
                if (rawkey[code] >= AKC_QUALIFIERS_FIRST && rawkey[code] <= AKC_QUALIFIERS_LAST)
                    qualmask[rawkey[code] - AKC_QUALIFIERS_FIRST] |= 1U << m;
                if (code == numlock)
                    num |= 1U << m;
                if (code == scrolllock)
                    scroll |= 1U << m;
            }
        }
        XCALL(XFreeModifiermap, map);
    }
    UNLOCK_X11

    /* a mask that also means a qualifier is no lock */
    for (k = 0; k < 8; k++)
    {
        num &= ~qualmask[k];
        scroll &= ~qualmask[k];
    }
    locks = 0;
    lockmask[locks++] = 0;
    if (num)
        lockmask[locks++] = num;
    if (scroll)
        lockmask[locks++] = scroll;
    if (num && scroll)
        lockmask[locks++] = num | scroll;
}

static VOID grab_variants(struct x11_staticdata *xsd, struct Grab *g, BOOL grab, unsigned int *masks, int count)
{
    int i;

    for (i = 0; i < count; i++)
    {
        if (grab)
            XCALL(XGrabKey, xsd->display, g->keycode, g->mods | masks[i], root, True, GrabModeAsync, GrabModeAsync);
        else
            XCALL(XUngrabKey, xsd->display, g->keycode, g->mods | masks[i], root);
    }
}

static BOOL find_grab(struct Grab *list, int count, struct Grab *g)
{
    int i;

    for (i = 0; i < count; i++)
        if (list[i].keycode == g->keycode && list[i].mods == g->mods)
            return TRUE;
    return FALSE;
}

/* Grabs for the current set. The old grabs go with the lock combinations
   they were made with (a mapping change may have moved NumLock), then every
   wanted key is grabbed with the current ones */
static VOID update_grabs(struct x11_staticdata *xsd)
{
    struct Grab *want;
    int nwant = 0, i, kc, b;

    if (!(want = AllocVec(MAX_GRABS * sizeof(struct Grab), MEMF_ANY)))
        return;

    for (i = 0; hotkeys && i < (int)hotkeys->Count; i++)
    {
        struct Grab g;
        BOOL ok = TRUE;

        g.mods = 0;
        for (b = 0; b < 8; b++)
        {
            if (!(hotkeys->Keys[i].Qualifier & (1 << b)))
                continue;
            if (!qualmask[b])
                ok = FALSE;
            g.mods |= qualmask[b];
        }
        if (!ok)
            continue;
        for (kc = 0; kc < 256 && nwant < MAX_GRABS; kc++)
        {
            if (rawkey[kc] != hotkeys->Keys[i].Code)
                continue;
            g.keycode = kc;
            if (!find_grab(want, nwant, &g))
                want[nwant++] = g;
        }
    }

    LOCK_X11
    for (i = 0; i < ngrabs; i++)
        grab_variants(xsd, &grabs[i], FALSE, grab_lockmask, grab_locks);

    ngrabs = 0;
    memcpy(grab_lockmask, lockmask, sizeof(grab_lockmask));
    grab_locks = locks;
    for (i = 0; i < nwant; i++)
    {
        /* all lock variants or none: a hotkey should not depend on NumLock */
        __atomic_store_n(&x11hotkeys_trap_failed, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&x11hotkeys_trap_armed, 1, __ATOMIC_RELEASE);
        grab_variants(xsd, &want[i], TRUE, lockmask, locks);
        XCALL(XSync, xsd->display, False);
        __atomic_store_n(&x11hotkeys_trap_armed, 0, __ATOMIC_RELEASE);
        if (__atomic_load_n(&x11hotkeys_trap_failed, __ATOMIC_ACQUIRE))
        {
            grab_variants(xsd, &want[i], FALSE, lockmask, locks);
            bug("[X11] hotkey (keycode %d, modifiers 0x%x) belongs to another X client\n", want[i].keycode,
                    want[i].mods);
            continue;
        }
        grabs[ngrabs++] = want[i];
    }
    XCALL(XFlush, xsd->display);
    UNLOCK_X11

    FreeVec(want);
}

VOID x11hotkeys_handle_signals(struct x11_staticdata *xsd)
{
    struct HostHotkeyMsg *msg, *latest = NULL;
    struct Message *reply;
    int i;

    /* the newest set replaces the others */
    while (hotkey_port && (msg = (struct HostHotkeyMsg *)GetMsg(hotkey_port)))
    {
        if (latest)
            FreeVec(latest);
        latest = msg;
    }
    if (latest)
    {
        if (hotkeys)
            FreeVec(hotkeys);
        hotkeys = latest;
        read_keyboard(xsd);
        update_grabs(xsd);
    }

    /* input.device is done with these events. The replies leave the port
       only here: WaitIO() would take a reply out of the port a second time */
    while (io_port && (reply = GetMsg(io_port)))
        for (i = 0; i < IO_SLOTS; i++)
            if ((struct Message *)io[i] == reply)
                io_busy[i] = FALSE;
}

/* The keyboard map changed (MappingNotify): grab the keys again */
VOID x11hotkeys_mapping_changed(struct x11_staticdata *xsd)
{
    if (hotkeys && hotkeys->Count)
    {
        read_keyboard(xsd);
        update_grabs(xsd);
    }
}

/****************************************************************************************/

static BOOL open_input(VOID)
{
    int i;

    if (io_open)
        return TRUE;
    if (!io_port)
        return FALSE;
    for (i = 0; i < IO_SLOTS; i++)
        if (!(io[i] = (struct IOStdReq *)CreateIORequest(io_port, sizeof(struct IOStdReq))))
            return FALSE;
    if (OpenDevice("input.device", 0, (struct IORequest *)io[0], 0))
        return FALSE;
    for (i = 1; i < IO_SLOTS; i++)
    {
        io[i]->io_Device = io[0]->io_Device;
        io[i]->io_Unit = io[0]->io_Unit;
    }
    io_open = TRUE;
    return TRUE;
}

/* A key with that rawkey code is down in the XQueryKeymap() bit vector */
static BOOL rawkey_down(const char *keys, WORD code)
{
    int kc;

    for (kc = 0; kc < 256; kc++)
        if (rawkey[kc] == code && (keys[kc >> 3] & (1 << (kc & 7))))
            return TRUE;
    return FALSE;
}

/* Qualifiers of a grabbed key from the X state. When the left and right key
   of a pair (Shift, Alt, Amiga) share one X modifier, the keys held down
   tell which of them it is */
static UWORD event_qualifiers(struct x11_staticdata *xsd, unsigned int state, UWORD code, BOOL repeat)
{
    UWORD qual = 0;
    char keys[32];
    BOOL have_keys = FALSE;
    int b;

    for (b = 0; b < 8; b++)
        if (qualmask[b] && (state & qualmask[b]))
            qual |= 1 << b;

    for (b = 1; b < 8; b += 2)
    {
        UWORD left = 1 << (b - 1), right = 1 << b;
        BOOL down_left, down_right;

        if (b == 3 || !(qual & left) || !(qual & right) || qualmask[b] != qualmask[b - 1])
            continue;
        if (!have_keys)
        {
            memset(keys, 0, sizeof(keys));
            LOCK_X11
            XCALL(XQueryKeymap, xsd->display, keys);
            UNLOCK_X11
            have_keys = TRUE;
        }
        down_left = rawkey_down(keys, AKC_QUALIFIERS_FIRST + b - 1);
        down_right = rawkey_down(keys, AKC_QUALIFIERS_FIRST + b);
        qual &= ~(left | right);
        if (down_right)
            qual |= right;
        if (down_left || !down_right)
            qual |= left;
    }
    if (isNumericPad(code))
        qual |= IEQUALIFIER_NUMERICPAD;
    if (repeat)
        qual |= IEQUALIFIER_REPEAT;
    return qual;
}

BOOL x11hotkeys_handle_event(struct x11_staticdata *xsd, XEvent *event)
{
    XKeyEvent *xk = &event->xkey;
    WORD code;
    BOOL repeat;
    int i;

    if ((event->type != KeyPress && event->type != KeyRelease) || !root || xk->window != root)
        return FALSE;

    /* An auto-repeated key comes as a release and a press at the same time.
       Commodities take presses only, so releases stop here */
    if (event->type == KeyRelease)
    {
        release_keycode = xk->keycode;
        release_time = xk->time;
        return TRUE;
    }
    repeat = (xk->keycode == release_keycode && xk->time == release_time);

    if (xk->keycode > 255 || (code = rawkey[xk->keycode]) < 0 || !open_input())
        return TRUE;

    for (i = 0; i < IO_SLOTS && io_busy[i]; i++)
        ;
    if (i == IO_SLOTS)
    {
        bug("[X11] hotkey dropped, input.device is busy\n");
        return TRUE;
    }

    memset(&io_event[i], 0, sizeof(struct InputEvent));
    io_event[i].ie_Class = IECLASS_RAWKEY;
    io_event[i].ie_Code = code;
    io_event[i].ie_Qualifier = event_qualifiers(xsd, xk->state, code, repeat);
    io[i]->io_Command = IND_WRITEEVENT;
    io[i]->io_Data = &io_event[i];
    io[i]->io_Length = sizeof(struct InputEvent);
    io[i]->io_Flags = 0;
    SendIO((struct IORequest *)io[i]);
    io_busy[i] = TRUE;

    return TRUE;
}

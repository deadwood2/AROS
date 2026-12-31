/*
    Copyright (C) 2022, The AROS Development Team. All rights reserved.
*/

#include <stdio.h>
#include <stdlib.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <proto/dos.h>
#include <proto/workbench.h>
#include <dos/dostags.h>

#include <intuition/intuition.h>
#include <graphics/utf8text.h>
#include <dos/hostnames.h>

#include "intuition_intern.h"
#include "inputhandler.h"
#include "intuition_x.h"


/****************************************************************************************/
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <string.h>
#include <unistd.h>
#include "../../arch/all-runtime/hidd/x11/x11_intui_bridge.h"
#define X11_TYPES_H
#include "../../arch/all-hosted/hidd/x11/x11.h"

#define INTUIXWINDOWCLASS "AxRT_Window"

enum
{
    ATOM_WM_CHANGE_STATE,
    ATOM_WM_DELETE_WINDOW,
    ATOM_WM_STATE,
    ATOM_WM_PROTOCOLS,

    ATOM__NET_CLOSE_WINDOW,
    ATOM__NET_ACTIVE_WINDOW,
    ATOM__NET_RESTACK_WINDOW,
    ATOM__NET_MOVERESIZE_WINDOW,
    ATOM__NET_WM_WINDOW_TYPE,
    ATOM__NET_WM_WINDOW_TYPE_DESKTOP,
    ATOM__NET_WM_WINDOW_TYPE_NORMAL,
    ATOM__NET_WM_WINDOW_TYPE_DOCK,
    ATOM__NET_WM_STATE,
    ATOM__NET_WM_STATE_SKIP_TASKBAR,
    ATOM__NET_WM_STATE_SKIP_PAGER,
    ATOM__NET_WM_NAME,
    ATOM__NET_WM_ICON,
    ATOM_UTF8_STRING,

    ATOM__MOTIF_WM_HINTS,

    ATOM__IWM_SCREEN_TITLE,

    ATOM_XdndAware,

    ATOM__AXRT_WINDOW,

    ATOM__NET_SUPPORTED,
    ATOM__NET_WM_MOVERESIZE,

    ATOM_LAST
};

#define GRAVITY_NORTHWEST   (1 << 0)
#define GRAVITY_STATIC      10
#define VALID_X             (1 << 8)
#define VALID_Y             (1 << 9)
#define VALID_WIDTH         (1 << 10)
#define VALID_HEIGHT        (1 << 11)
#define CLIENT_PAGER        (1 << 13)

#define likely(x)           __builtin_expect(!!(x), 1)

/* _MOTIF_WM_HINTS (Motif MwmUtil.h) */
#define MWM_HINTS_FUNCTIONS     (1L << 0)
#define MWM_HINTS_DECORATIONS   (1L << 1)
#define MWM_FUNC_RESIZE         (1L << 1)
#define MWM_FUNC_MOVE           (1L << 2)
#define MWM_FUNC_MINIMIZE       (1L << 3)
#define MWM_FUNC_MAXIMIZE       (1L << 4)
#define MWM_FUNC_CLOSE          (1L << 5)
#define MWM_DECOR_BORDER        (1L << 1)
#define MWM_DECOR_RESIZEH       (1L << 2)
#define MWM_DECOR_TITLE         (1L << 3)
#define MWM_DECOR_MENU          (1L << 4)
#define MWM_DECOR_MINIMIZE      (1L << 5)
#define MWM_DECOR_MAXIMIZE      (1L << 6)

static Atom atoms[ATOM_LAST];
static unsigned long *application_icon;
static int application_icon_length;
static Display *sendeventxd;

/* glibc: base name of the program's executable */
extern char *program_invocation_short_name;

static BOOL WSL_workaround = FALSE;

VOID int_activatewindowcall(struct Window *window, struct IntuitionBase *IntuitionBase);

/* Files dropped by another X11 program, on their way to the window's
   application (see HandleFromX11()) */
struct XDropDelivery
{
    struct IntuitionBase *ibase;
    struct Window        *window;
    struct XDropFiles    *files;
    WORD                 x, y;
};

/*
 * Hands dropped files to the application like Workbench hands it dropped
 * icons: an AppMessage to the window, if the window is an AppWindow.
 * SendAppWindowMessage() waits for the application's reply, so it runs in a
 * process of its own, not in input.device. The window is only compared with
 * the AppWindows, so it may have closed meanwhile.
 */
static void XDropDeliver(void)
{
    struct XDropDelivery *d = FindTask(NULL)->tc_UserData;
    struct DosLibrary *DOSBase = GetPrivIBase(d->ibase)->DOSBase;
    struct Library *WorkbenchBase;
    struct DateStamp ds;

    if ((WorkbenchBase = OpenLibrary("workbench.library", 0)))
    {
        /* The time of the drop as CurrentTime() gives it (X11 headers
           take that name for a constant) */
        DateStamp(&ds);
        SendAppWindowMessage(d->window, d->files->Count, d->files->Files, 0, d->x, d->y,
                (ds.ds_Days * 1440 + ds.ds_Minute) * 60 + ds.ds_Tick / TICKS_PER_SECOND,
                (ds.ds_Tick % TICKS_PER_SECOND) * (1000000 / TICKS_PER_SECOND));
        CloseLibrary(WorkbenchBase);
    }

    FreeVec(d->files);
    FreeVec(d);
}

static VOID StartDropDelivery(struct Window *win, struct FromX11Msg *msg, struct IntuitionBase *IntuitionBase)
{
    struct DosLibrary *DOSBase = GetPrivIBase(IntuitionBase)->DOSBase;
    struct XDropDelivery *d;

    if (!DOSBase)
        GetPrivIBase(IntuitionBase)->DOSBase = DOSBase = (struct DosLibrary *)TaggedOpenLibrary(TAGGEDOPEN_DOS);

    if (DOSBase && (d = AllocVec(sizeof(struct XDropDelivery), MEMF_ANY)))
    {
        d->ibase = IntuitionBase;
        d->window = win;
        d->files = msg->Data;
        d->x = msg->LeftEdge - win->LeftEdge - win->WScreen->LeftEdge;
        d->y = msg->TopEdge - win->TopEdge - win->WScreen->TopEdge;

        if (CreateNewProcTags(NP_Entry, (IPTR)XDropDeliver, NP_Name, (IPTR)"Intuition drop", NP_UserData, (IPTR)d,
                TAG_DONE))
            return;
        FreeVec(d);
    }

    FreeVec(msg->Data);
}

static struct Window *FindWindow(struct IntuitionBase *IntuitionBase, Window xwindow)
{
    struct Window *win;

    if (!IntuitionBase->ActiveScreen)
        return NULL;

    for (win = IntuitionBase->ActiveScreen->FirstWindow; win; win = win->NextWindow)
    {
        if (((struct IntWindow *)win)->XWindow == xwindow)
            return win;
    }

    return NULL;
}

/****************************************************************************************/

/* A later FROMX11_WINDOWPOSSIZE of the same X window in the list */
static BOOL LaterPosSize(struct List *list, Window xwindow)
{
    struct FromX11Msg *msg;

    ForeachNode(list, msg)
        if (msg->type == FROMX11_WINDOWPOSSIZE && msg->xwindow == xwindow)
            return TRUE;
    return FALSE;
}

/* The window with the focus becomes active. int_activatewindow() refuses that
   while a gadget of another window is active: the input handler then ends the
   gadget, as it does for a click in this window, or waits until the mouse
   lets a gadget of the window frame go */
static VOID ActivateFocusWindow(struct Window *win, struct IIHData *iihdata, struct IntuitionBase *IntuitionBase)
{
    if (iihdata->ActiveGadget && iihdata->GadgetInfo.gi_Window != win)
        iihdata->FocusWindow = win;
    else
        int_activatewindowcall(win, IntuitionBase);
}

VOID HandleFromX11(struct IntuitionBase *IntuitionBase)
{
    struct MsgPort *port = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->intuition_port;
    struct IIHData *iihdata = (struct IIHData *)GetPrivIBase(IntuitionBase)->InputHandler->is_Data;
    struct FromX11Msg *msg;
    struct List batch;

    /* A window manager resizes a window up to some 25 times a second while
       the user drags its border, and every step costs a redraw of the frame
       here. Steps that pile up behind a busy input.device delayed the
       window more and more, and starved the program drawing in it (all X
       calls share one lock). Only the last position and size of a window
       matter: take what the port holds and skip the older ones. */
    NEWLIST(&batch);
    while ((msg = (struct FromX11Msg *)GetMsg(port)))
        AddTail(&batch, (struct Node *)msg);

    while ((msg = (struct FromX11Msg *)RemHead(&batch)))
    {
        struct Window *win = FindWindow(IntuitionBase, msg->xwindow);

        if (msg->type == FROMX11_WINDOWPOSSIZE && LaterPosSize(&batch, msg->xwindow))
        {
            FreeMem(msg, sizeof(struct FromX11Msg));
            continue;
        }

        switch(msg->type)
        {
        case(FROMX11_WINDOWBITMAPRESIZED):
        {
            if (win)
            {
                /* Width */
                win->RPort->BitMap->BytesPerRow = ((msg->Width + 15) >> 3) & ~0x1;

                win->RPort->Layer->parent->bounds.MaxX = msg->Width - 1;
                win->RPort->Layer->parent->visibleshape->bounds.MaxX = msg->Width - 1;
                win->RPort->Layer->parent->visibleshape->RegionRectangle->bounds.MaxX = msg->Width - 1;
                win->RPort->Layer->parent->VisibleRegion->bounds.MaxX = msg->Width - 1;
                win->RPort->Layer->parent->Width = msg->Width;

                win->RPort->Layer->VisibleRegion->bounds.MaxX = msg->Width - 1;
                win->RPort->Layer->VisibleRegion->RegionRectangle->bounds.MaxX = msg->Width - 1;

                /* Height */
                win->RPort->BitMap->Rows = msg->Height;

                win->RPort->Layer->parent->bounds.MaxY = msg->Height - 1;
                win->RPort->Layer->parent->visibleshape->bounds.MaxY = msg->Height - 1;
                win->RPort->Layer->parent->visibleshape->RegionRectangle->bounds.MaxY = msg->Height - 1;
                win->RPort->Layer->parent->VisibleRegion->bounds.MaxY = msg->Height - 1;
                win->RPort->Layer->parent->Height = msg->Height;

                win->RPort->Layer->VisibleRegion->bounds.MaxY = msg->Height - 1;
                win->RPort->Layer->VisibleRegion->RegionRectangle->bounds.MaxY = msg->Height - 1;

            }
            break;
        }
        case(FROMX11_WINDOWPOSSIZE):
        {
            if (win)
            {
                Display *xd =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
                int dest_x, dest_y;
                Window child;

                /* Translate (0, 0) position of XWindow into screen coordinates */
                XTranslateCoordinates(xd, msg->xwindow, RootWindow(xd, DefaultScreen(xd)), 0, 0, &dest_x, &dest_y, &child);

                if (win->Width == msg->Width && win->Height == msg->Height)
                {
                    /* Only move */
                    DoMoveSizeWindow(win, (WORD)dest_x, (WORD)dest_y, win->Width, win->Height, FALSE, IntuitionBase);
                }
                else if (dest_x != win->LeftEdge || dest_y != win->TopEdge)
                {
                    /* The window manager moved and resized the window at once:
                       maximised (from its frame, a key or the panel), or back */
                    DoMoveSizeWindow(win, (WORD)dest_x, (WORD)dest_y, msg->Width, msg->Height, TRUE, IntuitionBase);
                }
                else
                {
                    /* Only re-size */
                    DoMoveSizeWindow(win, win->LeftEdge, win->TopEdge, msg->Width, msg->Height, TRUE, IntuitionBase);
                }
            }
            break;
        }
        case(FROMX11_DROP):
        {
            if (win)
                StartDropDelivery(win, msg, IntuitionBase);
            else
                FreeVec(msg->Data);
            break;
        }
        case(FROMX11_CLOSEWINDOW):
        {
            /* A window in the frame of the window manager closes from there
               only when it asked for a close gadget (the frame offers no close
               button then, but the window manager may still ask) */
            if (win && IW(win)->HostDecoration && !(IW(win)->HostFlags & WFLG_CLOSEGADGET))
                win = NULL;
            if (win) ih_fire_intuimessage(win,
                                 IDCMP_CLOSEWINDOW,
                                 0,
                                 win,
                                 IntuitionBase);
            break;
        }
        case(FROMX11_FOCUS):
        {
            iihdata->FocusWindow = NULL;
            if (win)
            {
                /* Check for WINDOWACTIVE flag. By the time roundtrip completed, window state might have changed */
                if ((msg->In) && !(win->Flags & WFLG_WINDOWACTIVE))
                {
                    ActivateFocusWindow(win, iihdata, IntuitionBase);
                }
                if ((!msg->In) && (win->Flags & WFLG_WINDOWACTIVE))
                {
                    ULONG lock;
                    struct Window *oldactive;

                    /* Code taken from ActivateWindow
                       Code in #if 0 / #endif blocks is left for comparison with origal code only. The assuption is
                       that activation of window has/will have taken care off all screen title operations, thus they
                       are disabled in deactivation code path. */
                    lock = LockIBase(0UL);
                    oldactive = IntuitionBase->ActiveWindow == win ? win : NULL;

                    if (oldactive)
                    {
#if 0
                        struct IntScreen *scr = NULL;
#endif

                        IntuitionBase->ActiveWindow = NULL;

                        ih_fire_intuimessage(oldactive,
                                    IDCMP_INACTIVEWINDOW,
                                    0,
                                    oldactive,
                                    IntuitionBase);

#if 0
                        scr = GetPrivScreen(oldactive->WScreen);
                        scr->Screen.Title = scr->Screen.DefaultTitle;
#endif
                    }

                    UnlockIBase(lock);

                    if (oldactive)
                    {
                        AROS_ATOMIC_AND(oldactive->Flags, ~WFLG_WINDOWACTIVE);

                        int_refreshwindowframe(oldactive, REFRESHGAD_BORDER, 0, IntuitionBase);
#if 0
                        if (!window || oldactive->WScreen != window->WScreen)
                            RenderScreenBar(oldactive->WScreen, FALSE, IntuitionBase);
#endif
                    }

                }
            }
            break;
        }
        default:
            break;
        }

        FreeMem(msg, sizeof(struct FromX11Msg));
    }
}

static APTR old_WhichLayer;
static struct IntuitionBase *whichlayer_ibase;
static struct Layer *WhichLayerAt_X11(struct Screen *scr, LONG x, LONG y, struct IntuitionBase *IntuitionBase);

/*
 * Every window here has its own Layer_Info (and X window), so the generic
 * WhichLayer() finds nothing on a screen's LayerInfo. For a screen, ask the X
 * server which window is at that point instead; other Layer_Infos (the ones
 * inside windows) keep the original function. Installed with SetFunction().
 */
static struct Layer *axrt_WhichLayer(struct Layer_Info *li, LONG x, LONG y, struct Library *LayersBase)
{
    struct IntuitionBase *IntuitionBase = whichlayer_ibase;
    struct Screen *scr;

    for (scr = IntuitionBase->FirstScreen; scr; scr = scr->NextScreen)
        if (&scr->LayerInfo == li)
            return WhichLayerAt_X11(scr, x, y, IntuitionBase);

    return ((struct Layer *(*)(struct Layer_Info *, LONG, LONG, struct Library *))old_WhichLayer)(li, x, y, LayersBase);
}

static unsigned long iconword(const unsigned char *bytes)
{
    return (unsigned long)bytes[0] | (unsigned long)bytes[1] << 8 |
           (unsigned long)bytes[2] << 16 | (unsigned long)bytes[3] << 24;
}

/* AXRT_WINDOW_ICON names a file of little-endian EWMH CARDINALs: one
   width, height and a row-major array of ARGB pixels. Xlib needs one
   unsigned long for each 32-bit property value, including on LP64. */
static void loadapplicationicon(void)
{
    const char *path = getenv("AXRT_WINDOW_ICON");
    FILE *file;
    unsigned char dimensions[8], pixel[4];
    unsigned int width, height;
    unsigned long *icon;
    int length, i;

    if (!path || !(file = fopen(path, "rb")))
        return;

    if (fread(dimensions, sizeof(dimensions), 1, file) == 1)
    {
        width = iconword(dimensions);
        height = iconword(dimensions + 4);
        if (width > 0 && width <= 128 && height > 0 && height <= 128)
        {
            length = 2 + width * height;
            if ((icon = malloc(length * sizeof(*icon))))
            {
                icon[0] = width;
                icon[1] = height;
                for (i = 2; i < length && fread(pixel, sizeof(pixel), 1, file) == 1; ++i)
                    icon[i] = iconword(pixel);

                if (i == length && fgetc(file) == EOF && !ferror(file))
                {
                    application_icon = icon;
                    application_icon_length = length;
                }
                else
                    free(icon);
            }
        }
    }
    fclose(file);
}

VOID StartupIntuitionX(struct IntuitionBase *IntuitionBase)
{
    struct Task *x11task = NULL;

    while ((x11task = FindTask("x11hidd task")) == NULL); // FindTask does not seem to work correctly in SMP!!
    GetPrivIBase(IntuitionBase)->intuixchng = x11task->tc_UserData;
    struct MsgPort *port = CreateMsgPort();
    FreeSignal(port->mp_SigBit);
    port->mp_SigBit  = -1;
    port->mp_Flags   = PA_IGNORE;
    port->mp_SigTask = NULL;
    ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->intuition_port = port;
    GetPrivIBase(IntuitionBase)->SBarScreen = NULL;

    /* Use separate Display to send events. If the same display used as one for receiving, sometimes events are not
       send immediately, even with XFlush() */
    sendeventxd = XOpenDisplay(NULL);

    loadapplicationicon();

    /* Cache Atoms */
    Display *xd = sendeventxd;

    atoms[ATOM_WM_CHANGE_STATE]             = XInternAtom(xd, "WM_CHANGE_STATE",                True);
    atoms[ATOM_WM_STATE]                    = XInternAtom(xd, "WM_STATE",                       True);
    atoms[ATOM_WM_PROTOCOLS]                = XInternAtom(xd, "WM_PROTOCOLS",                   True);

    atoms[ATOM__NET_CLOSE_WINDOW]           = XInternAtom(xd, "_NET_CLOSE_WINDOW",              True);
    atoms[ATOM__NET_ACTIVE_WINDOW]          = XInternAtom(xd, "_NET_ACTIVE_WINDOW",             True);
    atoms[ATOM__NET_RESTACK_WINDOW]         = XInternAtom(xd, "_NET_RESTACK_WINDOW",            True);
    atoms[ATOM__NET_MOVERESIZE_WINDOW]      = XInternAtom(xd, "_NET_MOVERESIZE_WINDOW",         True);
    /* Created when missing: the properties of the windows and their values,
       which the X server rejects with BadAtom for an atom it does not have
       (a server without a window manager), and a window manager started
       after the program still finds the types, titles, states and hints */
    atoms[ATOM_WM_DELETE_WINDOW]            = XInternAtom(xd, "WM_DELETE_WINDOW",               False);
    atoms[ATOM__NET_WM_WINDOW_TYPE]         = XInternAtom(xd, "_NET_WM_WINDOW_TYPE",            False);
    atoms[ATOM__NET_WM_WINDOW_TYPE_DESKTOP] = XInternAtom(xd, "_NET_WM_WINDOW_TYPE_DESKTOP",    False);
    atoms[ATOM__NET_WM_WINDOW_TYPE_NORMAL]  = XInternAtom(xd, "_NET_WM_WINDOW_TYPE_NORMAL",     False);
    atoms[ATOM__NET_WM_WINDOW_TYPE_DOCK]    = XInternAtom(xd, "_NET_WM_WINDOW_TYPE_DOCK",       False);
    atoms[ATOM__NET_WM_STATE]               = XInternAtom(xd, "_NET_WM_STATE",                  False);
    atoms[ATOM__NET_WM_STATE_SKIP_TASKBAR]  = XInternAtom(xd, "_NET_WM_STATE_SKIP_TASKBAR",     False);
    atoms[ATOM__NET_WM_STATE_SKIP_PAGER]    = XInternAtom(xd, "_NET_WM_STATE_SKIP_PAGER",       False);
    atoms[ATOM__NET_WM_NAME]                = XInternAtom(xd, "_NET_WM_NAME",                   False);
    atoms[ATOM__NET_WM_ICON]                = XInternAtom(xd, "_NET_WM_ICON",                   False);
    atoms[ATOM_UTF8_STRING]                 = XInternAtom(xd, "UTF8_STRING",                    False);

    atoms[ATOM__MOTIF_WM_HINTS]             = XInternAtom(xd, "_MOTIF_WM_HINTS",                False);

    atoms[ATOM__IWM_SCREEN_TITLE]           = XInternAtom(xd, "_IWM_SCREEN_TITLE",              True);

    atoms[ATOM_XdndAware]                   = XInternAtom(xd, "XdndAware",                      False);

    atoms[ATOM__AXRT_WINDOW]                = XInternAtom(xd, "_AXRT_WINDOW",                   False);

    atoms[ATOM__NET_SUPPORTED]              = XInternAtom(xd, "_NET_SUPPORTED",                 True);
    atoms[ATOM__NET_WM_MOVERESIZE]          = XInternAtom(xd, "_NET_WM_MOVERESIZE",             True);

    if ((atoms[ATOM__NET_CLOSE_WINDOW] == None) && (atoms[ATOM__NET_MOVERESIZE_WINDOW] == None))
    {
        WSL_workaround = TRUE;
        bug("<<INFO>>: WSL workaround enabled in Intuition\n");
    }

    /* Screen-wide WhichLayer() through the X server (WhichLayer is LVO 22) */
    whichlayer_ibase = IntuitionBase;
    old_WhichLayer = SetFunction((struct Library *)GetPrivIBase(IntuitionBase)->LayersBase,
                                 -22 * LIB_VECTSIZE, (APTR)axrt_WhichLayer);
}


/****************************************************************************************/

static VOID sendxevent(XEvent *event, struct IntuitionBase *IntuitionBase)
{
    Display *xd = sendeventxd;
    XSendEvent(xd, RootWindow(xd, DefaultScreen(xd)), False, SubstructureNotifyMask | SubstructureRedirectMask, event);
    XFlush(xd);
}

/*
 * Whether the window manager has to be asked to close, move or resize a
 * window. An EWMH window manager names its check window in
 * _NET_SUPPORTING_WM_CHECK of the root window; without one nobody answers
 * the _NET_* requests, so they would be lost. The _NET_* atoms alone tell
 * nothing: any client may create them (xdotool, a window manager that has
 * quit). Asked each time, as a window manager may start or stop while the
 * program runs.
 */
BOOL askwm(void)
{
    Display *xd = sendeventxd;
    Atom check, type = None;
    int format = 0;
    unsigned long count = 0, extra = 0;
    unsigned char *data = NULL;
    BOOL running = FALSE;

    if (WSL_workaround)
        return FALSE;

    check = XInternAtom(xd, "_NET_SUPPORTING_WM_CHECK", True);
    if (check != None &&
        XGetWindowProperty(xd, RootWindow(xd, DefaultScreen(xd)), check, 0, 1, False, XA_WINDOW,
                           &type, &format, &count, &extra, &data) == Success)
    {
        running = (type == XA_WINDOW && format == 32 && count == 1);
        if (data)
            XFree(data);
    }

    return running;
}

VOID SendToWM_Close(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    Window w = IW(win)->XWindow;

    if (likely(askwm()))
    {
        XEvent event;

        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = w;
        event.xclient.message_type = atoms[ATOM__NET_CLOSE_WINDOW];
        event.xclient.format = 32;
        event.xclient.data.l[0] = 0; // FIXME eventTime;
        event.xclient.data.l[1] = 2; //Pager

        sendxevent(&event, IntuitionBase);
    }
    else
    {
        Display *xd = sendeventxd;
        XEvent event;

        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = w;
        event.xclient.message_type = atoms[ATOM_WM_PROTOCOLS];
        event.xclient.format = 32;
        event.xclient.data.l[0] = atoms[ATOM_WM_DELETE_WINDOW];
        event.xclient.data.l[1] = 0; // FIXME eventTime;

        XSendEvent(xd, w, False, NoEventMask, &event);
        XFlush(xd);
    }
}

/* Does the window manager list this atom in _NET_SUPPORTED of the root? */
static BOOL wm_supports(Atom atom)
{
    Display *xd = sendeventxd;
    Atom type = None, *list = NULL;
    int format = 0;
    unsigned long count = 0, extra = 0, i;
    BOOL found = FALSE;

    if (atom == None || atoms[ATOM__NET_SUPPORTED] == None)
        return FALSE;
    if (XGetWindowProperty(xd, RootWindow(xd, DefaultScreen(xd)), atoms[ATOM__NET_SUPPORTED], 0, 4096, False, XA_ATOM,
                           &type, &format, &count, &extra, (unsigned char **)&list) == Success && list)
    {
        if (type == XA_ATOM && format == 32)
            for (i = 0; i < count && !found; i++)
                found = (list[i] == atom);
        XFree(list);
    }
    return found;
}

/*
 * Hands an interactive move or resize of a window in the frame of Intuition
 * to the window manager (_NET_WM_MOVERESIZE): the window then moves and
 * resizes with its contents, as the windows of the desktop do, and no
 * outline is drawn on the root window (which a compositor would leave on
 * the screen). Only when a window manager runs and supports it and the left
 * button is still down (a quick click stays a click). The automatic grab of
 * the button press is given up first, on the display that got the press
 * (the one of the x11 HIDD). direction: 8 move, 4 bottom right corner.
 * TRUE when the window manager was asked.
 */
BOOL SendToWM_MoveResizeDrag(struct Window *win, LONG direction, struct IntuitionBase *IntuitionBase)
{
    Display *xd = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay;
    Window w = IW(win)->XWindow, root, child;
    int rx, ry, wx, wy;
    unsigned int mask = 0;
    XEvent event;

    if (!w || !askwm() || !wm_supports(atoms[ATOM__NET_WM_MOVERESIZE]))
        return FALSE;
    if (!XQueryPointer(xd, w, &root, &child, &rx, &ry, &wx, &wy, &mask) || !(mask & Button1Mask))
        return FALSE;

    XUngrabPointer(xd, CurrentTime);
    XSync(xd, False);

    memset(&event, 0, sizeof(event));
    event.xclient.type = ClientMessage;
    event.xclient.window = w;
    event.xclient.message_type = atoms[ATOM__NET_WM_MOVERESIZE];
    event.xclient.format = 32;
    event.xclient.data.l[0] = rx;
    event.xclient.data.l[1] = ry;
    event.xclient.data.l[2] = direction;
    event.xclient.data.l[3] = Button1;
    event.xclient.data.l[4] = 1; /* a normal application */

    sendxevent(&event, IntuitionBase);
    return TRUE;
}

VOID SendToWM_Activate(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    XEvent event;
    Window w = IW(win)->XWindow;

    memset(&event, 0, sizeof(event));
    event.xclient.type = ClientMessage;
    event.xclient.window = w;
    event.xclient.message_type = atoms[ATOM__NET_ACTIVE_WINDOW];
    event.xclient.format = 32;
    event.xclient.data.l[0] = 2; //Pager
    event.xclient.data.l[1] = 0; // FIXME eventTime;
    event.xclient.data.l[2] = 0; // FIXME current active

    sendxevent(&event, IntuitionBase);
}

VOID SendToWM_Restack(struct Window *win, WORD topbottom, struct IntuitionBase *IntuitionBase)
{
    if (atoms[ATOM__NET_RESTACK_WINDOW] != None)
    {
        XEvent event;
        Window w = IW(win)->XWindow;
        int detail;

        switch(topbottom)
        {
            case(-1): detail = BottomIf; break;
            case(1): detail = TopIf; break;
            default: detail = Opposite; break;
        }

        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = w;
        event.xclient.message_type = atoms[ATOM__NET_RESTACK_WINDOW];
        event.xclient.format = 32;
        event.xclient.data.l[0] = 2;
        event.xclient.data.l[1] = 0; /* absolute */
        event.xclient.data.l[2] = detail;

        sendxevent(&event, IntuitionBase);
    }
}

VOID SendToWM_Move(struct Window *win, WORD new_left, WORD new_top, struct IntuitionBase *IntuitionBase)
{
    Window w = IW(win)->XWindow;

    if (likely(askwm()))
    {
        XEvent event;

        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = w;
        event.xclient.message_type = atoms[ATOM__NET_MOVERESIZE_WINDOW];
        event.xclient.format = 32;
        /* A window in the frame of the window manager gives the place of
           the window itself, not of the frame (static gravity) */
        event.xclient.data.l[0] = CLIENT_PAGER | VALID_Y | VALID_X |
            (IW(win)->HostDecoration ? GRAVITY_STATIC : GRAVITY_NORTHWEST);
        event.xclient.data.l[1] = new_left;
        event.xclient.data.l[2] = new_top;

        sendxevent(&event, IntuitionBase);
    }
    else
    {
        Display *xd = sendeventxd;

        XMoveWindow(xd, w, new_left, new_top);
        XFlush(xd);
    }
}

VOID SendToWM_Resize(struct Window *win, WORD new_width, WORD new_height, struct IntuitionBase *IntuitionBase)
{
    Window w = IW(win)->XWindow;

    if (likely(askwm()))
    {
        XEvent event;

        memset(&event, 0, sizeof(event));
        event.xclient.type = ClientMessage;
        event.xclient.window = w;
        event.xclient.message_type = atoms[ATOM__NET_MOVERESIZE_WINDOW];
        event.xclient.format = 32;
        event.xclient.data.l[0] = CLIENT_PAGER | VALID_WIDTH | VALID_HEIGHT |
            (IW(win)->HostDecoration ? GRAVITY_STATIC : GRAVITY_NORTHWEST);
        event.xclient.data.l[1] = 0;
        event.xclient.data.l[2] = 0;
        event.xclient.data.l[3] = new_width;
        event.xclient.data.l[4] = new_height;

        sendxevent(&event, IntuitionBase);
    }
    else
    {
        Display *xd = sendeventxd;

        XResizeWindow(xd, w, new_width, new_height);
        XFlush(xd);
    }
}

VOID SendToWM_Minimize(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    XEvent event;
    Window w = IW(win)->XWindow;

    memset(&event, 0, sizeof(event));
    event.xclient.type = ClientMessage;
    event.xclient.window = w;
    event.xclient.message_type = atoms[ATOM_WM_CHANGE_STATE];
    event.xclient.format = 32;
    event.xclient.data.l[0] = IconicState;

    sendxevent(&event, IntuitionBase);
}

/****************************************************************************************/

static struct Layer *int_searchactivescreen(Window w, struct IntuitionBase *IntuitionBase)
{
    struct Window *win;

    for (win = IntuitionBase->ActiveScreen->FirstWindow; win; win = win->NextWindow)
        if (((struct IntWindow *)win)->XWindow == w)
            return win->WLayer;

    return NULL;
}

static struct Layer *int_searchchildren(Window w, struct IntuitionBase *IntuitionBase)
{
    struct Layer *l = NULL;
    Display *xd;
    Window root, child, parent;
    Window *children = NULL;
    int count, i;

    child = w;
    xd = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx

    XQueryTree(xd, child, &root, &parent, &children, &count);

    for (i = count - 1; i >= 0; i--)
    {
        child = children[i];

        l = int_searchactivescreen(child, IntuitionBase);

        if (!l)
            l = int_searchchildren(child, IntuitionBase);

        if (l)
            break;
    }

    XFree(children);
    return l;
}

static struct Layer *int_searchscreen(struct Screen *scr, Window w)
{
    struct Window *win;

    for (win = scr->FirstWindow; win; win = win->NextWindow)
        if (((struct IntWindow *)win)->XWindow == w)
            return win->WLayer;

    return NULL;
}

static struct Layer *int_searchscreenchildren(struct Screen *scr, Display *xd, Window w)
{
    struct Layer *l = NULL;
    Window root, parent, *children = NULL;
    unsigned int count = 0;
    int i;

    if (!XQueryTree(xd, w, &root, &parent, &children, &count))
        return NULL;

    for (i = (int)count - 1; i >= 0 && !l; i--)
    {
        l = int_searchscreen(scr, children[i]);
        if (!l)
            l = int_searchscreenchildren(scr, xd, children[i]);
    }

    if (children)
        XFree(children);
    return l;
}

/* Layer of the topmost window of this screen at screen position x, y */
static struct Layer *WhichLayerAt_X11(struct Screen *scr, LONG x, LONG y, struct IntuitionBase *IntuitionBase)
{
    struct Layer *l;
    Display *xd;
    Window root, child = 0;
    int dx, dy;

    xd = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay;
    root = RootWindow(xd, DefaultScreen(xd));

    /* The topmost child of the root at that point: a WM frame, or the window
       itself when it has no frame */
    if (!XTranslateCoordinates(xd, root, root, x + scr->LeftEdge, y + scr->TopEdge, &dx, &dy, &child) || !child)
        return NULL;

    if ((l = int_searchscreen(scr, child)))
        return l;

    return int_searchscreenchildren(scr, xd, child);
}

struct Layer *WhichLayer_X11(struct Layer_Info *li, LONG x, LONG y, struct IntuitionBase *IntuitionBase)
{
    struct Layer *l = NULL;
    Display *xd;
    Window root, child;
    int xt,yt,mask;

    xd = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx

    /* Find window under pointer, this is:
        a) outer WM border window or
        b) Intuition window itself in case it is BORDERLESS or
        c) Intuition window itself when runnig under Intuition as Window Manager
    */
    XQueryPointer(xd, RootWindow(xd, DefaultScreen(xd)), &root, &child, &xt, &yt, &xt, &yt, &mask);
    if (child == 0)
        return NULL;

    l = int_searchactivescreen(child, IntuitionBase);

    if (l)
        return l; /* This is case b) or c) */

    /* This is case a). Intuition window is most likely a child (inner X11 window) */
    l = int_searchchildren(child, IntuitionBase);

    return l;
}

/* background: the pixel of the window background, for the strip a resize
   adds (NOTY_WINBACKGROUND); NULL for a window that keeps its size */
static void int_completewindowopening(Window xw, struct BitMap *bm, WORD width, WORD height,
        struct BitMap **windowBitMap, struct Layer_Info **layerInfo, const unsigned long *background,
        BOOL hidden, struct IntuitionBase *IntuitionBase)
{
    struct MsgPort *port;
    struct intuixchng *intuixchng = (struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng;
    struct GfxBase *GfxBase = GetPrivIBase(IntuitionBase)->GfxBase;
    struct LayersBase *LayersBase = GetPrivIBase(IntuitionBase)->LayersBase;

    /* Create bitmap using this window */
    {
        struct TagItem xwindowtags [] =
        {
            {BMATags_Friend, (IPTR)bm },
            {BMATags_Private1, (IPTR)xw },
            {TAG_DONE}
        };
        (*windowBitMap) = AllocBitMap(width, height, bm->Depth,
                BMF_CHECKVALUE, (struct BitMap *)xwindowtags);
    }

    /* The bitmap registered the window with the x11 task (NOTY_WINCREATE);
       tell it the background and the size before the first ConfigureNotify */
    if (background)
    {
        port = CreateMsgPort();
        struct notify_msg msg;

        memset(&msg, 0, sizeof(msg));
        msg.notify_type = NOTY_WINBACKGROUND;
        msg.xdisplay = intuixchng->xdisplay;
        msg.xwindow = xw;
        msg.width = width;
        msg.height = height;
        msg.background = *background;
        msg.execmsg.mn_ReplyPort = port;
        PutMsg(intuixchng->x11task_notify_port, &msg.execmsg);
        WaitPort(msg.execmsg.mn_ReplyPort);
        GetMsg(msg.execmsg.mn_ReplyPort);
        DeleteMsgPort(port);
    }

    /*
     * How this works:
     * Previous call to AllocBitMap with BMATags_Private1 element got passed to x11gfx.hidd where
     * this window became the backing buffer of bitmap. Window was also registered with
     * NOTY_WINCREATE call (X11BM_InitPM->X11BM_NotifyFB). Sending the NOTY_MAPWINDOW message
     * will map the window reply. We will only continue once window is mapped (WaitPort below)
     * NOTE: this sequence requires OPTION_DELAYXWINMAPPING set in x11gfx.hidd.
     * A window opened with WA_Hidden stays unmapped: the program draws in it and
     * shows its contents some other way.
     */
    if (!hidden)
    {
        port = CreateMsgPort();
        struct notify_msg msg;

        msg.notify_type = NOTY_MAPWINDOW;
        msg.xdisplay = intuixchng->xdisplay;
        msg.xwindow = xw;
        msg.execmsg.mn_ReplyPort = port;
        PutMsg(intuixchng->x11task_notify_port, &msg.execmsg);
        WaitPort(msg.execmsg.mn_ReplyPort);
        GetMsg(msg.execmsg.mn_ReplyPort);
        DeleteMsgPort(port);
    }

    /* Create layer info */
    (*layerInfo) = AllocMem(sizeof(struct Layer_Info), MEMF_CLEAR);
    InitLayers(*layerInfo);
}

VOID OpenScreenBarXWindow(struct BitMap *screenBitmap, struct BitMap **barBitMap, struct Layer_Info **layerInfo,
        WORD width, WORD height, struct IntuitionBase *IntuitionBase, struct GfxBase *GfxBase,
        struct LayersBase * LayersBase)
{
    Display *xd;
    Window xw;
    int xs;
    XSizeHints *hints;
    XClassHint *classhint;
    struct MsgPort *port;
    struct intuixchng *intuixchng = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng);

    xd =  intuixchng->xdisplay; /* Use display owned by x11gfx */

    xs = DefaultScreen(xd);
    xw = XCreateSimpleWindow(xd, RootWindow(xd, xs), 0, 0, width, height, 0, BlackPixel(xd, xs), WhitePixel(xd, xs));

    XSelectInput(xd, xw, ButtonPressMask | ButtonReleaseMask | ExposureMask);

    hints = XAllocSizeHints();
    hints->flags |= PMaxSize | PMinSize | PPosition;
    hints->min_width = hints->max_width = width;
    hints->min_height = hints->max_height = height;
    XSetWMNormalHints(xd, xw, hints);
    XFree(hints);

    /* Set the window class */
    classhint = XAllocClassHint();
    classhint->res_name = "SBar_Window";
    classhint->res_class = INTUIXWINDOWCLASS;
    XSetClassHint(xd, xw, classhint);
    XFree(classhint);

    Atom value = atoms[ATOM__NET_WM_WINDOW_TYPE_DESKTOP];
    XChangeProperty(xd, xw, atoms[ATOM__NET_WM_WINDOW_TYPE], XA_ATOM, 32, PropModeReplace, (unsigned char *) &value, 1);

    int_completewindowopening(xw, screenBitmap, width, height, barBitMap, layerInfo, NULL, FALSE, IntuitionBase);
}

/* Window title for the window manager and the panel: WM_NAME and
   _NET_WM_NAME, both in UTF-8, a byte that belongs to no complete sequence
   as U+FFFD. No title removes both. U+F03A, a ':' of a host name
   (<dos/hostnames.h>), is ':' there. */
static VOID storewindowtitle(Display *xd, Window xw, CONST_STRPTR title)
{
    unsigned char utf8[512], shown[512];
    ULONG n = 0, length, pos, size;

    if (!title)
    {
        XDeleteProperty(xd, xw, XA_WM_NAME);
        XDeleteProperty(xd, xw, atoms[ATOM__NET_WM_NAME]);
        return;
    }

    length = strlen(title);
    if (length < sizeof(shown) && strstr((const char *)title, HOSTNAME_COLON_UTF8))
    {
        memcpy(shown, title, length + 1);
        length = HostNameFromAmiga((char *)shown);
        title = shown;
    }
    for (pos = 0; pos < length; pos += size)
    {
        const char *bytes = (const char *)title + pos;
        ULONG copied = size = UTF8Sequence(bytes, length - pos);

        if (!size)
        {
            bytes = "\xef\xbf\xbd";
            copied = 3;
            size = 1;
        }
        if (n + copied > sizeof(utf8))
            break;
        memcpy(utf8 + n, bytes, copied);
        n += copied;
    }
    XChangeProperty(xd, xw, XA_WM_NAME, atoms[ATOM_UTF8_STRING], 8, PropModeReplace, utf8, n);
    XChangeProperty(xd, xw, atoms[ATOM__NET_WM_NAME], atoms[ATOM_UTF8_STRING], 8, PropModeReplace, utf8, n);
}

VOID SetXWindowTitle(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    Window xw = IW(win)->XWindow;

    if (xw)
    {
        storewindowtitle(sendeventxd, xw, win->Title);
        XFlush(sendeventxd);
    }
}

VOID SendToWM_SetScreenBarTitle(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    if (atoms[ATOM__IWM_SCREEN_TITLE] != None)
    {
        Display *xd = sendeventxd;

        XChangeProperty(xd, RootWindow(xd, DefaultScreen(xd)), atoms[ATOM__IWM_SCREEN_TITLE], atoms[ATOM_UTF8_STRING], 8,
            PropModeReplace, win->WScreen->Title, strlen(win->WScreen->Title));
        XFlush(xd);
    }
}

/* A window the user moves by a drag gadget of its own, as the borderless
   button banks of DOpus5 do; menus and pop-ups have no such gadget */
static BOOL HasDragGadget(struct Gadget *gad)
{
    for (; gad; gad = gad->NextGadget)
        if ((gad->GadgetType & GTYP_SYSTYPEMASK) == GTYP_WDRAGGING)
            return TRUE;
    return FALSE;
}

/* The X pixel of the background pen of a screen */
static unsigned long WindowBackgroundPixel(Display *xd, int xs, struct Screen *scr, struct GfxBase *GfxBase)
{
    ULONG rgb[3];
    XColor colour;

    if (!scr->ViewPort.ColorMap)
        return WhitePixel(xd, xs);
    GetRGB32(scr->ViewPort.ColorMap, GetPrivScreen(scr)->Pens[BACKGROUNDPEN], 1, rgb);
    colour.red = rgb[0] >> 16;
    colour.green = rgb[1] >> 16;
    colour.blue = rgb[2] >> 16;
    colour.flags = DoRed | DoGreen | DoBlue;
    if (!XAllocColor(xd, DefaultColormap(xd, xs), &colour))
        return WhitePixel(xd, xs);
    return colour.pixel;
}

VOID OpenXWindow(struct Window *win, struct Gadget *gadgets, BOOL hidden, struct BitMap **windowBitMap,
        struct Layer_Info **layerInfo, struct IntuitionBase *IntuitionBase, struct GfxBase *GfxBase,
        struct LayersBase * LayersBase)
{
    Display *xd;
    Window xw;
    unsigned long background;
    int xs;
    XSizeHints *hints;
    XClassHint *classhint;
    Atom wm_delete_window;
    Atom window_type_value;
    struct intuixchng *intuixchng = ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng);

    xd =  intuixchng->xdisplay; /* Use display owned by x11gfx */

    xs = DefaultScreen(xd);
    xw = XCreateSimpleWindow(xd, RootWindow(xd, xs), win->LeftEdge, win->TopEdge, win->Width, win->Height, 0,
                            BlackPixel(xd, xs), WhitePixel(xd, xs));

    /* While the window manager resizes the window, the server keeps its
       pixels in place and paints a new strip in the background colour of the
       screen, until Intuition draws the window at the new size. With the
       default ForgetGravity and a white background each step of a resize
       turned the whole window white until the copy from the pixmap. */
    background = WindowBackgroundPixel(xd, xs, win->WScreen, GfxBase);
    {
        XSetWindowAttributes attr;

        attr.bit_gravity = NorthWestGravity;
        attr.background_pixel = background;
        XChangeWindowAttributes(xd, xw, CWBitGravity | CWBackPixel, &attr);
    }
    storewindowtitle(xd, xw, win->Title);
    if (application_icon)
        XChangeProperty(xd, xw, atoms[ATOM__NET_WM_ICON], XA_CARDINAL, 32, PropModeReplace,
                        (unsigned char *)application_icon, application_icon_length);

    /* EnterWindowMask: the crossing after a drag the window manager took over
       tells the x11 HIDD that the button is up (SendToWM_MoveResizeDrag()) */
    XSelectInput(xd, xw, ButtonPressMask | ButtonReleaseMask | ExposureMask | PointerMotionMask | StructureNotifyMask
            | KeyPressMask | KeyReleaseMask | FocusChangeMask | EnterWindowMask);

    wm_delete_window = atoms[ATOM_WM_DELETE_WINDOW];
    XSetWMProtocols(xd, xw, &wm_delete_window, 1);

    hints = XAllocSizeHints();
    hints->flags    = PPosition | PSize;
    hints->x        = win->LeftEdge;
    hints->y        = win->TopEdge;
    hints->width    = win->Width;
    hints->height   = win->Height;
    /* In the frame of the window manager the position is that of the window
       itself: the frame goes around it, and a window reopened at its saved
       position does not creep down by the height of the title bar */
    if (IW(win)->HostDecoration)
    {
        hints->flags |= PWinGravity;
        hints->win_gravity = StaticGravity;
    }
    XSetWMNormalHints(xd, xw, hints);
    XFree(hints);

    /* Set the window class; the instance name is the program's, so the
       panel and the window manager can tell the programs apart */
    classhint = XAllocClassHint();
    classhint->res_name = program_invocation_short_name;
    classhint->res_class = INTUIXWINDOWCLASS;
    XSetClassHint(xd, xw, classhint);
    XFree(classhint);

    /* Set _NET_WM_WINDOW_TYPE: borderless windows (menus, pop-ups) are docks,
       above the other windows and not on the panel, unless the user can
       move them like the window of a program */
    window_type_value = atoms[ATOM__NET_WM_WINDOW_TYPE_NORMAL];

    if ((win->Flags & WFLG_BORDERLESS) && !(win->Flags & WFLG_BACKDROP) && !HasDragGadget(gadgets))
        window_type_value = atoms[ATOM__NET_WM_WINDOW_TYPE_DOCK];

    if (win->Flags & WFLG_BACKDROP)
        window_type_value = atoms[ATOM__NET_WM_WINDOW_TYPE_DESKTOP];

    XChangeProperty(xd, xw, atoms[ATOM__NET_WM_WINDOW_TYPE], XA_ATOM, 32, PropModeReplace, (unsigned char *) &window_type_value, 1);

    /* A borderless window the user moves by its drag gadget is a tool palette
       (the button banks of DOpus5): stacked like the other windows, but not
       on the panel, in the pager or in Alt+Tab. The initial state, read by
       the window manager when the window maps */
    if ((win->Flags & WFLG_BORDERLESS) && !(win->Flags & WFLG_BACKDROP) && HasDragGadget(gadgets))
    {
        Atom state[2];

        state[0] = atoms[ATOM__NET_WM_STATE_SKIP_TASKBAR];
        state[1] = atoms[ATOM__NET_WM_STATE_SKIP_PAGER];
        XChangeProperty(xd, xw, atoms[ATOM__NET_WM_STATE], XA_ATOM, 32, PropModeReplace, (unsigned char *) state, 2);
    }

    /* Inform the window manager not to put any decorations on the window, they will be rendered by Intuition;
       a window with WA_HostDecoration gets the frame of the window manager instead, with the buttons and
       actions of the title bar gadgets it asked for */
    {
        struct
        {
            unsigned long flags;
            unsigned long functions;
            unsigned long decorations;
            long          inputMode;
            unsigned long status;
        } mwmHints;

        Atom _motif_wm_hints = atoms[ATOM__MOTIF_WM_HINTS];
        /* All five fields go to the X server */
        memset(&mwmHints, 0, sizeof(mwmHints));
        mwmHints.flags = MWM_HINTS_DECORATIONS;
        mwmHints.decorations = 0; /* No decorations */
        if (IW(win)->HostDecoration)
        {
            ULONG asked = IW(win)->HostFlags;

            mwmHints.flags |= MWM_HINTS_FUNCTIONS;
            mwmHints.functions = MWM_FUNC_MINIMIZE;
            mwmHints.decorations = MWM_DECOR_BORDER | MWM_DECOR_TITLE | MWM_DECOR_MENU | MWM_DECOR_MINIMIZE;
            if (asked & WFLG_DRAGBAR)
                mwmHints.functions |= MWM_FUNC_MOVE;
            if (asked & WFLG_SIZEGADGET)
            {
                mwmHints.functions |= MWM_FUNC_RESIZE;
                mwmHints.decorations |= MWM_DECOR_RESIZEH;
            }
            if (asked & WFLG_HASZOOM)
            {
                mwmHints.functions |= MWM_FUNC_MAXIMIZE;
                mwmHints.decorations |= MWM_DECOR_MAXIMIZE;
            }
            if (asked & WFLG_CLOSEGADGET)
                mwmHints.functions |= MWM_FUNC_CLOSE;
        }
        XChangeProperty(xd, xw, _motif_wm_hints, _motif_wm_hints, 32, PropModeReplace, (unsigned char *) &mwmHints, 5);
    }

    /* Other X11 programs may drop files on the window (XDND version 5); the
       x11 task takes the drop and HandleFromX11() passes the files on */
    {
        Atom version = 5;
        XChangeProperty(xd, xw, atoms[ATOM_XdndAware], XA_ATOM, 32, PropModeReplace, (unsigned char *) &version, 1);
    }

    /* _AXRT_WINDOW: the process and the Intuition window of this X window
       (CARDINAL: pid, low and high 32 bits of the struct Window address).
       A Linux helper of the program, e.g. a dialog of the desktop, finds
       the X window of an Intuition window by it and makes itself transient
       for that window. */
    {
        unsigned long data[3];

        data[0] = (unsigned long) getpid();
        data[1] = (unsigned long) ((IPTR) win & 0xffffffffUL);
        data[2] = (unsigned long) (((UQUAD)(IPTR) win) >> 32);
        XChangeProperty(xd, xw, atoms[ATOM__AXRT_WINDOW], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) data, 3);
    }

    int_completewindowopening(xw, win->WScreen->RastPort.BitMap, win->Width, win->Height, windowBitMap, layerInfo,
            &background, hidden, IntuitionBase);

    IW(win)->XWindow = xw;

    XWindowLimits(win, IntuitionBase);
}

VOID GetXScreenDimensions(WORD *width, WORD *height, struct IntuitionBase *IntuitionBase)
{
    Display *xd =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
    *width = WidthOfScreen(DefaultScreenOfDisplay(xd));
    *height = HeightOfScreen(DefaultScreenOfDisplay(xd));
}

BOOL IsXWindowMinimized(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    Display *xd =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
    Window xw =  IW(win)->XWindow;
    BOOL _return = FALSE;

    int status;
    unsigned long count;
    unsigned long extra;
    Atom realType;
    int realFormat;
    unsigned long *temp;

    /* Only a window manager sets WM_STATE; without the atom no window is
       iconified, and the X server would reject the read with BadAtom */
    if (atoms[ATOM_WM_STATE] == None)
        return FALSE;

    count = 0;
    status = XGetWindowProperty(xd, xw, atoms[ATOM_WM_STATE], 0, 2, False, atoms[ATOM_WM_STATE],
                                &realType, &realFormat,&count, &extra, (unsigned char**)&temp);

    if(status == Success && realFormat != 0)
    {
        if (temp[0] == IconicState)
            _return = TRUE;

        XFree(temp);
    }

    return _return;
}

VOID XWindowLimits(struct Window *win, struct IntuitionBase *IntuitionBase)
{
    XSizeHints *hints;
    Display *xd =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
    Window xw =  IW(win)->XWindow;
    long temp;

    hints = XAllocSizeHints();
    XGetWMNormalHints(xd, xw, hints, &temp);

    hints->flags        |= PMinSize | PMaxSize;
    hints->min_width    = win->MinWidth;
    hints->min_height   = win->MinHeight;
    hints->max_width    = win->MaxWidth;
    hints->max_height   = win->MaxHeight;

    XSetWMNormalHints(xd, xw, hints);
    XFree(hints);

    /* The window manager has to have the hints before a request to size the
       window, which goes through another connection (ChangeWindowBox()) */
    XSync(xd, False);
}


/* Functions DrawOutline and ClearOutline are (C) Joe Wingbermuehle, part of JWM, MIT License */

static GC outlineGC = None;
static int lastX, lastY;
static int lastWidth, lastHeight;

/** Draw an outline. */
void DrawOutline(WORD x1, WORD y1, WORD x2, WORD y2, struct IntuitionBase *IntuitionBase)
{
    Display *display =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
    Window rootWindow = DefaultRootWindow(display);
    int height = y2 - y1 + 1;
    int width = x2 - x1 + 1;
    int x = x1;
    int y = y1;

    XGCValues gcValues;
    gcValues.function = GXinvert;
    gcValues.subwindow_mode = IncludeInferiors;
    gcValues.line_width = 2;
    outlineGC = XCreateGC(display, rootWindow,
                            GCFunction | GCSubwindowMode | GCLineWidth,
                            &gcValues);
    XDrawRectangle(display, rootWindow, outlineGC, x, y, width, height);
    lastX = x;
    lastY = y;
    lastWidth = width;
    lastHeight = height;
}

/** Clear the last outline. */
void ClearOutline(struct IntuitionBase *IntuitionBase)
{
    Display *display =  ((struct intuixchng *)GetPrivIBase(IntuitionBase)->intuixchng)->xdisplay; // use display owned by x11gfx
    Window rootWindow = DefaultRootWindow(display);

    if(outlineGC != None) {
        XDrawRectangle(display, rootWindow, outlineGC,
                        lastX, lastY, lastWidth, lastHeight);

        XFreeGC(display, outlineGC);
        outlineGC = None;
    }
}

/* Functions DrawOutline and ClearOutline are (C) Joe Wingbermuehle, part of JWM, MIT License */

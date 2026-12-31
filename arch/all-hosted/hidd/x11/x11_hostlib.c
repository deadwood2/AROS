/*
    Copyright (C) 1995-2022, The AROS Development Team. All rights reserved.
*/

#include "x11_debug.h"

#include <aros/symbolsets.h>

#include "x11_types.h"
#include LC_LIBDEFS_FILE
#include "x11_hostlib.h"

void *x11_handle = NULL;
void *libc_handle = NULL;
void *xf86vm_handle = NULL;
#if !X11SOFTMOUSE
void *xcursor_handle = NULL;
#endif

struct x11_func x11_func;
struct x11ov_func x11ov_func;
struct xshape_func xshape_func;
BOOL x11_overlay_ok;
static void *x11ov_handle = NULL;
static void *xshape_handle = NULL;
void *xkbcommon_handle = NULL;
struct xkbcommon_func xkbcommon_func;
struct libc_func libc_func;
struct xf86vm_func xf86vm_func;
#if !X11SOFTMOUSE
struct xcursor_func xcursor_func;
#endif

static const char *xf86vm_func_names[] = {
    "XF86VidModeGetAllModeLines",
    "XF86VidModeSwitchToMode",
    "XF86VidModeSetViewPort",
    "XF86VidModeQueryVersion",
    "XF86VidModeQueryExtension"
};

#define XF86VM_NUM_FUNCS (5)

static const char *x11_func_names[] = {
    "XCreateImage",
    "XInitImage",
    "XGetImage",
    "XOpenDisplay",
    "XDisplayName",
    "XInternAtom",
    "XCreateColormap",
    "XCreatePixmapCursor",
    "XCreateFontCursor",
    "XCreateGC",
    "XCreatePixmap",
    "XCreateSimpleWindow",
    "XCreateWindow",
    "XLookupKeysym",
    "XMaxRequestSize",
    "XVisualIDFromVisual",
    "XSetErrorHandler",
    "XSetIOErrorHandler",
    "XSetWMHints",
    "XGetWMHints",
    "XSetWMNormalHints",
    "XSetWMProtocols",
    "XAutoRepeatOff",
    "XAutoRepeatOn",
    "XChangeGC",
    "XChangeProperty",
    "XChangeWindowAttributes",
    "XClearArea",
    "XCloseDisplay",
    "XConfigureWindow",
    "XConvertSelection",
    "XCopyArea",
    "XCopyPlane",
    "XDefineCursor",
    "XDeleteProperty",
    "XDestroyWindow",
    "XDrawArc",
    "XDrawLine",
    "XDrawPoint",
    "XDrawString",
    "XEventsQueued",
    "XFillRectangle",
    "XFlush",
    "XFree",
    "XFreeColormap",
    "XFreeGC",
    "XFreePixmap",
    "XGetErrorText",
    "XGetVisualInfo",
    "XGetWindowProperty",
    "XGetWindowAttributes",
    "XGrabKeyboard",
    "XGrabPointer",
    "XMapRaised",
    "XMapWindow",
    "XNextEvent",
    "XParseGeometry",
    "XPending",
    "XPutImage",
    "XRecolorCursor",
    "XRefreshKeyboardMapping",
    "XSelectInput",
    "XSendEvent",
    "XSetBackground",
    "XSetClipMask",
    "XSetClipRectangles",
    "XSetFillStyle",
    "XSetForeground",
    "XSetFunction",
    "XSetIconName",
    "XSetSelectionOwner",
    "XStoreColor",
    "XStoreName",
    "XSync",
    "XAllocColor",
    "XLookupString",
    "XQueryExtension",
    "XDefaultScreen",
    "XRootWindow",
    "XAllocClassHint",
    "XSetClassHint",
    "XSetInputFocus",
    "XListPixmapFormats",
    "XGrabKey",
    "XUngrabKey",
    "XDisplayKeycodes",
    "XGetModifierMapping",
    "XFreeModifiermap",
    "XKeysymToKeycode",
    "XQueryKeymap",
    "XFreeCursor"
#if DEBUG_X11_SYNCHRON
    , "XSynchronize"
#endif
    ,"XInitThreads"
    ,"XGetSelectionOwner"
    ,"XkbKeycodeToKeysym"
    ,"XConvertCase"
};

#define X11_NUM_FUNCS (sizeof(x11_func_names) / sizeof(x11_func_names[0]))


static const char *x11ov_func_names[] = {
    "XCreateRegion",
    "XDestroyRegion",
    "XUnionRectWithRegion",
    "XUnionRegion",
    "XSubtractRegion",
    "XEmptyRegion",
    "XRaiseWindow",
    "XMoveResizeWindow",
    "XClipBox"
};

#define X11OV_NUM_FUNCS (9)

static const char *xshape_func_names[] = {
    "XShapeCombineRegion",
    "XShapeCombineRectangles"
};

#define XSHAPE_NUM_FUNCS (2)

static const char *xkbcommon_func_names[] = {
    "xkb_keysym_to_utf32"
};

#define XKBCOMMON_NUM_FUNCS (1)

static const char *libc_func_names[] = {
#if USE_XSHM
    "ftok",
    "shmctl",
    "shmget",
    "shmat",
    "shmdt",
#endif
    "raise",
    "poll",
    "usleep"
};

#if USE_XSHM
#define LIBC_NUM_FUNCS (8)
#else
#define LIBC_NUM_FUNCS (3)
#endif

#if !X11SOFTMOUSE
static const char *xcursor_func_names[] = {
    "XcursorImageCreate",
    "XcursorImageDestroy",
    "XcursorImageLoadCursor"
};

#define XCURSOR_NUM_FUNCS (3)
#endif

void *HostLibBase;

void *x11_hostlib_load_so(const char *sofile, const char **names, int nfuncs, void **funcptr)
{
    void *handle;
    char *err;
    int i;

    D(bug("[X11host] %s('%s')\n", __PRETTY_FUNCTION__, sofile));

    D(bug("[X11host] %s: attempting to load %d functions\n", __PRETTY_FUNCTION__, nfuncs));

    if ((handle = HostLib_Open(sofile, &err)) == NULL) {
        bug("[X11host] %s: failed to open '%s': %s\n", __PRETTY_FUNCTION__, sofile, err);
        return NULL;
    }

    for (i = 0; i < nfuncs; i++) {
        funcptr[i] = HostLib_GetPointer(handle, names[i], &err);
        D(bug("[X11host] %s: 0x%p = '%s'\n", __PRETTY_FUNCTION__, funcptr[i], names[i]));
        if (err != NULL) {
            bug("[X11host] %s: failed to get symbol '%s' (%s)\n", __PRETTY_FUNCTION__, names[i], err);
            HostLib_Close(handle, NULL);
            return NULL;
        }
    }

    return handle;
}

static int x11_hostlib_init(LIBBASETYPEPTR LIBBASE)
{
    D(bug("[X11host] %s()\n", __PRETTY_FUNCTION__));

    if ((HostLibBase = OpenResource("hostlib.resource")) == NULL) {
        bug("[X11host] %s: failed to open hostlib.resource!\n", __PRETTY_FUNCTION__);
        return FALSE;
    }

#if !X11SOFTMOUSE
    if ((xcursor_handle = x11_hostlib_load_so(XCURSOR_SOFILE,
        xcursor_func_names, XCURSOR_NUM_FUNCS, (void **) &xcursor_func))
        == NULL)
        return FALSE;
#endif

    if ((xf86vm_handle = x11_hostlib_load_so(XF86VM_SOFILE, xf86vm_func_names, XF86VM_NUM_FUNCS, (void **) &xf86vm_func)) == NULL)
        return FALSE;

    if ((x11_handle = x11_hostlib_load_so(X11_SOFILE, x11_func_names, X11_NUM_FUNCS, (void **) &x11_func)) == NULL)
        return FALSE;

    if ((libc_handle = x11_hostlib_load_so(LIBC_SOFILE, libc_func_names, LIBC_NUM_FUNCS, (void **) &libc_func)) == NULL) {
        HostLib_Close(x11_handle, NULL);
        return FALSE;
    }

#ifdef XEXT_SOFILE
    /* Optional: the screen overlay of AxRT */
    if ((x11ov_handle = x11_hostlib_load_so(X11_SOFILE, x11ov_func_names, X11OV_NUM_FUNCS, (void **) &x11ov_func)) != NULL &&
        (xshape_handle = x11_hostlib_load_so(XEXT_SOFILE, xshape_func_names, XSHAPE_NUM_FUNCS, (void **) &xshape_func)) != NULL)
        x11_overlay_ok = TRUE;
#endif

#ifdef XKBCOMMON_SOFILE
    xkbcommon_handle = x11_hostlib_load_so(XKBCOMMON_SOFILE, xkbcommon_func_names, XKBCOMMON_NUM_FUNCS, (void **) &xkbcommon_func);
#endif

    return TRUE;
}

static int x11_hostlib_expunge(LIBBASETYPEPTR LIBBASE)
{
    D(bug("[X11host] %s()\n", __PRETTY_FUNCTION__));

#if !X11SOFTMOUSE
    if (xcursor_handle != NULL)
        HostLib_Close(xcursor_handle, NULL);
#endif

    if (xf86vm_handle != NULL)
        HostLib_Close(xf86vm_handle, NULL);

    if (x11_handle != NULL)
        HostLib_Close(x11_handle, NULL);

    if (libc_handle != NULL)
        HostLib_Close(libc_handle, NULL);

    x11_overlay_ok = FALSE;
    if (xshape_handle != NULL)
        HostLib_Close(xshape_handle, NULL);
    if (x11ov_handle != NULL)
        HostLib_Close(x11ov_handle, NULL);
    if (xkbcommon_handle != NULL)
        HostLib_Close(xkbcommon_handle, NULL);

    return TRUE;
}

ADD2INITLIB(x11_hostlib_init, 0)
ADD2EXPUNGELIB(x11_hostlib_expunge, 0)


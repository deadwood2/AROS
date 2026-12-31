/*
    Copyright (C) 1995-2022, The AROS Development Team. All rights reserved.
*/

#ifndef X11_HOSTLIB_H
#define X11_HOSTLIB_H

#include <aros/config.h>
#include <proto/hostlib.h>
#include <poll.h>

#if USE_XSHM
#include <sys/shm.h>
#include <sys/ipc.h>
#endif

// Set to 1 if you want to disable the asynchronic nature of the X11 HIDD.
// This makes it easier to find the real reason of a misbehavior.
#define DEBUG_X11_SYNCHRON 0

struct x11_func {
    XImage * (*XCreateImage) ( Display* , Visual* , unsigned int , int , int , char* , unsigned int , unsigned int , int , int );
    int (*XInitImage) ( XImage* );
    XImage * (*XGetImage) ( Display* , Drawable , int , int , unsigned int , unsigned int , unsigned long , int );
    Display * (*XOpenDisplay) ( const char* );
    char * (*XDisplayName) ( const char* );
    Atom (*XInternAtom) ( Display* , const char* , int );
    Colormap (*XCreateColormap) ( Display* , Window , Visual* , int );
    Cursor (*XCreatePixmapCursor) ( Display* , Pixmap , Pixmap , XColor* , XColor* , unsigned int , unsigned int );
    Cursor (*XCreateFontCursor) ( Display* , unsigned int );
    GC (*XCreateGC) ( Display* , Drawable , unsigned long , XGCValues* );
    Pixmap (*XCreatePixmap) ( Display* , Drawable , unsigned int , unsigned int , unsigned int );
    Window (*XCreateSimpleWindow) ( Display* , Window , int , int , unsigned int , unsigned int , unsigned int , unsigned long , unsigned long );
    Window (*XCreateWindow) ( Display* , Window , int , int , unsigned int , unsigned int , unsigned int , int , unsigned int , Visual* , unsigned long , XSetWindowAttributes* );
    KeySym (*XLookupKeysym) ( XKeyEvent* , int );
    long (*XMaxRequestSize) ( Display* );
    VisualID (*XVisualIDFromVisual) ( Visual* );
    XErrorHandler (*XSetErrorHandler) ( XErrorHandler );
    XIOErrorHandler (*XSetIOErrorHandler) ( XIOErrorHandler );
    int (*XSetWMHints) ( Display* , Window , XWMHints* );
    XWMHints * (*XGetWMHints) ( Display* , Window );
    void (*XSetWMNormalHints)(Display *display, Window w, XSizeHints *hints);
    int (*XSetWMProtocols) ( Display* , Window , Atom* , int );
    int (*XAutoRepeatOff) ( Display* );
    int (*XAutoRepeatOn) ( Display* );
    int (*XChangeGC) ( Display* , GC , unsigned long , XGCValues* );
    int (*XChangeProperty) ( Display* , Window , Atom , Atom , int , int , const unsigned char* , int );
    int (*XChangeWindowAttributes) ( Display* , Window , unsigned long , XSetWindowAttributes* );
    int (*XClearArea) ( Display* , Window , int , int , unsigned int , unsigned int , int );
    int (*XCloseDisplay) ( Display* );
    int (*XConfigureWindow) ( Display* , Window , unsigned int , XWindowChanges* );
    int (*XConvertSelection) ( Display* , Atom , Atom , Atom , Window , Time );
    int (*XCopyArea) ( Display* , Drawable , Drawable , GC , int , int , unsigned int , unsigned int , int , int );
    int (*XCopyPlane) ( Display* , Drawable , Drawable , GC , int , int , unsigned int , unsigned int , int , int , unsigned long );
    int (*XDefineCursor) ( Display* , Window , Cursor );
    int (*XDeleteProperty) ( Display* , Window , Atom );
    int (*XDestroyWindow) ( Display* , Window );
    int (*XDrawArc) ( Display* , Drawable , GC , int , int , unsigned int , unsigned int , int , int );
    int (*XDrawLine) ( Display* , Drawable , GC , int , int , int , int );
    int (*XDrawPoint) ( Display* , Drawable , GC , int , int );
    int (*XDrawString) ( Display* , Drawable , GC , int , int , const char* , int );
    int (*XEventsQueued) ( Display* , int );
    int (*XFillRectangle) ( Display* , Drawable , GC , int , int , unsigned int , unsigned int );
    int (*XFlush) ( Display* );
    int (*XFree) ( void* );
    int (*XFreeColormap) ( Display* , Colormap );
    int (*XFreeGC) ( Display* , GC );
    int (*XFreePixmap) ( Display* , Pixmap );
    int (*XGetErrorText) ( Display* , int , char* , int );
    XVisualInfo * (*XGetVisualInfo) ( Display* , long , XVisualInfo* , int* );
    int (*XGetWindowProperty) ( Display* , Window , Atom , long , long , int , Atom , Atom* , int* , unsigned long* , unsigned long* , unsigned char** );
    int (*XGetWindowAttributes) ( Display* , Window , XWindowAttributes* );
    int (*XGrabKeyboard) ( Display* , Window , int , int , int , Time );
    int (*XGrabPointer) ( Display* , Window , int , unsigned int , int , int , Window , Cursor , Time );
    int (*XMapRaised) ( Display* , Window );
    int (*XMapWindow) ( Display* , Window );
    int (*XNextEvent) ( Display* , XEvent* );
    int (*XParseGeometry) ( const char* , int* , int* , unsigned int* , unsigned int* );
    int (*XPending) ( Display* );
    int (*XPutImage) ( Display* , Drawable , GC , XImage* , int , int , int , int , unsigned int , unsigned int );
    int (*XRecolorCursor) ( Display* , Cursor , XColor* , XColor* );
    int (*XRefreshKeyboardMapping) ( XMappingEvent* );
    int (*XSelectInput) ( Display* , Window , long );
    int (*XSendEvent) ( Display* , Window , int , long , XEvent* );
    int (*XSetBackground) ( Display* , GC , unsigned long );
    int (*XSetClipMask) ( Display* , GC , Pixmap );
    int (*XSetClipRectangles) ( Display* , GC , int , int , XRectangle* , int , int );
    int (*XSetFillStyle) ( Display* , GC , int );
    int (*XSetForeground) ( Display* , GC , unsigned long );
    int (*XSetFunction) ( Display* , GC , int );
    int (*XSetIconName) ( Display* , Window , const char* );
    int (*XSetSelectionOwner) ( Display* , Atom , Window , Time );
    int (*XStoreColor) ( Display* , Colormap , XColor* );
    int (*XStoreName) ( Display* , Window , const char* );
    int (*XSync) ( Display* , int );
    int (*XAllocColor) ( Display* , Colormap , XColor* );
    int (*XLookupString) ( XKeyEvent* , char* , int , KeySym* , XComposeStatus* );
    int (*XQueryExtension) (Display*, char*, int*, int*, int*);
    int (*XDefaultScreen) ( Display* );
    Window (*XRootWindow) ( Display*, int);
    XClassHint * (*XAllocClassHint) ();
    int (*XSetClassHint) (Display*, Window, XClassHint* );
    int (*XSetInputFocus) ( Display* , Window , int , Time );
    XPixmapFormatValues *(*XListPixmapFormats)( Display* , int* );
    int (*XGrabKey) ( Display* , int , unsigned int , Window , Bool , int , int );
    int (*XUngrabKey) ( Display* , int , unsigned int , Window );
    int (*XDisplayKeycodes) ( Display* , int* , int* );
    XModifierKeymap *(*XGetModifierMapping) ( Display* );
    int (*XFreeModifiermap) ( XModifierKeymap* );
    KeyCode (*XKeysymToKeycode) ( Display* , KeySym );
    int (*XQueryKeymap) ( Display* , char [32] );
    int (*XFreeCursor) ( Display* , Cursor );
#if DEBUG_X11_SYNCHRON
    void (*XSynchronize)(Display *, Bool );
#endif
    Status (*XInitThreads)();
    Window (*XGetSelectionOwner) ( Display* , Atom );
    KeySym (*XkbKeycodeToKeysym) ( Display* , KeyCode , int , int );
    void (*XConvertCase) ( KeySym , KeySym* , KeySym* );
};

#ifndef HAVE_XF86VMODE_H

/* Taken from xf86vmode.h */
typedef struct {
    unsigned int    dotclock;
    unsigned short    hdisplay;
    unsigned short    hsyncstart;
    unsigned short    hsyncend;
    unsigned short    htotal;
    unsigned short    hskew;
    unsigned short    vdisplay;
    unsigned short    vsyncstart;
    unsigned short    vsyncend;
    unsigned short    vtotal;
    unsigned int    flags;
    int            privsize;
    long        *c_private;
} XF86VidModeModeInfo;

#endif

struct xf86vm_func {
    Bool (*XF86VidModeGetAllModeLines) (Display *, int, int *, XF86VidModeModeInfo***);
    Bool (*XF86VidModeSwitchToMode) ( Display* , int , XF86VidModeModeInfo* );
    Bool (*XF86VidModeSetViewPort) ( Display* , int , int , int );
    Bool (*XF86VidModeQueryVersion) ( Display* , int* , int* );
    Bool (*XF86VidModeQueryExtension) ( Display* , int* , int* );
};

struct libc_func {
#if USE_XSHM
    key_t (*ftok) (const char *, int);
    int (*shmctl) (int, int, struct shmid_ds *);
    int (*shmget) (key_t, size_t, int);
    void * (*shmat) (int, const void *, int);
    int (*shmdt) (const void *);
#endif
    int (*raise) (int);
    int (*poll) (struct pollfd *, nfds_t, int);
    int (*usleep) (unsigned int);
};

struct xcursor_func {
    XcursorImage * (*XcursorImageCreate) ( int , int );
    void (*XcursorImageDestroy) ( XcursorImage * );
    Cursor (*XcursorImageLoadCursor) ( Display * , const XcursorImage * );
};

/*
 * AxRT: the screen overlay (X11BM_UpdateOverlay) needs regions and the
 * SHAPE extension. Both tables are optional: without them, or without
 * libXext, the overlay stays off.
 */
struct x11ov_func {
    Region (*XCreateRegion) ( void );
    int (*XDestroyRegion) ( Region );
    int (*XUnionRectWithRegion) ( XRectangle* , Region , Region );
    int (*XUnionRegion) ( Region , Region , Region );
    int (*XSubtractRegion) ( Region , Region , Region );
    int (*XEmptyRegion) ( Region );
    int (*XRaiseWindow) ( Display* , Window );
    int (*XMoveResizeWindow) ( Display* , Window , int , int , unsigned int , unsigned int );
    int (*XClipBox) ( Region , XRectangle* );
};

struct xshape_func {
    void (*XShapeCombineRegion) ( Display* , Window , int , int , int , Region , int );
    void (*XShapeCombineRectangles) ( Display* , Window , int , int , int , XRectangle* , int , int , int );
};

/* AxRT, optional: the characters of keysyms for the keymap of the X layout
   (x11_keymap.c); without it only Latin-1 and Unicode keysyms have one */
struct xkbcommon_func {
    unsigned int (*xkb_keysym_to_utf32) ( unsigned int );
};

extern struct x11ov_func x11ov_func;
extern struct xshape_func xshape_func;
extern BOOL x11_overlay_ok;

extern void *xkbcommon_handle;
extern struct xkbcommon_func xkbcommon_func;

extern void *xf86vm_handle;
extern struct xf86vm_func xf86vm_func;

extern void *xcursor_handle;
extern struct xcursor_func xcursor_func;

extern void *x11_handle;
extern struct x11_func x11_func;

extern void *libc_handle;
extern struct libc_func libc_func;

#ifdef HOST_OS_linux
#define X11_SOFILE    "libX11.so.6"
#define LIBC_SOFILE   "libc.so.6"
#define XF86VM_SOFILE "libXxf86vm.so.1"
#define XCURSOR_SOFILE "libXcursor.so.1"
#define XEXT_SOFILE   "libXext.so.6"
#define XKBCOMMON_SOFILE "libxkbcommon.so.0"
#endif

#ifdef HOST_OS_darwin
#define X11_SOFILE    "/usr/X11/lib/libX11.6.dylib"
#define LIBC_SOFILE   "libSystem.dylib"
#define XF86VM_SOFILE "/usr/X11/lib/libXxf86vm.1.dylib"
#define XCURSOR_SOFILE "/usr/X11/lib/libXcursor.1.dylib"
#endif

#ifndef X11_SOFILE
#define X11_SOFILE    "libX11.so"
#define LIBC_SOFILE   "libc.so"
#define XF86VM_SOFILE "libXxf86vm.so"
#define XCURSOR_SOFILE "libXcursor.so"
#endif

#define XVMCALL(func,...) (xf86vm_func.func(__VA_ARGS__))
#define XCCALL(func,...) (xcursor_func.func(__VA_ARGS__))
#define XCALL(func,...) (x11_func.func(__VA_ARGS__))
#define XOVCALL(func,...) (x11ov_func.func(__VA_ARGS__))
#define XSHAPECALL(func,...) (xshape_func.func(__VA_ARGS__))
#define CCALL(func,...) (libc_func.func(__VA_ARGS__))
#define XKBCALL(func,...) (xkbcommon_func.func(__VA_ARGS__))

#endif

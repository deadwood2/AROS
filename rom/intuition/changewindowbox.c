/*
    Copyright (C) 1995-2013, The AROS Development Team. All rights reserved.
    Copyright (C) 2001-2003, The MorphOS Development Team. All Rights Reserved.
 
    Change position and size of a window.
*/

#include "intuition_intern.h"
#include "inputhandler_actions.h"
#include "intuition_x.h"

struct ChangeWindowBoxActionMsg
{
    struct IntuiActionMsg    msg;
    struct Window           *window;
    LONG                     left;
    LONG                     top;
    LONG                     width;
    LONG                     height;
};

static VOID int_changewindowbox(struct ChangeWindowBoxActionMsg *msg,
                                struct IntuitionBase *IntuitionBase);

/*****************************************************************************

    NAME */
#include <proto/intuition.h>

        AROS_LH5(void, ChangeWindowBox,

/*  SYNOPSIS */
        AROS_LHA(struct Window *, window, A0),
        AROS_LHA(LONG           , left, D0),
        AROS_LHA(LONG           , top, D1),
        AROS_LHA(LONG           , width, D2),
        AROS_LHA(LONG           , height, D3),

/*  LOCATION */
        struct IntuitionBase *, IntuitionBase, 81, Intuition)

/*  FUNCTION
        Set the new position and size of a window in one call.

    INPUTS
        window - Change this window
        left, top - New position
        width, height - New size

    RESULT

    NOTES
        This call is deferred. Wait() for IDCMP_CHANGEWINDOW if your
        program depends on the new size.

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct ChangeWindowBoxActionMsg msg;

    DEBUG_CHANGEWINDOWBOX(dprintf("ChangeWindowBox: Window 0x%lx Left %d Top %d Width %d Height %d\n",
                                  window, left, top, width, height));

    if (!window)
        return;
    
    EXTENDWORD(left);
    EXTENDWORD(top);
    EXTENDWORD(width);
    EXTENDWORD(height);

    msg.window = window;
    msg.left   = left;
    msg.top    = top;
    msg.width  = width;
    msg.height = height;

    DoASyncAction((APTR)int_changewindowbox, &msg.msg, sizeof(msg), IntuitionBase);
//    DoSyncAction((APTR)int_changewindowbox, &msg.msg, IntuitionBase);

    AROS_LIBFUNC_EXIT

} /* ChangeWindowBox */


static VOID int_changewindowbox(struct ChangeWindowBoxActionMsg *msg,
                                struct IntuitionBase *IntuitionBase)
{
    struct Window *window = msg->window;
    
    if (!ResourceExisting(window, RESOURCE_WINDOW, IntuitionBase)) return;
    
    if (window->Flags & WFLG_SIZEGADGET)
    {
        if (msg->width < window->MinWidth) msg->width = window->MinWidth;
        if (msg->width > (UWORD)window->MaxWidth) msg->width = (UWORD)window->MaxWidth;
    }
    if (msg->width > window->WScreen->Width) msg->width = window->WScreen->Width;

    if (window->Flags & WFLG_SIZEGADGET)
    {
        if (msg->height < window->MinHeight) msg->height = window->MinHeight;
        if (msg->height > (UWORD)window->MaxHeight) msg->height = (UWORD)window->MaxHeight;
    }
    if (msg->height > window->WScreen->Height) msg->height = window->WScreen->Height;

    /* Without a size gadget the limits do not bind ChangeWindowBox(), but they
       are the size hints of the X window (XWindowLimits()), within which the
       window manager keeps it: widen them to the new size first */
    if (msg->width < window->MinWidth || msg->width > (UWORD)window->MaxWidth ||
        msg->height < window->MinHeight || msg->height > (UWORD)window->MaxHeight)
    {
        if (msg->width < window->MinWidth) window->MinWidth = msg->width;
        if (msg->width > (UWORD)window->MaxWidth) window->MaxWidth = msg->width;
        if (msg->height < window->MinHeight) window->MinHeight = msg->height;
        if (msg->height > (UWORD)window->MaxHeight) window->MaxHeight = msg->height;
        XWindowLimits(window, IntuitionBase);
    }

    /* As in MoveWindow() and ZipWindow(): the window manager moves and sizes
       the X window, and its ConfigureNotify completes the change in
       Intuition (FROMX11_WINDOWPOSSIZE) */
    SendToWM_Move(window, msg->left, msg->top, IntuitionBase);
    SendToWM_Resize(window, msg->width, msg->height, IntuitionBase);
}

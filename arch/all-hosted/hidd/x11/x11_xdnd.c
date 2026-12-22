/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: X11 hidd. Files dropped on our windows by other X11 programs.
*/

/*
 * The XDND protocol, version 5 (https://www.freedesktop.org/wiki/Specifications/XDND/):
 * Intuition marks every window with XdndAware, so a Linux file manager or
 * browser that drags files over it sends XdndEnter, XdndPosition and finally
 * XdndDrop to it. This task accepts drags that offer text/uri-list, fetches
 * the list from XdndSelection when the drop comes, answers XdndFinished and
 * passes the files on to Intuition as FROMX11_DROP, with AmigaDOS names on
 * ROOT:. Intuition hands them to the window's application like Workbench
 * does with dropped icons. One drag at a time; a new XdndEnter starts over.
 */

#include "x11_debug.h"

#include <proto/exec.h>
#include <dos/hostnames.h>

#include <X11/Xatom.h>

#include <string.h>

#include "x11_types.h"
#include "x11.h"
#include "x11_hostlib.h"
#include "../../../all-runtime/hidd/x11/x11_intui_bridge.h"

extern struct intuixchng intuixchng;

#define XDND_VERSION 5
#define XDND_MAX_LIST (1024 * 1024)

static Atom a_enter, a_position, a_status, a_leave, a_drop, a_finished, a_selection, a_typelist,
    a_copy, a_uri_list, a_property, a_incr;

static struct
{
    Window target;    /* our window the drag is over */
    Window source;
    BOOL   uri_list;  /* the source offers text/uri-list */
    BOOL   dropping;  /* XdndDrop came, the list is being fetched */
    Time   time;      /* timestamp of the XdndDrop, also in its SelectionNotify */
    LONG   x, y;      /* last position, root coordinates */
} drag;

VOID x11xdnd_init(struct x11_staticdata *xsd)
{
    LOCK_X11
    a_enter     = XCALL(XInternAtom, xsd->display, "XdndEnter", FALSE);
    a_position  = XCALL(XInternAtom, xsd->display, "XdndPosition", FALSE);
    a_status    = XCALL(XInternAtom, xsd->display, "XdndStatus", FALSE);
    a_leave     = XCALL(XInternAtom, xsd->display, "XdndLeave", FALSE);
    a_drop      = XCALL(XInternAtom, xsd->display, "XdndDrop", FALSE);
    a_finished  = XCALL(XInternAtom, xsd->display, "XdndFinished", FALSE);
    a_selection = XCALL(XInternAtom, xsd->display, "XdndSelection", FALSE);
    a_typelist  = XCALL(XInternAtom, xsd->display, "XdndTypeList", FALSE);
    a_copy      = XCALL(XInternAtom, xsd->display, "XdndActionCopy", FALSE);
    a_uri_list  = XCALL(XInternAtom, xsd->display, "text/uri-list", FALSE);
    a_property  = XCALL(XInternAtom, xsd->display, "AROS_XDND", FALSE);
    a_incr      = XCALL(XInternAtom, xsd->display, "INCR", FALSE);
    UNLOCK_X11
}

/****************************************************************************************/

static VOID send_message(struct x11_staticdata *xsd, Window to, Atom type, long l1, long l2, long l4)
{
    XEvent ev;

    memset(&ev, 0, sizeof(ev));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = to;
    ev.xclient.message_type = type;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = drag.target;
    ev.xclient.data.l[1] = l1;
    ev.xclient.data.l[2] = l2;
    ev.xclient.data.l[4] = l4;

    LOCK_X11
    XCALL(XSendEvent, xsd->display, to, FALSE, NoEventMask, &ev);
    XCALL(XFlush, xsd->display);
    UNLOCK_X11
}

/* Does the source offer text/uri-list (in the message, or in XdndTypeList
   on its window when it offers more than three types)? */
static BOOL offers_uri_list(struct x11_staticdata *xsd, XClientMessageEvent *ev)
{
    Atom type;
    int format;
    unsigned long count, after, i;
    unsigned char *data = NULL;
    BOOL found = FALSE;

    if (!(ev->data.l[1] & 1))
        return (Atom)ev->data.l[2] == a_uri_list || (Atom)ev->data.l[3] == a_uri_list ||
            (Atom)ev->data.l[4] == a_uri_list;

    LOCK_X11
    if (XCALL(XGetWindowProperty, xsd->display, (Window)ev->data.l[0], a_typelist, 0, 64, FALSE, XA_ATOM,
            &type, &format, &count, &after, &data) == Success && data && format == 32)
    {
        for (i = 0; i < count; i++)
            if (((unsigned long *)data)[i] == a_uri_list)
                found = TRUE;
    }
    if (data)
        XCALL(XFree, data);
    UNLOCK_X11

    return found;
}

static int hexvalue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* AmigaDOS name of a local file:// URI in place, NULL for anything else */
static char *uri_to_name(char *uri)
{
    char *path, *in, *out;
    int hi, lo;

    if (strncmp(uri, "file://", 7))
        return NULL;
    path = uri + 7;

    /* host: empty or localhost; other hosts are remote files */
    if (!strncmp(path, "localhost/", 10))
        path += 9;
    if (path[0] != '/')
        return NULL;

    /* "ROOT:" replaces the leading '/', the decoded name is never longer */
    for (in = out = path + 1; *in; in++)
    {
        if (*in == '%' && (hi = hexvalue(in[1])) >= 0 && (lo = hexvalue(in[2])) >= 0)
        {
            *out++ = (char)(hi << 4 | lo);
            in += 2;
        }
        else
            *out++ = *in;
    }
    *out = 0;
    if (strlen(path + 1) != (size_t)(out - path - 1))
        return NULL; /* an encoded NUL */

    /* a drawer may come with a trailing '/' */
    while (out > path + 1 && out[-1] == '/')
        *--out = 0;

    path -= 4;
    memcpy(path, "ROOT:", 5);
    return path;
}

/* The fetched list as one block for Intuition: struct XDropFiles, then the
   names; NULL when no local file is in it */
static struct XDropFiles *drop_files(char *list, unsigned long len)
{
    struct XDropFiles *files = NULL;
    char *line, *next, *name, *text;
    char **names;
    ULONG lines = 1, count = 0, size = 0, i;

    list[len] = 0;
    for (line = list; *line; line++)
        if (*line == '\n')
            lines++;
    if (!(names = AllocVec(lines * sizeof(char *), MEMF_ANY)))
        return NULL;

    /* one URI per line, lines end in CR LF; '#' starts a comment */
    for (line = list; *line && count < lines; line = next)
    {
        next = line + strcspn(line, "\r\n");
        if (*next)
            *next++ = 0;
        if (line[0] && line[0] != '#' && (name = uri_to_name(line)))
        {
            names[count++] = name;
            size += sizeof("ROOT:") + HostNameAmigaLength(name + 5);
        }
    }

    if (count && (files = AllocVec(sizeof(struct XDropFiles) + count * sizeof(char *) + size, MEMF_ANY)))
    {
        files->Count = count;
        files->Files = (char **)(files + 1);
        text = (char *)(files->Files + count);
        for (i = 0; i < count; i++)
        {
            /* the host path after "ROOT:", each ':' as U+F03A (<dos/hostnames.h>) */
            size_t n = HostNameAmigaLength(names[i] + 5) + 1;

            memcpy(text, names[i], 5);
            HostNameToAmiga(text + 5, n, names[i] + 5);
            files->Files[i] = text;
            text += 5 + n;
        }
    }

    FreeVec(names);
    return files;
}

static VOID drop_done(struct x11_staticdata *xsd, struct XDropFiles *files)
{
    struct FromX11Msg *msg;

    send_message(xsd, drag.source, a_finished, files ? 1 : 0, files ? (long)a_copy : 0, 0);

    if (files && intuixchng.intuition_port && (msg = AllocMem(sizeof(struct FromX11Msg), MEMF_CLEAR)))
    {
        msg->type = FROMX11_DROP;
        msg->xwindow = drag.target;
        msg->LeftEdge = drag.x;
        msg->TopEdge = drag.y;
        msg->Data = files;
        PutMsg(intuixchng.intuition_port, (struct Message *)msg);
    }
    else if (files)
        FreeVec(files);

    drag.target = drag.source = 0;
    drag.dropping = FALSE;
}

static VOID fetch_done(struct x11_staticdata *xsd, XSelectionEvent *ev)
{
    Atom type;
    int format;
    unsigned long count = 0, after = 0;
    unsigned char *data = NULL;
    char *list = NULL;

    if (ev->property == None)
    {
        drop_done(xsd, NULL);
        return;
    }

    /* One read; INCR transfers (lists over the request size) are refused.
       The property goes only after a read that takes it: deleting the INCR
       property would ask the source for the first chunk */
    LOCK_X11
    if (XCALL(XGetWindowProperty, xsd->display, drag.target, a_property, 0, XDND_MAX_LIST / 4, FALSE,
            AnyPropertyType, &type, &format, &count, &after, &data) == Success && data && format == 8 &&
            type != a_incr && !after)
    {
        if ((list = AllocVec(count + 1, MEMF_ANY)))
            memcpy(list, data, count);
        XCALL(XDeleteProperty, xsd->display, drag.target, a_property);
    }
    if (data)
        XCALL(XFree, data);
    UNLOCK_X11

    drop_done(xsd, list ? drop_files(list, count) : NULL);
    if (list)
        FreeVec(list);
}

BOOL x11xdnd_handle_event(struct x11_staticdata *xsd, XEvent *event)
{
    if (event->type == SelectionNotify)
    {
        if (event->xselection.selection != a_selection || !drag.dropping ||
                event->xselection.requestor != drag.target || event->xselection.target != a_uri_list ||
                event->xselection.time != drag.time)
            return event->xselection.selection == a_selection;
        fetch_done(xsd, &event->xselection);
        return TRUE;
    }

    if (event->type != ClientMessage || event->xclient.format != 32)
        return FALSE;

    if (event->xclient.message_type == a_enter)
    {
        if ((event->xclient.data.l[1] >> 24) < 2)
            return TRUE;
        /* A new drag while the list of the last drop is still coming: that
           drop fails, its source gets its XdndFinished */
        if (drag.dropping)
            drop_done(xsd, NULL);
        drag.target = event->xclient.window;
        drag.source = (Window)event->xclient.data.l[0];
        drag.uri_list = offers_uri_list(xsd, &event->xclient);
        drag.dropping = FALSE;
        return TRUE;
    }

    if (event->xclient.message_type == a_position)
    {
        if (event->xclient.window != drag.target || (Window)event->xclient.data.l[0] != drag.source)
            return TRUE;
        drag.x = (event->xclient.data.l[2] >> 16) & 0xffff;
        drag.y = event->xclient.data.l[2] & 0xffff;
        /* accept, no rectangle to stay quiet in: a position comes with every move */
        send_message(xsd, drag.source, a_status, drag.uri_list ? 1 : 0, 0, drag.uri_list ? (long)a_copy : 0);
        return TRUE;
    }

    if (event->xclient.message_type == a_leave)
    {
        if (event->xclient.window == drag.target && !drag.dropping)
            drag.target = drag.source = 0;
        return TRUE;
    }

    if (event->xclient.message_type == a_drop)
    {
        if (event->xclient.window != drag.target || (Window)event->xclient.data.l[0] != drag.source)
            return TRUE;
        if (!drag.uri_list)
        {
            drop_done(xsd, NULL);
            return TRUE;
        }
        drag.dropping = TRUE;
        drag.time = (Time)event->xclient.data.l[2];
        LOCK_X11
        XCALL(XConvertSelection, xsd->display, a_selection, a_uri_list, a_property, drag.target, drag.time);
        XCALL(XFlush, xsd->display);
        UNLOCK_X11
        return TRUE;
    }

    return FALSE;
}

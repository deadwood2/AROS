/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: Hotkeys of the active brokers for the host window system
*/

/*
 * On AxRT a program sees only the keys pressed in its own windows. So that
 * commodity hotkeys work while another program has the keyboard focus, as
 * they do on the Amiga, the X11 driver grabs them on the X root window and
 * feeds them back to input.device. It learns which keys to grab from here:
 * after every change of the broker tree the keys that the filters of the
 * active brokers take go to its public port (AXRT_HOTKEY_PORT). Without that
 * port nothing is sent.
 *
 * Only filters of one key with Control, Alt or Amiga among the qualifiers
 * count; a grab of a plain key (or Shift and a key) would take typing away
 * from the other programs. Filters inside filters are not followed.
 */

/* first: it defines CxObj, which libraries/commodities.h leaves opaque */
#include "cxintern.h"

#include <proto/exec.h>
#include <proto/commodities.h>
#include <devices/inputevent.h>
#include <libraries/commodities.h>
#include <exec/memory.h>

#include <string.h>

#include "../../../rom/devs/keyboard/abstractkeycodes.h"
#include "../../../arch/all-runtime/hidd/x11/x11_hotkeys.h"

#define HOTKEY_IX_MAX   128
#define HOTKEY_MAX      512

#define QUAL_KEYBOARD   (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT | IEQUALIFIER_CAPSLOCK | IEQUALIFIER_CONTROL | \
                         IEQUALIFIER_LALT | IEQUALIFIER_RALT | IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)
#define QUAL_GLOBAL     (IEQUALIFIER_CONTROL | IEQUALIFIER_LALT | IEQUALIFIER_RALT | IEQUALIFIER_LCOMMAND | \
                         IEQUALIFIER_RCOMMAND)

/* The set sent last, under cx_HotkeySemaphore */
static struct HostHotkey last_keys[HOTKEY_MAX];
static ULONG last_count = ~(ULONG)0;

/* IXs of the filters directly under the active brokers */
static ULONG collect_filters(struct CommoditiesBase *cx, IX *ix)
{
    CxObj *broker, *obj;
    ULONG count = 0;

    ObtainSemaphoreShared(&cx->cx_SignalSemaphore);
    ForeachNode(&cx->cx_BrokerList, broker)
    {
        if (CXOBJType(broker) != CX_BROKER || !(broker->co_Flags & COF_ACTIVE))
            continue;
        ForeachNode(&broker->co_ObjList, obj)
        {
            if (CXOBJType(obj) == CX_FILTER && (obj->co_Flags & COF_ACTIVE) && !(obj->co_Error & COERR_BADFILTER) &&
                    obj->co_Ext.co_FilterIX && obj->co_Ext.co_FilterIX->ix_Class == IECLASS_RAWKEY &&
                    count < HOTKEY_IX_MAX)
                ix[count++] = *obj->co_Ext.co_FilterIX;
        }
    }
    ReleaseSemaphore(&cx->cx_SignalSemaphore);

    return count;
}

/* Every code and qualifier combination of the filter's key that MatchIX()
   accepts, as keyboard.device would report it */
static ULONG filter_keys(IX *ix, struct HostHotkey *keys, ULONG count, struct Library *CxBase)
{
    struct InputEvent ie;
    UWORD code, qual;
    ULONG i;

    /* one key, not a qualifier key */
    if ((ix->ix_CodeMask & AMIGAKEYMASK) != AMIGAKEYMASK || (ix->ix_Code & KEYUPMASK & ix->ix_CodeMask))
        return count;
    code = ix->ix_Code & AMIGAKEYMASK;
    if (isQualifier(code))
        return count;

    memset(&ie, 0, sizeof(ie));
    ie.ie_Class = IECLASS_RAWKEY;
    ie.ie_Code = code;

    for (qual = 0; qual <= QUAL_KEYBOARD && count < HOTKEY_MAX; qual++)
    {
        if (!(qual & QUAL_GLOBAL))
            continue;
        ie.ie_Qualifier = qual | (isNumericPad(code) ? IEQUALIFIER_NUMERICPAD : 0);
        if (!MatchIX(&ie, ix))
            continue;
        for (i = 0; i < count; i++)
            if (keys[i].Code == code && keys[i].Qualifier == ie.ie_Qualifier)
                break;
        if (i == count)
        {
            keys[count].Code = code;
            keys[count].Qualifier = ie.ie_Qualifier;
            count++;
        }
    }

    return count;
}

VOID cx_HostHotkeys(struct Library *CxBase)
{
    struct CommoditiesBase *cx = GPB(CxBase);
    struct HostHotkeyMsg *msg;
    struct MsgPort *port;
    IX *ix;
    ULONG nix, count = 0, i, size;

    if (!(ix = AllocVec(HOTKEY_IX_MAX * sizeof(IX), MEMF_ANY)))
        return;
    size = sizeof(struct HostHotkeyMsg) + HOTKEY_MAX * sizeof(struct HostHotkey);
    if (!(msg = AllocVec(size, MEMF_CLEAR)))
    {
        FreeVec(ix);
        return;
    }

    /* One update at a time, so an older set never follows a newer one. The
       broker list is only read here, briefly: while it is locked the input
       handler lets events through unfiltered */
    ObtainSemaphore(&cx->cx_HotkeySemaphore);

    nix = collect_filters(cx, ix);
    for (i = 0; i < nix; i++)
        count = filter_keys(&ix[i], msg->Keys, count, CxBase);
    msg->Count = count;

    /* Send a changed set; a set that could not be sent is tried again */
    if (count != last_count || memcmp(msg->Keys, last_keys, count * sizeof(struct HostHotkey)))
    {
        msg->Msg.mn_Node.ln_Type = NT_MESSAGE;
        msg->Msg.mn_Length = size;

        Forbid();
        if ((port = FindPort(AXRT_HOTKEY_PORT)))
        {
            memcpy(last_keys, msg->Keys, count * sizeof(struct HostHotkey));
            last_count = count;
            PutMsg(port, &msg->Msg);
            msg = NULL;
        }
        Permit();
    }

    ReleaseSemaphore(&cx->cx_HotkeySemaphore);

    if (msg)
        FreeVec(msg);
    FreeVec(ix);
}

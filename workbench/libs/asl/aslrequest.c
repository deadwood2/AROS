/*
    Copyright (C) 1995-2015, The AROS Development Team. All rights reserved.

    Desc:
*/
#include <proto/dos.h>
#include <proto/utility.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <string.h>
#include <intuition/intuition.h>
#include "asl_intern.h"
#include "axrt_filechooser.h"

struct LayoutData *AllocCommon(ULONG, struct IntReq *, APTR, struct AslBase_intern *);
VOID FreeCommon(struct LayoutData *, struct AslBase_intern *);
BOOL HandleEvents(struct LayoutData *, struct AslReqInfo *, struct AslBase_intern *);



struct HostSelection
{
    struct IntFileReq *internal;
    struct FileRequester *request;
    struct AslBase_intern *base;
};

/* Allocate the entire result before replacing the previous one. The public
   requester retains its ASL-owned strings, WBArgs and single drawer lock. */
static int PublishHostSelection(void *context, const char *drawer, const char *const *files, unsigned int count,
                                const char *pattern)
{
    struct HostSelection *selection = context;
    struct IntFileReq *internal = selection->internal;
    struct FileRequester *request = selection->request;
    struct AslBase_intern *base = selection->base;
    APTR pool = internal->ifr_IntReq.ir_MemPool;
    STRPTR newdrawer = NULL, newfile = NULL, newpattern = NULL;
    STRPTR oldpattern = request->fr_Pattern;
    struct WBArg *args = NULL;
    BPTR lock = 0;
    unsigned int index = 0;

    if (count > 32767)
        return 0;
    newdrawer = VecPooledCloneString(drawer, NULL, pool, base);
    newfile = VecPooledCloneString(count ? files[0] : "", NULL, pool, base);
    if (pattern)
        newpattern = VecPooledCloneString(pattern, NULL, pool, base);
    if (!newdrawer || !newfile || (pattern && !newpattern))
        goto cleanup;

    if ((internal->ifr_Flags1 & FRF_DOMULTISELECT) && count)
    {
        lock = Lock(newdrawer, ACCESS_READ);
        if (!lock || !(args = MyAllocVecPooled(pool, sizeof(*args) * count, base)))
            goto cleanup;
        for (; index < count; index++)
        {
            args[index].wa_Name = VecPooledCloneString(files[index], NULL, pool, base);
            if (!args[index].wa_Name)
                goto cleanup;
            args[index].wa_Lock = lock;
        }
    }

    MyFreeVecPooled(request->fr_Drawer, base);
    MyFreeVecPooled(request->fr_File, base);
    StripRequester(request, ASL_FileRequest, base);
    request->fr_Drawer = internal->ifr_Drawer = newdrawer;
    request->fr_File = internal->ifr_File = newfile;
    if (pattern)
    {
        MyFreeVecPooled(oldpattern, base);
        oldpattern = newpattern;
    }
    request->fr_Pattern = internal->ifr_Pattern = oldpattern;
    request->fr_ArgList = args;
    request->fr_NumArgs = args ? count : 0;
    if (internal->ifr_GetSortBy)
        *internal->ifr_GetSortBy = internal->ifr_SortBy;
    if (internal->ifr_GetSortOrder)
        *internal->ifr_GetSortOrder = internal->ifr_SortOrder;
    if (internal->ifr_GetSortDrawers)
        *internal->ifr_GetSortDrawers = internal->ifr_SortDrawers;
    return 1;

cleanup:
    while (index > 0)
        MyFreeVecPooled(args[--index].wa_Name, base);
    MyFreeVecPooled(args, base);
    if (lock)
        UnLock(lock);
    MyFreeVecPooled(newdrawer, base);
    MyFreeVecPooled(newfile, base);
    MyFreeVecPooled(newpattern, base);
    return 0;
}

static int HostFileRequest(struct ReqNode *node, struct TagItem *tags, struct AslBase_intern *base)
{
    AxrtFileChooserHook choose = (AxrtFileChooserHook)GetTagData(AXRT_ASL_FILE_CHOOSER, 0, tags);
    struct IntFileReq *internal = (struct IntFileReq *)node->rn_IntReq;
    struct IntReq *common = &internal->ifr_IntReq;
    struct HostSelection selection = { internal, node->rn_Req, base };
    struct AxrtFileChooser request;

    /* Event hooks need ASL's own window and way of listing the files. */
    if (!choose || common->ir_IntuiMsgFunc || internal->ifr_FilterFunc || internal->ifr_HookFunc ||
        (internal->ifr_Flags2 & FRF_FILTERDRAWERS))
        return -1;

    request = (struct AxrtFileChooser){
        common->ir_Window,
        common->ir_TitleText ? common->ir_TitleText : GetString(common->ir_TitleID, common->ir_Catalog, base),
        common->ir_PositiveText,
        common->ir_NegativeText,
        internal->ifr_Drawer,
        internal->ifr_File,
        (internal->ifr_Flags1 & FRF_DOPATTERNS) ? internal->ifr_Pattern : NULL,
        (const char *)internal->ifr_AcceptPattern,
        (const char *)internal->ifr_RejectPattern,
        GetTagData(AXRT_ASL_FILE_CAPACITY, 256, tags),
        internal->ifr_Flags1, internal->ifr_Flags2,
        PublishHostSelection, &selection
    };
    return choose(&request);
}

#define SDEBUG 0
#define DEBUG 0


#  include <aros/debug.h>

/*****************************************************************************

    NAME */
#include <proto/asl.h>
#include <utility/tagitem.h>

        AROS_LH2(BOOL, AslRequest,

/*  SYNOPSIS */
        AROS_LHA(APTR            , requester, A0),
        AROS_LHA(struct TagItem *, tagList, A1),

/*  LOCATION */
        struct Library *, AslBase, 10, Asl)

/*  FUNCTION

    INPUTS

    RESULT

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

*****************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct ReqNode      *reqnode;
    struct IntReq       *intreq;
    struct AslReqInfo   *reqinfo;
    struct LayoutData   *ld;
    struct Window       *win;


    BOOL success = FALSE;

    D(bug("AslRequest(requester=%p, tagList=%p)\n", requester, tagList));

    if (!requester)
    {
        SetIoErr(ERROR_NO_FREE_STORE);
        return (FALSE);
    }

    /* Find the correspondent internal structure */
    reqnode = FindReqNode(requester, ASLB(AslBase));
    if (!reqnode)
    {
        return (FALSE);
    }

    intreq  = reqnode->rn_IntReq;
    reqinfo = &(ASLB(AslBase)->ReqInfo[intreq->ir_ReqType]);

/*  stegerg: this must be done when the Requester is terminated
**           before setting the new output variables in the Requester struct.
**
**    StripRequester(requester, intreq->ir_ReqType, ASLB(AslBase));
*/

    /* Parse new tags if supplied */
    if (tagList)
    {
        struct ParseTagArgs pta;

        ParseCommonTags(intreq, tagList, ASLB(AslBase));

        /* Parse requester specific tags */
        pta.pta_IntReq  = intreq;
        pta.pta_Req     = reqnode->rn_Req;
        pta.pta_Tags    = tagList;

        CallHookPkt(&(reqinfo->ParseTagsHook), &pta, ASLB(AslBase));
    }

    if (intreq->ir_ReqType == ASL_FileRequest && tagList)
    {
        int host = HostFileRequest(reqnode, tagList, ASLB(AslBase));

        if (host >= 0)
            return host > 0;
    }

    /* Now do the layout stuff */


    /* Do some allocations common for all requesters */
    ld = AllocCommon(reqinfo->UserDataSize, intreq, requester, ASLB(AslBase));
    if (ld)
    {
        D(bug("Common stuff allocated\n"));

        /* Tell the specific requester to initialize */

        ld->ld_Command = LDCMD_INIT;

        if (CallHookPkt( &(reqinfo->GadgetryHook), ld, ASLB(AslBase)))
        {
            struct NewWindow nw;
            struct TagItem   wintags[] =
            {
                {WA_CustomScreen        , (IPTR)ld->ld_Screen       }, /* stegerg: requesters should not use WA_PubScreen */
                {WA_AutoAdjust          , TRUE                      },
                {WA_NewLookMenus        , TRUE                      },
            #if AVOID_FLICKER
                {WA_BackFill            , (IPTR)LAYERS_NOBACKFILL   },
            #endif
                {TAG_DONE                                           }
            };
            ULONG           idcmp;
            BOOL            privateidcmp;

            memset(&nw, 0L, sizeof (struct NewWindow));

            /* Size */
            if (intreq->ir_Flags & IF_SIZE_REL)
            {
                nw.Width    = ld->ld_Screen->ViewPort.DWidth * ASLB(AslBase)->Prefs.ap_RelativeWidth / 100;
                nw.Height   = ld->ld_Screen->ViewPort.DHeight * ASLB(AslBase)->Prefs.ap_RelativeHeight / 100;
                /* Used only once. Next time requester is opened, it will remember it positions and size */
                intreq->ir_Flags &= ~IF_SIZE_REL;
            }
            else
            {
                nw.Width    = intreq->ir_Width;
                nw.Height   = intreq->ir_Height;
            }

            if (nw.Width < ld->ld_MinWidth) nw.Width = ld->ld_MinWidth;
            if (nw.Height < ld->ld_MinHeight) nw.Height = ld->ld_MinHeight;

            /* Position */
            if (intreq->ir_LeftEdge >= 0)
            {
                nw.LeftEdge = intreq->ir_LeftEdge;
            } else {
                nw.LeftEdge = (ld->ld_Screen->ViewPort.DWidth - (nw.Width + ld->ld_WBorLeft + ld->ld_WBorRight)) / 2
                              - ld->ld_Screen->LeftEdge;
            }
            if (intreq->ir_TopEdge >= 0)
            {
                nw.TopEdge = intreq->ir_TopEdge;
            } else {
                nw.TopEdge = (ld->ld_Screen->ViewPort.DHeight - (nw.Height + ld->ld_WBorTop + ld->ld_WBorBottom)) / 2
                             - ld->ld_Screen->TopEdge;
            }

            D(bug("MinWidth: %d, MinHeight: %d\n", ld->ld_MinWidth, ld->ld_MinHeight));

            nw.Title = intreq->ir_TitleText;
            if (!nw.Title)
            {
                nw.Title = GetString(intreq->ir_TitleID, intreq->ir_Catalog, ASLB(AslBase));
            }

            D(bug("\tWindow title: %s", nw.Title));

/*          nw.FirstGadget      = ld->ld_GList;
*/
            nw.Flags    =  WFLG_DRAGBAR    | WFLG_DEPTHGADGET   | WFLG_CLOSEGADGET    |
                           WFLG_SIZEGADGET | WFLG_SIZEBBOTTOM   | WFLG_SIMPLE_REFRESH |
                           WFLG_NOCAREREFRESH;

            if (!(intreq->ir_Flags & IF_OPENINACTIVE))
            {
                nw.Flags |= WFLG_ACTIVATE;
            }

            idcmp = IDCMP_CLOSEWINDOW | IDCMP_GADGETUP      | IDCMP_MOUSEMOVE  |
                    IDCMP_NEWSIZE     | IDCMP_REFRESHWINDOW | IDCMP_GADGETDOWN |
                    IDCMP_MENUPICK    | IDCMP_RAWKEY        | IDCMP_VANILLAKEY |
                    IDCMP_MOUSEBUTTONS;

            wintags[1].ti_Data  = nw.Width;
            wintags[2].ti_Data  = nw.Height;

            privateidcmp = ((intreq->ir_Flags & IF_PRIVATEIDCMP) || (!intreq->ir_Window));
            if (privateidcmp)
            {
                nw.IDCMPFlags = idcmp;
            }

            win = OpenWindowTagList(&nw, wintags);
            if (win)
            {
                struct Window *oldwinptr = (struct Window *) -1;
                struct Process *Self;

                if (!privateidcmp)
                {
                    win->UserPort = intreq->ir_Window->UserPort;
                    ModifyIDCMP(win, idcmp);
                }

                ld->ld_Window = win;

                ObtainSemaphore( &(ASLB(AslBase)->ReqListSem) );
                reqnode->rn_ReqWindow = win;
                ReleaseSemaphore(&(ASLB(AslBase)->ReqListSem));

                D(bug("Window opened\n"));

                D(bug
                (
                    "\tLeft: %d\n\tTop: %d\n\tWidth: %d\n\tHeight: %d\n",
                    win->LeftEdge,
                    win->TopEdge,
                    win->Width,
                    win->Height
                 ));


                /* Constraint the window minsize */

                WindowLimits
                (
                    win,
                    ld->ld_MinWidth + win->BorderLeft + win->BorderRight,
                    ld->ld_MinHeight + win->BorderTop + win->BorderBottom,
                    ~0,
                    ~0
                );

                D(bug("Window limits set\n"));

                SetFont(win->RPort, ld->ld_Font);


                /* Set process windowpointer to catch possible requesters
                    to correct screen & relative to requester window. - Piru
                    */
                Self = (struct Process *) FindTask(NULL);
                if (Self->pr_WindowPtr != (struct Window *) -1)
                {
                    oldwinptr = Self->pr_WindowPtr;
                    Self->pr_WindowPtr = win;
                }


                /* Layout the requester */
                ld->ld_Command = LDCMD_LAYOUT;
                if (CallHookPkt(&(reqinfo->GadgetryHook), ld, ASLB(AslBase)))
                {
                    D(bug("Gadgetry layout done\n"));

                    if (ld->ld_GList)
                    {
                        D(bug("Adding glist\n"));
                        AddGList(win, ld->ld_GList, -1, -1, NULL);
                        D(bug("Refreshing glist\n"));
                        RefreshGList(ld->ld_GList, win, NULL, -1);

                        D(bug("Gadgetlist refreshed\n"));
                    }

                    if (ld->ld_Menu) SetMenuStrip(win, ld->ld_Menu);

                    ld->ld_Command = LDCMD_WINDOWOPENED;
                    CallHookPkt(&(reqinfo->GadgetryHook), ld, ASLB(AslBase));

                    if (intreq->ir_Flags & IF_POPTOFRONT)
                    {
                        struct Screen   *frontscr;
                        ULONG            ilock;

                        ilock = LockIBase(0);
                        frontscr = IntuitionBase->FirstScreen;
                        UnlockIBase(ilock);

                        if (frontscr != win->WScreen)
                        {
                            ScreenToFront(win->WScreen);
                            intreq->ir_Flags |= IF_POPPEDTOFRONT;
                        }
                    }

                    /* Wait for the user to do something */
                    success = HandleEvents(ld, reqinfo, ASLB(AslBase));

                    /* Finished with event handling, clean up requester
                    specific stuff */

                    ld->ld_Command = LDCMD_CLEANUP;
                    CallHookPkt(&(reqinfo->GadgetryHook), ld, ASLB(AslBase));

                } /* if (CallHookPkt(&(reqinfo->GadgetryHook), ld, ASLB(AslBase))) */

                if (oldwinptr != (struct Window *) -1)
                {
                    Self->pr_WindowPtr = oldwinptr;
                }

                /* win is closed in FreeCommon */

            } /* if (win) */

        } /* if (CallHookPkt( &(reqinfo->GadgetryHook), ld, ASLB(AslBase))) */

        ObtainSemaphore( &(ASLB(AslBase)->ReqListSem) );
        reqnode->rn_ReqWindow = NULL;
        ReleaseSemaphore(&(ASLB(AslBase)->ReqListSem));

        FreeCommon(ld, ASLB(AslBase));

    } /* if (ld) */

    ReturnBool ("AslRequest", success);

    AROS_LIBFUNC_EXIT
} /* AslRequest */

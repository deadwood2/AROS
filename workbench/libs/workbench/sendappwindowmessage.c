/*
    Copyright (C) 1995-2013, The AROS Development Team. All rights reserved.

    Desc: check if the given window is an app window and send it a list of files
*/

#include <exec/types.h>
#include <exec/ports.h>
#include <dos/dos.h>
#include <intuition/intuition.h>

#include <proto/utility.h>

#include "workbench_intern.h"
#include <workbench/workbench.h>

#include <string.h>

static char *allocPath(char *str, APTR WorkbenchBase);

/*****************************************************************************

    NAME */
    #include <proto/workbench.h>

        AROS_LH8(BOOL, SendAppWindowMessage,
/*  SYNOPSIS */
        AROS_LHA(struct Window *, win, A0),
        AROS_LHA(ULONG, numfiles, D0),
        AROS_LHA(char **, files, A1),
        AROS_LHA(UWORD, class, D1),
        AROS_LHA(WORD, mousex, D2),
        AROS_LHA(WORD, mousey, D3),
        AROS_LHA(ULONG, seconds, D4),
        AROS_LHA(ULONG, micros, D5),

/*  LOCATION */
        struct WorkbenchBase *, WorkbenchBase, 26, Workbench)

/*  FUNCTION
        This function sends the given list of files to a registered
        AppWindow's application. If the window is not an AppWindow, nothing
        is done.

    INPUTS
        win -  window that should be checked
        numfiles - number of files in the attached array of string pointers
        files - files "list"

    RESULT
        TRUE if action succeeded

    NOTES

    EXAMPLE

        char *FileList[] =
            {"images:image1.png", "images:image2.png", "images:image3.png"};

        SendAppWindowMessage(myWindow, 3, FileList);

    BUGS

    SEE ALSO

    INTERNALS

******************************************************************************/
{
    AROS_LIBFUNC_INIT

    struct AppMessage *am;
    struct WBArg *wbargs;
    struct MsgPort *reply;
    BOOL success = FALSE, sent = FALSE, fail = FALSE;
    ULONG i;

    if (numfiles == 0) return FALSE;

    am = AllocVec(sizeof (struct AppMessage), MEMF_CLEAR);
    wbargs = AllocVec(sizeof(struct WBArg) * numfiles, MEMF_CLEAR);
    reply = CreateMsgPort();
    if (am && wbargs && reply)
    {
        /* Lock the parent directories before the Workbench lock: Lock() may take a while */
        for (i = 0; i < numfiles; i++)
        {
            char *path = allocPath(files[i], WorkbenchBase);

            wbargs[i].wa_Name = FilePart(files[i]);
            if (path)
            {
                wbargs[i].wa_Lock = Lock(path, SHARED_LOCK);
                if (wbargs[i].wa_Lock == BNULL) fail = TRUE;
                FreeVec(path);
            }
            else
                fail = TRUE;
        }

        if (!fail)
        {
            struct Node *s;

            LockWorkbenchShared();
            for (s = WorkbenchBase->wb_AppWindows.lh_Head; s->ln_Succ; s = s->ln_Succ)
            {
                struct AppWindow *aw = (struct AppWindow *) s;

                if (aw->aw_Window != win)
                    continue;
                am->am_NumArgs = numfiles;
                am->am_ArgList = wbargs;
                am->am_ID = aw->aw_ID;
                am->am_UserData = aw->aw_UserData;
                am->am_Type = AMTYPE_APPWINDOW;
                am->am_Version = AM_VERSION;
                am->am_Class = class;
                am->am_MouseX = mousex;
                am->am_MouseY = mousey;
                am->am_Seconds = seconds;
                am->am_Micros = micros;
                am->am_Message.mn_ReplyPort = reply;
                PutMsg(aw->aw_MsgPort, (struct Message *) am);
                sent = TRUE;
                break;
            }
            UnlockWorkbench();

            /*
             * Wait for the reply without the lock: the application may
             * remove its AppWindow (which needs the lock) before it answers.
             */
            if (sent)
            {
                WaitPort(reply);
                GetMsg(reply);
                success = TRUE;
            }
        }

        for (i = 0; i < numfiles; i++)
        {
            if (wbargs[i].wa_Lock) UnLock(wbargs[i].wa_Lock);
        }
    }
    if (reply)
        DeleteMsgPort(reply);
    FreeVec(wbargs);
    FreeVec(am);

    return success;

    AROS_LIBFUNC_EXIT
} /* SendAppWindowMessage() */

/*****************************************************************************/

static char *allocPath(char *str, APTR WorkbenchBase)
{
    char *s0, *s1, *s;

    s = NULL;
    s0 = str;

    s1 = PathPart(str);
    if (s1)
    {
        int  l;

        for (l = 0; s0 != s1; s0++,l++);
        s = AllocVec(l + 1, MEMF_CLEAR);
        if (s) strncpy(s, str, l);
    }
    return s;
}

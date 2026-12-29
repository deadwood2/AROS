/*
    Copyright  2011-2012, The AROS Development Team.
*/

#ifndef SCREENDECORCLASS_H
#define SCREENDECORCLASS_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/classes.h>

#include <exec/semaphores.h>

#include "newimage.h"

struct DecorConfig;
struct DecorImages;

struct ScreenData
{
    struct MinNode   node;      /* AxRuntime: in the list of open screens */
    struct Screen   *screen;
    LONG             fontheight;

    /* These are default decorator images translated to depth/attributes of screen
       on which the decorator is used. WindowData and MenuData points into these
       objects */
    struct DecorImages * di;
    
    struct NewImage *img_sdepth;
    struct NewImage *img_sbarlogo;
    struct NewImage *img_stitlebar;
    
    /* XXX HACK */
    /* This is needed because a call to Menu::DrawSysImage gets passed ScreenData
       as UserBuffer instead of MenuData */

    struct NewImage *img_amigakey;
    struct NewImage *img_menucheck;
    struct NewImage *img_submenu;
    /* XXX HACK */

    LONG            ActivePen;
    LONG            DeactivePen;
    BOOL            truecolor;
};

#define SDA_DecorImages     0x20003
#define SDA_DecorConfig     0x20004
#define SDA_TitleChild     0x20005

struct IClass * MakeScreenDecorClass();

/* AxRuntime: the skin of open screens and windows can change (see
   ChangeWindowSkin()). Every method of the three classes holds the lock
   shared; the change holds it exclusively, and so do the methods for a
   screen that opens or closes. Pointers to a configuration and to an image
   stay valid; what they point to changes. */
extern struct SignalSemaphore DecorLock;
extern ULONG DecorGeneration;       /* counts the changes */

void InitDecorLock(void);
void ChangeScreens(struct DecorConfig *dc, struct DecorImages *di);
void SwapImages(struct DecorImages *a, struct DecorImages *b);
#endif

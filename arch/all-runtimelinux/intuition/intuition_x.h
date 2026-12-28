#ifndef _INTUITION_X_H_
#define _INTUITION_X_H_

/*
    Copyright (C) 2022, The AROS Development Team. All rights reserved.
*/

#ifndef EXEC_TYPES_H
#   include <exec/types.h>
#endif
#ifndef INTUITION_INTUITION_H
#   include <intuition/intuition.h>
#endif

VOID StartupIntuitionX(struct IntuitionBase *IntuitionBase);

VOID HandleFromX11(struct IntuitionBase *IntuitionBase);
struct Layer *WhichLayer_X11(struct Layer_Info *li, LONG x, LONG y, struct IntuitionBase *IntuitionBase);

BOOL askwm(void);
VOID SendToWM_Close(struct Window *win, struct IntuitionBase *IntuitionBase);
VOID SendToWM_Activate(struct Window *win, struct IntuitionBase *IntuitionBase);
VOID SendToWM_Restack(struct Window *win, WORD topbottom, struct IntuitionBase *IntuitionBase);
VOID SendToWM_Move(struct Window *win, WORD new_left, WORD new_top, struct IntuitionBase *IntuitionBase);
VOID SendToWM_Resize(struct Window *win, WORD new_width, WORD new_height, struct IntuitionBase *IntuitionBase);
VOID SendToWM_Minimize(struct Window *win, struct IntuitionBase *IntuitionBase);
BOOL SendToWM_MoveResizeDrag(struct Window *win, LONG direction, struct IntuitionBase *IntuitionBase);
#define WM_MOVERESIZE_SIZE_BOTTOMRIGHT 4
#define WM_MOVERESIZE_MOVE 8
VOID SendToWM_SetScreenBarTitle(struct Window *win, struct IntuitionBase *IntuitionBase);
VOID SetXWindowTitle(struct Window *win, struct IntuitionBase *IntuitionBase);

/* gadgets: the gadget list given to OpenWindow() (WA_Gadgets), which
   Intuition adds to the window only after this call. hidden: the window
   was opened with WA_Hidden and its X window stays unmapped */
VOID OpenXWindow(struct Window *win, struct Gadget *gadgets, BOOL hidden, struct BitMap **windowBitMap,
    struct Layer_Info **layerInfo, struct IntuitionBase *IntuitionBase, struct GfxBase *GfxBase,
    struct LayersBase * LayersBase);
VOID XWindowLimits(struct Window *win, struct IntuitionBase *IntuitionBase);
VOID GetXScreenDimensions(WORD *width, WORD *height, struct IntuitionBase *IntuitionBase);
BOOL IsXWindowMinimized(struct Window *win, struct IntuitionBase *IntuitionBase);

VOID OpenScreenBarXWindow(struct BitMap *screenBitmap, struct BitMap **barBitMap, struct Layer_Info **layerInfo,
        WORD width, WORD height, struct IntuitionBase *IntuitionBase, struct GfxBase *GfxBase,
        struct LayersBase * LayersBase);

void DrawOutline(WORD x1, WORD y1, WORD x2, WORD y2, struct IntuitionBase *IntuitionBase);
void ClearOutline(struct IntuitionBase *IntuitionBase);

#endif /* _INTUITION_X_H_ */


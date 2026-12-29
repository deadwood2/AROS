#ifndef INTUITION_EXTENSIONS_H
#define INTUITION_EXTENSIONS_H

/*
    Copyright © 2003 - 2010, The AROS Development Team. All rights reserved.
    $Id$
*/

#include <exec/types.h>

/*** Sysiclass **************************************************************/
/*= SYSIA_Which ============================================================*/
#define ICONIFYIMAGE             (0x12L)
#define LOCKIMAGE                (0x13L)
#define MUIIMAGE                 (0x14L)
#define POPUPIMAGE               (0x15L)
#define SNAPSHOTIMAGE            (0x16L)
#define JUMPIMAGE                (0x17L)
#define MENUTOGGLEIMAGE          (0x19L)
#define SUBMENUIMAGE             (0x1AL)

/*** Window attributes ******************************************************/

#define WA_ExtraTitlebarGadgets                 (WA_Dummy + 151)
#define WA_ExtraGadgetsStartID                  (WA_Dummy + 152)
#define WA_ExtraGadget_Iconify                  (WA_Dummy + 153)
#define WA_ExtraGadget_Lock                     (WA_Dummy + 154)
#define WA_ExtraGadget_MUI                      (WA_Dummy + 155)
#define WA_ExtraGadget_PopUp                    (WA_Dummy + 156)
#define WA_ExtraGadget_Snapshot                 (WA_Dummy + 157)
#define WA_ExtraGadget_Jump                     (WA_Dummy + 158)

/* AxRuntime: WA_HostDecoration (BOOL, default FALSE) gives the window the
   frame of the window manager of the host: its title bar with the title and
   the buttons to minimise, to maximise (a window with a size or zoom
   gadget) and to close (a window with a close gadget), and its moving and
   resizing. Intuition then draws no title bar and none of the drag, close,
   depth and zoom gadgets; the left, right and bottom borders, the size
   gadget and the gadgets of the application stay. Closing from the window
   manager sends IDCMP_CLOSEWINDOW. Borderless and backdrop windows, and
   windows without a title bar, ignore it. */
#define WA_HostDecoration                       (WA_Dummy + 170)

/* AxRuntime: while Intuition draws a resize outline, show its pixel size
   in the window title. The application's title returns when the drag ends. */
#define WA_ShowResizeSize                       (TAG_USER + 0x41585201)


/* AxRuntime: gives the windows of this program the skin at path, an AmigaDOS
   path as in AXRT_THEME; THEME: leads there from then on. A window opened
   afterwards has the borders of the new skin. An open one keeps their sizes
   and shows the new images when its frame is drawn next (RefreshWindowFrame()
   or a change of the active window). FALSE, and nothing changed: there is no
   complete skin at path, or one with other images than the skin in use.
   Only for a process, not for a task. */
BOOL ChangeWindowSkin(CONST_STRPTR path);

/*= WA_ExtraTitlebarGadgets ================================================*/
/*- Flags ------------------------------------------------------------------*/
#define ETG_ICONIFY              (0x01L)
#define ETG_LOCK                 (0x02L)
#define ETG_MUI                  (0x04L)
#define ETG_POPUP                (0x08L)
#define ETG_SNAPSHOT             (0x10L)
#define ETG_JUMP                 (0x20L)

/*- Gadget ID offsets ------------------------------------------------------*/
#define ETD_Iconify              (0)
#define ETD_Lock                 (1)
#define ETD_MUI                  (2)
#define ETD_PopUp                (3)
#define ETD_Snapshot             (4)
#define ETD_Jump                 (5)

/*- Gadget IDs -------------------------------------------------------------*/
#define ETI_Dummy                (0xFFD0)
#define ETI_Iconify              (ETI_Dummy + ETD_Iconify)
#define ETI_Lock                 (ETI_Dummy + ETD_Lock)
#define ETI_MUI                  (ETI_Dummy + ETD_MUI)
#define ETI_PopUp                (ETI_Dummy + ETD_PopUp)
#define ETI_Snapshot             (ETI_Dummy + ETD_Snapshot)
#define ETI_Jump                 (ETI_Dummy + ETD_Jump)



/*** Defines for WindowAction() *********************************************/
/*= Commands ===============================================================*/
#define WAC_BASE                 (0x0001)
#define WAC_HIDEWINDOW           (WAC_BASE + 0)
#define WAC_SHOWWINDOW           (WAC_BASE + 1)
#define WAC_SENDIDCMPCLOSE       (WAC_BASE + 2)
#define WAC_MOVEWINDOW           (WAC_BASE + 3)
#define WAC_SIZEWINDOW           (WAC_BASE + 4)
#define WAC_CHANGEWINDOWBOX      (WAC_BASE + 5)
#define WAC_WINDOWTOFRONT        (WAC_BASE + 6)
#define WAC_WINDOWTOBACK         (WAC_BASE + 7)
#define WAC_ZIPWINDOW            (WAC_BASE + 8)
#define WAC_MOVEWINDOWINFRONTOF  (WAC_BASE + 9)
#define WAC_ACTIVATEWINDOW       (WAC_BASE + 10)

/*= Tags ===================================================================*/
#define WAT_BASE                 (TAG_USER)

/*- WAC_MOVEWINDOW ---------------------------------------------------------*/
#define WAT_MOVEWINDOWX          (WAT_BASE + 1)
#define WAT_MOVEWINDOWY          (WAT_BASE + 2)

/*- WAC_SIZEWINDOW ---------------------------------------------------------*/
#define WAT_SIZEWINDOWX          (WAT_BASE + 3)
#define WAT_SIZEWINDOWY          (WAT_BASE + 4)

/*- WAC_CHANGEWINDOWBOX ----------------------------------------------------*/
#define WAT_WINDOWBOXLEFT        (WAT_BASE + 5)
#define WAT_WINDOWBOXTOP         (WAT_BASE + 6)
#define WAT_WINDOWBOXWIDTH       (WAT_BASE + 7)
#define WAT_WINDOWBOXHEIGHT      (WAT_BASE + 8)

/*- WAC_MOVEWINDOWINFRONTOF ------------------------------------------------*/
#define WAT_MOVEWBEHINDWINDOW    (WAT_BASE + 9)

/*** Defines for GetMonitorList() *******************************************/
#define GMLA_Dummy	(TAG_USER + 0x4000)
#define GMLA_DisplayID	(GMLA_Dummy + 1)

#endif /* INTUITION_EXTENSIONS_H */

/*
    Copyright (C) 1995-2011, The AROS Development Team. All rights reserved.

    Desc: Draw the list of gels
*/

#include <aros/debug.h>
#include <proto/graphics.h>

#include "graphics_intern.h"
#include "gfxfuncsupport.h"
#include "gels_internal.h"

/*****************************************************************************

    NAME */
        #include <clib/graphics_protos.h>

        AROS_LH2(void, DrawGList,

/*  SYNOPSIS */
        AROS_LHA(struct RastPort *, rp, A1),
        AROS_LHA(struct ViewPort *, vp, A0),

/*  LOCATION */
        struct GfxBase *, GfxBase, 19, Graphics)

/*  FUNCTION
        Process the gel list, draw VSprites and Bobs.

    INPUTS
        rp - RastPort where Bobs will be drawn
        vp - ViewPort for VSprites

    RESULT

    NOTES

    EXAMPLE

    BUGS

    SEE ALSO

    INTERNALS

    HISTORY

*****************************************************************************/
{
        AROS_LIBFUNC_INIT

        struct VSprite * CurVSprite = rp->GelsInfo->gelHead;
        struct VSprite * AfterPathVSprite = NULL;
        int              followdrawpath;
        struct VSprite * PrevVSprite = NULL;
        struct VSprite * vs, * next;

        /* Remove Bobs before picking a DrawPath or building the new ClearPath.
         * RemIBob() restores the image underneath and calls RemVSprite(),
         * which repairs both paths and frees unused boundary IntVSprites.
         */
        for (vs = CurVSprite->NextVSprite; vs->NextVSprite; vs = next) {
                next = vs->NextVSprite;
                if (!(vs->Flags & VSPRITE) && vs->VSBob && (vs->VSBob->Flags & BOBSAWAY)) {
                        RemIBob(vs->VSBob, rp, vp);
                        vs->VSBob->Flags |= BOBNIX;
                        vs->Flags &= ~BACKSAVED;
                        vs->ClearPath = NULL;
                }
        }

        /*
         * CurVSprite is not a valid VSprite but the "boundary vsprite"
         * Should I follow the DrawPath?
         */
        if (NULL != CurVSprite->IntVSprite &&
            NULL != CurVSprite->IntVSprite->DrawPath) {
                followdrawpath = TRUE;
                AfterPathVSprite = CurVSprite->NextVSprite;
                CurVSprite = CurVSprite->IntVSprite->DrawPath;
        } else {
                followdrawpath = FALSE;
                CurVSprite = CurVSprite->NextVSprite;
        }

        /*
         * As long as I don't step on the last boundary vsprite
         */
        while (NULL != CurVSprite->NextVSprite) {
                /*
                 * Check a few flags that must not be set.
                 * The Bob should not be out of the rastport or already be drawn
                 */
                if ( 0 == (CurVSprite->Flags & (GELGONE)) ||
                   (NULL != (CurVSprite->VSBob) && 0 == (CurVSprite->VSBob->Flags & BDRAWN))) {
                        /*
                         * If this VSprite was overlapping with other VSprites
                         * the follow the ClearPath first and clear all the
                         * VSprites on that path. That routine will also reset
                         * the ClearPath variable on all encountered VSprites.
                         * If it was not overlapping with other VSprites but
                         * was visible before it will either clear or back up
                         * the previous background.
                         */

                        if (NULL != CurVSprite->VSBob)
                                _ClearBobAndFollowClearPath(CurVSprite,rp,GfxBase);

                        /*
                         * If I am supposed to back up the background then
                         * I have to do it now!!
                         * This unfortunatley has also to be done if the
                         * VSprite/Bob did not move since it could have
                         * changed its appearance.
                         */
                        if (0 != (CurVSprite->Flags & SAVEBACK) && NULL != CurVSprite->VSBob)
                        {
                                /*
                                 * AddVSprite() leaves the conversion to the drawing, so
                                 * the save buffer of a new Bob does not exist yet
                                 */
                                _ValidateIntVSprite(CurVSprite->IntVSprite,
                                                    rp,
                                                    FALSE,
                                                    GfxBase);
                                BltRastPortBitMap(rp,
                                                  CurVSprite->X,
                                                  CurVSprite->Y,
                                                  CurVSprite->IntVSprite->SaveBuffer,
                                                  0,
                                                  0,
                                                  CurVSprite->Width << 4,
                                                  CurVSprite->Height,
                                                  0x0c0, GfxBase);

                                CurVSprite->Flags |= BACKSAVED;
                        }
                        else kprintf("NOT SAVING BACKGROUND!\n");

                        /* Draw the VSprite or Bob at its current location. */
                        {
                                _ValidateIntVSprite(CurVSprite->IntVSprite,
                                                    rp,
                                                    FALSE,
                                                    GfxBase);

                                /* FIXME: Wrong minterm is used.
                                 * Need to implement mintern '0xe0'.
                                 */
                            
#if (0)
#define VS_MINTERM      0x0e0
#else
/* should be 0xe0! */
#define VS_MINTERM      0x0c0
#endif
                                if ((CurVSprite->VSBob) && (CurVSprite->VSBob->ImageShadow))
                                    BltMaskBitMapRastPort(CurVSprite->IntVSprite->ImageData,
                                                  0,
                                                  0,
                                                  rp,
                                                  CurVSprite->X,
                                                  CurVSprite->Y,
                                                  CurVSprite->Width << 4,
                                                  CurVSprite->Height,
                                                  VS_MINTERM,
                                                  (PLANEPTR)CurVSprite->VSBob->ImageShadow);
                                else
                                    BltBitMapRastPort(CurVSprite->IntVSprite->ImageData,
                                                  0,
                                                  0,
                                                  rp,
                                                  CurVSprite->X,
                                                  CurVSprite->Y,
                                                  CurVSprite->Width << 4,
                                                  CurVSprite->Height,
                                                  VS_MINTERM );
                                
#undef VS_MINTERM
                                /*
                                 * I will need to know the vsprite's coordinates
                                 * that it has now the next time as well for clearing
                                 * purposes.
                                 */
                                CurVSprite->OldX = CurVSprite->X;
                                CurVSprite->OldY = CurVSprite->Y;

                                if (CurVSprite->VSBob) {
                                        /*
                                         * it's a bob! mark it as drawn.
                                         */
                                        CurVSprite->VSBob->Flags |= BDRAWN;
                                        CurVSprite->VSBob->Flags &= ~BOBNIX;
                                }
                        }
                }
        
                /*
                 * ClearPath is followed by _ClearBobAndFollowClearPath(), which
                 * requires a Bob. Skip standalone VSprites in either draw order.
                 */
                if (CurVSprite->VSBob) {
                        if (NULL != PrevVSprite)
                                PrevVSprite->ClearPath = CurVSprite;
                        PrevVSprite = CurVSprite;
                }

                if (followdrawpath) {
                        CurVSprite = CurVSprite->IntVSprite->DrawPath;
                        if (NULL == CurVSprite) {
                                followdrawpath = FALSE;
                                PrevVSprite = NULL;
                                CurVSprite = AfterPathVSprite;
                        }
                } else {
                        CurVSprite = CurVSprite->NextVSprite;
                        /*
                         * Does a DrawPath start here?
                         * If yes, then I will follow the DrawPath
                         * after I am done with this VSprite.
                         * The tail has an IntVSprite only when AddBob() gave it
                         * one: not in a list of VSprites alone, nor once
                         * RemVSprite() freed it as the list became empty.
                         */
                        if (NULL != CurVSprite->IntVSprite &&
                            NULL != CurVSprite->IntVSprite->DrawPath) {
                                followdrawpath = TRUE;
                                AfterPathVSprite = CurVSprite->NextVSprite;
                        }
                }
        } /* while not all bobs/vsprites are drawn */

        AROS_LIBFUNC_EXIT
    
} /* DrawGList */

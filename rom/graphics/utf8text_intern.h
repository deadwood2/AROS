#ifndef GRAPHICS_UTF8TEXT_INTERN_H
#define GRAPHICS_UTF8TEXT_INTERN_H

#include <graphics/utf8text.h>

/* A UTF-8 RastPort takes text with a byte beyond ASCII to utf8text.c.
   ASCII keeps the font's own path. */
static inline BOOL utf8_text(const struct RastPort *rp, const char *text, ULONG count)
{
    if (!(rp->Flags & RPF_UTF8))
        return FALSE;
    while (count--)
        if ((UBYTE)*text++ >= 0x80)
            return TRUE;
    return FALSE;
}

/* utf8_text() for TextFit(): going backwards, text points at the last byte */
static inline BOOL utf8_fit_text(const struct RastPort *rp, const char *text, ULONG count, LONG direction)
{
    return utf8_text(rp, direction < 0 && count ? text - (count - 1) : text, count);
}

void utf8_draw(struct RastPort *, const char *, ULONG, struct GfxBase *);
WORD utf8_extent(struct RastPort *, const char *, ULONG, struct TextExtent *, struct GfxBase *);
ULONG utf8_fit(struct RastPort *, const char *, ULONG, struct TextExtent *,
               const struct TextExtent *, int, ULONG, ULONG, struct GfxBase *);

#endif

#ifndef GRAPHICS_UTF8TEXT_H
#define GRAPHICS_UTF8TEXT_H

#include <exec/types.h>
#include <graphics/text.h>
#include <utility/tagitem.h>

/* On AxRT, counts and positions in a UTF-8 RastPort are still byte offsets. */
#define RPF_UTF8 (1U << 15)

/* TextFontExtension tag pointing to the font's 256 native Unicode values. */
#define TA_AxRTCodePage (TAG_USER + 0x41585401)

static inline ULONG UTF8Sequence(const char *text, ULONG size)
{
    const UBYTE *s = (const UBYTE *)text;
    ULONG n, i;

    if (!size)
        return 0;
    if (s[0] < 0x80)
        return 1;
    if (s[0] < 0xc2 || s[0] > 0xf4)
        return 0;
    n = s[0] < 0xe0 ? 2 : s[0] < 0xf0 ? 3 : 4;
    if (size < n ||
        (s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] > 0x9f) ||
        (s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] > 0x8f))
        return 0;
    for (i = 1; i < n; ++i)
        if ((s[i] & 0xc0) != 0x80)
            return 0;
    return n;
}

/* Legacy strings and Linux names containing invalid byte sequences can
   continue to use the caller's existing single-byte font. */
static inline BOOL UTF8Multibyte(const char *text, ULONG size)
{
    BOOL multibyte = FALSE;
    ULONG n;

    while (size)
    {
        if (!(n = UTF8Sequence(text, size)))
            return FALSE;
        if (n > 1)
            multibyte = TRUE;
        text += n;
        size -= n;
    }
    return multibyte;
}

/* Every byte belongs to a complete UTF-8 sequence (plain ASCII included). */
static inline BOOL UTF8Valid(const char *text, ULONG size)
{
    ULONG n;

    while (size)
    {
        if (!(n = UTF8Sequence(text, size)))
            return FALSE;
        text += n;
        size -= n;
    }
    return TRUE;
}

/* Start of the character before byte offset pos of valid UTF-8 text. */
static inline ULONG UTF8Previous(const char *text, ULONG pos)
{
    if (!pos)
        return 0;
    for (--pos; pos && ((UBYTE)text[pos] & 0xc0) == 0x80; --pos)
        ;
    return pos;
}

/* The UTF-8 bytes of a character typed as one byte of the font's code page
   (TA_AxRTCodePage; Latin-1 for a font without one). Returns the number of
   bytes written to out (1 to 3), or 0 when the byte has no character. */
static inline ULONG UTF8FromNative(const struct TextFont *font, UBYTE byte, char *out)
{
    ULONG ch = byte;

    if (font && (font->tf_Style & FSF_TAGGED))
    {
        const struct TextFontExtension *ext = (const struct TextFontExtension *)font->tf_Extension;
        const struct TagItem *item;

        for (item = ext && ext->tfe_BackPtr == font ? ext->tfe_Tags : NULL; item && item->ti_Tag != TAG_DONE; ++item)
            if (item->ti_Tag == TA_AxRTCodePage)
            {
                ch = ((const UWORD *)item->ti_Data)[byte];
                break;
            }
    }
    if (!ch)
        return 0;
    if (ch < 0x80)
    {
        out[0] = (char)ch;
        return 1;
    }
    if (ch < 0x800)
    {
        out[0] = (char)(0xc0 | (ch >> 6));
        out[1] = (char)(0x80 | (ch & 0x3f));
        return 2;
    }
    out[0] = (char)(0xe0 | (ch >> 12));
    out[1] = (char)(0x80 | ((ch >> 6) & 0x3f));
    out[2] = (char)(0x80 | (ch & 0x3f));
    return 3;
}
#endif

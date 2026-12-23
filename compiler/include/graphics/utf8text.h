#ifndef GRAPHICS_UTF8TEXT_H
#define GRAPHICS_UTF8TEXT_H

#include <exec/types.h>
#include <graphics/text.h>
#include <utility/tagitem.h>

/* AxRT text is UTF-8: InitRastPort() sets the flag. Counts and positions
   stay byte offsets, and a byte that belongs to no complete sequence is one
   character, shown as U+FFFD. */
#define RPF_UTF8 (1U << 15)

/* TextFontExtension tag pointing to the Unicode values of the font's 256
   glyphs. Text with the flag above draws those characters from the font. */
#define TA_AxRTCodePage (TAG_USER + 0x41585401)
/* TextFontExtension tag naming the font's family, which draws the other
   characters; diskfont takes it from the .otag tag OT_AxRTFamily (indirect,
   the family Fontconfig knows the font file by) */
#define TA_AxRTFamily (TAG_USER + 0x41585402)
#define OT_AxRTFamily (TAG_USER + 0x41588001)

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

/* Bytes of the character at text: a complete sequence, or one byte that
   belongs to none. 0 only when size is 0. */
static inline ULONG UTF8Char(const char *text, ULONG size)
{
    ULONG n = UTF8Sequence(text, size);

    return n || !size ? n : 1;
}

/* Start of the character that holds byte offset pos of text */
static inline ULONG UTF8Start(const char *text, ULONG size, ULONG pos)
{
    ULONG start = 0, next;

    while (start < pos && start < size && (next = start + UTF8Char(text + start, size - start)) <= pos)
        start = next;
    return start;
}

/* Bytes of text cut at size, less the start of a sequence that the cut split */
static inline ULONG UTF8Cut(const char *text, ULONG size)
{
    const UBYTE *s = (const UBYTE *)text;
    ULONG lead = size;

    while (lead > 0 && size - lead < 3 && (s[lead - 1] & 0xc0) == 0x80)
        --lead;
    if (lead > 0 && s[lead - 1] >= 0xc2 && s[lead - 1] <= 0xf4 &&
        size - lead + 1 < (s[lead - 1] < 0xe0 ? 2U : s[lead - 1] < 0xf0 ? 3U : 4U))
        return lead - 1;
    return size;
}

/* Start of the character that ends at byte offset pos, which is a character
   boundary of text (bad bytes count as characters, as in UTF8Char()) */
static inline ULONG UTF8Previous(const char *text, ULONG pos)
{
    ULONG lead;

    if (!pos)
        return 0;
    for (lead = pos - 1; lead > 0 && pos - lead < 4 && ((UBYTE)text[lead] & 0xc0) == 0x80; --lead)
        ;
    if (lead < pos - 1 && UTF8Sequence(text + lead, pos - lead) == pos - lead)
        return lead;
    return pos - 1;
}
#endif

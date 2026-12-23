/*
    AxRT: text is UTF-8. Stricmp() and Strnicmp() compare characters: a
    complete sequence by the lower case of its Unicode character, any other
    byte as itself, after all characters. A character whose lower case takes
    other bytes (the Kelvin sign, U+212A, is k) stays as it is, so texts
    equal without case have the same length: emul-handler copies the name
    it finds in place of the one asked for.
*/
#include <glib.h>

#include <exec/types.h>
#include <graphics/utf8text.h>

#include "utf8compare.h"

/* The character at *text, folded, and the bytes it takes */
static guint32 folded_char(CONST_STRPTR text, ULONG *bytes)
{
    UBYTE c = *text;
    ULONG n;

    *bytes = 1;
    if (c < 0x80)
        return c >= 'A' && c <= 'Z' ? c + 0x20 : c;
    /* A sequence is at most 4 bytes; NUL ends it like any byte below 0x80 */
    if ((n = UTF8Sequence((const char *)text, 4)))
    {
        gunichar u = g_utf8_get_char((const char *)text), lower = g_unichar_tolower(u);

        *bytes = n;
        return g_unichar_to_utf8(lower, NULL) == (gint)n ? lower : u;
    }
    return 0x110000 + c;
}

LONG utf8_compare(CONST_STRPTR string1, CONST_STRPTR string2, LONG length)
{
    guint32 c1, c2;

    do
    {
        ULONG n1, n2;

        c1 = folded_char(string1, &n1);
        c2 = folded_char(string2, &n2);
        string1 += n1;
        string2 += n2;
        if (length > 0)
            length = length > (LONG)n1 ? length - (LONG)n1 : 0;
    } while (c1 == c2 && c1 && length);

    return c1 < c2 ? -1 : c1 > c2 ? 1 : 0;
}

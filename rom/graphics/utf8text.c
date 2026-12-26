/* UTF-8 text of AxRuntime RastPorts. Keep the active font's glyphs where
   available and use Pango for the other characters and complex shaping. */
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <fontconfig/fontconfig.h>
#include <pango/pangocairo.h>

#include "graphics_intern.h"
#undef CyberGfxBase
#include <graphics/utf8text.h>
#include <dos/hostnames.h>
#include <proto/graphics.h>
#include <proto/exec.h>
#include <proto/cybergraphics.h>

struct UTF8Layout
{
    PangoLayout *layout;
    double scale;
};

/* A tag of the font's TextFontExtension (diskfont adds the AxRT ones) */
static IPTR font_tag(const struct TextFont *font, Tag tag)
{
    struct TextFontExtension *ext = (struct TextFontExtension *)font->tf_Extension;
    if ((font->tf_Style & FSF_TAGGED) && ext && ext->tfe_BackPtr == font)
        for (const struct TagItem *item = ext->tfe_Tags; item && item->ti_Tag != TAG_DONE; ++item)
            if (item->ti_Tag == tag)
                return item->ti_Data;
    return 0;
}

static void finish_fonts(int status, void *data)
{
    (void)status;
    (void)data;
    /* exit() skips the calling thread's TLS destructors. Release its
       Pango font map while the Fontconfig configuration is still live. */
    pango_cairo_font_map_set_default(NULL);
    FcFini();
}

static struct UTF8Layout openlayout(const struct RastPort *rp)
{
    /* Fontconfig owns one configuration per process, shared by the
       Pango font maps of all tasks. Never finalize it per layout. */
    static gsize registered;
    if (g_once_init_enter(&registered))
    {
        on_exit(finish_fonts, NULL);
        g_once_init_leave(&registered, 1);
    }

    PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
    BOOL fixed = !(rp->Font->tf_Flags & FPF_PROPORTIONAL);
    CONST_STRPTR family = (CONST_STRPTR)font_tag(rp->Font, TA_AxRTFamily);
    PangoFontDescription *font = pango_font_description_new();
    PangoFontMetrics *metrics;
    double nominal = rp->TxHeight * (double)PANGO_SCALE, size = nominal;
    int ascent, descent;
    struct UTF8Layout result = {pango_layout_new(context), 1.0};

    /* The font's own family, else the system's Sans or Monospace, with
       Fontconfig's fallback fonts for characters it lacks */
    pango_font_description_set_family(font, family ? (const char *)family : fixed ? "Monospace" : "Sans");
    if (rp->AlgoStyle & FSF_BOLD)
        pango_font_description_set_weight(font, PANGO_WEIGHT_BOLD);
    if (rp->AlgoStyle & FSF_ITALIC)
        pango_font_description_set_style(font, PANGO_STYLE_ITALIC);

    pango_font_description_set_absolute_size(font, size);
    metrics = pango_context_get_metrics(context, font, NULL);
    ascent = pango_font_metrics_get_ascent(metrics);
    descent = pango_font_metrics_get_descent(metrics);
    if (ascent > 0)
        size = MIN(size, nominal * rp->TxBaseline * PANGO_SCALE / ascent);
    if (descent > 0)
        size = MIN(size, nominal * (rp->TxHeight - rp->TxBaseline) * PANGO_SCALE / descent);
    pango_font_metrics_unref(metrics);

    pango_font_description_set_absolute_size(font, MAX(size, PANGO_SCALE));
    pango_layout_set_font_description(result.layout, font);
    pango_layout_set_single_paragraph_mode(result.layout, TRUE);
    pango_font_description_free(font);
    g_object_unref(context);

    /* Keep Latin cells in a fixed-width run aligned with the Amiga font.
       Pango can give wide and combining characters their own widths. */
    if (fixed)
    {
        int width;
        pango_layout_set_text(result.layout, "0", 1);
        pango_layout_get_size(result.layout, &width, NULL);
        if (width)
            result.scale = (rp->TxWidth + rp->TxSpacing) * (double)PANGO_SCALE / width;
    }
    return result;
}

/* U+FFFD shows a byte that belongs to no complete sequence */
#define REPLACEMENT_UTF8 "\xef\xbf\xbd"

/* The text as Pango takes it: valid UTF-8 as it is, otherwise a copy with
   U+FFFD for each bad byte. *copy is the copy to free, *count its size. */
static const char *shown_text(const char *text, ULONG *count, char **copy)
{
    ULONG size = *count, bad = 0, used = 0, n;
    char *out;

    *copy = NULL;
    for (ULONG pos = 0; pos < size; pos += n)
        if (!(n = UTF8Sequence(text + pos, size - pos)))
            ++bad, n = 1;
    if (!bad)
        return text;

    out = g_malloc(size + 2 * bad);
    for (ULONG pos = 0; pos < size; pos += n)
    {
        if ((n = UTF8Sequence(text + pos, size - pos)))
        {
            memcpy(out + used, text + pos, n);
            used += n;
        }
        else
        {
            memcpy(out + used, REPLACEMENT_UTF8, 3);
            used += 3;
            n = 1;
        }
    }
    *count = used;
    return *copy = out;
}

/* Byte offsets of the characters of text and of its end; a bad byte is
   one character. Returns the number of characters. */
static ULONG char_bounds(const char *text, ULONG size, ULONG **bounds)
{
    ULONG chars = 0;

    *bounds = g_new(ULONG, size + 1);
    for (ULONG pos = 0; pos < size; pos += UTF8Char(text + pos, size - pos))
        (*bounds)[chars++] = pos;
    (*bounds)[chars] = size;
    return chars;
}

static WORD layout_width(const struct UTF8Layout *layout, const char *text, ULONG count)
{
    int width;

    /* U+F03A is a ':' of a host name (<dos/hostnames.h>) */
    if (g_strstr_len(text, count, HOSTNAME_COLON_UTF8))
    {
        char *shown = g_strndup(text, count);

        pango_layout_set_text(layout->layout, shown, HostNameFromAmiga(shown));
        g_free(shown);
    }
    else
        pango_layout_set_text(layout->layout, text, count);
    pango_layout_get_size(layout->layout, &width, NULL);
    return MIN((int)(width * layout->scale / PANGO_SCALE + 0.5), SHRT_MAX);
}

static void setextent(struct RastPort *rp, struct TextExtent *extent, WORD width)
{
    extent->te_Width = width;
    extent->te_Height = rp->TxHeight;
    extent->te_Extent.MinX = 0;
    extent->te_Extent.MaxX = width - 1;
    extent->te_Extent.MinY = -rp->TxBaseline;
    extent->te_Extent.MaxY = rp->TxHeight - rp->TxBaseline - 1;
}

/* The Unicode values of the font's glyphs: a character among them draws
   from the font, by the byte of its glyph. A font without them has its own
   glyphs only for ASCII. */
static const UWORD *font_codepage(const struct TextFont *font)
{
    return (const UWORD *)font_tag(font, TA_AxRTCodePage);
}

static int native_byte(const struct TextFont *font, const UWORD *codepage, gunichar ch)
{
    /* U+F03A is a ':' of a host name (<dos/hostnames.h>) */
    if (ch == HOSTNAME_COLON)
        ch = ':';
    if (ch >= 0x20 && ch <= 0x7e && ch >= font->tf_LoChar && ch <= font->tf_HiChar &&
        (!codepage || codepage[ch] == ch))
        return ch;
    if (codepage && ch >= 0xa0 && ch <= 0xffff)
        for (int i = font->tf_LoChar; i <= font->tf_HiChar; ++i)
            if (codepage[i] == ch)
                return i;
    return -1;
}

static BOOL native_runs(const char *text, ULONG count)
{
    PangoDirection direction = PANGO_DIRECTION_LTR;
    gsize characters = g_utf8_strlen(text, count);
    guint8 *levels;
    BOOL simple = TRUE;

    if (characters == count)
        return TRUE;
    /* Keep combining sequences, joiners and bidirectional text together. */
    for (const char *p = text; p < text + count; p = g_utf8_next_char(p))
    {
        gunichar ch = g_utf8_get_char(p);
        GUnicodeType type = g_unichar_type(ch);
        if (pango_is_zero_width(ch) || type == G_UNICODE_NON_SPACING_MARK ||
            type == G_UNICODE_SPACING_MARK || type == G_UNICODE_ENCLOSING_MARK)
            return FALSE;
    }

    levels = pango_log2vis_get_embedding_levels(text, count, &direction);
    if (!levels)
        return FALSE;
    for (gsize i = 0; i < characters; ++i)
        if (levels[i])
        {
            simple = FALSE;
            break;
        }
    g_free(levels);
    return simple;
}

static void draw_fallback(struct RastPort *rp, const struct UTF8Layout *layout,
                          WORD width, struct GfxBase *GfxBase, struct Library *CyberGfxBase)
{
    if (!width)
        return;
    if (CyberGfxBase)
    {
        cairo_surface_t *mask = cairo_image_surface_create(CAIRO_FORMAT_A8, width, rp->TxHeight);
        if (cairo_surface_status(mask) == CAIRO_STATUS_SUCCESS)
        {
            cairo_t *cr = cairo_create(mask);
            cairo_scale(cr, layout->scale, 1.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
            cairo_move_to(cr, 0, rp->TxBaseline - pango_layout_get_baseline(layout->layout) / (double)PANGO_SCALE);
            pango_cairo_show_layout(cr, layout->layout);
            cairo_destroy(cr);
            cairo_surface_flush(mask);
            BltTemplateAlpha(cairo_image_surface_get_data(mask), 0, cairo_image_surface_get_stride(mask),
                             rp, rp->cp_x, rp->cp_y - rp->TxBaseline, width, rp->TxHeight);
        }
        cairo_surface_destroy(mask);
    }
    Move(rp, rp->cp_x + width, rp->cp_y);
}

static WORD utf8_runs(struct RastPort *rp, const char *text, ULONG count, BOOL simple,
                      struct UTF8Layout *layout, struct GfxBase *GfxBase, BOOL draw)
{
    const char *end = text + count;
    const UWORD *codepage = simple ? font_codepage(rp->Font) : NULL;
    ULONG total = 0;
    struct Library *CyberGfxBase = NULL;
    BOOL tried_cybergraphics = FALSE;

    while (text < end && total < SHRT_MAX)
    {
        char bytes[128];
        unsigned int used = 0;
        int glyph;
        WORD width;
        while (simple && text < end && used < sizeof(bytes) &&
               (glyph = native_byte(rp->Font, codepage, g_utf8_get_char(text))) >= 0)
        {
            bytes[used++] = (char)glyph;
            text = g_utf8_next_char(text);
        }
        if (used)
        {
            UWORD flags = rp->Flags;
            rp->Flags &= ~RPF_UTF8;
            width = TextLength(rp, bytes, used);
            if (draw)
                Text(rp, bytes, used);
            rp->Flags = flags;
        }
        else
        {
            const char *start = text;
            if (simple)
            {
                do
                    text = g_utf8_next_char(text);
                while (text < end && native_byte(rp->Font, codepage, g_utf8_get_char(text)) < 0);
            }
            else
                text = end;

            if (!layout->layout)
                *layout = openlayout(rp);
            width = layout_width(layout, start, text - start);
            if (draw)
            {
                if (!tried_cybergraphics)
                {
                    CyberGfxBase = OpenLibrary("cybergraphics.library", 0);
                    tried_cybergraphics = TRUE;
                }
                draw_fallback(rp, layout, width, GfxBase, CyberGfxBase);
            }
        }
        total += MAX(width, 0);
    }
    if (CyberGfxBase)
        CloseLibrary(CyberGfxBase);
    return MIN(total, SHRT_MAX);
}

/* Width of the bytes text..count, a bad byte as U+FFFD */
static WORD text_width(struct RastPort *measure, const char *text, ULONG count,
                       struct UTF8Layout *layout, struct GfxBase *GfxBase)
{
    char *copy;
    const char *shown = shown_text(text, &count, &copy);
    WORD width = count ? utf8_runs(measure, shown, count, native_runs(shown, count), layout, GfxBase, FALSE) : 0;

    g_free(copy);
    return width;
}

WORD utf8_extent(struct RastPort *rp, const char *text, ULONG count, struct TextExtent *extent,
                 struct GfxBase *GfxBase)
{
    WORD width = 0;
    if (rp->TxHeight && count)
    {
        struct RastPort measure = *rp;
        struct UTF8Layout layout = {0};
        width = text_width(&measure, text, count, &layout, GfxBase);
        if (layout.layout)
            g_object_unref(layout.layout);
    }
    if (extent)
        setextent(rp, extent, width);
    return width;
}

/* Bytes of the first (forward) or last (backward) fitted characters */
static ULONG fit_bytes(const ULONG *bounds, ULONG chars, ULONG count, ULONG fitted, BOOL backward)
{
    return backward ? count - bounds[chars - fitted] : bounds[fitted];
}

ULONG utf8_fit(struct RastPort *rp, const char *text, ULONG count, struct TextExtent *extent,
               const struct TextExtent *constraint, int direction, ULONG width, ULONG height, struct GfxBase *GfxBase)
{
    BOOL backward = direction < 0;
    ULONG lower = 0, upper, chars, bytes;
    ULONG *bounds;
    struct UTF8Layout layout = {0};
    struct RastPort measure = *rp;
    setextent(rp, extent, 0);
    if (!count || !rp->TxHeight || height < rp->TxHeight)
        return 0;
    if (constraint)
    {
        if (constraint->te_Height < rp->TxHeight || constraint->te_Extent.MinX > 0 ||
            constraint->te_Extent.MinY > extent->te_Extent.MinY ||
            constraint->te_Extent.MaxY < extent->te_Extent.MaxY ||
            constraint->te_Width <= 0 || constraint->te_Extent.MaxX < 0)
            return 0;
        width = MIN(width, (ULONG)constraint->te_Width);
        width = MIN(width, (ULONG)constraint->te_Extent.MaxX + 1);
    }

    /* Going backwards, text points at the last byte of the region */
    if (backward)
        text -= count - 1;
    upper = chars = char_bounds(text, count, &bounds);
    while (lower < upper)
    {
        ULONG middle = lower + (upper - lower + 1) / 2;

        bytes = fit_bytes(bounds, chars, count, middle, backward);
        if ((ULONG)text_width(&measure, backward ? text + count - bytes : text, bytes, &layout, GfxBase) <= width)
            lower = middle;
        else
            upper = middle - 1;
    }
    bytes = fit_bytes(bounds, chars, count, lower, backward);
    g_free(bounds);
    setextent(rp, extent, text_width(&measure, backward ? text + count - bytes : text, bytes, &layout, GfxBase));
    if (layout.layout)
        g_object_unref(layout.layout);
    return bytes;
}

void utf8_draw(struct RastPort *rp, const char *text, ULONG count, struct GfxBase *GfxBase)
{
    struct UTF8Layout layout = {0};
    const char *shown;
    char *copy;

    if (!rp->TxHeight || !count)
        return;
    shown = shown_text(text, &count, &copy);
    utf8_runs(rp, shown, count, native_runs(shown, count), &layout, GfxBase, TRUE);
    g_free(copy);
    if (layout.layout)
        g_object_unref(layout.layout);
}

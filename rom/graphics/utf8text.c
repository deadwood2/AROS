/* UTF-8 for opt-in RastPorts on AxRuntime. Keep the active font's glyphs
   where available and use Pango for fallback and complex shaping. */
#include <limits.h>
#include <stdlib.h>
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

static void finish_fonts(int status, void *data)
{
    (void)status;
    (void)data;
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
    PangoFontDescription *font = pango_font_description_from_string(fixed ? "Monospace" : "Sans");
    PangoFontMetrics *metrics;
    double nominal = rp->TxHeight * (double)PANGO_SCALE, size = nominal;
    int ascent, descent;
    struct UTF8Layout result = {pango_layout_new(context), 1.0};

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

static ULONG valid_prefix(const char *text, ULONG size)
{
    const char *valid;
    if (!size)
        return 0;
    if (g_utf8_validate(text, size, &valid))
        return size;
    return valid - text;
}

/* Offset of the longest valid UTF-8 tail of text: from the end back to the
   last byte that is no part of a complete sequence (a region may start
   inside a character or hold invalid bytes) */
static ULONG valid_suffix_start(const char *text, ULONG size)
{
    ULONG pos = 0, start = 0;

    while (pos < size)
    {
        const char *next;

        if (g_utf8_validate(text + pos, size - pos, &next))
            break;
        /* Skip the bad byte and go on after it */
        pos = (next - text) + 1;
        start = pos;
    }
    return start;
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

/* Drawing a native glyph must use the same byte as graphics.library would
   use outside UTF-8 mode. Tagged fonts also expose their actual code page. */
static const UWORD *font_codepage(const struct TextFont *font)
{
    struct TextFontExtension *ext = (struct TextFontExtension *)font->tf_Extension;
    if ((font->tf_Style & FSF_TAGGED) && ext && ext->tfe_BackPtr == font)
        for (const struct TagItem *item = ext->tfe_Tags; item && item->ti_Tag != TAG_DONE; ++item)
            if (item->ti_Tag == TA_AxRTCodePage)
                return (const UWORD *)item->ti_Data;
    return NULL;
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

WORD utf8_extent(struct RastPort *rp, const char *text, ULONG count, struct TextExtent *extent,
                 struct GfxBase *GfxBase)
{
    WORD width = 0;
    if (rp->TxHeight && (count = valid_prefix(text, count)))
    {
        struct RastPort measure = *rp;
        struct UTF8Layout layout = {0};
        width = utf8_runs(&measure, text, count, native_runs(text, count), &layout, GfxBase, FALSE);
        if (layout.layout)
            g_object_unref(layout.layout);
    }
    if (extent)
        setextent(rp, extent, width);
    return width;
}

/* Round a proposed byte count down to a complete prefix or suffix. */
static ULONG complete_count(const char *text, ULONG size, ULONG count, BOOL backward)
{
    while (count && count < size && ((UBYTE)text[backward ? size - count : count] & 0xc0) == 0x80)
        --count;
    return count;
}

ULONG utf8_fit(struct RastPort *rp, const char *text, ULONG count, struct TextExtent *extent,
               const struct TextExtent *constraint, int direction, ULONG width, ULONG height, struct GfxBase *GfxBase)
{
    BOOL backward = direction < 0;
    ULONG lower = 0, upper;
    WORD chosen;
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

    if (backward)
    {
        /* Fitting from the end: the valid tail of the region counts */
        ULONG start;

        text -= count - 1;
        start = valid_suffix_start(text, count);
        text += start;
        count -= start;
    }
    else
        count = valid_prefix(text, count);
    upper = count;
    while (lower < upper)
    {
        ULONG middle = lower + (upper - lower + 1) / 2;
        ULONG n = complete_count(text, count, middle, backward);
        const char *part = backward ? text + count - n : text;
        WORD measured = utf8_runs(&measure, part, n, native_runs(part, n), &layout, GfxBase, FALSE);

        if (measured <= width)
            lower = middle;
        else
            upper = middle - 1;
    }
    lower = complete_count(text, count, lower, backward);
    const char *part = backward ? text + count - lower : text;
    chosen = utf8_runs(&measure, part, lower, native_runs(part, lower), &layout, GfxBase, FALSE);
    setextent(rp, extent, chosen);
    if (layout.layout)
        g_object_unref(layout.layout);
    return lower;
}

void utf8_draw(struct RastPort *rp, const char *text, ULONG count, struct GfxBase *GfxBase)
{
    struct UTF8Layout layout = {0};
    if (!rp->TxHeight || !(count = valid_prefix(text, count)))
        return;
    utf8_runs(rp, text, count, native_runs(text, count), &layout, GfxBase, TRUE);
    if (layout.layout)
        g_object_unref(layout.layout);
}

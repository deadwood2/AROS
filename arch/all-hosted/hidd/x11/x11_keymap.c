/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Desc: X11 hidd. The default keymap from the X keyboard layout.
*/

/*
 * AxRT: text is UTF-8. The keys of the main block send the rawkey of their
 * position (X keycodes are the evdev codes plus 8), and the default keymap
 * gives them the characters of the current group of the X layout as UTF-8
 * strings: levels 1-4 without a qualifier, with Shift, with Alt and with
 * Shift+Alt. Ctrl with a letter gives its control character, and Caps Lock
 * shifts the keys whose first two levels are a pair of letters. Dead keys
 * and Compose give nothing. The other keys keep the rawkeys of their
 * keysyms and the strings of the keymap AxRT started with.
 *
 * A keymap made the default stays allocated (SetKeyMapDefault()): each
 * group gets one at its first key press, and a new X keyboard map leaves
 * the old ones behind.
 */

#include "x11_debug.h"

#include <proto/exec.h>
#include <proto/keymap.h>
#include <devices/keymap.h>
#include <exec/memory.h>

#include "x11_types.h"
#include "x11.h"
#include "x11_hostlib.h"

#define KEYS   0x3b /* Rawkeys 0x00-0x3a, the main block */
#define DESCRS 8    /* Strings of KCF_STRING|KC_VANILLA: Shift, Alt, Ctrl */

/* The X keycodes of the main block by rawkey, 0 for none */
static const UBYTE keypos[KEYS] =
{
    49, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 51,  0,  0, /* ` 1-0 - = \ */
    24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35,  0,  0,  0,  0, /* q-p [ ] */
    38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48,  0,  0,  0,  0,  0, /* a-l ; ' */
    94, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61                      /* < z-m , . / */
};

struct x11keymap
{
    struct KeyMap km;
    UBYTE         types[0x40];
    IPTR          map[0x40];
    UBYTE         caps[8];
    /* Descriptors, then 4 levels of up to 4 bytes and a control character */
    UBYTE         strings[KEYS][2 * DESCRS + 4 * 4 + 1];
};

WORD x11keymap_rawkey(unsigned int keycode)
{
    WORD r;

    for (r = 0; r < KEYS; r++)
        if (keypos[r] && keypos[r] == keycode)
            return r;
    return -1;
}

/* The character of keysym ks in UTF-8 at buf. Returns its bytes, 0 when it
   has none. */
static ULONG keysym_utf8(KeySym ks, UBYTE *buf)
{
    static const UBYTE lead[5] = { 0, 0, 0xc0, 0xe0, 0xf0 };
    ULONG u, n, i;

    if (xkbcommon_handle)
        u = XKBCALL(xkb_keysym_to_utf32, (unsigned int)ks);
    else if ((ks & 0xff000000) == 0x01000000)
        u = ks & 0xffffff;
    else
        u = ks < 0x100 ? ks : 0;
    if (u < 0x20 || (u >= 0x7f && u < 0xa0) || (u >= 0xd800 && u < 0xe000) || u > 0x10ffff)
        return 0;
    if (u < 0x80)
    {
        buf[0] = u;
        return 1;
    }
    n = u < 0x800 ? 2 : u < 0x10000 ? 3 : 4;
    buf[0] = lead[n] | (u >> (6 * (n - 1)));
    for (i = 1; i < n; i++)
        buf[i] = 0x80 | ((u >> (6 * (n - 1 - i))) & 0x3f);
    return n;
}

/* The control character of key r, whose level 1 starts with c: from that
   letter, or else from the letter of the keymap AxRT started with */
static UBYTE ctrl_char(UBYTE c, struct KeyMap *base, int r)
{
    if ((c | 0x20) < 'a' || (c | 0x20) > 'z')
        c = base->km_LoKeyMapTypes[r] & (KCF_STRING | KCF_DEAD | KCF_NOP) ? 0 : base->km_LoKeyMap[r] & 0xff;
    return (c | 0x20) >= 'a' && (c | 0x20) <= 'z' ? c & 0x1f : 0;
}

/* The strings of key r in group of the X layout */
static void build_key(struct x11_staticdata *xsd, struct x11keymap *k, int r, int group)
{
    UBYTE *slot = k->strings[r], *text = slot + 2 * DESCRS;
    KeySym ks[4], lower, upper;
    ULONG n;
    int i;

    /* X gives a key without the group its first one */
    if (group && !XCALL(XkbKeycodeToKeysym, xsd->display, keypos[r], group, 0))
        group = 0;
    for (i = 0; i < 4; i++)
        ks[i] = XCALL(XkbKeycodeToKeysym, xsd->display, keypos[r], group, i);
    /* Levels the key lacks, as the types with fewer levels give them */
    if (!ks[1])
        ks[1] = ks[0];
    if (!ks[2])
        ks[2] = ks[0];
    if (!ks[3])
        ks[3] = ks[1];

    for (i = 0; i < DESCRS; i++)
    {
        n = 0;
        if (i < 4)
            n = keysym_utf8(ks[i], text);
        else if (i == 4 && (*text = ctrl_char(slot[0] ? slot[2 * DESCRS] : 0, xsd->basekeymap, r)))
            n = 1;
        slot[2 * i] = n;
        slot[2 * i + 1] = text - slot;
        text += n;
    }
    k->types[r] = KCF_STRING | KC_VANILLA;
    k->map[r] = (IPTR)slot;

    XCALL(XConvertCase, ks[0], &lower, &upper);
    if (ks[0] != ks[1] && lower == ks[0] && upper == ks[1])
        k->caps[r >> 3] |= 1 << (r & 7);
    else
        k->caps[r >> 3] &= ~(1 << (r & 7));
}

/* The keymap of group of the X layout, NULL without memory */
static struct KeyMap *build_keymap(struct x11_staticdata *xsd, int group)
{
    struct KeyMap *base = xsd->basekeymap;
    struct x11keymap *k = AllocMem(sizeof(*k), MEMF_PUBLIC | MEMF_CLEAR);
    int r;

    if (!k)
        return NULL;
    k->km = *base;
    k->km.km_LoKeyMapTypes = k->types;
    k->km.km_LoKeyMap = k->map;
    k->km.km_LoCapsable = k->caps;
    CopyMem((APTR)base->km_LoKeyMapTypes, k->types, sizeof(k->types));
    CopyMem((APTR)base->km_LoKeyMap, k->map, sizeof(k->map));
    CopyMem((APTR)base->km_LoCapsable, k->caps, sizeof(k->caps));

    LOCK_X11
    for (r = 0; r < KEYS; r++)
        if (keypos[r])
            build_key(xsd, k, r, group);
    UNLOCK_X11

    return &k->km;
}

/* A key press with X state: the keymap of its group becomes the default */
VOID x11keymap_select(struct x11_staticdata *xsd, unsigned int state)
{
    struct Library *KeymapBase;
    int group = (state >> 13) & 3;

    if (xsd->keymapgroup == group + 1)
        return;
    if (!xsd->keymapbase && !(xsd->keymapbase = OpenLibrary("keymap.library", 0)))
        return;
    KeymapBase = xsd->keymapbase;
    if (!xsd->basekeymap)
        xsd->basekeymap = AskKeyMapDefault();
    if (!xsd->keymaps[group])
        xsd->keymaps[group] = build_keymap(xsd, group);
    if (xsd->keymaps[group])
    {
        SetKeyMapDefault(xsd->keymaps[group]);
        xsd->keymapgroup = group + 1;
    }
}

/* The X keyboard map changed (MappingNotify): the next key press builds the
   keymap of its group again */
VOID x11keymap_mapping_changed(struct x11_staticdata *xsd)
{
    int group;

    for (group = 0; group < 4; group++)
        xsd->keymaps[group] = NULL;
    xsd->keymapgroup = 0;
}

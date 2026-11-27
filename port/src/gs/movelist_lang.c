/*
 * The skill lists and technique names in the menu's language (TRANSLATION_MOVELISTS_RECON.md, option A).
 *
 * Every character file of the USA disc (model file 0x590 + chara * 10 + costume) holds its skill script in nine
 * languages: entry 0x2D is the US English one the game reads (BtlObj_BindTables, bobj_a.c: battle object + 0xBC),
 * 0x30 Spanish, 0x31 German, 0x32 French, 0x33 Italian. The whole file is loaded, so the other languages are already
 * in memory. When the menu's language is one of those four, the drawing (BtlText_DrawList and BtlText_DrawEntryName,
 * btl_seq.c; the HUD mods' panel, fight_panels.c) is handed that language's script instead of the English one.
 *
 * Only the drawing: what the game counts and keeps (BtlText_CountEntries over gBtlMenu's script, the cursor, the
 * fighter's +0xBC, gProgress->unk00) stays the English script, so the language never changes the game state (part 230's
 * rule). The other language is used only when its lines match the English ones: the same lines in the same order with
 * the same mask, unlock mark, tag, page digit and icon digits ('%' detail lines aside: in chara 11, 73, 75, 77 and 80
 * the US English script has one detail line more; they are never counted). Otherwise (a file a mod changed, an entry
 * missing) the English script is drawn, as before.
 *
 * Language: MenuTranslation_Locale() (the menus' catalog); when no catalog is loaded (a language whose catalog is not
 * installed, a run without a window), BT3_MENU_LANG. Its first two letters pick the entry (es, de, fr, it; "es-419"
 * is Spanish too); anything else, English.
 *
 * Nothing here is game state (a gs_ object: make_state.py leaves it out); it only reads the game's memory.
 * BT3_TRACE_MOVELIST=1 (testing): one line on stderr each time a script is looked up (not cached).
 */
#include "movelist_lang.h"
#include "../port_addr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char *MenuTranslation_Locale(void); /* gs/menu_translation.c: NULL until a catalog is loaded */
extern void *BtlObj_Get(int id);                 /* src/battle/btl_obj.c: NULL for an unused id */

#define OBJ_IDS (12 + 8)  /* BTL_OBJ_MAX + BTL_OBJ_PORT_EXTRA (include/battle/btl_obj.h) */
#define OBJ_SLOT 0x14     /* BObj: the resource slot it was built from (include/battle/bobj_b.h) */
#define OBJ_SCRIPT 0xBC   /* BObj: mdl.unkA4, the skill script (entry 0x2D + gProgress->unk00) */
#define ENTRY_EN 0x2D
#define CACHE_MAX 16

static uint32_t rd32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* The file entry of the menu's language (0x30..0x33), 0 for English / any other language. */
static int lang_entry(void) {
    static const struct { char code[3]; int entry; } kLang[] = { {"es", 0x30}, {"de", 0x31}, {"fr", 0x32}, {"it", 0x33} };
    const char *l = MenuTranslation_Locale();
    int i;
    if (l == NULL || l[0] == '\0') {
        l = getenv("BT3_MENU_LANG");
    }
    if (l == NULL || l[0] == '\0' || l[1] == '\0' || (l[2] != '\0' && l[2] != '-' && l[2] != '_')) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if ((l[0] | 0x20) == kLang[i].code[0] && (l[1] | 0x20) == kLang[i].code[1]) {
            return kLang[i].entry;
        }
    }
    return 0;
}

/* One line as the game walks it (BtlText_CheckLineMask / CheckUnlock / NextLine): its signature (the two first
   characters, the "&ddd" unlock mark, the tag, and the page digit of '$' / the icon digits of '*') in sig, how many in
   *n, the tag in *tag. Detail lines ('%') are stepped over. Returns the start of the next line, or NULL when the text
   ends (NUL or the entry's end) before a line's tag. */
static const uint16_t *line_sig(const uint16_t *q, const uint16_t *end, uint16_t sig[10], int *n, int *tag) {
    for (;;) {
        const uint16_t *r;
        int k = 0, extra = 0;
        if (q + 3 > end || q[0] == 0) {
            return NULL;
        }
        sig[k++] = q[0];
        sig[k++] = q[1];
        r = q + 2;
        if (r[0] == '&') {
            if (r + 5 > end) {
                return NULL;
            }
            sig[k++] = r[0], sig[k++] = r[1], sig[k++] = r[2], sig[k++] = r[3];
            r += 4;
        }
        *tag = r[0];
        sig[k++] = r[0];
        extra = r[0] == '$' ? 1 : r[0] == '*' ? 3 : 0;
        if (r + 1 + extra > end) {
            return NULL;
        }
        memcpy(sig + k, r + 1, (size_t)extra * 2);
        k += extra;
        /* BtlText_NextLine: past the first CR or LF */
        while (r < end && *r != 0) {
            if (*r == 10 || *r == 13) {
                r++;
                break;
            }
            r++;
        }
        if (*tag == '%') {
            q = r;
            continue;
        }
        *n = k;
        return r;
    }
}

/* 1 when the two scripts have the same lines (see the top), each walked from after its first character to its '@'. */
static int same_lines(const uint16_t *a, const uint16_t *aEnd, const uint16_t *b, const uint16_t *bEnd) {
    uint16_t sa[10], sb[10];
    int na, nb, ta, tb;
    a++;
    b++;
    for (;;) {
        a = line_sig(a, aEnd, sa, &na, &ta);
        b = line_sig(b, bEnd, sb, &nb, &tb);
        if (a == NULL || b == NULL || na != nb || memcmp(sa, sb, (size_t)na * 2) != 0) {
            return 0;
        }
        if (ta == '@') {
            return 1;
        }
    }
}

typedef struct MlCache {
    const uint16_t *en;  /* key: the English script, ... */
    const void *buf;     /* ... its file, */
    int id, size, entry; /* ... the file's id and size, the language's entry, */
    uint32_t offEn, offLang, endLang; /* ... and the two entries' offsets */
    const uint16_t *out; /* what to draw */
} MlCache;
static MlCache sCache[CACHE_MAX];
static int sCacheNext;

const uint16_t *PortMoveList_Localize(const uint16_t *en) {
    const int entry = lang_entry();
    const uint8_t *buf = NULL;
    const uint16_t *out = en;
    uint32_t offEn = 0, offLang = 0, endLang = 0, endEn = 0;
    int id = -1, size = 0, i;
    if (en == NULL || entry == 0) {
        return en;
    }
    /* the fighter whose script it is, and its character file (the resource slot's file 0) */
    for (i = 0; i < OBJ_IDS && buf == NULL; i++) {
        const uint8_t *obj = (const uint8_t *)BtlObj_Get(i);
        const uint8_t *slot;
        if (obj == NULL || (const uint16_t *)Port_Ptr(rd32(obj + OBJ_SCRIPT)) != en) {
            continue;
        }
        slot = (const uint8_t *)Port_Ptr(rd32(obj + OBJ_SLOT));
        if (slot == NULL) {
            continue;
        }
        buf = (const uint8_t *)Port_Ptr(rd32(slot + 0x00)); /* BtlResFile: buf, size, id */
        size = (int)rd32(slot + 0x04);
        id = (int)rd32(slot + 0x08);
        if (buf == NULL || size <= (0x35 + 1) * 4) {
            buf = NULL;
            continue;
        }
        offEn = rd32(buf + ENTRY_EN * 4) >> 2 << 2;
        endEn = rd32(buf + (ENTRY_EN + 1) * 4);
        offLang = rd32(buf + entry * 4) >> 2 << 2;
        endLang = rd32(buf + (entry + 1) * 4);
        if ((const uint16_t *)(buf + offEn) != en) { /* (not the script of entry 0x2D of this file) */
            buf = NULL;
        }
    }
    if (buf == NULL) {
        return en;
    }
    for (i = 0; i < CACHE_MAX; i++) {
        const MlCache *c = &sCache[i];
        if (c->en == en && c->buf == buf && c->id == id && c->size == size && c->entry == entry && c->offEn == offEn &&
            c->offLang == offLang && c->endLang == endLang) {
            return c->out;
        }
    }
    if (endEn > offEn && endEn <= (uint32_t)size && endLang > offLang && endLang <= (uint32_t)size &&
        same_lines(en, (const uint16_t *)(buf + (endEn & ~1u)), (const uint16_t *)(buf + offLang),
                   (const uint16_t *)(buf + (endLang & ~1u)))) {
        out = (const uint16_t *)(buf + offLang);
    }
    if (getenv("BT3_TRACE_MOVELIST") != NULL) {
        fprintf(stderr, "movelist: file %d entry 0x%X: %s\n", id, entry, out != en ? "used" : "not the same lines: English");
    }
    sCache[sCacheNext] = (MlCache){ en, buf, id, size, entry, offEn, offLang, endLang, out };
    sCacheNext = (sCacheNext + 1) % CACHE_MAX;
    return out;
}

/*
 * Skins per fighter (part S1; the interface and the rules: plat_skin.h; the findings: tagteam_pc_port/SKIN_TEST_RECON.md
 * "Parte 254" (the drawing-only overlay), "Parte 300r" (per fighter) and "Parte S1").
 *
 * The check (skin_check) is STRICT: a skin file must have the size of the game's model file and be the same byte for
 * byte except where drawing is all that reads it:
 *   - entry 0x0C (the textures: pixels, palettes, their table) and any texture entry of 4..0x11 (eyes), whole, when it
 *     has the original's shape: the same number of textures, each with pixels / a palette where the original has them,
 *     every packet inside the entry, no more of the character's VRAM than the original uses;
 *   - in every mesh (entry 3: each node record from + 0x60; the mesh entries of 4..0x11: mouths), walked as the VIF
 *     sees it (each DMA tag's upper 8 bytes, then its data): of each "unpack 5 quadwords at 0" batch header, the 64-bit
 *     values of TEX0_1 / TEX0_2 (its 2nd / 3rd quadword, A+D registers 0x06 / 0x07), and of each "unpack 3n quadwords"
 *     vertex block the s and t of each vertex (its 3rd quadword, whose 3rd word is 1.0). Positions, bone weights,
 *     normals, GIF tags, VIF codes and DMA tags must be the original's;
 *   - byte 0x4C of the body mesh's header (the texture the eye textures take their alpha from; it must have a palette
 *     of 16 colours);
 *   - (part skincel13) bit 0 of byte 0x0F of the body mesh's header, the model flag 0x1000000 (lit from the camera,
 *     ObjDraw_SetLight: drawing only; BT4 Beta-8 cleared it on its soft Super Saiyans). The byte's other bits may not change.
 * A changed word may not be one of the two words the binder looks for (MdlTex_RebaseChain: 0x6C058000, 0x70000000).
 * Anything else that differs (geometry, a node box, the skeleton, the body volumes, parameters, technique names,
 * texts, lip tracks, another size, another character's file, a cut file) refuses the WHOLE skin, with the first place
 * that differs named in the log. Every offset is checked against the file before it is read. A skin that passes is
 * therefore the game's file with only drawn bytes changed: it is put over the fighter's copy as it is.
 *
 * Testing: BT3_FIGHT_SKINS=<fighter>:<character>:<costume>:<file>[,...] (also ';' between items; the file is the rest of
 * the item, so a Windows path with its drive letter is fine; costume 0..3, "0d".."3d" or 4..7 = its torn-clothes
 * model). Items of the same fighter make one skin. Read and checked at the first fight's freeze; unset: nothing.
 * BT3_TRACE_SKINS=1: a line also for each bind that wears no skin (another file, already bound).
 * (Its variables are not part of the game's saved state: port/tools/make_state.py lists the files that are.)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "plat_skin.h"

enum { MODEL_MAX = 0xCE000 /* BTL_RES_MODEL_SIZE */, MESH_FIRST = 4, MESH_LAST = 0x11, TEX_ENTRY = 0xC, BODY = 3, SEG_MAX = 64 };
enum { A_NO, A_TEXTURE, A_TEX0, A_UV, A_FACE, A_LIGHT }; /* what a byte of the model is to the check: may it change, and as what */
#define VIF_TEX 0x6C058000u /* MdlTex_RebaseChain's marks (src/sys/gfxm_e_c.c) */
#define VIF_END 0x70000000u
#define FILE_CHARA 0x590    /* BTL_FILE_CHARA */

typedef struct Buf {
    const uint8_t *d;
    size_t n;
} Buf;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* ===================================================================================================== the check */

/* Entry k of a pack (word 0 = count N, word k = entry k's offset, entry k ends where k + 1 starts): its offset and
   length. 0 when the table does not hold it inside the file. */
static int entry(const Buf *b, uint32_t k, size_t *o, size_t *len) {
    uint32_t N, a, z;

    if (b->n < 8) {
        return 0;
    }
    N = rd32(b->d);
    if (k < 1 || k > N || (uint64_t)4 * (k + 2) > b->n) {
        return 0;
    }
    a = rd32(b->d + 4 * k) & ~3u;
    z = rd32(b->d + 4 * k + 4) & ~3u;
    if (z < a || z > b->n) {
        return 0;
    }
    *o = a;
    *len = z - a;
    return 1;
}

/* A texture file (count, table offset in words, 0x40-byte records with the pixel and palette packets' offsets in
   words and sizes in bytes; each packet starts with a VIF DIRECT code that spans it): 1 when it is one, with the
   VRAM it reaches (largest block offset + blocks, of the pixels and of the palettes). (part 254) */
static int tex_shape(const uint8_t *e, size_t n, uint32_t *count, int64_t *tEnd, int64_t *cEnd) {
    uint64_t cnt, eo, i;
    int k;

    if (n < 0x10) {
        return 0;
    }
    cnt = rd32(e);
    eo = rd32(e + 4);
    if (cnt < 1 || cnt > 1024 || eo < 4 || eo > 0x1000 || eo * 4 + cnt * 0x40 > n) {
        return 0;
    }
    *count = (uint32_t)cnt;
    *tEnd = *cEnd = 0;
    for (i = 0; i < cnt; i++) {
        const uint8_t *r = e + eo * 4 + i * 0x40;
        int32_t tStep = (int32_t)rd32(r + 0x10), cStep = (int32_t)rd32(r + 0x14);
        int32_t tOfs = (int32_t)rd32(r + 0x20), cOfs = (int32_t)rd32(r + 0x24);
        for (k = 0; k < 2; k++) {
            uint64_t o = rd32(r + k * 4);
            int64_t s = (int32_t)rd32(r + 8 + k * 4);
            const uint8_t *p;
            if (o == 0) {
                continue;
            }
            if (o > 0x4000000 || s < 0x20 || s % 16 != 0 || o * 4 < eo * 4 + cnt * 0x40 || o * 4 + (uint64_t)s > n) {
                return 0;
            }
            p = e + o * 4;
            if (rd32(p) != 0 || rd32(p + 4) != 0 || rd32(p + 8) != 0 || (rd32(p + 12) >> 24) != 0x50 ||
                (rd32(p + 12) & 0xFFFF) != (uint32_t)(s / 16 - 1)) {
                return 0;
            }
        }
        if (tStep < 0 || cStep < 0 || tOfs < 0 || cOfs < 0 || tStep > 0x4000 || cStep > 0x4000 || tOfs > 0x4000 || cOfs > 0x4000) {
            return 0;
        }
        if (rd32(r) != 0 && tOfs + tStep > *tEnd) {
            *tEnd = tOfs + tStep;
        }
        if (rd32(r + 4) != 0 && cOfs + cStep > *cEnd) {
            *cEnd = cOfs + cStep;
        }
    }
    return 1;
}

/* (part skinfix) Which bytes of a texture entry `e` (`n` bytes, at `o` of the file; tex_shape said it is one) a skin may
   change: its table (count, records: tex_fits checks their shape) and, inside each pixel / palette packet, only the pixels
   and colours themselves (the data of each GIF IMAGE tag). The packet's VIF code, its GIF tags and the A+D register writes
   between them (BITBLTBUF, TRXPOS, TRXREG, TRXDIR, TEXFLUSH) stay the original's: a skin that changed them (the shop's test
   skins of 2026-11-28 had the TEXFLUSH packet after each palette inverted with the colours: a GIF tag of NLOOP 0x7FFE) sent
   the GS garbage registers in a window (thousands of textures a frame, the PC stalled) and was accepted. 0 when a packet's
   GIF tags cannot be read to its end: the whole entry stays the original's. */
static int tex_allow(const uint8_t *d, size_t o, size_t n, uint8_t *allow) {
    const uint8_t *e = d + o;
    uint64_t cnt = rd32(e), eo = rd32(e + 4), i;
    int k;

    memset(allow + o, A_NO, n);
    memset(allow + o, A_TEXTURE, (size_t)(eo * 4 + cnt * 0x40));
    for (i = 0; i < cnt; i++) {
        const uint8_t *r = e + eo * 4 + i * 0x40;
        for (k = 0; k < 2; k++) {
            uint64_t po = rd32(r + k * 4);
            size_t s = (size_t)(int32_t)rd32(r + 8 + k * 4), at, end;
            if (po == 0) {
                continue;
            }
            at = (size_t)po * 4 + 16; /* after the VIF NOP, NOP, NOP, DIRECT quadword (tex_shape checked it) */
            end = (size_t)po * 4 + s;
            while (at < end) {
                uint64_t lo, hi, nloop, flg, nreg, q;
                if (at + 16 > end) {
                    return 0;
                }
                lo = (uint64_t)rd32(e + at) | (uint64_t)rd32(e + at + 4) << 32;
                hi = (uint64_t)rd32(e + at + 8) | (uint64_t)rd32(e + at + 12) << 32;
                (void)hi;
                nloop = lo & 0x7FFF;
                flg = (lo >> 58) & 3;
                nreg = (lo >> 60) & 15;
                if (nreg == 0) {
                    nreg = 16;
                }
                at += 16;
                q = flg == 2 || flg == 3 ? nloop : flg == 0 ? nloop * nreg : (nloop * nreg + 1) / 2; /* quadwords of data */
                if (at + q * 16 > end) {
                    return 0;
                }
                if (flg == 2) {
                    memset(allow + o + at, A_TEXTURE, (size_t)q * 16);
                }
                at += (size_t)q * 16;
            }
        }
    }
    return 1;
}

/* A texture entry of the skin in place of the original's (both `n` bytes): the same count, pixels / palette where the
   original has them, no more VRAM. NULL or why not. */
static const char *tex_fits(const uint8_t *base, const uint8_t *skin, size_t n) {
    uint32_t bc, sc, i;
    int64_t bt, bcl, st, scl;

    if (!tex_shape(base, n, &bc, &bt, &bcl)) {
        return "the original's texture entry has an unexpected shape";
    }
    if (!tex_shape(skin, n, &sc, &st, &scl)) {
        return "a texture entry whose table or packets do not fit";
    }
    if (sc != bc) {
        return "a texture entry with another number of textures";
    }
    if (st > bt || scl > bcl) {
        return "textures that take more VRAM than the original's";
    }
    for (i = 0; i < sc; i++) {
        const uint8_t *rb = base + (size_t)rd32(base + 4) * 4 + i * 0x40, *rs = skin + (size_t)rd32(skin + 4) * 4 + i * 0x40;
        if ((rd32(rb) != 0) != (rd32(rs) != 0) || (rd32(rb + 4) != 0) != (rd32(rs + 4) != 0)) {
            return "a texture without pixels or palette where the original has them (or the reverse)";
        }
    }
    return NULL;
}

/* The VIF stream of a mesh: the DMA packets at [a, z) of `d` (tags of id 1 = cnt followed by more, the last of id 6 =
   ret or 7 = end), as the VIF sees them: each tag's upper 8 bytes, then the packet's data. */
typedef struct Stream {
    size_t o[SEG_MAX], n[SEG_MAX], total;
    int segs;
} Stream;

static const char *stream_of(const uint8_t *d, size_t a, size_t z, Stream *s) {
    size_t p = a;

    s->segs = 0;
    s->total = 0;
    for (;;) {
        uint32_t tag, id;
        size_t len;
        if (p + 16 > z) {
            return "a mesh whose DMA packets do not end inside it";
        }
        tag = rd32(d + p);
        id = (tag >> 28) & 7;
        len = (size_t)(tag & 0xFFFF) * 16;
        if (id != 1 && id != 6 && id != 7) {
            return "a mesh DMA tag this check does not know";
        }
        if (p + 16 + len > z) {
            return "a mesh DMA packet past its place";
        }
        if (s->segs + 2 > SEG_MAX) {
            return "a mesh of too many DMA packets";
        }
        s->o[s->segs] = p + 8;
        s->n[s->segs++] = 8;
        if (len != 0) {
            s->o[s->segs] = p + 16;
            s->n[s->segs++] = len;
        }
        s->total += 8 + len;
        p += 16 + len;
        if (id != 1) {
            return NULL;
        }
    }
}

/* The file offset of stream byte i (i < total; every segment is a multiple of 8 bytes, so a word never straddles). */
static size_t soff(const Stream *s, size_t i) {
    int k;
    for (k = 0; k < s->segs; k++) {
        if (i < s->n[k]) {
            return s->o[k] + i;
        }
        i -= s->n[k];
    }
    return (size_t)-1;
}

static uint32_t sword(const uint8_t *d, const Stream *s, size_t i) { return rd32(d + soff(s, i)); }

static void allow_word(uint8_t *allow, size_t o, uint8_t kind) {
    memset(allow + o, kind, 4);
}

/* Walks the original's mesh at [a, z) and marks in `allow` the words a skin may change (the TEX0 values, the s / t).
   NULL when the whole stream is understood, else why not. */
static const char *mesh_allow(const uint8_t *d, size_t a, size_t z, uint8_t *allow) {
    Stream s;
    size_t i = 0;
    const char *why = stream_of(d, a, z, &s);

    if (why != NULL) {
        return why;
    }
    while (i + 4 <= s.total) {
        uint32_t w = sword(d, &s, i), cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF;
        size_t len;
        if (cmd >= 0x60) { /* UNPACK: vn = components - 1, vl = 32 / 16 / 8 bits / V4-5 */
            uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3, n = num != 0 ? num : 256, q, v;
            if (vl == 3 && vn != 3) {
                return "a mesh with a VIF unpack format that does not exist";
            }
            len = vl == 3 ? (size_t)n * 2 : (size_t)n * (vn + 1) * (vl == 0 ? 4 : vl == 1 ? 2 : 1);
            len = (len + 3) & ~(size_t)3;
            if (i + 4 + len > s.total) {
                return "a mesh whose VIF unpack runs past its end";
            }
            if (cmd == 0x6C && (imm & 0x3FF) == 0 && n == 5) { /* a batch header: GIF tag, TEX0_1, TEX0_2, 2 strip tags */
                for (q = 1; q <= 2; q++) {
                    size_t b = i + 4 + q * 16;
                    if (sword(d, &s, b + 8) == 5 + q && sword(d, &s, b + 12) == 0) {
                        allow_word(allow, soff(&s, b), A_TEX0);
                        allow_word(allow, soff(&s, b + 4), A_TEX0);
                    }
                }
            } else if (cmd == 0x6C && (imm & 0x3FF) != 0 && n % 3 == 0) { /* vertices: position + weight, normal, s t 1 */
                for (v = 0; v < n / 3; v++) {
                    size_t b = i + 4 + (size_t)(3 * v + 2) * 16;
                    if (sword(d, &s, b + 8) == 0x3F800000u) {
                        allow_word(allow, soff(&s, b), A_UV);
                        allow_word(allow, soff(&s, b + 4), A_UV);
                    }
                }
            }
            i += 4 + len;
            continue;
        }
        switch (cmd) {
        case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: /* NOP .. MARK */
        case 0x10: case 0x11: case 0x13: case 0x14: case 0x15: case 0x17:                       /* FLUSH*, MSCAL*, MSCNT */
            len = 0;
            break;
        case 0x20: /* STMASK */
            len = 4;
            break;
        case 0x30: case 0x31: /* STROW, STCOL */
            len = 16;
            break;
        case 0x4A: /* MPG */
            len = (size_t)(num != 0 ? num : 256) * 8;
            break;
        case 0x50: case 0x51: /* DIRECT, DIRECTHL */
            len = (size_t)(imm != 0 ? imm : 65536) * 16;
            break;
        default:
            return "a mesh with a VIF code this check does not know";
        }
        if (i + 4 + len > s.total) {
            return "a mesh whose VIF code runs past its end";
        }
        i += 4 + len;
    }
    return i == s.total ? NULL : "a mesh whose last VIF code is cut";
}

/* What the byte at `off` of the original is, for the log. */
static void where(const Buf *b, size_t off, char *out, size_t n) {
    size_t o, len, o1, l1;
    uint32_t N = rd32(b->d), k;

    if (!entry(b, 1, &o1, &l1) || off < o1) {
        snprintf(out, n, "the entry table (byte 0x%X)", (unsigned)off);
        return;
    }
    for (k = 1; k <= N && k < 4096; k++) {
        if (!entry(b, k, &o, &len) || off < o || off >= o + len) {
            continue;
        }
        if (k == BODY) {
            size_t rel = off - o, rb;
            int i, last = 0;
            if (rel < 0x70) {
                snprintf(out, n, "the body mesh's header (byte 0x%X)", (unsigned)rel);
                return;
            }
            rb = rd32(b->d + o + 0x6C);
            for (i = 0; i < 4096 && !last && rb + 8 <= len; i++) {
                int32_t next = (int32_t)rd32(b->d + o + rb);
                last = (rd32(b->d + o + rb + 4) >> 16) != 0;
                if (rel >= rb && (rel < rb + (size_t)(next > 0 ? next : 0) || last)) {
                    snprintf(out, n, rel < rb + 0x60 ? "node record %d's head (node, bounds box) of the body mesh"
                                                     : "the body mesh's geometry (vertex position, weight or normal, GIF tag, VIF code) in node record %d", i);
                    return;
                }
                if (next <= 0) {
                    break;
                }
                rb += (size_t)next;
            }
            snprintf(out, n, "the body mesh (byte 0x%X)", (unsigned)rel);
        } else if (k >= MESH_FIRST && k <= MESH_LAST) {
            snprintf(out, n, "the geometry or tags of entry 0x%02X (mouth / eye meshes)", (unsigned)k);
        } else if (k == 2) {
            snprintf(out, n, "the body volumes (entry 2)");
        } else if (k == 0x2C) {
            snprintf(out, n, "the texts (entry 0x2C)");
        } else if (k >= 0x2D && k <= 0x34) {
            snprintf(out, n, "the technique names (entry 0x%02X)", (unsigned)k);
        } else if (k >= 0x35) {
            snprintf(out, n, "a lip track (entry 0x%02X)", (unsigned)k);
        } else {
            snprintf(out, n, "entry 0x%02X (not a drawn part: skeleton, parameters, hair chains, motions or cameras)", (unsigned)k);
        }
        return;
    }
    snprintf(out, n, "the bytes after the last entry (byte 0x%X)", (unsigned)off);
}

/* What each byte of the game's file `base` is to the check (A_NO: must stay; A_TEXTURE, A_TEX0, A_UV, A_FACE: drawn, may
   change) into `allow` (base->n bytes, zeroed by the caller). NULL, or why the game's file cannot be read as a model. */
static const char *drawn_mask(const Buf *base, uint8_t *allow, char *why, size_t whySize) {
    size_t o, len;
    uint32_t N, k;
    const char *bad;

    if (base->n < 0x80 || base->n > MODEL_MAX) {
        return "the game's model file has an unexpected size";
    }
    N = rd32(base->d);
    if (N < MESH_LAST + 1 || N > 4096 || (uint64_t)4 * (N + 2) > base->n) {
        return "the game's file is not a character model";
    }
    for (k = 1; k <= N; k++) { /* the original's table, in order and inside the file (the skin's must be the same) */
        if (!entry(base, k, &o, &len)) {
            return "the game's file has an entry table this check does not know";
        }
    }
    /* the body mesh: the header byte 0x4C, the TEX0 values and the s / t of every node record's mesh */
    entry(base, BODY, &o, &len);
    if (len != 0) {
        const uint8_t *eb = base->d + o;
        size_t rb;
        int r, last = 0;
        if (len < 0x70 || memcmp(eb, "pmdl", 4) != 0) {
            return "the game's body mesh (entry 3) is not a model";
        }
        allow[o + 0x4C] = A_FACE;
        allow[o + 0x0F] = A_LIGHT; /* (part skincel13) only its bit 0: the model flag 0x1000000, lit from the camera (ObjDraw_SetLight) */
        rb = rd32(eb + 0x6C);
        for (r = 0; r < 4096 && !last; r++) {
            int32_t next;
            if (rb < 0x70 || rb + 0x60 > len) {
                return "the game's body mesh has a node record outside it";
            }
            next = (int32_t)rd32(eb + rb);
            last = (rd32(eb + rb + 4) >> 16) != 0;
            if (next > 0x60) {
                if (rb + (size_t)next > len) {
                    return "the game's body mesh has a node record past its end";
                }
                bad = mesh_allow(base->d, o + rb + 0x60, o + rb + (size_t)next, allow);
                if (bad != NULL) {
                    snprintf(why, whySize, "node record %d of the game's body mesh: %s", r, bad);
                    return why;
                }
            } else if (!last && next != 0x40 && next != 0x60) {
                return "the game's body mesh has a node record of unexpected length";
            }
            if (!last) {
                rb += (size_t)next;
            }
        }
        if (!last) {
            return "the game's body mesh's node list does not end";
        }
    }
    /* entries 4..0x11: textures whole, meshes by their TEX0 values and s / t */
    for (k = MESH_FIRST; k <= MESH_LAST; k++) {
        uint32_t c;
        int64_t t, cl;
        entry(base, k, &o, &len);
        if (len == 0) {
            continue;
        }
        if (tex_shape(base->d + o, len, &c, &t, &cl)) {
            if (!tex_allow(base->d, o, len, allow)) { /* (part skinfix) only the pixels and colours of its packets */
                memset(allow + o, A_NO, len);
            }
        } else if (mesh_allow(base->d, o, o + len, allow) != NULL) {
            memset(allow + o, A_NO, len); /* not a mesh this check reads: the original's byte for byte (the comparison below) */
        }
    }
    return NULL;
}

/* The strict check of `skin` against the game's file `base`. NULL (and what it changes in `note`) or why it is refused. */
static const char *skin_check(const Buf *base, const Buf *skin, char *note, size_t noteSize) {
    static char why[320];
    uint8_t *allow;
    size_t o, len, so, sl, i, tex = 0, uv = 0, diff = 0, texEntries = 0;
    uint32_t k;
    const char *bad = NULL;
    int face = -1, light = 0;

    if (base->n < 0x80 || base->n > MODEL_MAX) {
        return "the game's model file has an unexpected size";
    }
    if (skin->n != base->n) {
        int w = snprintf(why, sizeof(why), "another size (%u bytes; the game's file has %u): another model, or a cut or padded file", (unsigned)skin->n,
                         (unsigned)base->n);
        if (skin->n >= 8 && rd32(skin->d) == rd32(base->d) && w > 0 && (size_t)w < sizeof(why)) { /* (for the modder: which entries) */
            uint32_t n = 0, kk, NN = rd32(base->d);
            size_t used = (size_t)w;
            for (kk = 1; kk <= NN && kk < 4096 && used + 40 < sizeof(why); kk++) {
                size_t bo, bl, so2, sl2;
                if (entry(base, kk, &bo, &bl) && (!entry(skin, kk, &so2, &sl2) || sl2 != bl)) {
                    if (n++ < 8) {
                        used += (size_t)snprintf(why + used, sizeof(why) - used, "%s0x%02X", n == 1 ? "; entries of another length: " : ", ", (unsigned)kk);
                    }
                }
            }
            if (n > 8 && used + 24 < sizeof(why)) {
                snprintf(why + used, sizeof(why) - used, " and %u more", (unsigned)(n - 8));
            }
        }
        return why;
    }
    allow = calloc(base->n, 1);
    if (allow == NULL) {
        return "out of memory";
    }
    bad = drawn_mask(base, allow, why, sizeof(why));
    if (bad != NULL) {
        goto out;
    }
    entry(base, BODY, &o, &len);
    if (len != 0) {
        face = skin->d[o + 0x4C];
    }
    /* a texture entry the skin changes must have the original's shape */
    for (k = MESH_FIRST; k <= MESH_LAST; k++) {
        entry(base, k, &o, &len);
        if (len != 0 && allow[o] == A_TEXTURE && memcmp(base->d + o, skin->d + o, len) != 0) {
            const char *w = tex_fits(base->d + o, skin->d + o, len);
            if (w != NULL) {
                snprintf(why, sizeof(why), "entry 0x%02X: %s", (unsigned)k, w);
                bad = why;
                goto out;
            }
            texEntries++;
        }
    }

    /* every byte outside the drawn ones must be the original's */
    for (i = 0; i < base->n; i++) {
        if (base->d[i] != skin->d[i]) {
            if (allow[i] == A_LIGHT && ((base->d[i] ^ skin->d[i]) & ~1u) == 0) { /* (part skincel13) the frontal light flag only */
                light = 1;
                diff++;
                continue;
            }
            if (allow[i] == A_NO || allow[i] == A_LIGHT) {
                char w[200];
                where(base, i, w, sizeof(w));
                snprintf(why, sizeof(why), "it changes %s; only textures, texture words and UVs may change", w);
                bad = why;
                goto out;
            }
            diff++;
        }
    }
    /* a changed mesh word must not look like the binder's marks (MdlTex_RebaseChain scans the mesh words for them) */
    for (i = 0; i + 4 <= base->n; i += 4) {
        if ((allow[i] == A_TEX0 || allow[i] == A_UV) && rd32(base->d + i) != rd32(skin->d + i)) {
            uint32_t v = rd32(skin->d + i);
            if (allow[i] == A_TEX0) {
                tex++;
            } else {
                uv++;
            }
            if (v == VIF_TEX || v == VIF_END) {
                snprintf(why, sizeof(why), "a changed texture word or UV at byte 0x%X has the value the binder takes for a VIF mark (0x%08X)",
                         (unsigned)i, (unsigned)v);
                bad = why;
                goto out;
            }
        }
    }
    /* the eye textures copy the alpha of texture `face` of entry 0x0C: it must have a palette of 16 colours */
    if (face >= 0 && diff != 0 && entry(base, TEX_ENTRY, &o, &len)) {
        uint32_t c;
        int64_t t, cl;
        const uint8_t *e = skin->d + o, *r;
        if (!tex_shape(e, len, &c, &t, &cl) || (uint32_t)face >= c) {
            bad = "the eye textures' source texture (body mesh header byte 0x4C) is not in the texture entry";
            goto out;
        }
        r = e + (size_t)rd32(e + 4) * 4 + (size_t)face * 0x40;
        if (rd32(r + 4) == 0 || (int32_t)rd32(r + 0xC) < 0x60 + 0x40) {
            bad = "the eye textures' source texture has no 16-colour palette";
            goto out;
        }
    }
    entry(base, BODY, &so, &sl);
    snprintf(note, noteSize, "%u bytes differ: %u texture entr%s, %u TEX0 words, %u s / t words%s%s", (unsigned)diff, (unsigned)texEntries,
             texEntries == 1 ? "y" : "ies", (unsigned)tex, (unsigned)uv, face >= 0 && sl != 0 && base->d[so + 0x4C] != (uint8_t)face ? ", the eyes' alpha texture" : "",
             light ? ", the frontal light flag" : "");
out:
    free(allow);
    return bad;
}

/* (part S1b, the skin tool: plat_skin_tool.c) The check and the map of drawn bytes, on bytes already in memory. */
const char *Port_Skin_CheckBytes(const void *base, size_t baseSize, const void *skin, size_t skinSize, char *note, size_t noteSize) {
    Buf b, s;
    b.d = base;
    b.n = baseSize;
    s.d = skin;
    s.n = skinSize;
    return skin_check(&b, &s, note, noteSize);
}

const char *Port_Skin_DrawnMask(const void *base, size_t baseSize, unsigned char *mask, char *why, size_t whySize) {
    Buf b;
    b.d = base;
    b.n = baseSize;
    memset(mask, A_NO, baseSize);
    return drawn_mask(&b, mask, why, whySize);
}

/* ===================================================================================================== the tables */

extern long Port_GameFileSize(int id);                                  /* plat_file.c: the file the game would read */
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes);
extern unsigned gPortVBlanks;

typedef struct SkinFile {
    int fileId;     /* FILE_CHARA + 10 * character + costume, + 4 torn clothes */
    uint8_t *skin;  /* the checked skin: what is put over the fighter's copy */
    uint8_t *base;  /* the game's file it was checked against: the copy must hold exactly this when it is put */
    size_t n;
    char note[160];
    int warned;     /* (the log says once that a copy did not hold the file checked) */
} SkinFile;

typedef struct Skin {
    int refs;
    int baseChara, baseCostume;
    char label[64];
    int count;
    SkinFile file[PORT_SKIN_FILES];
} Skin;

static Skin *sPending[PORT_SKIN_FIGHTERS]; /* what the callers assigned */
static Skin *sActive[PORT_SKIN_FIGHTERS];  /* the fight's, frozen at its load */
static int sFrozen, sActiveAny, sOwner = -1, sEnvDone, sTrace = -1;
static volatile int sLock;

static void lock(void) {
    while (__sync_lock_test_and_set(&sLock, 1)) {
    }
}
static void unlock(void) { __sync_lock_release(&sLock); }

static int trace(void) {
    if (sTrace < 0) {
        const char *t = getenv("BT3_TRACE_SKINS");
        sTrace = t != NULL && atoi(t) != 0;
    }
    return sTrace;
}

/* (under the lock, or with the skin no longer reachable) */
static void unref(Skin *s) {
    int i;
    if (s == NULL || --s->refs > 0) {
        return;
    }
    for (i = 0; i < s->count; i++) {
        free(s->file[i].skin);
        free(s->file[i].base);
    }
    free(s);
}

/* ===================================================================================================== the fight */

static void load_env(void); /* (testing, below) */

void Port_Skin_Freeze(void) {
    int f, was;

    if (!sEnvDone) {
        sEnvDone = 1;
        load_env();
    }
    if (!sFrozen) {
        /* (part T3) the cosmetics manager (gs/net_cosm.c) gives each fighter of an online session what it wears (the
           skins it assigns here, its accessories to bt3_accessory.c, frozen with this table); nothing outside a session */
        extern void Port_Cosm_FightBegin(void);
        Port_Cosm_FightBegin();
    }
    lock();
    was = sFrozen;
    if (!sFrozen) {
        sFrozen = 1;
        sActiveAny = 0;
        for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
            unref(sActive[f]);
            sActive[f] = sPending[f];
            if (sActive[f] != NULL) {
                sActive[f]->refs++;
                sActiveAny = 1;
            }
        }
    }
    unlock();
    for (f = 0; f < PORT_SKIN_FIGHTERS && !was; f++) {
        if (sActive[f] != NULL) {
            int i;
            fprintf(stderr, "bt3: skins: this fight's table: fighter %d wears '%s' (for character %d costume %d) on model file%s", f, sActive[f]->label,
                    sActive[f]->baseChara, sActive[f]->baseCostume, sActive[f]->count > 1 ? "s" : "");
            for (i = 0; i < sActive[f]->count; i++) {
                fprintf(stderr, " 0x%X", (unsigned)sActive[f]->file[i].fileId);
            }
            fprintf(stderr, "\n");
        }
    }
}

void Port_Skin_Thaw(void) {
    int f;
    lock();
    for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
        unref(sActive[f]);
        sActive[f] = NULL;
    }
    sFrozen = 0;
    sActiveAny = 0;
    sOwner = -1;
    unlock();
    {
        extern void Port_Cosm_FightEnd(void); /* (part T3) gs/net_cosm.c: the accessories' table thawed too */
        Port_Cosm_FightEnd();
    }
}

int Port_Skin_Active(void) { return sFrozen && sActiveAny; }

void Port_Skin_SetObjectOwner(int fighter) { sOwner = fighter; }

int Port_Skin_ObjectOwner(void) { return sOwner; }

/* Fighter `fighter`'s own copy of model file `fileId` (`size` bytes at `buf`, the game's memory) is about to be bound
   (btl_obj.c BtlObj_Setup): its skin for that file goes over it, when it has one and the copy is still the file that
   was checked (not bound yet: binding rewrites its texture words in place). */
void Port_Skin_Apply(int fighter, int fileId, void *buf, int size) {
    Skin *s;
    SkinFile *sf = NULL;
    uint8_t *b = buf;
    struct timespec t0, t1;
    int i;

    if (!Port_Skin_Active() || fighter < 0 || fighter >= PORT_SKIN_FIGHTERS || buf == NULL) {
        return;
    }
    s = sActive[fighter];
    for (i = 0; s != NULL && i < s->count; i++) {
        if (s->file[i].fileId == fileId) {
            sf = &s->file[i];
        }
    }
    if (sf == NULL) {
        if (trace()) {
            fprintf(stderr, "bt3: skins: blank %u: fighter %d binds model file 0x%X as the game's (no skin for it)\n", gPortVBlanks, fighter, (unsigned)fileId);
        }
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (size < 0 || (size_t)size < sf->n) {
        if (!sf->warned++) {
            fprintf(stderr, "bt3: skins: fighter %d: the copy of model file 0x%X is shorter than the file checked: drawn as the game's\n", fighter,
                    (unsigned)fileId);
        }
        return;
    }
    {   /* bound already (the game binds the same copy again, e.g. twice at the start): the skin is in place or not, as the
           first bind left it */
        uint32_t o3 = rd32(b + 12) & ~3u;
        if ((size_t)o3 + 0x10 <= sf->n && (rd32(b + o3 + 0xC) >> 31) != 0) {
            if (trace()) {
                fprintf(stderr, "bt3: skins: blank %u: fighter %d's copy of model file 0x%X is bound already: left as it is\n", gPortVBlanks, fighter,
                        (unsigned)fileId);
            }
            return;
        }
    }
    if (memcmp(b, sf->base, sf->n) != 0) {
        if (!sf->warned++) {
            fprintf(stderr, "bt3: skins: fighter %d: the copy of model file 0x%X is not the file checked: drawn as the game's\n", fighter, (unsigned)fileId);
        }
        return;
    }
    memcpy(b, sf->skin, sf->n);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    {   /* (whole numbers only: no 64-bit integer to floating point conversion in this program) */
        int us = (int)(t1.tv_sec - t0.tv_sec) * 1000000 + (int)((t1.tv_nsec - t0.tv_nsec) / 1000);
        fprintf(stderr, "bt3: skins: blank %u: fighter %d wears '%s' on its own copy of model file 0x%X (%s) in %d.%03d ms\n", gPortVBlanks, fighter,
                s->label, (unsigned)fileId, sf->note, us / 1000, us % 1000);
    }
}

/* ===================================================================================================== the interface (plat_skin.h) */

static int file_id(int chara, int costume, int damaged) { return FILE_CHARA + 10 * chara + costume + (damaged ? 4 : 0); }

/* The game's own file `id` into memory (at most the model buffer). 0 when there is none. */
static int read_game(int id, Buf *b) {
    long size = Port_GameFileSize(id);
    uint8_t *d;

    b->d = NULL;
    b->n = 0;
    if (size <= 0 || size > MODEL_MAX) {
        return 0;
    }
    d = malloc((size_t)size);
    if (d == NULL || Port_GameFileReadAt(id, 0, d, (int)size) != (int)size) {
        free(d);
        return 0;
    }
    b->d = d;
    b->n = (size_t)size;
    return 1;
}

const char *Port_Skin_Check(int chara, int costume, int damaged, const void *data, size_t size, char *why, size_t whySize) {
    Buf base, skin;
    char note[160];
    const char *w;

    if (chara < 0 || chara > 160 || costume < 0 || costume > 3) {
        w = "no such character / costume";
    } else if (data == NULL || size == 0 || size > MODEL_MAX) {
        w = size > MODEL_MAX ? "larger than the model buffer (843776 bytes)" : "empty";
    } else if (!read_game(file_id(chara, costume, damaged), &base)) {
        w = "the game's model file cannot be read";
    } else {
        skin.d = data;
        skin.n = size;
        w = skin_check(&base, &skin, note, sizeof(note));
        free((void *)base.d);
    }
    if (w != NULL && why != NULL && whySize != 0) {
        snprintf(why, whySize, "%s", w);
        return why;
    }
    return w;
}

int Port_Skin_AssignFighter(int fighter, int baseChara, int baseCostume, const PortSkinFile *files, int count, const char *label,
                            char *report, size_t reportSize) {
    Skin *s, *old;
    int i, accepted;
    size_t used = 0;

    if (report != NULL && reportSize != 0) {
        report[0] = '\0';
    }
    if (fighter < 0 || fighter >= PORT_SKIN_FIGHTERS) {
        return 0;
    }
    s = calloc(1, sizeof(Skin));
    if (s == NULL) {
        return 0;
    }
    s->refs = 1;
    s->baseChara = baseChara;
    s->baseCostume = baseCostume;
    snprintf(s->label, sizeof(s->label), "%s", label != NULL ? label : "skin");
    for (i = 0; files != NULL && i < count; i++) {
        const PortSkinFile *f = &files[i];
        SkinFile *sf = &s->file[s->count < PORT_SKIN_FILES ? s->count : PORT_SKIN_FILES - 1];
        int id = file_id(f->chara, f->costume, f->damaged), k, dup = 0;
        const char *why = NULL;
        char note[160];
        Buf base = { NULL, 0 }, skin;
        for (k = 0; k < s->count; k++) {
            dup |= s->file[k].fileId == id;
        }
        if (s->count >= PORT_SKIN_FILES) {
            why = "too many files in one skin";
        } else if (dup) {
            why = "a second file for the same model";
        } else if (f->chara < 0 || f->chara > 160 || f->costume < 0 || f->costume > 3) {
            why = "no such character / costume";
        } else if (f->data == NULL || f->size == 0 || f->size > MODEL_MAX) {
            why = f->size > MODEL_MAX ? "larger than the model buffer (843776 bytes)" : "empty";
        } else if (!read_game(id, &base)) {
            why = "the game's model file cannot be read";
        } else {
            skin.d = f->data;
            skin.n = f->size;
            why = skin_check(&base, &skin, note, sizeof(note));
        }
        if (why == NULL && ((sf->skin = malloc(f->size)) == NULL)) {
            why = "out of memory";
        }
        if (why == NULL) {
            memcpy(sf->skin, f->data, f->size);
            sf->base = (uint8_t *)base.d;
            sf->n = base.n;
            sf->fileId = id;
            snprintf(sf->note, sizeof(sf->note), "%s", note);
            s->count++;
            fprintf(stderr, "bt3: skins: fighter %d, '%s' (for character %d costume %d): model file 0x%X (character %d costume %d%s) accepted: %s\n",
                    fighter, s->label, baseChara, baseCostume, (unsigned)id, f->chara, f->costume, f->damaged ? ", torn clothes" : "", note);
        } else {
            free((void *)base.d);
            fprintf(stderr, "bt3: skins: fighter %d, '%s': model file 0x%X (character %d costume %d%s) REFUSED: %s; that model is drawn as the game's\n",
                    fighter, s->label, (unsigned)id, f->chara, f->costume, f->damaged ? ", torn clothes" : "", why);
        }
        if (report != NULL && used + 1 < reportSize) {
            int w = snprintf(report + used, reportSize - used, "%s0x%X %s%s", used != 0 ? "; " : "", (unsigned)id, why == NULL ? "ok" : "refused: ",
                             why == NULL ? "" : why);
            used = w < 0 ? used : used + (size_t)w >= reportSize ? reportSize - 1 : used + (size_t)w;
        }
    }
    accepted = s->count;
    if (accepted == 0) {
        unref(s);
        s = NULL;
    }
    lock();
    old = sPending[fighter];
    sPending[fighter] = s;
    unref(old);
    unlock();
    return accepted;
}

void Port_Skin_ClearFighter(int fighter) {
    if (fighter < 0 || fighter >= PORT_SKIN_FIGHTERS) {
        return;
    }
    lock();
    unref(sPending[fighter]);
    sPending[fighter] = NULL;
    unlock();
}

void Port_Skin_ClearAll(void) {
    int f;
    for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
        Port_Skin_ClearFighter(f);
    }
}

/* BT3_FIGHT_SKINS (testing): <fighter>:<character>:<costume>:<file>[,...] */
/* ===================================================================================================== testing */

static void load_env(void) {
    const char *v = getenv("BT3_FIGHT_SKINS");
    static char tmp[4096];
    static PortSkinFile files[PORT_SKIN_FIGHTERS][PORT_SKIN_FILES];
    static void *data[PORT_SKIN_FIGHTERS][PORT_SKIN_FILES];
    static char label[PORT_SKIN_FIGHTERS][64];
    int n[PORT_SKIN_FIGHTERS] = {0}, f, i;
    char *item, *next;

    if (v == NULL || v[0] == '\0') {
        return;
    }
    if (strlen(v) >= sizeof(tmp)) {
        fprintf(stderr, "bt3: skins: BT3_FIGHT_SKINS is too long: no skins\n");
        return;
    }
    strcpy(tmp, v);
    for (item = tmp; item != NULL && *item != '\0'; item = next) {
        char *p[3], *path;
        int k, fighter, chara, costume, damaged = 0;
        FILE *fp;
        long size;
        void *d;
        next = strpbrk(item, ",;");
        if (next != NULL) {
            *next++ = '\0';
        }
        p[0] = item;
        for (k = 1; k < 3; k++) {
            p[k] = strchr(p[k - 1], ':');
            if (p[k] == NULL) {
                break;
            }
            *p[k]++ = '\0';
        }
        path = k == 3 ? strchr(p[2], ':') : NULL;
        if (path == NULL) {
            fprintf(stderr, "bt3: skins: BT3_FIGHT_SKINS item '%s' not understood (<fighter>:<character>:<costume>:<file>)\n", item);
            continue;
        }
        *path++ = '\0';
        fighter = atoi(p[0]);
        chara = atoi(p[1]);
        costume = atoi(p[2]);
        if (strchr(p[2], 'd') != NULL || costume >= 4) {
            damaged = 1;
            costume &= 3;
        }
        if (fighter < 0 || fighter >= PORT_SKIN_FIGHTERS || n[fighter] >= PORT_SKIN_FILES) {
            fprintf(stderr, "bt3: skins: BT3_FIGHT_SKINS item for fighter %s left out\n", p[0]);
            continue;
        }
        fp = fopen(path, "rb");
        size = -1;
        if (fp != NULL && fseek(fp, 0, SEEK_END) == 0) {
            size = ftell(fp);
            fseek(fp, 0, SEEK_SET);
        }
        d = fp != NULL && size > 0 && size <= MODEL_MAX + 1 ? malloc((size_t)size) : NULL;
        if (d == NULL || fread(d, 1, (size_t)size, fp) != (size_t)size) {
            fprintf(stderr, "bt3: skins: %s cannot be read (or is larger than the model buffer): fighter %d left without it\n", path, fighter);
            free(d);
            if (fp != NULL) {
                fclose(fp);
            }
            continue;
        }
        fclose(fp);
        if (n[fighter] == 0) {
            const char *slash = strrchr(path, '/'), *bslash = strrchr(path, '\\'), *base = path;
            if (slash != NULL && slash + 1 > base) {
                base = slash + 1;
            }
            if (bslash != NULL && bslash + 1 > base) {
                base = bslash + 1;
            }
            snprintf(label[fighter], sizeof(label[0]), "%s", base);
        }
        data[fighter][n[fighter]] = d;
        files[fighter][n[fighter]].chara = chara;
        files[fighter][n[fighter]].costume = costume;
        files[fighter][n[fighter]].damaged = damaged;
        files[fighter][n[fighter]].data = d;
        files[fighter][n[fighter]].size = (size_t)size;
        n[fighter]++;
    }
    for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
        if (n[f] != 0) {
            Port_Skin_AssignFighter(f, files[f][0].chara, files[f][0].costume, files[f], n[f], label[f], NULL, 0);
            for (i = 0; i < n[f]; i++) {
                free(data[f][i]);
            }
        }
    }
}


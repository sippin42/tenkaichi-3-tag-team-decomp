/*
 * Cosmetic accessories: the pieces drawn on the characters (ACCESSORIES_BONES_RECON.md, parts 229 = F1 and 251 = F2).
 *
 * TESTING ONLY, behind BT3_TEST_ACC_FILE (unset: this file does nothing at all and the game runs byte for byte as
 * before). BT3_TEST_ACC_FILE = one or more `.bt3acc` files separated by ';' (made by tools/acc_convert.py from a
 * modder's glTF + PNG + JSON). They are loaded the first time a model is drawn, into the port's presentation region
 * (Port_ViewAlloc: below 4 GB, NOT part of the game's state), and every character model drawn by BtlObjDraw_DrawModel
 * (src/sys/gfxm_d_c.c: the fight, its cinematics and split views, Character Reference, the View 2 viewer) gets one of
 * them, rigidly on the piece's anchor node: object id k gets piece k mod (number of pieces), so one file puts the same
 * piece on everybody and three files show the three on different characters at once. No per-character size or
 * position yet (the same numbers for everybody, those of the reference body; the per-character table is part F3).
 * BT3_TEST_ACC=2: also a log line each time an object starts / stops getting its piece or changes character, and
 * every 1800 blanks the measured cost. (Part 229's placeholder, the owner's own right hand above its head behind
 * BT3_TEST_ACC=1, is replaced by the loaded pieces.)
 *
 * The .bt3acc file (little-endian; written and documented by tools/acc_convert.py):
 *   +0x00 "BT3ACC\0\0", +0x08 version 1, +0x0C file size, +0x10 part (0 head, 1 face, 2 neck, 3 back, 4 left wrist,
 *   5 right wrist, 6 waist), +0x14 anchor node, +0x18 / +0x1C chain offset / size, +0x20 / +0x24 pixels (one byte
 *   per pixel), +0x28 / +0x2C palette (256 x RGBA, index order), +0x30 width, +0x32 height, +0x34 strip vertices,
 *   +0x36 triangles, +0x38 material slot, +0x39 ramp, +0x3A batches, +0x40 FNV-1a 64 of everything from +0x80 on,
 *   +0x50 name (32 bytes), +0x70 author (16 bytes); the chain starts at +0x80.
 * The loader checks all of it (sizes, the hash, the part's anchor, the limits) and walks the chain: it must be one DMA
 * "ret" packet of program-0 batches (5 header quadwords, 3..38 vertices, MSCNT). It writes the batch headers again
 * itself (GIF tags and TEX0 values: where the texture, palette and ramp are in GS memory is the port's business, not
 * the file's), and builds the GIF upload packets of the texture (PSMT8 at block 0x3480) and the palette (CT32, CSM1,
 * at block 0x3C00) itself. A file that fails is not drawn (one log line says why).
 *
 * Draw only. The packets go into the frame's DMA list like the owner's own parts (Port_AccQueueMesh, gfxm_d_c.c);
 * this file only reads (object type / character / alpha row, the fighters' fusion flag) and keeps its own variables
 * out of the game's state (PORT_HOST; pc_bt3_accessory is not in make_state.py's PORT_STATE). No random number is
 * drawn, no VU0 register is written, nothing the fight or the online digest reads changes.
 *
 * The fused fighter (the result of a fusion: the user's rule "no accessory while fused, back after") is skipped, see
 * acc_fused. The fusion dance's companion (the teammate's model as an extra object, type 2) is drawn with its piece.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_addr.h"
#include "port_host.h"

#if (defined(__x86_64__) || defined(__aarch64__)) && defined(__clang__)
#undef __ptr32 /* the Windows headers of mingw define these two away */
#undef __uptr
#define GAME_PTR *__ptr32 __uptr
#else
#define GAME_PTR *
#endif

extern int gPortResim;          /* gs/state.c: blanks being run again */
extern unsigned gPortVBlanks;   /* plat_stub.c: vertical blanks since start */
extern unsigned Port_ViewUs(void); /* plat_mem.c: a clock in microseconds */
extern unsigned Port_ViewAlloc(int size); /* plat_mem.c: the presentation region (below 4 GB, not the game's state) */

/* src/sys/gfxm_d_c.c (part 251) */
extern int Port_AccQueueMesh(void GAME_PTR obj, void GAME_PTR view, int anchorNode, unsigned chain, unsigned pix, int pixSize,
                             unsigned clut, int clutSize);
extern int Port_AccAlphaRow(void GAME_PTR obj);

/* the fighters (src/battle/btl_char_mgr.c / btl_char_get.c / btl_char_member.c); gBtlChars is NULL outside a battle */
extern void GAME_PTR gBtlChars;
extern int BtlChar_GetCount(void);
extern void GAME_PTR BtlChar_Get(int i);
extern void GAME_PTR BtlChar_GetObj(void GAME_PTR chr);
extern void GAME_PTR BtlMember_GetActiveGauge(void GAME_PTR chr);

#define ACC_CHARA_MAX 161     /* character model files: 0x590 + 10 x 0..160 */
#define ACC_OBJ_MAX 32        /* object ids followed by the log (the game has 12 + the port's extras) */
#define GAUGE_FUSED 0x34      /* BtlMgrGauge.unk34 / BtlMemberGauge.fused */

/* the contract (tools/acc_convert.py, ACCESSORIES_BONES_RECON.md "Parte 251") */
#define ACC_VERSION 1
#define ACC_HEADER 0x80
#define ACC_PARTS 7
#define ACC_MAX_PIECES 8
#define ACC_MAX_FILE 0x40000
#define ACC_MAX_CHAIN 0x8000  /* 32 KB */
#define ACC_MAX_STRIP 600
#define ACC_MAX_BATCH 38
#define ACC_ROWS 17           /* alpha rows: slot + row x 15 must fit in a byte */
#define ACC_TBP 0x3480        /* the characters' texture block (ObjDraw_UploadTextures) */
#define ACC_CBP 0x3C00        /* their first CLUT blocks */
#define ACC_RAMP_TBP 0x3D40   /* the owner's shading ramp and its palettes (not touched) */
#define ACC_RAMP_CBP 0x3D00

static const int kPartNode[ACC_PARTS] = {0x2F, 0x2F, 0x2E, 0x11, 0x23, 0x15, 0x03};
static const char *const kPartName[ACC_PARTS] = {"head", "face", "neck", "back", "wrist_left", "wrist_right", "waist"};

typedef struct AccPiece {
    char name[33];
    int part, node, slot;
    unsigned chain;               /* game address of the chain (presentation region) */
    unsigned pix;                 /* the texture's upload packet */
    int pixSize;
    unsigned clut[ACC_ROWS];      /* the palette's upload packet for each alpha row, made when first needed */
    int clutSize;
    uint8_t pal[1024];            /* the palette in GS storage order (CSM1), alpha written per row */
} AccPiece;

PORT_HOST static int sMode = -1;                 /* 0 off, 1 on, 2 on + log */
PORT_HOST static AccPiece sPieces[ACC_MAX_PIECES];
PORT_HOST static int sPieceCount;
PORT_HOST static int sLastChara[ACC_OBJ_MAX];    /* log: last character seen per object id (+1; 0 = none yet) */
PORT_HOST static int sLastState[ACC_OBJ_MAX];    /* log: 1 drawn, 2 skipped as fused, 3 no node / not shown, 4 no palette */
PORT_HOST static unsigned sCostUs, sCostCalls, sCostPieces, sCostFrom;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned rd16(const uint8_t *p) {
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void wr64(uint8_t *p, uint64_t v) {
    wr32(p, (uint32_t)v);
    wr32(p + 4, (uint32_t)(v >> 32));
}

static int log2_of(unsigned v) {
    int n = 0;
    while ((1u << n) < v) {
        n++;
    }
    return (1u << n) == v ? n : -1;
}

/* One GIF upload packet as the game's own texture data has it (TexEntry.pix): VIF NOP x3 + DIRECT, a GIF tag of four
   A+D registers (BITBLTBUF, TRXPOS, TRXREG, TRXDIR), the IMAGE tag, the data. Returns its game address, 0 if no room. */
static unsigned acc_upload_packet(unsigned dbp, unsigned dbw, unsigned dpsm, unsigned w, unsigned h, const uint8_t *data,
                                  unsigned bytes, int *size) {
    unsigned qw = bytes / 16, total = 16 * 7 + bytes, a = Port_ViewAlloc((int)total);
    uint8_t *p;
    if (a == 0) {
        return 0;
    }
    p = (uint8_t *)Port_Ptr(a);
    memset(p, 0, 16 * 7);
    wr32(p + 12, 0x50000000u | (6 + qw));                                /* DIRECT: the GIF data's quadwords */
    wr64(p + 16, 4 | 1ull << 15 | 1ull << 60);                          /* 4 loops, EOP, one register: A+D */
    wr64(p + 24, 0xE);
    wr64(p + 32, (uint64_t)dbp << 32 | (uint64_t)dbw << 48 | (uint64_t)dpsm << 56);
    wr64(p + 40, 0x50);                                                  /* BITBLTBUF */
    wr64(p + 56, 0x51);                                                  /* TRXPOS 0 */
    wr64(p + 64, (uint64_t)w | (uint64_t)h << 32);
    wr64(p + 72, 0x52);                                                  /* TRXREG */
    wr64(p + 88, 0x53);                                                  /* TRXDIR 0: host to GS */
    wr64(p + 96, qw | 1ull << 15 | 2ull << 58);                          /* IMAGE, EOP */
    memcpy(p + 112, data, bytes);
    *size = (int)total;
    return a;
}

/* Walks the chain (one DMA "ret" packet of program-0 batches) and writes every batch header again with the port's
   own GIF tags and TEX0 values. Returns the number of strip vertices, -1 if the chain is not such a chain. */
static int acc_check_chain(uint8_t *c, unsigned size, int tw, int th, unsigned tbw, unsigned ramp) {
    uint32_t tag = rd32(c), qwc = tag & 0xFFFF, words, i;
    uint64_t t1 = (uint64_t)ACC_TBP | (uint64_t)tbw << 14 | 0x13ull << 20 | (uint64_t)tw << 26 | (uint64_t)th << 30 |
                  1ull << 34 | (uint64_t)ACC_CBP << 37 | 1ull << 61;
    uint64_t t2 = 0x21310000ull | ACC_RAMP_TBP | (0x2000000Eull | (uint64_t)(ACC_RAMP_CBP + ramp) << 5) << 32;
    int verts = 0;
    if ((tag & 0xFFFF0000u) != 0x60000000u || rd32(c + 4) != 0 || 16 * (qwc + 2) > size || rd32(c + 16 * (qwc + 1)) != 0x70000000u) {
        return -1;
    }
    words = 4 + 4 * qwc; /* the VIF stream: from word 2 of the tag (its upper half) to the end of the packet's qwc
                            quadwords that follow the tag (part 251b: was 2 + 4 x qwc, two words short) */
    for (i = 2; i < words;) {
        uint32_t code = rd32(c + 4 * i), n;
        uint8_t *h;
        if (code == 0) { /* NOP: only as padding at the end */
            i++;
            continue;
        }
        if (code != 0x6C058000u || i + 23 >= words) {
            return -1;
        }
        h = c + 4 * (i + 1);
        code = rd32(h + 80);
        n = (code >> 16 & 0xFF) / 3;
        if ((code & 0xFF00FFFFu) != 0x6C008005u || n < 3 || n > ACC_MAX_BATCH || (code >> 16 & 0xFF) != 3 * n ||
            i + 22 + 12 * n >= words || rd32(c + 4 * (i + 22 + 12 * n)) != 0x17000000u) {
            return -1;
        }
        wr64(h, 1 | 1ull << 60);                                         /* GIF tag: one loop of A+D */
        wr64(h + 8, 0xE);
        wr64(h + 16, t1);                                                /* TEX0_1: the piece's texture */
        wr64(h + 24, 0x06);
        wr64(h + 32, t2);                                                /* TEX0_2: the owner's ramp */
        wr64(h + 40, 0x07);
        wr64(h + 48, n | 1ull << 46 | 0x5Cull << 47 | 3ull << 60);       /* strip, context 1 */
        wr64(h + 56, 0x412);
        wr64(h + 64, n | 1ull << 15 | 1ull << 46 | 0x25Cull << 47 | 3ull << 60); /* strip, context 2, EOP */
        wr64(h + 72, 0x412);
        verts += (int)n;
        i += 23 + 12 * n;
    }
    return verts;
}

static uint64_t acc_fnv(const uint8_t *p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    while (n--) {
        h = (h ^ *p++) * 0x100000001B3ull;
    }
    return h;
}

/* Loads one .bt3acc into sPieces; prints one line either way. */
static void acc_load(const char *path) {
    AccPiece *pc = &sPieces[sPieceCount];
    uint8_t *f = NULL;
    const char *why = NULL;
    long len = 0;
    FILE *fp = fopen(path, "rb");
    uint32_t chainOfs, chainSize, pixOfs, pixSize, palOfs, palSize, w, h, i;
    int tw, th, verts;
    unsigned tbw, a;

    if (sPieceCount >= ACC_MAX_PIECES) {
        why = "too many pieces";
    } else if (fp == NULL) {
        why = "cannot open the file";
    } else if (fseek(fp, 0, SEEK_END) != 0 || (len = ftell(fp)) < ACC_HEADER || len > ACC_MAX_FILE || fseek(fp, 0, SEEK_SET) != 0 ||
               (f = (uint8_t *)malloc((size_t)len)) == NULL || fread(f, 1, (size_t)len, fp) != (size_t)len) {
        why = "not a piece (size)";
    }
    if (fp != NULL) {
        fclose(fp);
    }
    if (why == NULL) {
        chainOfs = rd32(f + 0x18), chainSize = rd32(f + 0x1C), pixOfs = rd32(f + 0x20), pixSize = rd32(f + 0x24);
        palOfs = rd32(f + 0x28), palSize = rd32(f + 0x2C), w = rd16(f + 0x30), h = rd16(f + 0x32);
        tw = log2_of(w), th = log2_of(h);
        if (memcmp(f, "BT3ACC\0\0", 8) != 0) {
            why = "not a .bt3acc file";
        } else if (rd32(f + 8) != ACC_VERSION) {
            why = "unknown version (convert it again)";
        } else if (rd32(f + 0x0C) != (uint32_t)len || rd32(f + 0x10) >= ACC_PARTS || rd32(f + 0x14) != (uint32_t)kPartNode[rd32(f + 0x10)]) {
            why = "bad size or part";
        } else if (acc_fnv(f + ACC_HEADER, (size_t)len - ACC_HEADER) != ((uint64_t)rd32(f + 0x40) | (uint64_t)rd32(f + 0x44) << 32)) {
            why = "the hash does not match (damaged file)";
        } else if (tw < 3 || tw > 8 || th < 3 || th > 8 || pixSize != w * h || palSize != 1024 || chainOfs != ACC_HEADER ||
                   chainSize < 32 || chainSize > ACC_MAX_CHAIN || chainSize % 16 || pixOfs != chainOfs + chainSize ||
                   palOfs != pixOfs + pixSize || palOfs + palSize != (uint32_t)len || f[0x38] > 14 || f[0x39] > 15) {
            why = "out of the limits (texture 8..256 a side, chain 32 KB)";
        }
    }
    if (why == NULL) {
        tbw = w <= 128 ? 2 : 4;
        verts = acc_check_chain(f + chainOfs, chainSize, tw, th, tbw, (unsigned)f[0x39] * 4);
        if (verts < 0) {
            why = "the drawing chain is not a program-0 chain";
        } else if (verts > ACC_MAX_STRIP) {
            why = "more than 600 strip vertices";
        }
    }
    if (why == NULL) {
        memset(pc, 0, sizeof(*pc));
        memcpy(pc->name, f + 0x50, 32);
        pc->part = (int)rd32(f + 0x10);
        pc->node = kPartNode[pc->part];
        pc->slot = f[0x38];
        for (i = 0; i < 256; i++) { /* CSM1: entry i lives at the place whose bits 3 and 4 are i's swapped */
            unsigned k = (i & 0xE7) | ((i & 8) << 1) | ((i & 0x10) >> 1);
            memcpy(pc->pal + 4 * k, f + palOfs + 4 * i, 4);
        }
        a = Port_ViewAlloc((int)chainSize);
        if (a == 0 || (pc->pix = acc_upload_packet(ACC_TBP, tbw, 0x13, w, h, f + pixOfs, pixSize, &pc->pixSize)) == 0) {
            why = "no room in the presentation region";
        } else {
            memcpy(Port_Ptr(a), f + chainOfs, chainSize);
            pc->chain = a;
            sPieceCount++;
            printf("bt3: acc: loaded \"%s\" (%s, node 0x%02X): %u triangles, %d strip vertices, texture %ux%u, from %s\n",
                   pc->name, kPartName[pc->part], pc->node, rd16(f + 0x36), verts, w, h, path);
        }
    }
    if (why != NULL) {
        printf("bt3: acc: %s: not loaded: %s\n", path, why);
    }
    fflush(stdout);
    free(f);
}

/* The palette's upload packet with the alpha of this row (material slot + row x 15), made the first time. */
static unsigned acc_clut_for(AccPiece *pc, int row) {
    if (row < 0 || row >= ACC_ROWS) {
        return 0;
    }
    if (pc->clut[row] == 0) {
        uint8_t pal[1024];
        int i;
        memcpy(pal, pc->pal, sizeof(pal));
        for (i = 0; i < 256; i++) {
            pal[4 * i + 3] = (uint8_t)(pc->slot + row * 15);
        }
        pc->clut[row] = acc_upload_packet(ACC_CBP, 1, 0x00, 16, 16, pal, sizeof(pal), &pc->clutSize);
    }
    return pc->clut[row];
}

static void acc_init(void) {
    const char *e = getenv("BT3_TEST_ACC");
    const char *files = getenv("BT3_TEST_ACC_FILE");
    char buf[1024], *p, *q;
    sMode = e != NULL ? atoi(e) : 1;
    sCostFrom = gPortVBlanks;
    if (files == NULL || files[0] == '\0' || sMode <= 0) {
        sMode = 0;
        return;
    }
    snprintf(buf, sizeof(buf), "%s", files);
    for (p = buf; p != NULL && *p != '\0'; p = q) {
        q = strchr(p, ';');
        if (q != NULL) {
            *q++ = '\0';
        }
        if (*p != '\0') {
            acc_load(p);
        }
    }
    if (sPieceCount == 0) {
        sMode = 0;
    }
}

/* Which fighter's object is obj (-1: none, e.g. a companion object, a viewer model, outside a battle). */
static int acc_fighter_of(void GAME_PTR obj) {
    int i, n;
    if (gBtlChars == NULL) {
        return -1;
    }
    n = BtlChar_GetCount();
    for (i = 0; i < n; i++) {
        void GAME_PTR chr = BtlChar_Get(i);
        if (chr != NULL && BtlChar_GetObj(chr) == obj) {
            return i;
        }
    }
    return -1;
}

/* The fighter f shows the RESULT of a fusion: its character is one of the game's fusion results (Gotenks 48..50,
   Vegito 51..52, Gogeta 53..54, all their forms) AND its active member went through a fusion (gauge +0x34). The flag
   alone is not enough: nothing clears it at the Tag Team defusion (measured: back to Kid Trunks with the flag still
   1), and the character alone would hide a Gotenks / Vegito picked at the select screen. A Tag Team fusion of a pair
   the game has no fusion for keeps the initiator's own character: it keeps its piece. */
static int acc_fused(int f, int chara) {
    void GAME_PTR chr;
    unsigned char GAME_PTR g;
    if (f < 0 || chara < 48 || chara > 54) {
        return 0;
    }
    chr = BtlChar_Get(f);
    g = chr != NULL ? (unsigned char GAME_PTR)BtlMember_GetActiveGauge(chr) : NULL;
    return g != NULL && *(int GAME_PTR)(g + GAUGE_FUSED) != 0;
}

/* The hook (end of BtlObjDraw_DrawModel): obj = the battle object being drawn, view = its record of this view. */
void Bt3Acc_DrawFor(void GAME_PTR obj, void GAME_PTR view) {
    int type, chara, id, f, st, t0 = 0;
    AccPiece *pc;
    unsigned clut;
    if (sMode < 0) {
        acc_init();
    }
    if (sMode <= 0 || obj == NULL) {
        return;
    }
    if (sMode >= 2) {
        t0 = (int)Port_ViewUs();
    }
    type = *(int GAME_PTR)((unsigned char GAME_PTR)obj + 0x0);   /* BtlObj.type: 1 = an effect model, not a character */
    chara = *(int GAME_PTR)((unsigned char GAME_PTR)obj + 0xC);  /* BtlObj.chara = (model file id - 0x590) / 10 */
    id = *(int GAME_PTR)((unsigned char GAME_PTR)obj + 0x10);    /* BtlObj.id */
    if (type == 1 || chara < 0 || chara >= ACC_CHARA_MAX) {
        return;
    }
    pc = &sPieces[(id >= 0 ? id : 0) % sPieceCount];
    f = acc_fighter_of(obj);
    if (acc_fused(f, chara)) {
        st = 2;
    } else if ((clut = acc_clut_for(pc, Port_AccAlphaRow(obj))) == 0) {
        st = 4;
    } else {
        st = Port_AccQueueMesh(obj, view, pc->node, pc->chain, pc->pix, pc->pixSize, clut, pc->clutSize) ? 1 : 3;
    }
    if (sMode >= 2) {
        sCostUs += (unsigned)((int)Port_ViewUs() - t0);
        sCostCalls++;
        sCostPieces += st == 1;
        if (!gPortResim && id >= 0 && id < ACC_OBJ_MAX && (sLastChara[id] != chara + 1 || sLastState[id] != st)) {
            static const char *const kSt[5] = {"", "piece drawn", "skipped: fused fighter", "no anchor node shown",
                                               "no palette (alpha row out of range or no room)"};
            printf("bt3: acc: blank %u object %d (type %d) character %d fighter %d: \"%s\": %s\n", gPortVBlanks, id, type,
                   chara, f, pc->name, kSt[st]);
            fflush(stdout);
            sLastChara[id] = chara + 1;
            sLastState[id] = st;
        }
        if (!gPortResim && gPortVBlanks - sCostFrom >= 1800) {
            unsigned frames = gPortVBlanks - sCostFrom;
            printf("bt3: acc: cost over %u blanks: %u calls, %u pieces, %u us in all (%u.%03u us per call, %u.%03u ms per 100 blanks)\n",
                   frames, sCostCalls, sCostPieces, sCostUs, sCostCalls ? sCostUs / sCostCalls : 0,
                   sCostCalls ? (sCostUs * 1000u / sCostCalls) % 1000u : 0, sCostUs * 100u / frames / 1000u,
                   (sCostUs * 100u / frames) % 1000u);
            fflush(stdout);
            sCostUs = sCostCalls = sCostPieces = 0;
            sCostFrom = gPortVBlanks;
        }
    }
}

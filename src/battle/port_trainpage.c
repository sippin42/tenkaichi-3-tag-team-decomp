#include "common.h"
#include "battle/hud_0.h"
#include "battle/btl_input.h"
#include "sys/dma.h"
#include "sys/gfx.h"
#include "sys/bpe.h"
#include "menu/port_trainmenu.h"

#ifdef PORT
/*
 * PC only, part 220: the training menu's part B1 (tagteam_pc_port/TRAINING_DEMO_BOX_RECON.md section 5 row B1, the
 * user's design D' with the still Ultimate Training painting, part 216). The technique's page around the box of part
 * 219: while a training scenario plays in WATCH with its box (port/src/bt3_trainer.c Bt3Trainer_Box), battle.c draws the
 * frame with PortTrainPage_Frame instead of Battle_Draw / Battle_DrawSplit:
 *   - the fight in the box (btl_cam.c BtlCam_PortBoxDraw, part 219);
 *   - around it Ultimate Training's background painting, still (ut_bg: section 2 of the screen's pack, file id 462 =
 *     pzs3us1/00461.bin; read and unpacked once into the port's view region, which is not game state; only its 273 KB
 *     are kept), across the whole width on a wide screen as the training screen itself shows it;
 *   - on it, in the pause's own pieces (the skill list's window and page bar, BtlMenu_* of hud_0_b.c, the game's font):
 *     a window at the left with the technique's name, its text and its note "with New mechanics" (user decision 7),
 *     all from the training menu's table by the technique's id (menu/port_trainmenu.c PortTrn_TechTexts: English and
 *     the Spanish column, decision 10); a frame around the box; under it a window with the buttons fighter 0 of the
 *     clip presses, drawn with the game's own button icons (<PAD=...> of the font), the newest row on top, lit while
 *     it is held, with how many frames it was held;
 *   - until the clip's loop starts (the fight's intro, "Ready? Fight", the clip's lead-in) the box is drawn empty
 *     (black) and the blanks run fast (Bt3Trainer_PageHidden / PortTrainer_SpeedPercent): the page starts with the loop.
 * Layout: the page is laid out on the 4:3 picture (512 x 448) and on a wide screen it is a 4:3 page in the middle, as
 * every 2D piece of a fight (gs_draw.c narrows them about the middle): the box itself is narrowed the same way before
 * the fight is drawn into it (so the fight fills a 4:3 box showing its middle), and only the painting is drawn
 * pre-widened so that it fills the width (part 216's two widescreen findings).
 * Drawing only: the fight reads none of it. The variables here are the port's (section .porthst: not game state, not
 * saved / restored / compared); the game's font and menu engines are used as the pause uses them (style pushed and
 * popped, queue flushed). BT3_TRACE_TRAINPAGE=1 (testing): what was loaded, the icons found, when the loop first shows.
 */

#define TP_HOST __attribute__((section(".porthst")))

extern char *getenv(const char *);
extern int printf(const char *, ...);
extern void *memcpy(void *, const void *, u32);
extern long Port_GameFileSize(int id);
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes);
extern unsigned Port_ViewAlloc(int size);
extern int Port_ViewFree(unsigned addr);
extern unsigned Port_ViewUs(void);
extern float Port_WideFactor(void);
extern void Port_GsMarker(int effect);
extern void Port_SettingText(const char *name, const char *def, char *out, int size);

extern int Bt3Trainer_Box(int *x, int *y, int *w, int *h);
extern int Bt3Trainer_PageHidden(void);
extern int Bt3Trainer_Student(void); /* (part 235) the clip's student: its viewer first, "You" */
extern int Bt3Trainer_PageOnlyYou(void); /* (part 247) the page's Square: only the student's buttons */
extern int Bt3Trainer_PageSpeed(void); /* (part 248) the page's Circle: the replay's speed, percent */
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
extern void Bt3Trainer_EditMask(unsigned mask, unsigned dirs); /* (part 249) the cleaning list */
extern int Bt3Trainer_EditState(int *side, int *cur);
extern int Bt3Trainer_EditRow(int side, int i, unsigned *combo, int *from, int *len);
extern int Bt3Trainer_CleanTool(void); /* (part 249) BT3_TRAINER_CLEAN=1 only */
#endif
extern int Bt3Trainer_ClipInputAt(int f, int t, unsigned int *buttons);
extern const char *Bt3Trainer_PageTech(void);
extern int Bt3Trainer_ScenarioInfo(int *mode, int *cycle, int *tick, int *loopStart, int *ticks);

extern void BtlCam_PortBoxDraw(s32 split, s32 bx, s32 by, s32 bw, s32 bh);
extern void BtlCam_PortBoxFill(s32 x0, s32 y0, s32 x1, s32 y1);
extern void TexFile_UploadOne(void *res, s32 index, s32 tbp, s32 cbp);
extern void Res_RelocateOffsets(void *out, void *base, void *hdr);
extern void Gfx_AddDefaultEnv(void);

extern s32 BtlMenu_PortLive(void);
extern void BtlMenu_UploadTex(void);
extern void BtlMenu_BeginDraw(u64 **pkt);
extern void BtlMenu_EndDraw(u64 **pkt);
extern void BtlMenu_DrawFrame(u64 **pkt, s32 x0, s32 x1, s32 y0, s32 y1, s32 kind);
extern void BtlMenu_DrawPageBar(u64 **pkt, s32 x0, s32 x1, s32 y0, s32 y1, s32 page);
extern void BtlMenu_PutSprite(u64 **pkt, s32 x0, s32 y0, s32 x1, s32 y1, s32 u0, s32 v0, s32 u1, s32 v1, u32 color,
                              s32 tex, s32 clut);

extern s32 Font_GetCmdCount(void);
extern void Font_Flush(s32 first);
extern s32 Font_GetWidth(u16 *str);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetScale(f32 scale);
extern void Font_SetScaleXY(f32 sx, f32 sy);
extern void Font_SetClip(s32 x0, s32 y0, s32 x1, s32 y1);
extern void Font_SetAlign(s32 align);
extern void Font_SetFlags(s32 flags);
extern void Font_SetShadowMode(s32 mode);
extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetColor2RGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetShadowColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern s32 FontIcon_PortIndex(const u16 *name);
extern f32 gFontIconPortScale;

/* ============================================================================================ the painting (ut_bg) */
#define TP_BG_FILE 462  /* Ultimate Training's file (menu_a.h baseFile 449 + 13; File_OpenById numbering) */
#define TP_BG_SUB 2     /* its screen's pack: section 2 = ut_bg (menu_h_d.c Train_Init) */
#define TP_TBP 0x3000   /* as Sprite_DrawPicture (sprite.h SPRITE_TBP / SPRITE_CBP_PICTURE) */

typedef struct TpTex { u8 unk0[0x10]; s32 cbpOfs; u8 unk14[0x1C]; u64 tex0; u8 unk38[8]; } TpTex; /* sprite.h SpriteTex */
typedef struct TpRes { u8 unk0[0x10]; TpTex *tex; } TpRes;                                       /* sprite.h SpriteRes */

static TpRes *sTpBg TP_HOST;      /* the painting (8 textures of 128 x 256), NULL until loaded */
static s32 sTpBgTried TP_HOST;
static s32 sTpTrace TP_HOST = -1;

static s32 TpTrace(void) {
    if (sTpTrace < 0) {
        sTpTrace = getenv("BT3_TRACE_TRAINPAGE") != NULL;
    }
    return sTpTrace;
}

/* Reads the screen's pack (812 KB packed), unpacks it (2.5 MB) and keeps only the painting (273 KB), all in the view
   region (not game state, not the game heap); the big blocks are given back. Once; NULL when anything fails. */
static void TpBg_Load(void) {
    u32 head[3], packAt, packEnd, packed, *pack;
    unsigned packBuf = 0, rawBuf = 0, bgBuf = 0;
    s32 raw = 0;
    u32 subAt, subEnd, size;
    unsigned t0 = Port_ViewUs();

    sTpBgTried = 1;
    if (Port_GameFileSize(TP_BG_FILE) <= 0 || Port_GameFileReadAt(TP_BG_FILE, 0, head, 12) != 12 || head[0] < 1) {
        printf("bt3: trainpage: file %d not read: no painting (black around the box)%c", TP_BG_FILE, 10);
        return;
    }
    packAt = head[1] >> 2 << 2; /* (word 0 = the count of sections; MPACK_AT(pack, 1) = the first: Train_Init) */
    packEnd = head[2] >> 2 << 2;
    packed = packEnd - packAt;
    if (packEnd <= packAt || packed > 0x400000 || (packBuf = Port_ViewAlloc((s32)packed)) == 0 ||
        Port_GameFileReadAt(TP_BG_FILE, (long)packAt, (void *)packBuf, (s32)packed) != (s32)packed) {
        printf("bt3: trainpage: file %d: its first section (at %u, %u bytes) not read: no painting%c", TP_BG_FILE, packAt, packed, 10);
        if (packBuf != 0) {
            Port_ViewFree(packBuf);
        }
        return;
    }
    raw = ((BpeHeader *)packBuf)->rawSize;
    if (raw <= 0 || raw > 0x800000 || ((BpeHeader *)packBuf)->packSize > (s32)packed - 8 || (rawBuf = Port_ViewAlloc(raw)) == 0) {
        printf("bt3: trainpage: unpacked size %d: no painting%c", (int)raw, 10);
        Port_ViewFree(packBuf);
        return;
    }
    Bpe_Decode((void *)packBuf, (void *)rawBuf, &raw);
    Port_ViewFree(packBuf);
    pack = (u32 *)rawBuf;
    subAt = pack[TP_BG_SUB] >> 2 << 2;
    subEnd = pack[TP_BG_SUB + 1] >> 2 << 2;
    size = subEnd - subAt;
    if ((s32)pack[0] < TP_BG_SUB + 1 || subEnd <= subAt || subEnd > (u32)raw || (bgBuf = Port_ViewAlloc((s32)size + 64)) == 0) {
        printf("bt3: trainpage: section %d at %u..%u of %d: no painting%c", TP_BG_SUB, subAt, subEnd, (int)raw, 10);
        Port_ViewFree(rawBuf);
        return;
    }
    bgBuf += subAt & 63; /* (the same alignment as in the unpacked pack: the textures' data is quadword aligned) */
    memcpy((void *)bgBuf, (u8 *)rawBuf + subAt, size);
    Port_ViewFree(rawBuf);
    Res_RelocateOffsets(&sTpBg, (void *)bgBuf, (void *)bgBuf);
    if (TpTrace()) {
        printf("bt3: trainpage: painting loaded: file %d first section %u bytes packed, %d unpacked, ut_bg %u bytes; %u us%c",
               TP_BG_FILE, packed, (int)raw, size, Port_ViewUs() - t0, 10);
    }
}

/* The painting where the page is not the box: the parts of the 8 tiles outside the box (bx0..bx1, by0..by1 in the
   picture as it will be shown), each piece with its own texture coordinates (no scissor: part 216 found the scissor
   and the sprites converted differently on a wide screen). The painting fills the shown picture: on a wide screen
   each piece is drawn widened about the middle by the factor gs_draw.c narrows it by. */
static void TpBg_Piece(s32 idx, f32 wide, f32 x0, f32 y0, f32 x1, f32 y1) {
    s32 col = idx & 3, row = idx >> 2;
    f32 u0 = x0 - col * 128.0f, u1 = x1 - col * 128.0f;
    f32 v0 = (y0 - row * 224.0f) * 256.0f / 224.0f, v1 = (y1 - row * 224.0f) * 256.0f / 224.0f;
    f32 dx0 = 256.0f + (x0 - 256.0f) * wide, dx1 = 256.0f + (x1 - 256.0f) * wide;
    u64 *p = Dma_BeginDirect();

    p[0] = GIF_TAG_EX(1, 1, GIF_FLG_REGLIST, 6);
    p[1] = 0x535306; /* TEX0_1, PRIM, UV, XYZ2, UV, XYZ2 */
    p += 2;
    p[0] = sTpBg->tex[idx].tex0 | ((u64)(sTpBg->tex[idx].cbpOfs + TP_TBP) << 37) | ((u64)4 << 32) | TP_TBP;
    p[1] = 0x156; /* sprite, textured, alpha blended, UV coordinates */
    p += 2;
    p[0] = GS_SET_UV((s32)(u0 * 16.0f), (s32)(v0 * 16.0f));
    p[1] = GS_SET_XYZ((s32)((1792.0f + dx0) * 16.0f), (s32)((1824.0f + y0) * 16.0f), 0);
    p += 2;
    p[0] = GS_SET_UV((s32)(u1 * 16.0f), (s32)(v1 * 16.0f));
    p[1] = GS_SET_XYZ((s32)((1792.0f + dx1) * 16.0f), (s32)((1824.0f + y1) * 16.0f), 0);
    p += 2;
    Dma_EndDirect(p);
}

static void TpBg_Draw(f32 wide, f32 bx0, f32 by0, f32 bx1, f32 by1) {
    f32 band[4][4];
    s32 idx, b;
    u64 *p;

    band[0][0] = 0.0f; band[0][1] = 0.0f; band[0][2] = 512.0f; band[0][3] = by0;   /* above the box */
    band[1][0] = 0.0f; band[1][1] = by1; band[1][2] = 512.0f; band[1][3] = 448.0f; /* below */
    band[2][0] = 0.0f; band[2][1] = by0; band[2][2] = bx0; band[2][3] = by1;       /* left */
    band[3][0] = bx1; band[3][1] = by0; band[3][2] = 512.0f; band[3][3] = by1;     /* right */
    Gfx_AddDefaultEnv();
    p = Dma_BeginDirect();
    p[0] = GIF_TAG(5, 1, 1);
    p[1] = GIF_REG_AD;
    p += 2;
    p[0] = 0x44; /* Cs * As + Cd * (1 - As) */
    p[1] = GS_ALPHA_1;
    p += 2;
    p[0] = 0;
    p[1] = GS_FBA_1;
    p += 2;
    p[0] = 0x30000; /* alpha and depth tests always pass */
    p[1] = GS_TEST_1;
    p += 2;
    p[0] = ((u64)0x80 << 24) | 0x808080;
    p[1] = GS_RGBAQ;
    p += 2;
    p[0] = 5; /* clamp S and T */
    p[1] = GS_CLAMP_1;
    p += 2;
    Dma_EndDirect(p);
    for (idx = 0; idx < 8; idx++) {
        f32 tx0 = (idx & 3) * 128.0f, tx1 = tx0 + 128.0f, ty0 = (idx >> 2) * 224.0f, ty1 = ty0 + 224.0f;
        s32 any = 0;
        for (b = 0; b < 4; b++) {
            f32 x0 = band[b][0] > tx0 ? band[b][0] : tx0, x1 = band[b][2] < tx1 ? band[b][2] : tx1;
            f32 y0 = band[b][1] > ty0 ? band[b][1] : ty0, y1 = band[b][3] < ty1 ? band[b][3] : ty1;
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            if (!any) { /* (one upload per tile: its pieces follow) */
                TexFile_UploadOne(sTpBg, idx, TP_TBP, sTpBg->tex[idx].cbpOfs + TP_TBP);
                Dma_AddTexFlush();
                any = 1;
            }
            TpBg_Piece(idx, wide, x0, y0, x1, y1);
        }
    }
}

/* ============================================================================================ text */
#define TP_STR 160
#define TP_LINES 40 /* (part entren15: 24 -> 40, the owner's longer texts in smaller letters) */
static u16 sTpLine[TP_LINES][TP_STR] TP_HOST; /* (the font keeps pointers until its flush: one buffer per line) */
static s32 sTpLines TP_HOST;
static s32 sTpDry TP_HOST; /* (part entren15) TpWrap only measures (how many lines a text takes), nothing is printed */

extern s32 PortTrn_Utf16(const char *s, s32 len, u16 *d, s32 max); /* menu/port_trainmenu.c (part 227) */

static u16 *TpStr(const char *s, s32 n) { /* the next line buffer with n bytes of s (UTF-8: part 227, a translation) */
    u16 *d;
    if (sTpLines >= TP_LINES) {
        return NULL;
    }
    d = sTpLine[sTpLines++];
    PortTrn_Utf16(s, n, d, TP_STR);
    return d;
}

/* Prints `text` ('|' = a new line) word-wrapped into width w from (x, y), lines `step` apart, at the current style;
   returns the y below its last line. */
static s32 TpWrap(const char *text, s32 x, s32 y, s32 w, s32 step) {
    while (text != NULL && *text != 0 && sTpLines < TP_LINES) {
        s32 end = 0, fit = 0;
        u16 *line;
        while (text[end] != 0 && text[end] != '|') {
            s32 next = end;
            while (text[next] == ' ') {
                next++;
            }
            while (text[next] != 0 && text[next] != ' ' && text[next] != '|') {
                next++;
            }
            line = TpStr(text, next);
            sTpLines--; /* (measured only) */
            if (line == NULL || (fit > 0 && Font_GetWidth(line) > w)) {
                break;
            }
            fit = end = next;
        }
        if (fit == 0) { /* (one word longer than the width: as it is) */
            while (text[end] != 0 && text[end] != ' ' && text[end] != '|') {
                end++;
            }
            fit = end;
        }
        line = TpStr(text, fit);
        if (line != NULL && !sTpDry) {
            Font_PrintAt(x, y, line);
        }
        y += step;
        text += fit;
        while (*text == ' ') {
            text++;
        }
        if (*text == '|') {
            text++;
        }
    }
    return y;
}

/* ============================================================================================ the button viewer */
/* The clip's record of fighter 0 (the bt3_ttrec.c layout: the fight's button word, the stick merged into the
   directions, btl_input.h BTLB_*) shown as the pad buttons of the default controls, in the skill list's order: the
   direction first, then the shoulder buttons, then the face buttons. Each icon by the skill list's own tag names; the
   first name the font knows is used (BT3_TRACE_TRAINPAGE prints which). */
typedef struct TpIcon {
    u32 bit;
    u16 names[3][3]; /* candidates, each up to 2 letters */
    const char *text; /* when the font knows none of them */
} TpIcon;

static const TpIcon kTpIcons[] = {
    {BTLB_UP, {{0x2191, 0}, {0}, {0}}, "Up"},
    {BTLB_DOWN, {{0x2193, 0}, {0}, {0}}, "Down"},
    {BTLB_LEFT, {{0x2190, 0}, {0}, {0}}, "Left"},
    {BTLB_RIGHT, {{0x2192, 0}, {0}, {0}}, "Right"},
    {BTLB_LOCKON, {{0xFF2C, 0xFF11, 0}, {0}, {0}}, "L1"},
    {BTLB_CHARGE, {{0xFF2C, 0xFF12, 0}, {0}, {0}}, "L2"},
    {BTLB_ASCEND, {{0xFF32, 0xFF11, 0}, {0}, {0}}, "R1"},
    {BTLB_DESCEND, {{0xFF32, 0xFF12, 0}, {0}, {0}}, "R2"},
    {BTLB_RUSH, {{0x25A1, 0}, {0}, {0}}, "Square"},
    {BTLB_BLAST, {{0x25B3, 0}, {0}, {0}}, "Triangle"},
    {BTLB_GUARD, {{0x25CB, 0}, {0}, {0}}, "Circle"},
    {BTLB_DASH, {{0x00D7, 0}, {0xFF38, 0}, {0x2573, 0}}, "Cross"},
    {BTLB_R3, {{0xFF32, 0xFF13, 0}, {0}, {0}}, "R3"},
};
#define TP_ICONS ((s32)(sizeof(kTpIcons) / sizeof(kTpIcons[0])))
static s32 sTpIconPick[TP_ICONS] TP_HOST; /* which candidate (+1), -1 none; 0 = not looked up yet */
static const u16 kTpPlus[2] = {0xFF0B, 0};
static s32 sTpPlusOk TP_HOST;

static u32 TpMask(void) {
    u32 m = 0;
    s32 i;
    for (i = 0; i < TP_ICONS; i++) {
        m |= kTpIcons[i].bit;
    }
    return m;
}

static void TpIcons_Look(void) {
    s32 i, k;
    if (sTpIconPick[0] != 0) {
        return;
    }
    for (i = 0; i < TP_ICONS; i++) {
        sTpIconPick[i] = -1;
        for (k = 0; k < 3 && kTpIcons[i].names[k][0] != 0; k++) {
            if (FontIcon_PortIndex(kTpIcons[i].names[k]) >= 0) {
                sTpIconPick[i] = k + 1;
                break;
            }
        }
        if (TpTrace()) {
            printf("bt3: trainpage: icon %s: %s%c", kTpIcons[i].text, sTpIconPick[i] > 0 ? "found" : "NOT FOUND (its name in letters)", 10);
        }
    }
    sTpPlusOk = FontIcon_PortIndex(kTpPlus) >= 0;
}

/* One row: the buttons of `combo` as icon tags joined by "+" into a line buffer. */
static u16 *TpCombo(u32 combo) {
    u16 *d;
    s32 i, n = 0, first = 1, k;
    if (sTpLines >= TP_LINES) {
        return NULL;
    }
    d = sTpLine[sTpLines++];
    for (i = 0; i < TP_ICONS && n < TP_STR - 16; i++) {
        if (!(combo & kTpIcons[i].bit)) {
            continue;
        }
        if (!first) {
            if (sTpPlusOk) {
                static const u16 kTag[5] = {'<', 'P', 'A', 'D', '='};
                for (k = 0; k < 5; k++) d[n++] = kTag[k];
                d[n++] = kTpPlus[0];
                d[n++] = '>';
            } else {
                d[n++] = '+';
            }
        }
        first = 0;
        if (sTpIconPick[i] > 0) {
            const u16 *name = kTpIcons[i].names[sTpIconPick[i] - 1];
            static const u16 kTag[5] = {'<', 'P', 'A', 'D', '='};
            for (k = 0; k < 5; k++) d[n++] = kTag[k];
            for (k = 0; k < 2 && name[k] != 0; k++) d[n++] = name[k];
            d[n++] = '>';
        } else {
            const char *t = kTpIcons[i].text;
            for (k = 0; t[k] != 0 && n < TP_STR - 2; k++) d[n++] = (u8)t[k];
        }
    }
    d[n] = 0;
    return d;
}

/* (part 223, the user: "falta algún botón que te especifique 'X Try' o el icono de triángulo y 'Back'") The page's prompt:
   the game's Cross icon and "Try", the Triangle icon and "Back" (texts from the training menu's table), one line. */
extern const char *PortTrn_Text(const char *key);
static s32 TpPut(u16 *d, s32 n, s32 icon, const char *word) {
    static const u16 kTag[5] = {'<', 'P', 'A', 'D', '='};
    s32 k;
    if (sTpIconPick[icon] > 0) {
        const u16 *name = kTpIcons[icon].names[sTpIconPick[icon] - 1];
        for (k = 0; k < 5; k++) d[n++] = kTag[k];
        for (k = 0; k < 2 && name[k] != 0; k++) d[n++] = name[k];
        d[n++] = '>';
    } else {
        for (k = 0; kTpIcons[icon].text[k] != 0 && n < TP_STR - 40; k++) d[n++] = (u8)kTpIcons[icon].text[k];
    }
    d[n++] = ' ';
    if (n < TP_STR - 12) {
        n += PortTrn_Utf16(word, -1, d + n, TP_STR - 12 - n); /* (part 227: a translation's accents) */
    }
    return n;
}
static u16 *TpPrompts(void) {
    u16 *d;
    s32 n, k;
    if (sTpLines >= TP_LINES) {
        return NULL;
    }
    d = sTpLine[sTpLines++];
    n = TpPut(d, 0, 11, PortTrn_Text("page_try"));   /* (kTpIcons[11] = Cross) */
    for (k = 0; k < 4; k++) d[n++] = ' ';
    n = TpPut(d, n, 9, PortTrn_Text("page_back"));   /* (kTpIcons[9] = Triangle) */
    d[n] = 0;
    return d;
}

#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
/* (part 249) two buttons on one line: icon, word, a gap, icon, word (an empty first word: the two icons side by side) */
static u16 *TpPromptPair(s32 icon1, const char *word1, s32 icon2, const char *word2) {
    u16 *d;
    s32 n, k;
    if (sTpLines >= TP_LINES) {
        return NULL;
    }
    d = sTpLine[sTpLines++];
    n = TpPut(d, 0, icon1, word1);
    if (word1[0] != 0) {
        for (k = 0; k < 3; k++) d[n++] = ' ';
    }
    n = TpPut(d, n, icon2, word2);
    d[n] = 0;
    return d;
}

#endif
/* (part 247) one more of the page's buttons on its own line: the icon and its word */
static u16 *TpPromptOne(s32 icon, const char *word) {
    u16 *d;
    s32 n;
    if (sTpLines >= TP_LINES) {
        return NULL;
    }
    d = sTpLine[sTpLines++];
    n = TpPut(d, 0, icon, word);
    d[n] = 0;
    return d;
}

#define TP_ROWS 6
typedef struct TpRow { u32 combo; s32 from, len; } TpRow;

/* The rows of the loop so far (clip ticks loopStart .. t): each a run of the same buttons held; the last TP_ROWS
   kept, the newest first. Read from the clip, not from the fight: nothing here needs the past frames. */
static s32 TpRows(TpRow *out, s32 f, s32 loopStart, s32 t, s32 ticks, s32 *held) { /* (part 234: fighter f) */
    TpRow ring[TP_ROWS];
    s32 n = 0, k, i;
    u32 prev = 0, mask = TpMask();
    *held = 0;
    if (t >= ticks) {
        t = ticks - 1;
    }
    for (k = loopStart; k <= t; k++) {
        u32 b = 0;
        if (!Bt3Trainer_ClipInputAt(f, k, &b)) {
            break;
        }
        b &= mask;
        if (b != 0 && b == prev) {
            ring[(n - 1) % TP_ROWS].len++;
        } else if (b != 0) {
            ring[n % TP_ROWS].combo = b;
            ring[n % TP_ROWS].from = k;
            ring[n % TP_ROWS].len = 1;
            n++;
        }
        prev = b;
    }
    *held = prev != 0;
    for (i = 0; i < TP_ROWS && i < n; i++) {
        out[i] = ring[(n - 1 - i) % TP_ROWS];
    }
    return i;
}

/* ============================================================================================ the frame around the box */
/* A ring of the skill list's window (sheet entry kind + 1, drawn mirrored about its middle as BtlMenu_PutMirrored
   draws a whole window) around the box, its inside left out: the window box X0..X1, Y0..Y1 minus the box. */
static void TpRing(u64 **pkt, s32 X0, s32 Y0, s32 X1, s32 Y1, s32 bx0, s32 by0, s32 bx1, s32 by1, s32 kind) {
    s32 cx = (X0 + X1) / 2, cy = (Y0 + Y1) / 2, tex = kind + 1;
    u32 c = 0x80808080;
    /* top band, bottom band (left and right halves) */
    BtlMenu_PutSprite(pkt, X0, Y0, cx, by0, 0, 0, cx - X0, by0 - Y0, c, tex, tex);
    BtlMenu_PutSprite(pkt, X1, Y0, cx, by0, 0, 0, X1 - cx, by0 - Y0, c, tex, tex);
    BtlMenu_PutSprite(pkt, X0, Y1, cx, by1, 0, 0, cx - X0, Y1 - by1, c, tex, tex);
    BtlMenu_PutSprite(pkt, X1, Y1, cx, by1, 0, 0, X1 - cx, Y1 - by1, c, tex, tex);
    /* left band, right band (top and bottom halves) */
    BtlMenu_PutSprite(pkt, X0, by0, bx0, cy, 0, by0 - Y0, bx0 - X0, cy - Y0, c, tex, tex);
    BtlMenu_PutSprite(pkt, X0, by1, bx0, cy, 0, Y1 - by1, bx0 - X0, Y1 - cy, c, tex, tex);
    BtlMenu_PutSprite(pkt, X1, by0, bx1, cy, 0, by0 - Y0, X1 - bx1, cy - Y0, c, tex, tex);
    BtlMenu_PutSprite(pkt, X1, by1, bx1, cy, 0, Y1 - by1, X1 - bx1, Y1 - cy, c, tex, tex);
}

/* ============================================================================================ the page */
static s32 sTpLang TP_HOST = -1;
static s32 sTpShown TP_HOST;      /* (trace) the loop was shown once */
static unsigned sTpT0 TP_HOST;    /* (trace) the page's first frame */

static void TpPage_Draw(s32 bx, s32 by, s32 bw, s32 bh, s32 hidden) {
    const char *id = Bt3Trainer_PageTech(), *name = NULL, *say = NULL, *nm = NULL;
    s32 font, mode = 0, cycle = 0, tick = 0, loopStart = 0, ticks = 0, i, y, two = 0, split = 0, edit = 0, edSide = 0, edCur = 0;
    s32 m = 8;                                          /* the ring around the box */
    s32 px0 = 12, px1 = bx - m - 8, py0 = by - m, py1 = 436; /* the text window, left of the box */
    s32 vx0 = bx - m, vx1 = bx + bw + m, vy0 = by + bh + m + 8, vy1 = 436; /* the button window, under the box */
    u64 *pkt;

    if (sTpLang < 0) {
        char lang[16];
        lang[0] = 0;
        Port_SettingText("menu_lang", "", lang, sizeof(lang));
        sTpLang = lang[0] == 'e' && lang[1] == 's';
    }
    PortTrn_TechTexts(id, sTpLang, &name, &say, &nm);
    Bt3Trainer_ScenarioInfo(&mode, &cycle, &tick, &loopStart, &ticks);
    {   /* (part 234) does the clip's fighter 1 press anything in the loop? (two viewers) */
        s32 k;
        unsigned int b = 0;
        for (k = loopStart; k < ticks && !two; k++) {
            two = Bt3Trainer_ClipInputAt(1 - Bt3Trainer_Student(), k, &b) && (b & TpMask()) != 0; /* (part 235: the other fighter) */
        }
    }
    split = two && !Bt3Trainer_PageOnlyYou(); /* (part 247) the page's Square: only the student's buttons, one viewer */
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    Bt3Trainer_EditMask(TpMask(), BTLB_UP | BTLB_DOWN | BTLB_LEFT | BTLB_RIGHT); /* (part 249) the presses the list shows */
    edit = name != NULL && Bt3Trainer_EditState(&edSide, &edCur); /* (part 249) R1: the cleaning list in the viewer's place */
    if (edit) {
        split = 0;
    }
#endif
    if (!BtlMenu_PortLive()) {
        return;
    }
    sTpLines = 0;
    TpIcons_Look();
    BtlMenu_UploadTex();
    font = Font_GetCmdCount();
    BtlMenu_BeginDraw(&pkt);
    TpRing(&pkt, bx - m, by - m, bx + bw + m, by + bh + m, bx, by, bx + bw, by + bh, 1);
    if (px1 - px0 >= 96) {
        BtlMenu_DrawFrame(&pkt, px0, px1, py0, py1, 1);
        BtlMenu_DrawPageBar(&pkt, px0, px1, py0 + 8, py0 + 45, 0);
    }
    if (vy1 - vy0 >= 48) {
        if (split) { /* (part 234) two viewers */
            BtlMenu_DrawFrame(&pkt, vx0, vx1, vy0, (vy0 + vy1) / 2 - 4, 1);
            BtlMenu_DrawFrame(&pkt, vx0, vx1, (vy0 + vy1) / 2 + 4, vy1, 1);
        } else {
            BtlMenu_DrawFrame(&pkt, vx0, vx1, vy0, vy1, 1);
        }
    }
    BtlMenu_EndDraw(&pkt);
    /* the texts (the pause's colours: the page title, the list's white lines, the light blue detail line) */
    Font_PushStyle();
    Font_SetFlags(1);
    Font_SetAlign(0);
    Font_SetClip(0, 0, 0x1FF, 0x1BF);
    Font_SetShadowMode(2);
    if (px1 - px0 >= 96) {
        s32 w = px1 - px0 - 28;
        Font_SetScaleXY(0.85f, 0.85f);
        Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
        Font_SetShadowColorRGBA(0x56, 0x3D, 0x39, 0x80);
        if (name != NULL) {
            u16 *t = TpStr(name, TP_STR);
            if (t != NULL) {
                /* (part entren15) a long title (the owner's "Esquive de perseguidores con step") in smaller letters, so
                   it stays inside the title bar */
                static const f32 kTitle[5] = {0.85f, 0.78f, 0.72f, 0.66f, 0.6f};
                s32 k;
                for (k = 0; k < 4 && Font_GetWidth(t) > w; k++) {
                    Font_SetScaleXY(kTitle[k + 1], kTitle[k + 1]);
                }
                Font_PrintAt(px0 + 14, py0 + 14 + (k > 0 ? 2 : 0), t);
            }
        }
        {   /* (part entren15) the owner's techniques have texts of up to ~260 letters: the text and the "New mechanics"
               line take the first size whose lines all end above the window's buttons (the original 0.7 / 22 first) */
            static const f32 kScale[3] = {0.7f, 0.62f, 0.55f};
            static const s32 kStep[3] = {22, 19, 17};
            s32 bottom = py1 - (two ? 106 : 82) - 6, k, save, yy; /* (part entren15, round 3: the L1 + R1 line too) */
            for (k = 0; k < 2; k++) {
                Font_SetScaleXY(kScale[k], kScale[k]);
                save = sTpLines;
                sTpDry = 1;
                yy = TpWrap(say, px0 + 14, py0 + 60, w, kStep[k]);
                yy = TpWrap(nm, px0 + 14, yy + (k == 0 ? 12 : kStep[k] / 2), w, kStep[k]);
                sTpDry = 0;
                sTpLines = save;
                if (yy - kStep[k] + kStep[k] * 3 / 4 <= bottom) {
                    break;
                }
            }
            Font_SetScaleXY(kScale[k], kScale[k]);
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
            Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
            y = TpWrap(say, px0 + 14, py0 + 60, w, kStep[k]);
            Font_SetColorRGBA(0xAA, 0xD7, 0xFF, 0x80);
            Font_SetShadowColorRGBA(0x2B, 0x36, 0x40, 0x40);
            TpWrap(nm, px0 + 14, y + (k == 0 ? 12 : kStep[k] / 2), w, kStep[k]); /* (12: as before) */
        }
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
        if (!hidden && name != NULL && edit) { /* (part 249, the cleaning tool: BT3_TRAINER_CLEAN=1 only) its buttons */
            u16 *t;
            Font_SetScaleXY(0.7f, 0.7f);
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
            Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
            Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
            t = TpPromptPair(11, "Remove", 9, "Done");
            if (t != NULL) {
                Font_PrintAt(px0 + 14, py1 - 34, t);
            }
            t = TpPromptOne(8, "Undo all cleaning");
            if (t != NULL) {
                Font_PrintAt(px0 + 14, py1 - 58, t);
            }
            t = TpPromptPair(0, "", 1, "Choose");
            if (t != NULL) {
                Font_PrintAt(px0 + 14, py1 - 82, t);
            }
            if (two) {
                t = TpPromptPair(2, "", 3, "Other fighter");
                if (t != NULL) {
                    Font_PrintAt(px0 + 14, py1 - 106, t);
                }
            }
        }
#endif
        if (!hidden && name != NULL && !edit) { /* (part 234: not on a scenario launcher's page, which has no technique and no buttons) */ /* (part 223) the page's buttons, at the window's foot: Cross Try, Triangle Back */
            u16 *t = TpPrompts();
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
            if (Bt3Trainer_CleanTool()) { /* (part 249) the cleaning tool's launcher only: R1 opens its list */
                u16 *c = TpPromptOne(6, "Clean inputs"); /* (kTpIcons[6] = R1) */
                Font_SetScaleXY(0.7f, 0.7f);
                Font_SetColorRGBA(0xFF, 0xD8, 0x40, 0x80);
                Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
                Font_SetShadowColorRGBA(0x30, 0x24, 0x08, 0x40);
                if (c != NULL) {
                    Font_PrintAt(px0 + 14, py1 - (two ? 106 : 82), c);
                }
            }
#endif
            Font_SetScaleXY(0.7f, 0.7f);
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
            Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
            Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
            if (t != NULL) {
                Font_PrintAt(px0 + 14, py1 - 34, t);
            }
            if (two) { /* (part 247) Square: the opponent's buttons hidden / shown again (only when the clip has them) */
                t = TpPromptOne(8, PortTrn_Text(split ? "page_hide_opp" : "page_show_opp")); /* (kTpIcons[8] = Square) */
                if (t != NULL) {
                    Font_PrintAt(px0 + 14, py1 - 58, t);
                }
            }
            {   /* (part 248) Circle: the replay's speed in the box, "Replay speed 50%" */
                char word[96];
                const char *s = PortTrn_Text("page_speed");
                s32 n = 0, sp = Bt3Trainer_PageSpeed();
                for (; s != NULL && *s != 0 && n < 80; s++) {
                    word[n++] = *s;
                }
                word[n++] = ' ';
                if (sp >= 100) {
                    word[n++] = (char)('0' + sp / 100 % 10);
                }
                if (sp >= 10) {
                    word[n++] = (char)('0' + sp / 10 % 10);
                }
                word[n++] = (char)('0' + sp % 10);
                word[n++] = '%';
                word[n] = 0;
                t = TpPromptOne(10, word); /* (kTpIcons[10] = Circle) */
                if (t != NULL) {
                    Font_PrintAt(px0 + 14, py1 - (two ? 82 : 58), t);
                }
            }
            {   /* (part entren15, round 3) L1 + R1: the practice's quick restart (port/src/bt3_trainer.c PortTrainer_PadGate) */
                u16 *d = sTpLines < TP_LINES ? sTpLine[sTpLines++] : NULL;
                if (d != NULL) {
                    s32 n = TpPut(d, 0, 4, "+");              /* (kTpIcons[4] = L1) */
                    n = TpPut(d, n, 6, PortTrn_Text("page_restart")); /* (kTpIcons[6] = R1) */
                    d[n] = 0;
                    Font_PrintAt(px0 + 14, py1 - (two ? 106 : 82), d);
                }
            }
        }
    }
    Font_PopStyle();
    gFontIconPortScale = 0.8f; /* (the prompt's icons about the letters' size) */
    Font_Flush(font);
    gFontIconPortScale = 1.0f;
    /* the button viewer: the rows of fighter 0's buttons in the loop so far; (part 234) when the clip's fighter 1 also
       presses buttons in the loop (a clip recorded in two passes), two viewers one above the other, "Fighter 1" and
       "Fighter 2", each the newest rows of its fighter */
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    if (!hidden && vy1 - vy0 >= 48 && edit) {
        /* (part 249, the cleaning tool) every press of the loop of the chosen fighter, the oldest first, the cursor's in
           the pause list's yellow; Cross removes it from the clip */
        s32 rowH = 26, top = vy0 + 12, total = Bt3Trainer_EditRow(edSide, -1, NULL, NULL, NULL), fit, first, r;
        u16 *lab = TpStr(PortTrn_Text(edSide == 0 ? "viewer_you" : "viewer_opp"), TP_STR);
        font = Font_GetCmdCount();
        Font_PushStyle();
        Font_SetFlags(1);
        Font_SetAlign(0);
        Font_SetClip(0, 0, 0x1FF, 0x1BF);
        Font_SetShadowMode(2);
        Font_SetScaleXY(0.6f, 0.6f);
        Font_SetColorRGBA(0xAA, 0xD7, 0xFF, 0x80);
        Font_SetColor2RGBA(0xAA, 0xD7, 0xFF, 0x80);
        Font_SetShadowColorRGBA(0x2B, 0x36, 0x40, 0x40);
        if (lab != NULL) {
            Font_PrintAt(vx0 + 14, top, lab);
        }
        top += 22;
        fit = (vy1 - 4 - top) / rowH;
        first = edCur - fit + 1 > 0 ? edCur - fit + 1 : 0;
        Font_SetScaleXY(0.7f, 0.7f);
        if (total <= 0) {
            u16 *t = TpStr("No presses", TP_STR);
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x60);
            Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x60);
            if (t != NULL) {
                Font_PrintAt(vx0 + 14, top, t);
            }
        }
        for (r = 0; r < fit && first + r < total; r++) {
            unsigned combo = 0;
            s32 from = 0, len = 0, k = 0, d = 10000;
            char num[16];
            u16 *row, *t;
            if (!Bt3Trainer_EditRow(edSide, first + r, &combo, &from, &len)) {
                break;
            }
            if (first + r == edCur) {
                Font_SetColorRGBA(0xFF, 0xF7, 0x0F, 0x80);
                Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
                Font_SetShadowColorRGBA(0x1C, 0x20, 0x15, 0x40);
            } else {
                Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x70);
                Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x70);
                Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
            }
            row = TpCombo(combo);
            if (row != NULL) {
                Font_PrintAt(vx0 + 14, top + r * rowH, row);
            }
            from -= loopStart; /* (when in the loop, in frames from its start, then how long: "at 52  x 17") */
            for (; d > 0; d /= 10) {
                if (from >= d || d == 1 || k > 0) {
                    num[k++] = (char)('0' + from / d % 10);
                }
            }
            num[k++] = ' ';
            num[k++] = ' ';
            num[k++] = 'x';
            for (d = 1000; d > 0; d /= 10) {
                if (len >= d || d == 1 || num[k - 1] != 'x') {
                    num[k++] = (char)('0' + len / d % 10);
                }
            }
            num[k] = 0;
            t = TpStr(num, k);
            if (t != NULL) {
                Font_PrintAt(vx1 - 14 - Font_GetWidth(t), top + r * rowH, t);
            }
        }
        Font_PopStyle();
        gFontIconPortScale = 0.75f;
        Font_Flush(font);
        gFontIconPortScale = 1.0f;
    } else
#endif
    if (!hidden && vy1 - vy0 >= 48) {
        s32 v, nv = split ? 2 : 1, rowH = 26;
        font = Font_GetCmdCount();
        Font_PushStyle();
        Font_SetFlags(1);
        Font_SetAlign(0);
        Font_SetClip(0, 0, 0x1FF, 0x1BF);
        Font_SetShadowMode(2);
        for (v = 0; v < nv; v++) {
            TpRow rows[TP_ROWS];
            s32 wy0 = split ? (v == 0 ? vy0 : (vy0 + vy1) / 2 + 4) : vy0, wy1 = split ? (v == 0 ? (vy0 + vy1) / 2 - 4 : vy1) : vy1;
            s32 held = 0, n = TpRows(rows, v == 0 ? Bt3Trainer_Student() : 1 - Bt3Trainer_Student(), loopStart, tick, ticks, &held), top = wy0 + 12;
            if (two) { /* (its fighter's label, the page's light blue) */
                u16 *lab = TpStr(PortTrn_Text(v == 0 ? "viewer_you" : "viewer_opp") /* (part 235: the student first) */, TP_STR);
                Font_SetScaleXY(0.6f, 0.6f);
                Font_SetColorRGBA(0xAA, 0xD7, 0xFF, 0x80);
                Font_SetColor2RGBA(0xAA, 0xD7, 0xFF, 0x80);
                Font_SetShadowColorRGBA(0x2B, 0x36, 0x40, 0x40);
                if (lab != NULL) {
                    Font_PrintAt(vx0 + 14, top, lab);
                }
                top += 22;
            }
            Font_SetScaleXY(0.7f, 0.7f);
            for (i = 0; i < n && top + 2 + (i + 1) * rowH <= wy1; i++) {
                u16 *row = TpCombo(rows[i].combo);
                char num[12];
                s32 len = rows[i].len, k = 0, d = 1000;
                if (i == 0 && held) { /* (held now: the cursor's yellow, as the pause's list) */
                    Font_SetColorRGBA(0xFF, 0xF7, 0x0F, 0x80);
                    Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
                    Font_SetShadowColorRGBA(0x1C, 0x20, 0x15, 0x40);
                } else {
                    Font_SetColorRGBA(0xFF, 0xFF, 0xFF, i == 0 ? 0x80 : 0x60);
                    Font_SetColor2RGBA(0x80, 0x80, 0x80, i == 0 ? 0x80 : 0x60);
                    Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
                }
                if (row != NULL) {
                    Font_PrintAt(vx0 + 14, top + i * rowH, row);
                }
                if (len > 9999) {
                    len = 9999;
                }
                for (; d > 0; d /= 10) { /* (how many frames it was held: digits only, no words) */
                    if (len >= d || d == 1 || k > 0) {
                        num[k++] = (char)('0' + len / d % 10);
                    }
                }
                num[k] = 0;
                {
                    u16 *t = TpStr(num, k);
                    if (t != NULL) {
                        Font_PrintAt(vx1 - 14 - Font_GetWidth(t), top + i * rowH, t);
                    }
                }
            }
        }
        Font_PopStyle();
        gFontIconPortScale = 0.75f; /* (the icons about the letters' size) */
        Font_Flush(font);
        gFontIconPortScale = 1.0f;
    }
    if (TpTrace() && !hidden && !sTpShown) {
        if (id == NULL) {
            id = "(none)";
        }
        sTpShown = 1;
        printf("bt3: trainpage: the loop shows at clip tick %d (cycle %d), %u ms after the page's first frame; technique %s%c", (int)tick,
               (int)cycle, (Port_ViewUs() - sTpT0) / 1000u, id, 10);
    }
}

/* battle.c Battle_Loop: the frame while the page is on (Bt3Trainer_Box: a scenario in WATCH with its box). bx, by, bw,
   bh = the box in the 4:3 picture. */
void PortTrainPage_Frame(s32 split, s32 bx, s32 by, s32 bw, s32 bh) {
    f32 wf = Port_WideFactor(); /* (1 on a 4:3 picture; 4/3 at 16:9 in a fight) */
    f32 nar = wf > 1.0f ? 1.0f / wf : 1.0f;
    s32 nx0 = (s32)(256.0f + ((f32)bx - 256.0f) * nar + 0.5f), nx1 = (s32)(256.0f + ((f32)(bx + bw) - 256.0f) * nar + 0.5f);
    s32 hidden = Bt3Trainer_PageHidden();

    if (sTpT0 == 0) {
        sTpT0 = Port_ViewUs() | 1;
    }
    if (!sTpBgTried) {
        TpBg_Load();
    }
    /* the fight in the box (narrowed as the 2D pieces will be: the page is a 4:3 page in the middle) */
    BtlCam_PortBoxDraw(split, nx0, by, nx1 - nx0, bh);
    Port_GsMarker(0x13); /* (2D outside the HUD from here: narrowed about the middle, gs_draw.c) */
    if (sTpBg != NULL && hidden) {
        /* (the loop has not started: the painting behind the box too, no black; the renderer shows only the page's first
           such picture, gs_draw.c / bt3_trainer.c PortTrainer_HideFrame) */
        TpBg_Draw(wf > 1.0f ? wf : 1.0f, 0.0f, 448.0f, 0.0f, 448.0f);
    } else if (sTpBg != NULL) {
        TpBg_Draw(wf > 1.0f ? wf : 1.0f, (f32)nx0, (f32)by, (f32)nx1, (f32)(by + bh));
    } else {
        Gfx_AddDefaultEnv();
        BtlCam_PortBoxFill(0, 0, 512, by); /* (no painting: black, as part 219's provisional page; full width / full */
        BtlCam_PortBoxFill(0, by + bh, 512, 448); /* height pieces are never narrowed: the shown box's edges) */
        BtlCam_PortBoxFill(0, 0, nx0, 448);
        BtlCam_PortBoxFill(nx1, 0, 512, 448);
    }
    if (hidden && sTpBg == NULL) {
        Gfx_AddDefaultEnv();
        BtlCam_PortBoxFill(bx, by, bx + bw, by + bh); /* (the loop has not started: the box stays empty) */
    }
    TpPage_Draw(bx, by, bw, bh, hidden);
}

/* ============================================================================================ the practice (part 223) */
extern int Bt3Trainer_TryOk(int *age);
extern int Bt3Trainer_TryVerdict(int *kind, int *age);
extern int Bt3Trainer_TryCue(unsigned int *buttons, int *ticksTo);

#define TP_CUE_LEAD 30  /* the cue shows this many ticks (1 s) before the demo's press */
#define TP_CUE_LIT 4    /* and is lit from the press for this many ticks (the longest window, the melee vanish's 4) */
#define TP_OK_TICKS 60  /* "Success!" stays 2 s after the contact the OK was given at */

/* battle.c Battle_Loop, after the fight's own picture, while a menu technique's practice runs (Bt3Trainer_TryPause)
   and the pause menu is not up. Drawing only, in the game's font with its button icons:
   - (request 6) bottom left, the button(s) the demo presses (its first new press in the loop, read from the clip): shown
     TP_CUE_LEAD ticks before that tick in white growing brighter, then lit in the pause cursor's yellow, a bit bigger,
     from that tick for TP_CUE_LIT ticks; it marks the demo's timing (with the trainee where the demo's fighter stands,
     the blow lands there too);
   - (request 5) bottom right, after an OK of the validator in this cycle, "Success!" for TP_OK_TICKS ticks. */
void PortTrainPage_TryFrame(void) {
    unsigned int cue = 0;
    s32 to = 0, age = 0, kind = -1, font, showCue, ok, miss;
    showCue = Bt3Trainer_TryCue(&cue, &to) && to <= TP_CUE_LEAD && to > -TP_CUE_LIT;
    ok = Bt3Trainer_TryVerdict(&kind, &age) && age >= 0 && age < TP_OK_TICKS;
    /* (part 226) EARLY, and LOCKOUT (a press while an earlier one still locks the window: also too early), read
       "Too early"; LATE "Too late"; FREEZE (the trainee could not act) nothing */
    miss = ok && (kind == 1 || kind == 3) ? 1 : ok && kind == 2 ? 2 : 0;
    ok = ok && kind == 0;
    if (!showCue && !ok && !miss) {
        return;
    }
    sTpLines = 0;
    TpIcons_Look();
    Port_GsMarker(0x13); /* (2D outside the HUD: narrowed about the middle on a wide screen, as the page) */
    font = Font_GetCmdCount();
    Font_PushStyle();
    Font_SetFlags(1);
    Font_SetClip(0, 0, 0x1FF, 0x1BF);
    Font_SetShadowMode(2);
    if (showCue) {
        u16 *row = TpCombo(cue);
        s32 lit = to <= 0;
        Font_SetAlign(0);
        Font_SetScaleXY(lit ? 1.0f : 0.85f, lit ? 1.0f : 0.85f);
        if (lit) {
            Font_SetColorRGBA(0xFF, 0xF7, 0x0F, 0x80);
            Font_SetShadowColorRGBA(0x1C, 0x20, 0x15, 0x60);
        } else {
            s32 a = 0x30 + (TP_CUE_LEAD - to) * 0x40 / TP_CUE_LEAD;
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, a > 0x70 ? 0x70 : a);
            Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
        }
        Font_SetColor2RGBA(0x80, 0x80, 0x80, 0x80);
        if (row != NULL) {
            Font_PrintAt(28, lit ? 386 : 390, row);
        }
    }
    if (ok || miss) {
        /* (part 226, the user: "con la fuente del juego (la dejavu sans condensed)" / "cambiemos la fuente del success")
           "Success!" bottom right and "Too early" / "Too late" at the left above the cue: the game's text printer at the
           page texts' size, which the port draws with its Dialogue / UI font (fonts.tsv: DejaVu Sans Condensed), plain
           colours (no gradient); fading out over the last 10 ticks */
        u16 *t = TpStr(PortTrn_Text(ok ? "success" : miss == 1 ? "too_early" : "too_late"), TP_STR);
        s32 a = age > TP_OK_TICKS - 10 ? (TP_OK_TICKS - age) * 0x80 / 10 : 0x80;
        Font_SetAlign(0);
        Font_SetScaleXY(0.85f, 0.85f);
        if (ok) {
            Font_SetColorRGBA(0xFF, 0xF7, 0x0F, a); /* (the pause cursor's yellow) */
            Font_SetColor2RGBA(0xFF, 0xF7, 0x0F, a);
        } else {
            Font_SetColorRGBA(0xFF, 0xFF, 0xFF, a); /* (the page's white) */
            Font_SetColor2RGBA(0xFF, 0xFF, 0xFF, a);
        }
        Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, a / 2);
        if (t != NULL) {
            Font_PrintAt(ok ? 484 - Font_GetWidth(t) : 28, ok ? 388 : 356, t);
        }
    }
    Font_PopStyle();
    gFontIconPortScale = showCue && to <= 0 ? 1.15f : 1.0f;
    Font_Flush(font);
    gFontIconPortScale = 1.0f;
}

/* ============================================================================================ the recording mode (part 232) */
extern int Bt3Trainer_RecState(int *state, int *tick, const char **saved);
extern int Bt3Trainer_RecDrivesStudent(void); /* (part 235) */

/* battle.c Battle_Loop, after the fight's picture, while the fight records a clip (the recording launcher:
   BT3_TRAINER_MODE=rec with F8): a small window of the pause's skill list at the bottom left (part 236; was the top left), in the game's font, saying
   what F8 does now: "Recording / F8: mark where the loop starts", then "Loop start marked. F8: mark where it ends",
   then for 5 s "Clip saved. The technique's page plays it now." and the file's name (or "could not be saved"). The
   texts are the training menu's catalog lines (training/rec_*). Drawing only. */
void PortTrainPage_RecFrame(void) {
    s32 state = 0, tick = -1, font, x0 = 16, x1 = 300, y0 = 334, y1 = 424; /* (part 236: at the bottom left, clear of the game's own technique-name callout under the gauges) */
    const char *saved = NULL, *line;
    u64 *pkt;
    u16 *t;
    char status[200];
    s32 hasStatus, yText;
    extern int Bt3Trainer_RecStatus(char *out, int size); /* (part trainer15) controller 2, the fixed gauges */
    if (!Bt3Trainer_RecState(&state, &tick, &saved) || !BtlMenu_PortLive()) {
        return;
    }
    hasStatus = Bt3Trainer_RecStatus(status, sizeof status);
    y0 = hasStatus ? 286 : 316; /* (part trainer15: one more line of keys, and the status line) */
    sTpLines = 0;
    Port_GsMarker(0x13); /* (2D outside the HUD, as the page) */
    BtlMenu_UploadTex();
    BtlMenu_BeginDraw(&pkt);
    BtlMenu_DrawFrame(&pkt, x0, x1, y0, y1, 1);
    BtlMenu_EndDraw(&pkt);
    font = Font_GetCmdCount();
    Font_PushStyle();
    Font_SetFlags(1);
    Font_SetAlign(0);
    Font_SetClip(0, 0, 0x1FF, 0x1BF);
    Font_SetShadowMode(2);
    Font_SetScaleXY(0.75f, 0.75f);
    if (state == 0 && tick != 2) { /* (part 236: the positioning's title in a yellow: not recording yet) */
        Font_SetColorRGBA(0xFF, 0xD8, 0x40, 0x80);
        Font_SetColor2RGBA(0xFF, 0xD8, 0x40, 0x80);
        Font_SetShadowColorRGBA(0x30, 0x24, 0x08, 0x40);
    } else if (state <= 1) { /* (the title in a recording red, while recording) */
        Font_SetColorRGBA(0xFF, 0x50, 0x40, 0x80);
        Font_SetColor2RGBA(0xFF, 0x50, 0x40, 0x80);
        Font_SetShadowColorRGBA(0x30, 0x08, 0x08, 0x40);
    }
    if (state <= 1) {
        /* (part 236) state 0 of pass 1 is the positioning: who the pad drives now (F6 switches it) */
        extern int Bt3Trainer_RecPad2(void); /* (part trainer15) pass 1 with controller 2 on the opponent */
        t = TpStr(tick != 2 && Bt3Trainer_RecPad2() ? (state == 0 ? "Positioning: both controllers" : "Recording: both controllers")
                  : PortTrn_Text(state == 0 && tick != 2 ? (Bt3Trainer_RecDrivesStudent() ? "rec_pos_you" : "rec_pos_opp")
                                                        : Bt3Trainer_RecDrivesStudent() ? (tick == 2 ? "rec_you2" : "rec_you1") : (tick == 2 ? "rec_opp2" : "rec_opp1")), TP_STR);
        if (t != NULL) {
            Font_PrintAt(x0 + 14, y0 + 12, t);
        }
    }
    line = PortTrn_Text(state == 0 ? "rec_wait" : state == 1 ? (tick == 2 ? "rec_run2" : "rec_started") : state == 2 ? (tick == 1 ? "rec_saved1" : "rec_saved") : "rec_failed"); /* (part 234: tick = the pass) */
    Font_SetScaleXY(0.6f, 0.6f);
    Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
    Font_SetColor2RGBA(0xFF, 0xFF, 0xFF, 0x80);
    Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x40);
    yText = TpWrap(line, x0 + 14, state <= 1 ? y0 + 36 : y0 + 14, x1 - x0 - 28, 18);
    if (hasStatus) { /* (part trainer15) controller 2 for the opponent, the fixed gauges: under the keys' lines */
        Font_SetScaleXY(0.5f, 0.5f);
        Font_SetColorRGBA(0xFF, 0xD8, 0x40, 0x80);
        Font_SetColor2RGBA(0xFF, 0xD8, 0x40, 0x80);
        yText = TpWrap(status, x0 + 14, yText + 2, x1 - x0 - 28, 14);
        Font_SetScaleXY(0.6f, 0.6f);
    }
    if (state == 2 && saved != NULL) { /* the file's name (its folder: the launcher says it) */
        const char *base = saved, *p;
        for (p = saved; *p != 0; p++) {
            if (*p == '/' || *p == '\\') {
                base = p + 1;
            }
        }
        Font_SetColorRGBA(0xAA, 0xD7, 0xFF, 0x80);
        Font_SetColor2RGBA(0xAA, 0xD7, 0xFF, 0x80);
        t = TpStr(base, TP_STR);
        if (t != NULL) {
            Font_PrintAt(x0 + 14, hasStatus ? yText + 2 : y1 - 26, t); /* (part trainer15: under the status line) */
        }
    }
    Font_PopStyle();
    Font_Flush(font);
}
#endif

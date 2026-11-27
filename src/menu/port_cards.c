#include "common.h"
#include "sys/pad.h"
#include "menu/port_screen.h"
#include "menu/tbo_art.h"
#include "menu/tbo_card.h"

#ifdef PORT
/*
 * PC only (shop client, part G4): the shop's card pictures on a page (port/src/gs/tbo_card.c decodes and keeps them;
 * the renderer draws place TBO_CARD_BASE + n as the screens' other pictures). Ps_CardFit is what the real Shop /
 * Inventory screens (parts G1 / G2) draw a card with. PortCards_TestRun is a test screen of its own, only with
 * BT3_TEST_CARDS=<folder of PNGs> (port/src/gs/tbo_card.h): run before the game's boot, it changes nothing of the game
 * and is not part of its state (its variables are PORT_HOST).
 */
#include "../../port/src/port_host.h"

extern int PortCard_Size(int id);
extern int PortCards_TestLoad(void);
extern int PortCards_TestId(int i);
extern int PortCards_TestName(int i, char *out, int size);
extern int gPortOverlayOpen;

/* A card picture inside a box of the page (x0, y0)-(x1, y1), its own shape kept (a unit is 7:6 wide: PS_UNIT_X), centred
   in it. Nothing when the place is empty. */
void Ps_CardFit(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 alpha) {
    s32 wh = PortCard_Size(id);
    f32 iw, ih, bw = x1 - x0, bh = y1 - y0, w, h, cx, cy;

    if (wh == 0 || bw <= 0.0f || bh <= 0.0f) {
        return;
    }
    iw = (f32)((wh >> 16) & 0xFFFF);
    ih = (f32)(wh & 0xFFFF);
    h = bh;
    w = bh * iw / ih * PS_UNIT_X;
    if (w > bw) {
        h = h * bw / w;
        w = bw;
    }
    cx = (x0 + x1) * 0.5f;
    cy = (y0 + y1) * 0.5f;
    Ps_Sprite(id, cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, alpha);
}

static char sCardsTitle[] PORT_HOST = "Shop cards (BT3_TEST_CARDS)";
static char sCardsEmpty[] PORT_HOST = "No PNG in the folder";
static char sCardsBack[] PORT_HOST = "Continue";
static char sCardsName[48] PORT_HOST;

/* the shop's 4 x 2 grid of the mock-up, each card in a window of the kit, the chosen one in gold */
static void PortCards_Draw(s32 count, s32 cur, s32 frame) {
    s32 i;
    f32 left = 36.0f, top = 74.0f, cw = 110.0f, ch = 150.0f, gap = 0.0f;

    Ps_PageSet();
    Ps_SetShift(0.0f);
    Ps_Rect(Ps_Left(), 0.0f, 512.0f - Ps_Left(), 448.0f, Ps_Rgba(0, 0, 0, 0x80), Ps_Rgba(0, 0, 0, 0x80));
    Ps_SpriteScreen(TBO_BG, 0.0f, 0.0f, 512.0f, 448.0f, 0.0f, 0.0f, 1.0f, 1.0f, PS_PLAIN, 0x80);
    Ps_Align(1);
    Ps_Text(256.0f, 22.0f, sCardsTitle, 1.0f, 440.0f, 2);
    gap = (512.0f - 2.0f * left - 4.0f * cw) / 3.0f;
    if (count == 0) {
        Ps_Text(256.0f, 200.0f, sCardsEmpty, 1.0f, 440.0f, 4);
    }
    for (i = 0; i < count && i < 8; i++) {
        f32 x0 = left + (f32)(i % 4) * (cw + gap), y0 = top + (f32)(i / 4) * (ch + 22.0f);
        s32 id = PortCards_TestId(i);
        if (i == cur) {
            u32 glow = Ps_Rgba(0xFF, 0xC8, 0x40, 0x50 + (frame / 4 % 8) * 4);
            Ps_Rect(x0 - 4.0f, y0 - 4.0f, x0 + cw + 4.0f, y0 + ch + 4.0f, glow, glow);
        }
        Ps_Panel(TBO_KIT_WINDOW, x0, y0, x0 + cw, y0 + ch, 0x80);
        if (id >= 0) {
            Ps_CardFit(id, x0 + 7.0f, y0 + 7.0f, x0 + cw - 7.0f, y0 + ch - 28.0f, 0x80);
        }
        PortCards_TestName(i, sCardsName, sizeof(sCardsName));
        Ps_Text(x0 + cw * 0.5f, y0 + ch - 26.0f, sCardsName, 0.62f, cw - 10.0f, i == cur ? 1 : 0);
    }
    Ps_Align(0);
    Ps_PromptsClear();
    Ps_Prompt(0, sCardsBack);
    Ps_PromptsDraw();
}

/* BT3_TEST_CARDS (testing): the grid until Cross / Circle / Start; then the boot goes on as always. */
void PortCards_TestRun(void) {
    static s32 sCur PORT_HOST;
    static s32 sFrame PORT_HOST;
    s32 count = PortCards_TestLoad();
    s32 done = 0;

    if (count < 0) {
        return; /* (no BT3_TEST_CARDS: the usual boot) */
    }
    while (!done) {
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        if (!gPortOverlayOpen && count > 0) {
            if (gPad[0].gameRepeat & (PADG_RIGHT | PADG_RIGHT2)) {
                sCur = (sCur + 1) % count;
            } else if (gPad[0].gameRepeat & (PADG_LEFT | PADG_LEFT2)) {
                sCur = (sCur + count - 1) % count;
            } else if (gPad[0].gameRepeat & (PADG_DOWN | PADG_DOWN2 | PADG_UP | PADG_UP2)) {
                sCur = (sCur + 4) % 8 < count ? (sCur + 4) % 8 : sCur;
            }
        }
        if (!gPortOverlayOpen && (gPad[0].gamePressed & (PADG_CROSS | PADG_CIRCLE | PADG_START))) {
            done = 1;
        }
        PortCards_Draw(count, sCur, sFrame++);
        Gfx_EndFrame(1);
        Dma_Flush();
        File_Stub264D90();
    }
    Dma_ResetBuffers();
}
#endif

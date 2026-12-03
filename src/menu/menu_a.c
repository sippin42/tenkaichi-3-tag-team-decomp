#include "common.h"
#include "menu/menu_a.h"
#ifdef PORT
extern void Port_NetMenuOpen(void);
extern int Port_NetMenuListed(void);
extern int Port_NetSession(void);
extern void Port_NetLeave(void);
#endif
#include "sys/pad.h"
#include "sys/save.h"
#ifdef PORT
extern void Port_MenuPage(int screen); /* port/src/gs_marker.c: widescreen menus */
extern void Port_MenuFill(int on);
#include "../../port/src/port_host.h"
#endif

/* The screen's work (overlay .data, 0x3B0E80). */
MainMenu *gMainMenu = NULL;

/*
 * MainMenu: the main menu of the game (progress mode 4), 0x334C00..0x336A90. First object of the menu
 * overlay DBZP.BIN. A ring of up to 11 items, six plates visible, the cursor on rows 0..3; four guide
 * characters (Gohan, Videl, Trunks, Goten) of which one talks; the seven dragon balls of the save.
 */

#define MAINMENU_VOICE_BASE 0x86F9

/* The item under the cursor. */
#define MAINMENU_CUR(m) ((m)->items[((m)->top + (m)->cursor + 1) % (m)->itemCount])

#ifdef PORT
/*
 * PC only: "Tenkaichi Budokai Online" (item 11), listed after Dragon Net Battle (after Duel when that one is
 * hidden). Its label is written into the free fourth row of the second label sheet of each plate state (label 11,
 * the item's own number), put together from the letters of the other labels of the player's disc
 * (port/src/gs/menu_text.c, Port_MainItemLabel); without them (another edition of the game) from port_tbo_label.h. Its
 * icon is Dragon Net Battle's. Choosing it opens the port's screen mode (menu/port_screen.c) with the screens of
 * menu/port_tbo.c. It has no voiced line of the guides.
 */
#include "port_tbo_label.h"

#define MAINMENU_TBO 11
/* (part 120) "Tag Team", listed right after Duel: the duel menu as the Tag Team menu (src/menu/port_ttmenu.c). Its
   icon is Dragon Net Battle's too (shared with Tenkaichi Budokai Online: the user's choice); its label is in a third
   label sheet of each plate state, a copy of the second whose free row holds "Tag Team" (PortMainMenu_TtSheet). */
#define MAINMENU_TT 12
#define MM_ICON(item) ((item) == MAINMENU_TBO || (item) == MAINMENU_TT ? 4 : (item)) /* whose icon an item shows */
#define MM_LABEL_ROW(item) ((item) == MAINMENU_TT ? 3 : (item) % 8)  /* the label's row of its sheet */
#define MM_LABEL_TEX(item) ((item) == MAINMENU_TT ? 2 : (item) / 8)  /* and its sheet (the clip's texture) */
extern s32 gPortTtMenu; /* menu/port_ttmenu.c: the duel menu runs as the Tag Team menu */

/* A label sheet's pixels are stored the way the GS keeps 8-bit textures (in blocks): where pixel (x, y) is. */
static s32 PortMainMenu_PixelAt(s32 x, s32 y) {
    s32 block = (y & ~0xF) * 512 + (x & ~0xF) * 2;
    s32 swap = (((y + 2) >> 2) & 1) * 4;
    s32 line = (((y & ~3) >> 1) + (y & 1)) & 7;

    return block + line * 512 * 2 + ((x + swap) & 7) * 4 + ((y >> 1) & 1) + ((x >> 2) & 2);
}

/* Writes runs of palette indices into label row `row` of a sheet. */
static void PortMainMenu_WriteRuns(u8 *tex, s32 row, const PortLabelRun *run, s32 count) {
    u8 *px = *(u8 **)(tex + 0x38) + 0x60;
    s32 i;
    s32 k;

    for (i = 0; i < count; i++) {
        for (k = 0; k < run[i].len; k++) {
            px[PortMainMenu_PixelAt(run[i].x + k, row * 0x20 + run[i].y)] = run[i].v;
        }
    }
}

/* The label in the disc's lettering into row `row` of a sheet; 0 when it could not be made. */
static s32 PortMainMenu_WriteDisc(u8 *tex, s32 row, s32 lit) {
    extern s32 Port_MainItemLabel(s32 entry, s32 lit, s32 out);
    static u8 index[512 * 0x20];
    u8 *px = *(u8 **)(tex + 0x38) + 0x60;
    s32 x;
    s32 y;

    if (!Port_MainItemLabel((s32)(u32)tex, lit, (s32)(u32)index)) {
        return 0;
    }
    for (y = 0; y < 0x20; y++) {
        for (x = 0; x < 512; x++) {
            px[PortMainMenu_PixelAt(x, row * 0x20 + y)] = index[y * 512 + x];
        }
    }
    return 1;
}
#define MAINMENU_VOICED(item) ((item) < MAINMENU_TBO)

/* (part 120) the third label sheet of a plate state (texture slot 8 or 12): the two entries of the sheet and a copy
   of the second (its own pixels) whose free row 3 holds "Tag Team" in the disc's lettering; the clips show it as
   their texture 2 (the movie's textures are drawn by entry: tex + n * 0x40, FlashDraw_UploadTex). Without the
   letters (another edition) the row is left empty. */
static u8 *sPortTtSheet[2];

static s32 PortMainMenu_WriteDiscTt(u8 *tex, s32 row, s32 lit) {
    extern s32 Port_MainItemLabelTagTeam(s32 entry, s32 lit, s32 out);
    static u8 index[512 * 0x20];
    u8 *px = *(u8 **)(tex + 0x38) + 0x60;
    s32 x;
    s32 y;

    if (!Port_MainItemLabelTagTeam((s32)(u32)tex, lit, (s32)(u32)index)) {
        return 0;
    }
    for (y = 0; y < 0x20; y++) {
        for (x = 0; x < 512; x++) {
            px[PortMainMenu_PixelAt(x, row * 0x20 + y)] = index[y * 512 + x];
        }
    }
    return 1;
}

/* (part 120c) the message window's lines for "Tag Team": the other items' four are the guides' voiced lines (their
   subtitles, the game's text file: MsgWin_Draw of voiceLine); this item has no voice, so its four lines are written by
   the same text box (MsgWin_PortDrawString: the same window and letters), one after the other every 4 s while it is
   chosen. English; a translation of the menus' lines (translations/port/<language>.json) may give them in another
   language (Port_TrLine). (part 120d: three lines, each row inside the box's margin; the free-for-all line comes back
   with the free-for-all) */
#define PORT_TT_SAY 4
static const char *const kPortTtSay[PORT_TT_SAY] = {
    "Team up! Up to 3 vs 3, with friends\nor the computer at your side.", /* (part 161: 3 vs 3 since parts 139 / 140) */
    "Your teammate can revive you, and the\ntwo of you can fuse into one fighter!",
    "In Battle Settings, press Square\nto choose the Tag Team rules.",
    "Every fighter for themselves:\na free-for-all of four!", /* (part 125: back with the free-for-all) */
};
static s32 sPortTtSayFrames = -1; /* frames "Tag Team" has been chosen, -1: it is not */
static s32 sPortTtSaid;           /* the window shows a line of ours (the game's text is given back after) */

/* Draws the message window; non-zero when it was ours. */
static s32 PortMainMenu_TtSay(void) {
    extern void MsgWin_PortDrawString(u16 *str);
    extern void MsgWin_SetText(void *text);
    extern int Port_TrLine(const char *original, char *out, int size);
    /* (part 230) the lines in this PC's language: PORT_HOST, not the game's state (two players with other languages
       keep the same game state; the window's text pointer is one of these buffers whatever the language) */
    static u16 buf[PORT_TT_SAY][160] PORT_HOST;
    static s32 made PORT_HOST;
    s32 k;
    s32 i;
    s32 n;

    if (MAINMENU_CUR(gMainMenu) != MAINMENU_TT || !(gMainMenu->flags & MAINMENU_GREETED)) {
        sPortTtSayFrames = -1;
        if (sPortTtSaid) {
            sPortTtSaid = 0;
            MsgWin_SetText(gMainMenu->msgText);
        }
        return 0;
    }
    if (!made) { /* (once: each line its own buffer, the screen reader tells lines apart by where they are) */
        made = 1;
        for (k = 0; k < PORT_TT_SAY; k++) {
            char tr[320];
            const char *s = Port_TrLine(kPortTtSay[k], tr, sizeof(tr)) ? tr : kPortTtSay[k];
            buf[k][0] = 0xFEFF;
            for (i = 0, n = 1; s[i] != 0 && n < 158; i++) {
                u32 c = (u8)s[i];
                if (c >= 0xC0 && c < 0xE0 && s[i + 1] != 0) { /* (a translation's accents: UTF-8 to the box's 16 bits) */
                    c = ((c & 0x1F) << 6) | ((u8)s[i + 1] & 0x3F);
                    i++;
                }
                buf[k][n++] = (u16)c;
            }
            buf[k][n] = 0;
        }
    }
    sPortTtSayFrames++;
    MsgWin_PortDrawString(buf[(sPortTtSayFrames / 240) % PORT_TT_SAY]);
    sPortTtSaid = 1;
    return 1;
}

static void PortMainMenu_TtSheet(s32 k, s32 slot) {
    u8 *base = gMainMenu->tex[slot];
    u8 *second = base + 0x40;
    s32 size = *(s32 *)(second + 0x08);
    u8 *blk;
    u8 *pix;
    s32 x;
    s32 y;

    if (size <= 0) {
        return;
    }
    blk = Heap_Alloc(0x100 + size, 0x80, 0, 2);
    if (blk == NULL) {
        return;
    }
    memcpy(blk, base, 0x80);           /* entries 0 and 1, as they are */
    memcpy(blk + 0x80, second, 0x40);  /* entry 2: entry 1's, with pixels of its own */
    pix = blk + 0x100;
    memcpy(pix, *(u8 **)(second + 0x38), size);
    *(u8 **)(blk + 0x80 + 0x38) = pix;
    if (!PortMainMenu_WriteDiscTt(blk + 0x80, 3, slot == 12)) {
        u8 *px = pix + 0x60;
        u8 clear = px[PortMainMenu_PixelAt(0, 3 * 0x20)]; /* (the row's corner: the sheet's see-through colour) */
        for (y = 0; y < 0x20; y++) {
            for (x = 0; x < 512; x++) {
                px[PortMainMenu_PixelAt(x, 3 * 0x20 + y)] = clear;
            }
        }
    }
    sPortTtSheet[k] = blk;
    gMainMenu->tex[slot] = blk;
}

/* (part 157, the user's choice: ICON_RECON.md option B) "Tag Team"'s icon is the game's own 4-star dragon ball (the
   loose balls 1..7 of this screen, pack section 10 = tex[43], 256 x 128, cells of 64: ball n at ((n-1) % 4, (n-1) / 4)),
   still (no animation of its own). The icon atlas's texture file (pack section 7: entry 0 the still icons = tex[7], entry
   1 the animated ones = tex[11], entry 2 Shenron's) is copied with a fourth entry, the balls' entry as it is (its own
   palette and pixels): the "off" icon clip draws entry 3, the "play" clip (whose file starts at entry 1) its texture 2.
   The other items keep their icons; Tenkaichi Budokai Online keeps Dragon Net Battle's. Drawing only. */
static u8 *sPortTtIcon;
#define MM_TT_BALL_X 0xC0 /* ball 4: cell (3, 0) */
#define MM_TT_BALL_Y 0x00
static void PortMainMenu_TtIcon(void) {
    u8 *blk;

    if (gMainMenu->tex[7] == NULL || gMainMenu->tex[43] == NULL || gMainMenu->tex[11] != gMainMenu->tex[7] + 0x40) {
        return; /* (not the layout this was written for: the shared icon stays) */
    }
    blk = Heap_Alloc(0x100, 0x80, 0, 2);
    if (blk == NULL) {
        return;
    }
    memcpy(blk, gMainMenu->tex[7], 0xC0);      /* entries 0..2, as they are */
    memcpy(blk + 0xC0, gMainMenu->tex[43], 0x40); /* entry 3: the dragon balls' entry */
    sPortTtIcon = blk;
    gMainMenu->tex[7] = blk;
    gMainMenu->tex[11] = blk + 0x40;
}

/* The ball's rectangle for item `item` ("off" clip: the whole 64 x 64 cell; "play" clip, drawn 48 x 48: the cell's middle
   48 x 48, so the ball keeps its size); 0 when the item is not Tag Team or the icon could not be set up. */
static s32 PortMainMenu_TtIconUv(s32 item, s32 play, MFlashUv *uv) {
    if (item != MAINMENU_TT || sPortTtIcon == NULL) {
        return 0;
    }
    uv->x0 = MM_TT_BALL_X + (play ? 8 : 0);
    uv->y0 = MM_TT_BALL_Y + (play ? 8 : 0);
    uv->x1 = uv->x0 + (play ? 0x30 : 0x40);
    uv->y1 = uv->y0 + (play ? 0x30 : 0x40);
    return 1;
}
#else
#define MM_ICON(item) (item)
#define MM_LABEL_ROW(item) ((item) % 8)
#define MM_LABEL_TEX(item) ((item) / 8)
#define MAINMENU_VOICED(item) 1
#endif

/* Starts the idle loop of the seven dragon balls (all seven collected). */
void MainMenu_StartBallLoops(void) {
    MFlashRef ref;
    char name[64];
    s32 i;
    MFlash *flash = &gMainMenu->flash[0];

    for (i = 0; i < 7; i++) {
        sprintf(name, "mc_ch_a_db_%d", i + 1);
        Flash_FindLabel(flash, NULL, name, &ref);
        Flash_ClipGotoLabel(flash, &ref, "fl_loop");
    }
}

#define MM_RES(n) \
    res = (MTexRes *)MPACK_AT(gMainMenu->res, n); \
    Res_RelocateOffsets(&res, res, res)

/* Loads and unpacks the screen (section `section` of archive 1), builds the item list and the windows. */
void MainMenu_Init(s32 section) {
    MTexRes *res = NULL;
    s32 i;

    if (gMenuArc1 == NULL) {
        gMenuArc1 = File_LoadSync(gProgress->baseFile + 1, NULL, 0);
    }
#ifdef PORT
    gMainMenu = Heap_Alloc(sizeof(MainMenu), 0x20, 0, 2); /* (its item list is longer on the PC: MAINMENU_ITEM_MAX) */
    memset(gMainMenu, 0, sizeof(MainMenu));
#else
    gMainMenu = Heap_Alloc(0x188, 0x20, 0, 2);
    memset(gMainMenu, 0, 0x188);
#endif
    gMainMenu->pack = (u32 *)MPACK_AT(gMenuArc1, section);
    gMainMenu->res = Sprite_Unpack(gMainMenu->pack, NULL, NULL);
    MM_RES(1);
    gMainMenu->bg = res;
    MM_RES(2);
    gMainMenu->tex[0] = MTEX(res, 0);
    gMainMenu->tex[1] = MTEX(res, 1);
    MM_RES(3);
    gMainMenu->tex[5] = MTEX(res, 0);
    gMainMenu->tex[4] = MTEX(res, 1);
    MM_RES(4);
    gMainMenu->tex[2] = MTEX(res, 0);
    gMainMenu->tex[3] = MTEX(res, 1);
    MM_RES(5);
    gMainMenu->tex[8] = MTEX(res, 0);
    MM_RES(6);
    gMainMenu->tex[12] = MTEX(res, 0);
    MM_RES(7);
    gMainMenu->tex[7] = MTEX(res, 0);
    gMainMenu->tex[11] = MTEX(res, 1);
    MM_RES(8);
    gMainMenu->tex[6] = MTEX(res, 0);
    gMainMenu->tex[10] = MTEX(res, 1);
    gMainMenu->tex[9] = MTEX(res, 2);
    MM_RES(9);
    gMainMenu->tex[41] = MTEX(res, 0);
    MM_RES(10);
    gMainMenu->tex[43] = MTEX(res, 0);
    MM_RES(11);
    gMainMenu->tex[42] = MTEX(res, 0);
    MM_RES(12);
    gMainMenu->tex[44] = MTEX(res, 0);
    gMainMenu->tex[45] = MTEX(res, 1);
    gMainMenu->tex[46] = MTEX(res, 2);
    gMainMenu->tex[47] = MTEX(res, 3);
    gMainMenu->tex[48] = MTEX(res, 4);
    gMainMenu->tex[49] = MTEX(res, 5);
    MM_RES(13);
    gMainMenu->tex[22] = MTEX(res, 0);
    MM_RES(26);
    gMainMenu->tex[27] = MTEX(res, 0);
    gMainMenu->tex[28] = MTEX(res, 1);
    gMainMenu->tex[29] = MTEX(res, 2);
    MM_RES(15);
    gMainMenu->tex[30] = MTEX(res, 0);
    gMainMenu->tex[13] = MTEX(res, 1);
    gMainMenu->tex[14] = MTEX(res, 2);
    gMainMenu->tex[15] = MTEX(res, 3);
    MM_RES(14);
    gMainMenu->tex[31] = MTEX(res, 0);
    gMainMenu->tex[32] = MTEX(res, 1);
    gMainMenu->tex[33] = MTEX(res, 2);
    MM_RES(24);
    gMainMenu->tex[38] = MTEX(res, 0);
    gMainMenu->tex[39] = MTEX(res, 1);
    gMainMenu->tex[40] = MTEX(res, 2);
    MM_RES(25);
    gMainMenu->tex[19] = MTEX(res, 0);
    gMainMenu->tex[20] = MTEX(res, 1);
    gMainMenu->tex[21] = MTEX(res, 2);
    gMainMenu->tex[16] = MTEX(res, 3);
    gMainMenu->tex[17] = MTEX(res, 4);
    gMainMenu->tex[18] = MTEX(res, 5);
    MM_RES(16);
    gMainMenu->tex[23] = MTEX(res, 0);
    gMainMenu->tex[24] = MTEX(res, 2);
    MM_RES(17);
    gMainMenu->tex[25] = MTEX(res, 0);
    gMainMenu->tex[26] = MTEX(res, 2);
    MM_RES(18);
    gMainMenu->tex[35] = MTEX(res, 0);
    gMainMenu->tex[34] = MTEX(res, 2);
    MM_RES(19);
    gMainMenu->tex[37] = MTEX(res, 0);
    gMainMenu->tex[36] = MTEX(res, 2);
    Flash_Create(&gMainMenu->flash[0], MPACK_AT(gMainMenu->res, 20), gMainMenu->tex);
    Flash_Play(&gMainMenu->flash[0], 1);
    MM_RES(23);
    IconWin_Init(MPACK_AT(gMainMenu->res, 22), res);
    IconWin_Open();
    gMainMenu->msgText = MPACK_AT(gMainMenu->res, 28);
    gMainMenu->subtitles = MPACK_AT(gMainMenu->res, 27);
    MsgWin_Init(MPACK_AT(gMainMenu->res, 21), gMainMenu->msgText, 1, 0);
    MsgWin_Open();

    for (i = 0; i < MAINMENU_ITEM_MAX; i++) {
#ifdef PORT
        /* Item 4, "Dragon Net Battle", is the one entry the PS2 game never lists: it has its plate, label, icon and
           the guides' voiced lines on the disc, and no mode behind it (the Wii version's online mode). The port
           lists it only when the player asks for it (F1 > Online > Advanced: Port_NetMenuListed, port/src/headless.c):
           Tenkaichi Budokai Online, listed after Duel then, is the way into online play. BT3_MENU_ITEM4=1 lists it
           whatever the setting (tests: the pad recordings made while it was always listed count on that menu). */
        if (i == 4 && !Port_NetMenuListed()) {
            continue;
        }
        if (i == MAINMENU_TBO || i == MAINMENU_TT) { /* (listed after Dragon Net Battle / Duel, below: not again at the end) */
            continue;
        }
#else
        if (i == 4) {
            continue;
        }
#endif
        if (i == 10 && (gSaveData->unlockFlags & 0x7F) != 0x7F) {
            continue;
        }
        gMainMenu->items[gMainMenu->itemCount++] = i;
#ifdef PORT
        if (i == 3) { /* (part 120) "Tag Team" right after Duel */
            gMainMenu->items[gMainMenu->itemCount++] = MAINMENU_TT;
        }
        if (i == (Port_NetMenuListed() ? 4 : 3)) {
            gMainMenu->items[gMainMenu->itemCount++] = MAINMENU_TBO;
        }
#endif
    }
#ifdef PORT
    /* the second sheet of each state (slot 8 not chosen, 12 chosen) is the entry behind the first */
    if (!PortMainMenu_WriteDisc(gMainMenu->tex[8] + 0x40, 3, 0) || !PortMainMenu_WriteDisc(gMainMenu->tex[12] + 0x40, 3, 1)) {
        PortMainMenu_WriteRuns(gMainMenu->tex[8] + 0x40, 3, sPortTboOff, sizeof(sPortTboOff) / sizeof(sPortTboOff[0]));
        PortMainMenu_WriteRuns(gMainMenu->tex[12] + 0x40, 3, sPortTboOn, sizeof(sPortTboOn) / sizeof(sPortTboOn[0]));
    }
    PortMainMenu_TtSheet(0, 8); /* (part 120) after the second sheets have the online item's label */
    PortMainMenu_TtSheet(1, 12);
    PortMainMenu_TtIcon(); /* (part 157: the 4-star dragon ball as Tag Team's icon) */
    gPortTtMenu = 0;
    {
        extern void PortTt_MainMenuInit(void); /* (part 121: the duel's choice back, no Tag Team fight pending) */
        PortTt_MainMenuInit();
    }
    {
        extern int gPortPadPlayOpen; /* (testing: plat_stub.c, BT3_PAD_PLAY_MENU) */
        gPortPadPlayOpen = 1;
    }
    {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("BT3_TRACE_TTMENU") != NULL) { /* (testing) the ring, in list order */
            printf("bt3: ttmenu: main menu items:");
            for (i = 0; i < gMainMenu->itemCount; i++) {
                printf(" %d", (int)gMainMenu->items[i]);
            }
            printf(" (Tag Team sheets %d %d)%c", sPortTtSheet[0] != NULL, sPortTtSheet[1] != NULL, 10);
        }
    }
#endif
    gMainMenu->top = gMainMenu->itemCount - 1;
    for (i = 0; i < gMainMenu->itemCount; i++) {
        if (gMainMenu->items[i] == gProgress->mainMenuItem) {
            gMainMenu->top = i - 1;
            if (gMainMenu->top < 0) {
                gMainMenu->top += gMainMenu->itemCount;
            }
            break;
        }
    }
    gMainMenu->voiceLine = -1;
    for (i = 0; i < 4; i++) {
        gMainMenu->blink[i] = Rand_Range(0x20);
    }
}

/* Frees the screen.
   The movies of a screen are an array (MainMenu_PlateGoto takes the index) of ONE, and Term / Update / Draw
   walk it with a loop. The loop compiles away, but it is what makes the original load the work pointer for the
   Flash call separately (`lw a0,%lo(gMainMenu)(s0)`) instead of sharing the address register with the code
   after it: without the loop the function does not match. */
void MainMenu_Term(void) {
    s32 i;

#ifdef PORT
    if (sPortTtIcon != NULL) { /* (part 157) */
        Heap_Free(sPortTtIcon);
        sPortTtIcon = NULL;
    }
    for (i = 0; i < 2; i++) { /* (part 120) the Tag Team label sheets */
        if (sPortTtSheet[i] != NULL) {
            Heap_Free(sPortTtSheet[i]);
            sPortTtSheet[i] = NULL;
        }
    }
#endif
    MsgWin_Term();
    IconWin_Term();
    for (i = 0; i < MAINMENU_FLASH_NUM; i++) {
        Flash_Destroy(&gMainMenu->flash[i]);
    }
    if (gMainMenu->res != NULL) {
        Heap_Free(gMainMenu->res);
        gMainMenu->res = NULL;
    }
    if (gMainMenu != NULL) {
        Heap_Free(gMainMenu);
        gMainMenu = NULL;
    }
}

/* Draws the background, sets up every clip of the movie for this frame and draws it and the two windows. */
void MainMenu_Draw(void) {
    MFlashRef ref;
    MFlashUv uv;
    char name[64];
    MFlashRef eye;
    MFlashRef mouth;
    s32 i;
    s32 item;
    MFlash *flash;

#ifdef PORT
    Port_MenuPage(2); /* widescreen menus: this screen's page (PORT_MENU_SCREEN in port/src/gs_marker.c), its backdrop filling the width */
    Port_MenuFill(1);
    Sprite_DrawPicture(gMainMenu->bg, 0, 0, 0x80);
    Port_MenuFill(0);
#else
    Sprite_DrawPicture(gMainMenu->bg, 0, 0, 0x80);
#endif
    flash = &gMainMenu->flash[0];
    for (i = 0; i < 4; i++) {
        switch (i) {
        case 0:
            Flash_FindLabel(flash, NULL, "mc_guide_gohan_eye", &eye);
            Flash_FindLabel(flash, NULL, "mc_guide_gohan_mouth", &mouth);
            break;
        case 1:
            Flash_FindLabel(flash, NULL, "mc_guide_bidel_eye", &eye);
            Flash_FindLabel(flash, NULL, "mc_guide_bidel_mouth", &mouth);
            break;
        case 3:
            Flash_FindLabel(flash, NULL, "mc_guide_torankusu_eye", &eye);
            Flash_FindLabel(flash, NULL, "mc_guide_torankusu_mouth", &mouth);
            break;
        case 2:
            Flash_FindLabel(flash, NULL, "mc_guide_goten_eye", &eye);
            Flash_FindLabel(flash, NULL, "mc_guide_goten_mouth", &mouth);
            break;
        }
        FlashAnim_Blink(flash, &eye, &gMainMenu->blink[i], 0);
        if (gMainMenu->guide == i) {
            FlashAnim_Talk(flash, &mouth, &gMainMenu->talk[i], 0);
        } else {
            FlashAnim_ShowNext2(flash, &mouth, 0);
        }
    }

    {
        /* columns of each item's animated icon sheet */
        s32 cols[MAINMENU_ITEM_MAX] = { 4, 4, 4, 5, 5, 5, 5, 4, 5, 5, 4 };

        for (i = 0; i < 6; i++) {
            item = gMainMenu->items[(gMainMenu->top + i) % gMainMenu->itemCount];
            uv.x0 = 0;
            uv.x1 = 0x200;
            uv.y0 = MM_LABEL_ROW(item) * 0x20;
            uv.y1 = uv.y0 + 0x20;
            sprintf(name, "mc_menu_plate_%d", i + 1);
            Flash_FindLabel(flash, name, "mc_menu_text_off", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, MM_LABEL_TEX(item));
            Flash_FindLabel(flash, name, "mc_menu_text_on", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, MM_LABEL_TEX(item));
            uv.x0 = (MM_ICON(item) % 4) * 0x40;
            uv.y0 = (MM_ICON(item) / 4) * 0x40;
            uv.x1 = uv.x0 + 0x40;
            uv.y1 = uv.y0 + 0x40;
            Flash_FindLabel(flash, name, "mc_icon_off", &ref);
#ifdef PORT
            if (PortMainMenu_TtIconUv(item, 0, &uv)) { /* (part 157) */
                Flash_ClipSetTex(flash, &ref, 3);
            } else if (sPortTtIcon != NULL) {
                Flash_ClipSetTex(flash, &ref, 0);
            }
#endif
            Flash_ClipSetUv(flash, &ref, &uv);
            uv.x0 = 0;
            uv.y0 = (MM_ICON(item) % 10) * 0x30;
            uv.x1 = 0x30;
            uv.y1 = uv.y0 + 0x30;
            Flash_FindLabel(flash, name, "mc_icon_play", &ref);
#ifdef PORT
            if (PortMainMenu_TtIconUv(item, 1, &uv)) { /* (part 157: still: no animation of its own) */
                Flash_ClipSetUv(flash, &ref, &uv);
                Flash_ClipSetTex(flash, &ref, 2);
                continue;
            }
#endif
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, MM_ICON(item) / 10);
            if (item == MAINMENU_CUR(gMainMenu)) {
                FlashAnim_Sheet(flash, &ref, &gMainMenu->iconTimer, &gMainMenu->iconFrame, &uv,
                                cols[MM_ICON(MAINMENU_CUR(gMainMenu))], 1, MM_ICON(MAINMENU_CUR(gMainMenu)) == 3 ? 3 : 6);
            }
        }
    }

    {
        item = gMainMenu->items[gMainMenu->extra];
        uv.x1 = 0x200;
        uv.x0 = 0;
        uv.y0 = MM_LABEL_ROW(item) * 0x20;
        uv.y1 = uv.y0 + 0x20;
        Flash_FindLabel(flash, "mc_menu_plate_7", "mc_menu_text_off", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_ClipSetTex(flash, &ref, MM_LABEL_TEX(item));
        Flash_FindLabel(flash, "mc_menu_plate_7", "mc_menu_text_on", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_ClipSetTex(flash, &ref, MM_LABEL_TEX(item));
        uv.x0 = (MM_ICON(item) % 4) * 0x40;
        uv.y0 = (MM_ICON(item) / 4) * 0x40;
        uv.x1 = uv.x0 + 0x40;
        uv.y1 = uv.y0 + 0x40;
        Flash_FindLabel(flash, "mc_menu_plate_7", "mc_icon_off", &ref);
#ifdef PORT
        if (PortMainMenu_TtIconUv(item, 0, &uv)) { /* (part 157) */
            Flash_ClipSetTex(flash, &ref, 3);
        } else if (sPortTtIcon != NULL) {
            Flash_ClipSetTex(flash, &ref, 0);
        }
#endif
        Flash_ClipSetUv(flash, &ref, &uv);
        uv.x0 = 0;
        uv.y0 = (MM_ICON(item) % 10) * 0x30;
        uv.x1 = 0x30;
        uv.y1 = uv.y0 + 0x30;
        Flash_FindLabel(flash, "mc_menu_plate_7", "mc_icon_play", &ref);
#ifdef PORT
        if (PortMainMenu_TtIconUv(item, 1, &uv)) { /* (part 157) */
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, 2);
        } else
#endif
        {
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_ClipSetTex(flash, &ref, MM_ICON(item) / 10);
        }
    }

    for (i = 0; i < 2; i++) {
        uv.x0 = i * 0x20;
        uv.y0 = 0x20;
        uv.x1 = uv.x0 + 0x20;
        uv.y1 = 0x40;
        Flash_FindLabel(flash, NULL, i ? "mc_menu_yajirusi_down" : "mc_menu_yajirusi_up", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
    }

    for (i = 0; i < 7; i++) {
        sprintf(name, "mc_ch_a_db_%d", i + 1);
        if (gSaveData->unlockFlags & (s32)(1U << i)) {
            Flash_FindLabel(flash, NULL, name, &ref);
            Flash_ClipSetFlags(flash, &ref, 2, 1);
            uv.x0 = (i % 4) * 0x40;
            uv.y0 = (i / 4) * 0x40;
            uv.x1 = uv.x0 + 0x40;
            uv.y1 = uv.y0 + 0x40;
            Flash_FindLabel(flash, name, "mc_dragonball", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
        } else {
            Flash_FindLabel(flash, NULL, name, &ref);
            Flash_ClipSetFlags(flash, &ref, 2, 0);
        }
    }

    for (i = 0; i < 2; i++) {
        uv.y0 = 0;
        uv.y1 = 0x100;
        uv.x0 = 0;
        uv.x1 = 0x200;
        Flash_FindLabel(flash, NULL, i ? "mc_bg_cloud" : "mc_bg_cloud_a", &ref);
        FlashAnim_Scroll(flash, &ref, &uv, &gMainMenu->cloud[i], NULL, i ? -0.18962963f : -0.35555556f, 0.0f);
    }

    for (i = 0; i < MAINMENU_FLASH_NUM; i++) {
        Flash_Draw(&gMainMenu->flash[i]);
    }
    IconWin_Draw();
#ifdef PORT
    if (!PortMainMenu_TtSay()) { /* (part 120c) "Tag Team"'s lines */
        MsgWin_Draw(0, 0, gMainMenu->voiceLine);
    }
    {   /* (part reportes13, as the private menu of part 297) Square's hint: "Visit us", the Tag Team's site */
        extern void PortOnline_MainMenuHint(void); /* menu/online_menu.c */
        PortOnline_MainMenuHint();
    }
    Port_MenuPage(0);
#else
    MsgWin_Draw(0, 0, gMainMenu->voiceLine);
#endif
}

/* Sends the plate under the cursor of movie `idx` to a label. */
void MainMenu_PlateGoto(s32 idx, char *label) {
    MFlashRef ref;
    char name[64];
    MFlash *flash = &gMainMenu->flash[idx];

    sprintf(name, "mc_menu_plate_%d", gMainMenu->cursor + 2);
    Flash_FindLabel(flash, NULL, name, &ref);
    Flash_ClipGotoLabel(flash, &ref, label);
}

/* Per frame: when the guide's greeting has ended, lets a random guide read out the current item; steps the movie. */
void MainMenu_Update(void) {
    s32 i;

    if (gMainMenu->flags & MAINMENU_GREETED) {
        if (gMainMenu->voiceLine == gMainMenu->guide + 0xC || gMainMenu->voiceLine == gMainMenu->guide + 0x3C) {
            if (Voice_GetStat(0) == 5) {
                gMainMenu->guide = Rand_Range(4);
                if (MAINMENU_VOICED(MAINMENU_CUR(gMainMenu))) {
                    gMainMenu->voiceLine = MAINMENU_CUR(gMainMenu) * 4 + gMainMenu->guide + 0x10;
                    Voice_PlayWithSubtitle(gMainMenu->subtitles, MAINMENU_VOICE_BASE, gMainMenu->voiceLine);
                } else {
                    gMainMenu->voiceLine = -1;
                }
            }
        }
    }
    for (i = 0; i < MAINMENU_FLASH_NUM; i++) {
        Flash_Advance(&gMainMenu->flash[i]);
    }
}

/* What a choice does: marks the screen as leaving, sets the next mode and plays the movie out. */
#define MAINMENU_CHOOSE(next) \
    gMainMenu->flags |= MAINMENU_CHOSEN; \
    gMainMenu->flags |= MAINMENU_LEAVING; \
    gMainMenu->timer = 15; \
    gProgress->mode = (next); \
    Flash_GotoLabel(&gMainMenu->flash[0], "fl_out", 1)

/* Counts the choices made on the main menu in the save, 0..23. */
#define MAINMENU_COUNT() \
    gSaveData->unkA0C++; \
    if (gSaveData->unkA0C >= 24) { \
        gSaveData->unkA0C = 0; \
    }

/* Pad 0: up / down move the cursor (the ring scrolls at the ends), confirm enters a mode, cancel leaves. */
void MainMenu_Input(s32 *result) {
    if (!(gMainMenu->flash[0].flags & MFLASH_PAD)) {
        return;
    }
#ifdef PORT
    {   /* In a lobby (joined from the Dragon Net Battle window, or back here after its match): its screen, in
           Tenkaichi Budokai Online (menu/port_tbo.c; port/src/gs/net_lobby.c) */
        extern int Port_LobbyWantsScreen(void);

        if (!(gMainMenu->flags & MAINMENU_LEAVING) && Port_LobbyWantsScreen()) {
            gPortScreen = PORT_SCREEN_TBO;
            MAINMENU_CHOOSE(MPROG_MODE_PORT_SCREEN);
            return;
        }
    }
#endif
    if (!(gMainMenu->flags & MAINMENU_STARTED)) {
#ifdef PORT
        {   /* (part 297, testing, as the mock's part 272m) BT3_P297_MAINTOP=<row>: the list scrolled to that row first, for
               pictures of the items further down (the online item) */
            extern int Port_ViewEnv(const char *name, int def);
            s32 top = Port_ViewEnv("BT3_P297_MAINTOP", -1);
            if (top >= 0 && top < gMainMenu->itemCount) {
                gMainMenu->top = top;
                gMainMenu->extra = (top + 6) % gMainMenu->itemCount;
            }
        }
#endif
        MainMenu_PlateGoto(0, "fl_on_start");
        if ((gSaveData->unlockFlags & 0x7F) == 0x7F) {
            MainMenu_StartBallLoops();
        }
        gMainMenu->flags |= MAINMENU_STARTED;
    }
#ifdef PORT
    {   /* (part reportes13, as the private menu of part 297; the owner 2026-11-26) Square: the Tag Team's site
           (btleague.org/tagteam) in the system's browser; the main menu does nothing else with Square (gs/net_login.c builds
           the address and opens it on its own thread; the hint: PortOnline_MainMenuHint). Never in an online session. */
        extern int Port_Login_OpenSite(void);
        extern int Port_NetSession(void);

        if ((gPad[0].gamePressed & PADG_SQUARE) && !(gMainMenu->flags & MAINMENU_LEAVING) && !Port_NetSession()) {
            Snd_PlaySe(1, Port_Login_OpenSite() ? 1 : 7);
            return;
        }
    }
#endif
    if (gPad[0].gameRepeat & 8) {
        MainMenu_PlateGoto(0, "fl_off_start");
        gMainMenu->iconTimer = 0;
        gMainMenu->iconFrame = 0;
        gMainMenu->cursor--;
        if (gMainMenu->cursor < 0) {
            gMainMenu->cursor = 0;
            Flash_GotoLabel(&gMainMenu->flash[0], "fl_menu_down", 1);
            gMainMenu->top--;
            if (gMainMenu->top < 0) {
                gMainMenu->top += gMainMenu->itemCount;
            }
            gMainMenu->extra = (gMainMenu->top + 6) % gMainMenu->itemCount;
        }
        goto moved;
    } else if (gPad[0].gameRepeat & 4) {
        MainMenu_PlateGoto(0, "fl_off_start");
        gMainMenu->iconTimer = 0;
        gMainMenu->iconFrame = 0;
        gMainMenu->cursor++;
        if (gMainMenu->cursor >= MAINMENU_ROWS) {
            gMainMenu->cursor = MAINMENU_ROWS - 1;
            Flash_GotoLabel(&gMainMenu->flash[0], "fl_menu_up", 1);
            gMainMenu->extra = gMainMenu->top;
            gMainMenu->top++;
            if (gMainMenu->top >= gMainMenu->itemCount) {
                gMainMenu->top -= gMainMenu->itemCount;
            }
        }
    moved:
        MainMenu_PlateGoto(0, "fl_on_start");
        gMainMenu->guide = Rand_Range(4);
        if (MAINMENU_VOICED(MAINMENU_CUR(gMainMenu))) {
            gMainMenu->voiceLine = MAINMENU_CUR(gMainMenu) * 4 + gMainMenu->guide + 0x10;
            Voice_PlayWithSubtitle(gMainMenu->subtitles, MAINMENU_VOICE_BASE, gMainMenu->voiceLine);
        } else {
            gMainMenu->voiceLine = -1;
        }
        Snd_PlaySe(1, 0);
    } else if (gPad[0].gamePressed & 0x200) {
        switch (MAINMENU_CUR(gMainMenu)) {
        case 0:
            MAINMENU_CHOOSE(6);
            MAINMENU_COUNT();
            break;
        case 1:
            MAINMENU_CHOOSE(13);
            MAINMENU_COUNT();
            break;
        case 2:
            MAINMENU_CHOOSE(33);
            MAINMENU_COUNT();
            break;
        case 3:
            MAINMENU_CHOOSE(38);
            MAINMENU_COUNT();
            break;
        case 4:
#ifdef PORT
            Port_NetMenuOpen(); /* the port's own screen for online play (port/src/gs/ui.cpp); the menu stays where it is */
#endif
            break;
        case 5:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(48);
            break;
        case 6:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(44);
            break;
        case 7:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(53);
            break;
        case 8:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(60);
            break;
        case 9:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(62);
            break;
        case 10:
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(70);
            break;
#ifdef PORT
        case MAINMENU_TBO: /* the online item: (part R2) "Dragon Online", the Tag Team's online menu (menu/online_menu.c);
                              BT3_OLD_TBO=1 the old Tenkaichi Budokai Online screens (menu/port_tbo.c), as part 297 */
        {
            extern int Port_ViewEnv(const char *name, int def);
            gPortScreen = Port_ViewEnv("BT3_OLD_TBO", 0) ? PORT_SCREEN_TBO : PORT_SCREEN_ONLINE;
        }
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(MPROG_MODE_PORT_SCREEN);
            break;
        case MAINMENU_TT: /* (part 120) "Tag Team": the duel menu as the Tag Team menu (menu/port_ttmenu.c) */
            gPortTtMenu = 1;
            MAINMENU_COUNT();
            MAINMENU_CHOOSE(38);
            break;
#endif
        }
        MainMenu_PlateGoto(0, "fl_ok");
        Snd_PlaySe(1, 1);
    } else if (gPad[0].gamePressed & 0x400) {
        Flash_GotoLabel(&gMainMenu->flash[0], "fl_cancel", 1);
        IconWin_Close();
        MsgWin_Close();
        ColorFade_StartOut(0, 0, 0, 0x14);
        *result = 0;
        Snd_PlaySe(1, 2);
    }
}

/* The main menu's own frame loop. Returns 1 when a mode was chosen (gProgress->mode is set), 0 on cancel. */
s32 MainMenu_Run(s32 section) {
    s32 result = 1;

#ifdef PORT
    if (Port_NetSession()) {
        Port_NetLeave(); /* an online session lives in the versus mode: back at the main menu it is over (no return) */
    }
#endif
    MainMenu_Init(section);
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        ColorFade_Update();
        if (!(gProgress->flags & MPROG_FREEZE)) {
            MainMenu_Update();
        }
        MainMenu_Draw();
        ColorFade_Draw();
        Gfx_EndFrame(1);
        Dma_Flush();
        File_Stub264D90();
        if (gProgress->flags & MPROG_FREEZE) {
            continue;
        }
        if (ColorFade_IsInDone()) {
            if (!(gMainMenu->flags & MAINMENU_GREETED) && (gMainMenu->flash[0].flags & MFLASH_PAD)) {
                gMainMenu->flags |= MAINMENU_GREETED;
                gMainMenu->guide = Rand_Range(4);
                if ((gSaveData->unlockFlags & 0x7F) == 0x7F) {
                    gMainMenu->voiceLine = gMainMenu->guide + 0x3C;
                } else {
                    gMainMenu->voiceLine = gMainMenu->guide + 0xC;
                }
                Voice_PlayWithSubtitle(gMainMenu->subtitles, MAINMENU_VOICE_BASE, gMainMenu->voiceLine);
            }
        }
        if (ColorFade_IsFadingOut()) {
            Voice_FadeOutStep(0);
            Bgm_FadeOutStep();
            continue;
        }
        if (ColorFade_IsOutDone()) {
            break;
        }
        if (gMainMenu->flags & MAINMENU_LEAVING) {
            if (--gMainMenu->timer == -1) {
                ColorFade_StartOut(0, 0, 0, 0x14);
                gProgress->mainMenuItem = MAINMENU_CUR(gMainMenu);
            }
        } else {
            MainMenu_Input(&result);
        }
    }
    sceGsSyncPath(0, 0);
    MainMenu_Term();
    Dma_ResetBuffers();
    return result;
}

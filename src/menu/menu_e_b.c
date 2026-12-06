#include "common.h"
#include "menu/menu_e.h"
#include "menu/menu_f.h"
#include "sys/pad.h"
#include "sys/save.h"
#ifdef PORT
#include "battle/col_c.h" /* FontStyle / FONT_ALIGN_* / FONT_SHADOW_*, for the names of added songs */
#include "plat_songs.h"   /* the songs added from outside the disc (the music select) */
/* The port's song-name overlay (port/src/gs/ui.cpp / gs_draw.c), as the duel's select uses it (menu_c_e.c). */
extern volatile int gUiSongX, gUiSongY, gUiSongW, gUiSongH;
extern volatile int gUiSongIdx, gUiSongReady, gUiSongLit;
static s32 sPortSongNameHidden;
#include "plat_stages.h" /* the stages added from outside the disc: their ids and names */
extern int Bt3TagTeam_Side(int f), Bt3TagTeam_Member(int f); /* (part 160: bt3_tagteam.c, the team table) */
/* The port's stage-name overlay, as the duel's select uses it. */
extern volatile int gUiNameX, gUiNameY, gUiNameW, gUiNameH;
extern volatile int gUiNameIdx, gUiNameReady;
static s32 sPortStageNameHidden;
static s32 sPortStagesAdded; /* this stage select shows stages from outside the disc */
static s32 sPortSongsAdded;  /* ... and its music list songs from outside the disc */
static s32 sPortStageRows = TS_STAGE_COLS; /* rows of the stage reel: the game's 6, more with stages added */
static s32 *sPortTsFullIds; /* (part 207) the list before the Tag Team menu's stages not offered were taken out */
/* The picture behind the reel: a disc stage's own (0x39D + id); an added stage borrows one (its id past 0x23
   would fall on the loading screens' files), as in the duel's select. */
#define TS_STAGE_PICTURE(id) (TS_STAGE_FILE + ((id) < 0x24 ? (id) : (id) - 0x24))
/* include/battle/view_a.h holds these; repeated here (pulling it in clashes with the menu headers). The PC build
   moves the locked / empty markers up so added stages keep their own ids. */
#define STGGRID_ID_LOCKED 0x3E
#define STGGRID_ID_EMPTY 0x3F
#endif
#ifdef PORT
extern void Port_MenuPage(int screen); /* port/src/gs_marker.c: widescreen menus */
extern void Port_MenuMovie(int index);
extern void Port_MenuFill(int on);
/* (part 121) The Tag Team menu's fights (src/menu/port_ttmenu.c) choose their fighters here: each side shows and fills
   only the slots its fighters use (PortTt_TeamMax, 2; 3 in "3 vs 3", part 139), may end its team with PortTt_TeamMin members (2v1, 1v2,
   1v1: the game's END with one member), and its choices are kept in the settings (tt_ts<side><member>_*), not in the
   duel's remembered team. Out of it (the duel's own team battle) the max is 5 and the min 1: the game's. */
extern s32 PortTt_TeamActive(void);
extern s32 PortTt_TeamMax(s32 side);
extern s32 PortTt_TeamMin(s32 side);
extern void PortTt_TeamBattle(const s32 *count, const s32 *memChara, const s32 *memCostume, s32 levelSetting, s32 *handicap);
/* (part 163, MV3) team B up to 5 in 1P VS COM once team A is confirmed (port_ttmenu.c): the fighter slot of a member, the
   most a side may ever show (its remembered picks) */
extern s32 PortTt_LayoutSlot(const s32 *count, s32 side, s32 member);
extern s32 PortTt_TeamMaxEver(s32 side);
extern void Bt3Match_ClearRuntime(void);
extern int Port_Setting(const char *name, int def);
extern void Port_SettingSave(const char *name, int value);
extern void Port_SettingsWrite(void);
extern s32 PortTt_SlotCtrl(s32 f);
extern void PortTt_TeamJoinPoll(void);
extern void PortTt_TeamOverlay(void);
extern char *getenv(const char *); /* (part 139: BT3_TRACE_TTMENU's select lines) */
extern int atoi(const char *); /* (part 156) */
extern int printf(const char *, ...);
#define TS_TT_KEYS 5
static const char *const kTsTtKey[TS_TT_KEYS] = { "col", "row", "form", "plate", "color" };

/* (part 125) a side's members so far, for the Tag Team menu's rules (port_ttmenu.c PortTt_TeamMax) */
s32 TeamSel_PortMemberCount(s32 side) {
    return gTeamSel != NULL && side >= 0 && side < TEAMSEL_SIDES ? gTeamSel->side[side]->memberCount : 0;
}

/* (part 163, MV3) 1 while a side's team is confirmed (END pressed: the other side, or the stage, is being chosen) */
s32 TeamSel_PortSideDone(s32 side) {
    return gTeamSel != NULL && side >= 0 && side < TEAMSEL_SIDES && gTeamSel->side[side] != NULL &&
           gTeamSel->side[side]->state == TEAMSEL_ST_DONE;
}

/* (part 163) the team bar slots the port hid (TeamSel_Draw), a bit per slot and side: shown again when the side's most
   grows (team B's slots 3 / 4 once team A is confirmed with 1 or 2 fighters) */
static s32 sPortTsHidden[TEAMSEL_SIDES];

static void TeamSel_PortTtKey(char *out, s32 side, s32 j, s32 k) {
    sprintf(out, "tt_ts%d%d_%s", (int)side, (int)j, kTsTtKey[k]);
}

/* TeamSel_Init: the Tag Team menu's last choices (each member's grid cursor, form, plate and colour). */
static void TeamSel_PortTtLoad(void) {
    char key[32];
    s32 i, j, k, v[TS_TT_KEYS];

    for (i = 0; i < TEAMSEL_SIDES; i++) {
        for (j = 0; j < TS_MEMBER_MAX; j++) {
            memset(&gTeamSel->side[i]->member[j], 0, sizeof(TsMember));
            gTeamSel->side[i]->member[j].col = i;
            gTeamSel->side[i]->member[j].chara = -1;
            if (j >= PortTt_TeamMaxEver(i)) { /* (part 163: team B's 5 in 1P VS COM) */
                continue;
            }
            for (k = 0; k < TS_TT_KEYS; k++) {
                TeamSel_PortTtKey(key, i, j, k);
                v[k] = Port_Setting(key, k == 0 ? i : 0);
                if (v[k] < 0 || v[k] > 63) {
                    v[k] = k == 0 ? i : 0;
                }
            }
            gTeamSel->side[i]->member[j].col = v[0];
            gTeamSel->side[i]->member[j].row = v[1];
            gTeamSel->side[i]->member[j].form = v[2];
            gTeamSel->side[i]->member[j].plate = v[3] < 4 ? v[3] : 0;
            gTeamSel->side[i]->member[j].color = v[4] < 4 ? v[4] : 0;
        }
    }
}

/* TeamSel_Run, leaving with a fight: the Tag Team menu's choices kept for its next visit. */
static void TeamSel_PortTtSave(void) {
    char key[32];
    s32 i, j, k, v[TS_TT_KEYS];

    for (i = 0; i < TEAMSEL_SIDES; i++) {
        for (j = 0; j < PortTt_TeamMaxEver(i) && j < TS_MEMBER_MAX; j++) { /* (part 163: team B's 5 in 1P VS COM) */
            v[0] = gTeamSel->side[i]->member[j].col;
            v[1] = gTeamSel->side[i]->member[j].row;
            v[2] = gTeamSel->side[i]->member[j].form;
            v[3] = gTeamSel->side[i]->member[j].plate;
            v[4] = gTeamSel->side[i]->member[j].color;
            for (k = 0; k < TS_TT_KEYS; k++) {
                TeamSel_PortTtKey(key, i, j, k);
                Port_SettingSave(key, v[k]);
            }
        }
    }
    /* (part 148) the Tag Team menu's own last stage and music (ids; Random = TS_STAGE_RANDOM / TS_BGM_RANDOM, saved as
       chosen, before the draw): the duel's remembered ones (gTsProgress) are not written from a Tag Team select */
    Port_SettingSave("tt_stage", gTeamSel->stage->stage);
    Port_SettingSave("tt_bgm", gTeamSel->bgmIds[gTeamSel->stage->bgm]);
    Port_SettingsWrite();
}
#endif

/*
 * TeamSel: the team character / stage / music select of the versus modes, 0x348D78..0x351C38. One object,
 * written as two chunks (menu_e_b.c 0x348D78..0x34D368: helpers, loaders, Init, Term, Draw; menu_f.c
 * 0x34D368..0x351C38: Update, Input, Run) and merged here. Two sides choose up to five fighters each from the
 * character grid (form reel, custom-character list, item-set plates, costume plates), optionally under a DP
 * limit (battleType 2: each character has a cost and the team total may not exceed 10 / 15 / 20), then the
 * stage and the music; TeamSel_Run, the frame loop, ends by writing the battle setup. It is the team version
 * of CharSel (0x342190..0x348D78) and shares its movies, grids and loaders. Called by Duel_Main (0x352CB8,
 * progress modes 38..41).
 */

TeamSel *gTeamSel = NULL;

extern s32 ChrTbl_GetCost(s32 chara);
extern s32 ChrTbl_IsRelated(s32 a, s32 b);
extern void TextBox_Init(MTextBox *box, void *text, u32 preset);
extern void TextBox_SetUnk80(MTextBox *box, s32 value);
extern void TextBox_AttachLine(MFlash *flash, MFlashRef *ref, s32 x, s32 y, s32 line, MTextBox *box);
extern void Flash_ClipSetOffset(MFlash *flash, MFlashRef *ref, s32 x, s32 y);
extern void Num_Draw(MFlash *flash, char *fmt, s32 first, s32 count, s32 value, s32 w, s32 h, s32 mode);
extern s32 ChrGrid_IsSelectable(TsCell *cells, s32 index);
extern s32 StgGrid_IsSelectable(s32 *ids, s32 index);
extern void ChrGrid_Build(s32 *outCount, TsCell *out, s32 *inCount, TsCell *in, s32 *customCount, TsCell *custom);
extern void StgGrid_ApplyUnlocks(s32 *count, s32 *ids);
extern void BgmList_ApplyUnlocks(s32 *count, s32 *ids);

/* First word of a section of a pack (the count of a list section, whose entries start at +0x10). */
#define TS_PACK_WORD(pack, n) (*(s32 *)(((((u32 *)(pack))[n] >> 2) << 2) + (u32)(pack)))

/* The common resources of the main executable (include/sys/common.h). */
typedef struct TsCommonRes {
    /* 0x00 */ void *boot;
    /* 0x04 */ u32 *data[3]; /* files 2, 3, 4 */
} TsCommonRes;
extern TsCommonRes *gCommonRes;

/* Neighbours in the overlay: the item panel of a side (0x351C38.., names from config/symbols/menu_g.txt) and the
   item help window (0x399240.., not named yet). */
extern void ItemPanel_Init(void *data, s32 side);
extern void ItemPanel_Term(s32 side);
extern void ItemPanel_Draw(s32 side);
extern void ItemHelp_Init(void *data);
extern void ItemHelp_Term(void);
extern void ItemHelp_Draw(s32 arg);

/* DP battle: adds up the cost of a side's members; with skipCur the member being chosen is left out. */
void TeamSel_SumCost(s32 side, s32 skipCur) {
    s32 i;

    if (gTeamSel->battleType == 2) {
        gTeamSel->side[side]->cost = 0;
        for (i = 0; i < gTeamSel->side[side]->memberCount; i++) {
            if (i != gTeamSel->side[side]->cur || !skipCur) {
                gTeamSel->side[side]->cost += ChrTbl_GetCost(gTeamSel->side[side]->member[i].chara);
            }
        }
    }
}

/* Returns 0 if another member of the side's team is the same person as `chara` (a form of the same character). */
s32 TeamSel_IsCharaFree(s32 side, s32 chara) {
    s32 ok = 1;
    s32 i;

    for (i = 0; i < gTeamSel->side[side]->memberCount; i++) {
        if (i != gTeamSel->side[side]->cur) {
            if (ChrTbl_IsRelated(chara, gTeamSel->side[side]->member[i].chara)) {
                ok = 0;
            }
        }
    }
    return ok;
}

/* DP battle: whether the side's team can still afford `chara`. Always 1 otherwise and for the special cells. */
s32 TeamSel_FitsDp(s32 side, s32 chara) {
    TeamSel *w = gTeamSel;

    if (w->battleType != 2) {
        return 1;
    }
    if (chara == TS_RANDOM || chara == TS_CUSTOM) {
        return 1;
    }
    return gTeamSel->side[side]->cost + ChrTbl_GetCost(chara) <= w->dpMax;
}

/* Takes member `idx` out of a side's team: the members behind it move up and the last slot is emptied. */
void TeamSel_RemoveMember(s32 side, s32 idx) {
    s32 i;

    memset(&gTeamSel->side[side]->member[idx], 0, sizeof(TsMember));
    gTeamSel->side[side]->member[idx].chara = -1;
    if (idx < gTeamSel->side[side]->memberCount) {
        for (i = idx; i < gTeamSel->side[side]->memberCount - 1; i++) {
            gTeamSel->side[side]->member[i] = gTeamSel->side[side]->member[i + 1];
        }
        memset(&gTeamSel->side[side]->member[gTeamSel->side[side]->memberCount - 1], 0, sizeof(TsMember));
        gTeamSel->side[side]->member[gTeamSel->side[side]->memberCount - 1].chara = -1;
    }
}

/* The six stage chips show the cursor's row of the stage grid. */
void TeamSel_SetStageChips(void) {
    s32 slot[6] = { 8, 11, 12, 13, 14, 15 };
    s32 i;

    for (i = 0; i < 6; i++) {
        s32 id = gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + i];
        MTexRes *res;

        gTeamSel->stage->chip[1][i] = gTeamSel->stage->chip[0][i];
        gTeamSel->stage->chip[0][i] = id;
#ifdef PORT
        /* PC build: the markers moved up, so they keep the locked / empty icons (37, 38). */
        {
            /* (a stage added from outside the disc, id 0x24 on, borrows an icon as in the duel's select) */
            s32 icon = id == STGGRID_ID_LOCKED ? 37 : (id == STGGRID_ID_EMPTY ? 38 : (id >= 0x24 ? 1 + (id - 0x24) % 36 : id + 1));
            res = (MTexRes *)MPACK_AT(gTeamSel->stagePack, icon);
        }
#else
        res = (MTexRes *)MPACK_AT(gTeamSel->stagePack, id + 1);
#endif
        gTeamSel->tex[41 + i] = gTeamSel->tex[slot[i]];
        gTeamSel->tex[slot[i]] = res->tex;
    }
}

/* The seven chips of a side's reel show the cursor's row of the character grid. */
void TeamSel_SetChips(s32 side) {
    s32 slot[7] = { 8, 11, 12, 13, 14, 15, 16 };
    s32 i;

    for (i = 0; i < 7; i++) {
        s32 id = gTeamSel->cells[side][gTeamSel->side[side]->member[gTeamSel->side[side]->cur].row * 7 + i].id;
        MTexRes *res;

        gTeamSel->side[side]->chip[1][i] = gTeamSel->side[side]->chip[0][i];
        gTeamSel->side[side]->chip[0][i] = id;
        res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, id + 1);
        gTeamSel->sideTex[side][18 + i] = gTeamSel->sideTex[side][slot[i]];
        gTeamSel->sideTex[side][slot[i]] = res->tex;
    }
}

/* The seven chips of a side's reel show the forms of the grid cell under the cursor. */
void TeamSel_SetGridFormChips(s32 side) {
    s32 slot[7] = { 8, 11, 12, 13, 14, 15, 16 };
    s32 i;

    for (i = 0; i < 7; i++) {
        s32 id;
        MTexRes *res;

        if (i < gTeamSel->cells[side][gTeamSel->side[side]->member[gTeamSel->side[side]->cur].col +
                                      gTeamSel->side[side]->member[gTeamSel->side[side]->cur].row * 7].formCount) {
            id = gTeamSel->cells[side][gTeamSel->side[side]->member[gTeamSel->side[side]->cur].col +
                                       gTeamSel->side[side]->member[gTeamSel->side[side]->cur].row * 7].form[i];
        } else {
            id = TS_EMPTY;
        }
        gTeamSel->side[side]->chip[1][i] = gTeamSel->side[side]->chip[0][i];
        gTeamSel->side[side]->chip[0][i] = id;
        res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, id + 1);
        gTeamSel->sideTex[side][18 + i] = gTeamSel->sideTex[side][slot[i]];
        gTeamSel->sideTex[side][slot[i]] = res->tex;
    }
}

/* The seven chips of a side's reel show a row of the custom-character list. */
void TeamSel_SetCustomChips(s32 side) {
    s32 slot[7] = { 8, 11, 12, 13, 14, 15, 16 };
    s32 i;

    for (i = 0; i < 7; i++) {
        s32 id = gTeamSel->custom[side][i + gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customRow * 7].id;
        MTexRes *res;

        gTeamSel->side[side]->chip[1][i] = gTeamSel->side[side]->chip[0][i];
        gTeamSel->side[side]->chip[0][i] = id;
        res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, id + 1);
        gTeamSel->sideTex[side][18 + i] = gTeamSel->sideTex[side][slot[i]];
        gTeamSel->sideTex[side][slot[i]] = res->tex;
    }
}

/* The seven chips of a side's reel show the forms of the custom cell under the cursor. */
void TeamSel_SetFormChips(s32 side) {
    s32 slot[7] = { 8, 11, 12, 13, 14, 15, 16 };
    s32 i;

    for (i = 0; i < 7; i++) {
        s32 id;
        MTexRes *res;

        if (i < gTeamSel->custom[side][gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customCol +
                                       gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customRow * 7].formCount) {
            id = gTeamSel->custom[side][gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customCol +
                                        gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customRow * 7].form[i];
        } else {
            id = TS_EMPTY;
        }
        gTeamSel->side[side]->chip[1][i] = gTeamSel->side[side]->chip[0][i];
        gTeamSel->side[side]->chip[0][i] = id;
        res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, id + 1);
        gTeamSel->sideTex[side][18 + i] = gTeamSel->sideTex[side][slot[i]];
        gTeamSel->sideTex[side][slot[i]] = res->tex;
    }
}

/* Puts the chips of a side's members on its team movie and, in a DP battle, adds up their cost. */
void TeamSel_SetTeamTex(s32 side) {
    s32 slot[5] = { 1, 4, 5, 6, 7 };
    s32 i;

    if (gTeamSel->battleType == 2) {
        gTeamSel->side[side]->cost = 0;
    }
    for (i = 0; i < 5; i++) {
        gTeamSel->teamTex[side][slot[i]] = NULL;
        if (i < gTeamSel->side[side]->memberCount) {
            s32 id = gTeamSel->side[side]->member[i].chara;
            MTexRes *res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, id + 1);

            gTeamSel->teamTex[side][slot[i]] = res->tex;
            if (gTeamSel->battleType == 2) {
                gTeamSel->side[side]->cost += ChrTbl_GetCost(id);
            }
        }
    }
}

/* One step of the background loader of the two portraits. */
void TeamSel_UpdateFaceLoad(void) {
    MTexRes *res;

    switch (gTeamSel->faceState) {
    case TEAMSEL_LOAD_ABORT:
        if (gTeamSel->side[gTeamSel->faceSide ^ 1]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
            gTeamSel->faceSide ^= 1;
        }
        gTeamSel->faceState = TEAMSEL_LOAD_RESTART;
        break;
    case TEAMSEL_LOAD_RESTART:
        if (gTeamSel->side[gTeamSel->faceSide]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
            gTeamSel->side[gTeamSel->faceSide]->flags ^= TEAMSEL_SIDE_FACE_CHANGE;
        }
        gTeamSel->faceState = TEAMSEL_LOAD_REQUEST;
        break;
    case TEAMSEL_LOAD_REQUEST:
        File_CancelRequests();
        if (gTeamSel->side[gTeamSel->faceSide]->chara < 0) {
            gTeamSel->side[gTeamSel->faceSide]->flags |= TEAMSEL_SIDE_NO_FACE;
            gTeamSel->side[gTeamSel->faceSide]->flags |= TEAMSEL_SIDE_FACE_READY;
            if (gTeamSel->side[gTeamSel->faceSide ^ 1]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
                gTeamSel->faceSide ^= 1;
                gTeamSel->faceState = TEAMSEL_LOAD_RESTART;
            } else {
                gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
            }
        } else {
            File_Request(gTeamSel->side[gTeamSel->faceSide]->chara + TS_FACE_FILE,
                         gTeamSel->faceFile[gTeamSel->faceSide], 0x16800);
            gTeamSel->faceState = TEAMSEL_LOAD_READ;
        }
        break;
    case TEAMSEL_LOAD_READ:
        if (File_UpdateRequests()) {
            gTeamSel->faceState = TEAMSEL_LOAD_UNPACK;
        }
        break;
    case TEAMSEL_LOAD_UNPACK:
        Sprite_Unpack(gTeamSel->faceFile[gTeamSel->faceSide], gTeamSel->faceRes[gTeamSel->faceSide], NULL);
        res = gTeamSel->faceRes[gTeamSel->faceSide];
        Res_RelocateOffsets(&res, res, res);
        if (gTeamSel->faceSide == 0) {
            gTeamSel->tex[23] = MTEX(res, 0);
        } else {
            gTeamSel->tex[22] = MTEX(res, 0);
        }
        gTeamSel->side[gTeamSel->faceSide]->flags |= TEAMSEL_SIDE_FACE_READY;
        if (gTeamSel->side[gTeamSel->faceSide ^ 1]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
            gTeamSel->faceSide ^= 1;
            gTeamSel->faceState = TEAMSEL_LOAD_RESTART;
        } else {
            gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
        }
        break;
    case TEAMSEL_LOAD_IDLE:
        if (gTeamSel->stageState != TEAMSEL_LOAD_IDLE) {
            break;
        }
        if (gTeamSel->side[0]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
            gTeamSel->tex[23] = NULL;
            gTeamSel->faceSide = 0;
            gTeamSel->faceState = TEAMSEL_LOAD_RESTART;
        } else if (gTeamSel->side[1]->flags & TEAMSEL_SIDE_FACE_CHANGE) {
            gTeamSel->tex[22] = NULL;
            gTeamSel->faceSide = 1;
            gTeamSel->faceState = TEAMSEL_LOAD_RESTART;
        }
        break;
    }
}

/* A side's character changed: hide its portrait, or abort its load in progress, and ask for the new one. */
void TeamSel_RequestFace(s32 side) {
    if (gTeamSel->side[side]->flags & TEAMSEL_SIDE_FACE_READY) {
        gTeamSel->side[side]->flags ^= TEAMSEL_SIDE_FACE_READY;
    } else if (gTeamSel->faceSide == side) {
        gTeamSel->faceState = TEAMSEL_LOAD_ABORT;
    }
    if (gTeamSel->side[side]->flags & TEAMSEL_SIDE_NO_FACE) {
        gTeamSel->side[side]->flags ^= TEAMSEL_SIDE_NO_FACE;
    }
    gTeamSel->side[side]->flags |= TEAMSEL_SIDE_FACE_CHANGE;
}

/* One step of the background loader of the stage picture. */
void TeamSel_UpdateStageLoad(void) {
    MTexRes *res;

    switch (gTeamSel->stageState) {
    case TEAMSEL_LOAD_ABORT:
        gTeamSel->stageState = TEAMSEL_LOAD_RESTART;
        break;
    case TEAMSEL_LOAD_RESTART:
        if (gTeamSel->flags & TEAMSEL_STAGE_CHANGE) {
            gTeamSel->flags ^= TEAMSEL_STAGE_CHANGE;
        }
        gTeamSel->stageState = TEAMSEL_LOAD_REQUEST;
        break;
    case TEAMSEL_LOAD_REQUEST:
        File_CancelRequests();
#ifdef PORT
        File_Request(TS_STAGE_PICTURE(gTeamSel->stage->stage), gTeamSel->stageFile, 0x3B800);
#else
        File_Request(gTeamSel->stage->stage + TS_STAGE_FILE, gTeamSel->stageFile, 0x3B800);
#endif
        gTeamSel->stageState = TEAMSEL_LOAD_READ;
        break;
    case TEAMSEL_LOAD_READ:
        if (File_UpdateRequests()) {
            gTeamSel->stageState = TEAMSEL_LOAD_UNPACK;
        }
        break;
    case TEAMSEL_LOAD_UNPACK:
        Sprite_Unpack(gTeamSel->stageFile, gTeamSel->stageRes[gTeamSel->stageBuf], NULL);
        res = gTeamSel->stageRes[gTeamSel->stageBuf];
        Res_RelocateOffsets(&res, res, res);
        gTeamSel->bg[0] = res;
        gTeamSel->stageBuf ^= 1;
        gTeamSel->flags |= TEAMSEL_STAGE_READY;
        gTeamSel->stageState = TEAMSEL_LOAD_IDLE;
        break;
    case TEAMSEL_LOAD_IDLE:
        if (gTeamSel->faceState != TEAMSEL_LOAD_IDLE) {
            break;
        }
        if (gTeamSel->flags & TEAMSEL_STAGE_CHANGE) {
            gTeamSel->stageState = TEAMSEL_LOAD_RESTART;
        }
        break;
    }
}

/* The stage under the cursor changed: start the cross fade, or abort a load in progress, and ask for the new picture. */
void TeamSel_RequestStage(void) {
    if (gTeamSel->flags & TEAMSEL_STAGE_READY) {
        gTeamSel->flags ^= TEAMSEL_STAGE_READY;
    } else {
        gTeamSel->stageState = TEAMSEL_LOAD_ABORT;
    }
    gTeamSel->flags |= TEAMSEL_STAGE_CHANGE;
    gTeamSel->bg[0] = gTeamSel->stageRes[gTeamSel->stageBuf];
    gTeamSel->bg[1] = gTeamSel->stageRes[gTeamSel->stageBuf ^ 1];
}

/* Sends the clip of one chip or plate of a movie to a label; `kind` says which clip and from which cursor. */
void TeamSel_ClipGoto(s32 flash, s32 side, s32 kind, char *label) {
    MFlashRef ref;
    char name[64];
    MFlash *f = &gTeamSel->flash[flash];

    switch (kind) {
    case TEAMSEL_CLIP_CHIP:
        sprintf(name, "mc_chara_chip_%03d", gTeamSel->side[side]->member[gTeamSel->side[side]->cur].col);
        break;
    case TEAMSEL_CLIP_FORM_CHIP:
        sprintf(name, "mc_chara_chip_%03d", gTeamSel->side[side]->member[gTeamSel->side[side]->cur].form);
        break;
    case TEAMSEL_CLIP_CUSTOM_PLATE:
        sprintf(name, "mc_custom_plate_%d", gTeamSel->side[side]->member[gTeamSel->side[side]->cur].plate + 1);
        break;
    case TEAMSEL_CLIP_COLOR_PLATE:
        sprintf(name, "mc_color_plate_%d", gTeamSel->side[side]->member[gTeamSel->side[side]->cur].color + 1);
        break;
    case TEAMSEL_CLIP_TEAM:
        switch (gTeamSel->side[side]->cur) {
        case TS_MEMBER_MAX:
            sprintf(name, "mc_menu_plate");
            break;
        default:
            sprintf(name, "mc_team_%d", gTeamSel->side[side]->cur);
            break;
        }
        break;
    case TEAMSEL_CLIP_CUSTOM_CHIP:
        sprintf(name, "mc_chara_chip_%03d", gTeamSel->side[side]->member[gTeamSel->side[side]->cur].customCol);
        break;
    case TEAMSEL_CLIP_STAGE_CHIP:
        if (gTeamSel->stage->col == 6) {
            sprintf(name, "mc_bgm_now");
        } else {
            sprintf(name, "mc_map_chip_%02d", gTeamSel->stage->col);
        }
        break;
    case 3:
    case 10:
        return;
    case 4:
    case 8:
    default:
        /* original oddity: these kinds go on with `name` never written */
        break;
    }
    Flash_FindLabel(f, NULL, name, &ref);
    Flash_ClipGotoLabel(f, &ref, label);
}

#ifdef PORT
/* (part 177) VISTA 1 of the ONLINE character select (SELECT_SCREEN_RECON.md, ROADMAP_MASTER 14b): the four fighters of
   a 2 vs 2 as four big portraits in quadrants of the 512 x 448 page, leaders on top, partners below (team A the left
   column, team B the right one), each one the TOP HALF of its 256 x 512 render (per character offsets: kTsV1Crop), its
   name big and its form small in a band at the quadrant's top. Only the drawing and a loader of 4 portraits (a
   compressed + unpacked pair per quadrant, the game's 2 pairs for the leaders and 2 more): the fight, the battle setup
   and the choices are untouched. There is no online select yet: BT3_SEL_V1=1 (testing, off by default) shows it in the
   Tag Team menu's 2 vs 2 team select (Players vs Players, COM VS COM Team) instead of the game's two big portraits;
   without it nothing here runs. sTsV1.view is the view index Vista 2 (the 3D models, SELECT) will switch. */
#define TS_V1_QUADS 4
#define TS_V1_NONE (-2)          /* a quadrant's buffer holds nothing yet */
#define TS_V1_PAIR_FILE 0x16800  /* the game's sizes of a compressed / unpacked portrait */
#define TS_V1_PAIR_RES 0x20800
#define TS_V1_QW 256             /* quadrant: 256 wide, between the two rosters (page lines 86..366: 2 rows of 140) */
#define TS_V1_QH 140
#define TS_V1_TOP 86
#define TS_V1_PAGE_H 448         /* (part 182) the page's height: the partners' portraits go on down to it */
#define TS_V1_SCALE 875          /* per mille: render texels to page pixels (the render's 256 texels -> 224 pixels, the
                                    game's own big pictures' scale) */
#define TS_V1_FADE 40            /* the outer 40 pixels of each side of a portrait fade out (no hard cut: the user) */
#define TS_V1_STRIPS 20
#define TS_V1_DY 96              /* the crop's first texel row: the quadrant shows rows 96..256, the lower part of the top half,
                                    where the renders' heads are (above it: hair, space); the name bars cover its top */
/* Per character crop of the render's top half (the test BT3_SEL_V1_TEST captured all 161; SELECT_SCREEN_RECON.md has the
   results): { id, dy = texels down, zoom = percent (100: the 256 x 256 top half; less shows more of the render) }. */
static const s16 kTsV1Crop[][3] = {
    {53, 60, 100}, /* Great Saiyaman 2: the helmet's visor sits high (under the name bar at row 96) */
    {-1, 0, 100},
};
/* a sprite record as src/sys/sprite.c Sprite_DrawList reads it (include/sys/loading.h LoadSprite) */
typedef struct TsV1Spr {
    s32 flags, x0, y0, x1, y1, u0, v0, u1, v1, tex, r, g, b, a;
} TsV1Spr;
extern void Sprite_DrawList(void *res, s32 x, s32 y, TsV1Spr *list);
extern int Port_MenuPart(int part); /* port/src/gs_marker.c: the widescreen part what follows belongs to */
extern s32 Heap_GetFreeSize(void);
extern u32 Heap_GetLargestFree(void);
extern unsigned Port_GameBigAlloc(int size);
extern unsigned Port_LowTopKB(void);
extern void PortTt_KeepDuelProg(void);
extern s32 gPortTtMenu, gPortTtFight; /* port_ttmenu.c */
extern s32 PortTt_TeamFfa(void);
extern const u16 *UiText_TranslateLine(const u32 *table, int line, const u16 *original);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetAlign(s32 align);
extern void Font_SetScaleXY(f32 sx, f32 sy);
extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetShadowMode(s32 mode);
extern void Font_SetShadowOffset(s32 x, s32 y);
extern void Font_SetShadowColor(u32 color);
extern void Font_SetClip(s32 x0, s32 y0, s32 x1, s32 y1);
extern void Font_SetSpacing(s32 x, s32 y);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
static struct {
    s32 on;                     /* this select shows Vista 1 */
    s32 view;                   /* 0 Vista 1 (Vista 2's part adds SELECT and the saved last view) */
    s32 me;                     /* the quadrant (slot) of this player: online each player moves only his own slot's cursor, the
                                   four picks in parallel (ONLINE_DECISIONS.md); BT3_SEL_V1_ME=0..3 (testing, default 0). Drawn
                                   like the others (the user: no dimming in Vista 1); the online select logic will use it */
    s32 want[TS_V1_QUADS];      /* character each quadrant must show (-1 none) */
    s32 have[TS_V1_QUADS];      /* character its buffers hold (TS_V1_NONE nothing) */
    s32 alpha[TS_V1_QUADS];     /* fade in, 0..0x80 */
    void *file[TS_V1_QUADS];
    MTexRes *res[TS_V1_QUADS];
    s32 own[TS_V1_QUADS];       /* buffers of this view (freed in Term); the leaders' are the game's */
    s32 slot, loadId, reqFrame; /* the loader: quadrant, character and frame of the load in progress */
    s32 frame, changeFrame, said;
    s32 testEvery, testStart, testFrames; /* BT3_SEL_V1_TEST */
    s32 trace;                  /* BT3_TRACE_SELV1 */
    u32 sum[0xA8];              /* (trace) each portrait's checksum, first load: a later load must give the same */
    s32 barY[2];                /* the game's name / form bars' lines on the original screen (measured) */
    s32 lineDx[2], lineDy[2];   /* (TeamSel_PortV1Bars: where the name / form line goes from its clip) */
    s32 formGap[2];             /* (part 179) each side's form line: lines from its top to its bar's middle */
    s32 boxes;                  /* the 8 text boxes below are set up */
    MTextBox nameBox[TS_V1_QUADS], formBox[TS_V1_QUADS]; /* each quadrant's name / form line on the game's bars */
} sTsV1;

/* (part 181) THE FOUR PARALLEL PICKS of the online select (SELECT_SCREEN_RECON.md "ESTADO SELECCION PARALELA parte 181";
   the user's rule: each player has only his own selector and slot, nobody waits for anybody). BT3_SEL_PAR=1 (testing,
   off by default; it also turns Vista 1 on) in the Tag Team 2 vs 2 team select: slot q (= quadrant q: side q & 1, member
   q >> 1; 0 / 1 the leaders of team A / B, 2 / 3 their partners) has its own state and is driven only by its owner's pad
   (testing: pad q, i.e. controller q + 1; online the local player's slot by his pad, the 3 others from the network:
   TeamSel_PortParPad). Each slot: character grid -> form reel (if the cell has forms) -> Select Color -> confirmed
   ("Ready"); no Normal / Custom plates and no Z Items (always the plain set), no custom characters (refused); Random
   since part randsel (drawn with the map vote's result: TeamSel_PortParRandDraw). The same person twice in a team is refused at every confirm (the
   game's buzzer; the teammate's confirmed character dimmed on the reel): the first to confirm keeps it, and in one
   frame the leader is handled first (the user: the leader wins). Cancel undoes only that slot's last step (confirmed ->
   Select Color -> form reel -> grid; on the grid it does nothing). When the 4 are confirmed: the stage and the music, as
   the game (pad 0; its cancel undoes slot 0's confirmation). The state the network would carry is only `st`, `pend`,
   `formPick` and each slot's TsMember (col, row, form, color, chara): made from the pads alone (no clock, no random).
   Each side's reel / Select Color panel (one per side in the game's movies) shows one member's view, `focus`: the last
   of the two to press (testing, everybody local) or, with BT3_SEL_V1_ME set, the local player's on his side; both
   members' cursors are lit on the reel while they are on the row shown. Presentation only (not synchronised). */
#define TS_PAR_GRID 0
#define TS_PAR_FORM 1
#define TS_PAR_COLOR 2
#define TS_PAR_DONE 3
#define TS_PAR_END 4 /* (part 191, session of 4 copies only) Select Color done, the cursor on this player's own END */
#define TS_PAR_HOSTBACK 90 /* (part randsel) the fade's frames when the lobby host goes back (longer than the leave takes) */
extern int Port_NetLobbySession(void); /* gs/net.c (part lobbyfull): a code lobby's session */
#define TS_PAR_M(q) (gTeamSel->side[(q) & 1]->member[(q) >> 1])
/* (part 191) THE PER-PLAYER VIEW of the online select, in a session of 4 copies (gs/net.c BT3_NET_PEERS=4; ONLINE_4COPIES_RECON.md
   "parte 191"). `net` set: my slot is Port_NetMe() (not BT3_SEL_V1_ME); each slot has one more step, its own END: grid ->
   form reel -> Select Color -> END (the game's own team panel, "mc_menu_plate", of the slot's side) -> confirmed. The
   teammate rule (the same person twice in a team refused, the leader first in one frame) is checked at the END press, the
   confirmation. Cancel: confirmed -> END -> Select Color -> ... What each copy DRAWS is its own player's selector only:
   his side's reel with only his cursor, his Select Color, his END and team panel (his pick, and his partner's once that one
   is confirmed); the rival side's reel, panel and team panel are not drawn (the user: the rival team's roster bar is
   hidden); the 4 quadrants and their "Ready" for everybody. The others' button sounds are asked for as on their copies,
   with no volume (gPortSeSilent, as the online pause menu). Presentation (movies' clips, the side's cur / chara / mask /
   flags, focus, chipSt, panel, endShown, teamTex) differs between the copies by design; nothing of the shared state (st,
   pend, formPick, the members) is written from it, and the state hash covers only the shared state (END included). Without
   the session nothing of this runs: the local test (BT3_SEL_PAR alone) is part 189's. */
extern int Port_NetMeshCopies(void), Port_NetMe(void); /* port/src/gs/net.c */
extern int Port_NetSlotKind(int g), Port_NetLobbyHostSlot(void); /* (part lobbyfull) gs/net.c: a code lobby's CPU / empty places */
extern int Port_NetLobbyLeaderSlot(void); /* (part espect12) gs/net.c: the leader's game slot, -1 when he watches */
static s32 sTsParDrv = -1; /* (part lobbyfull) the slot the host's pad drives this frame (TeamSel_PortParInput) */
/* (part randsel; the owner: "no veo la barra de selector como lider para poder elegir los personajes de las CPU") The slot whose
   selector THIS copy shows (its roster, Select Color, END, cursor, sounds): my own, except the lobby host while his pad drives a
   CPU place (sTsParDrv: then that CPU's, on its side, partner or rival). Presentation only. */
static s32 TeamSel_PortParMine(void);
extern s32 gPortSeSilent;                              /* src/sys/snd.c */
static struct {
    s32 on;
    s32 net;                      /* (part 191) a session of 4 copies: the per-player view, the END step */
    s32 endShown[TEAMSEL_SIDES];  /* (part 191) my side's team panel: 0 out (the reel in), 1 in with the END cursor, 2 END done;
                                     (part randsel) per side: the lobby host also shows a CPU's side */
    s32 me;                       /* -1: the 4 slots local (testing); else the local player's slot (BT3_SEL_V1_ME; part 191: in a
                                     session of 4 copies Port_NetMe()) */
    s32 st[TS_V1_QUADS];          /* TS_PAR_ */
    s32 pend[TS_V1_QUADS];        /* the character picked on the grid / form reel (Select Color, confirmed) */
    s32 formPick[TS_V1_QUADS];    /* ... from the form reel */
    s32 colors[TS_V1_QUADS];      /* costumes the pick has */
    s32 torn[TS_V1_QUADS];        /* (part 243) Select Color shows the battle-damaged versions (Square): the costume is torn */
    s32 focus[TEAMSEL_SIDES];     /* the member whose view the side's reel and panel show */
    s32 shownMode[TEAMSEL_SIDES]; /* what the reel shows: 0 a grid row (shownKey), 1 the forms of a cell (shownKey) */
    s32 shownKey[TEAMSEL_SIDES];
    s32 chipSt[TEAMSEL_SIDES][TS_COLS]; /* each chip's clip: 0 off, 1 cursor, 2 picked; -1 not known */
    s32 panel[TEAMSEL_SIDES];     /* the side's Select Color panel is open for member panel - 1 (0 closed) */
    s32 vdir[TS_V1_QUADS];        /* (part 182) this frame's grid move of slot q: -1 up, 1 down, 0 none (the reel's way) */
    s32 trace, frame;             /* BT3_TRACE_SELPAR */
    s32 rnd[TS_V1_QUADS];         /* (part randsel) slot q's character was drawn for its Random (TeamSel_PortParRandDraw) */
    s32 hostBack;                 /* (part randsel) a code lobby's host went back from the select: the frame (fade, then all to the lobby) */
} sTsPar;

/* (part 285) THE MAP VOTE of the online session (ONLINE_DECISIONS.md "Fondo del selector online = mapa elegido; votación de
   mapa"; the user, 2026-11-26: "cada uno ve su propio mapa, los 4 jugadores eligen mapa por su cuenta separado a los demás, y
   después si hay empate en la selección de mapa se elige aleatorio entre esos mapas y sino se elige el más votado"). Only in a
   session of 4 copies in the session mode (gs/net.c BT3_NET_PEERS=4 + BT3_NET_SESSION=1; Port_NetSession): once the 4 are
   confirmed, EACH slot has its own map and music select, driven by its own pad (the game's Map / BGM Select: the same movie,
   chips, names, picture, music list and sounds), and each copy SHOWS only its own player's (gTeamSel->stage mirrors my slot's:
   the drawing, the stage picture, View 2's stage behind the four). Confirming a stage casts the slot's vote (stage + the
   music chosen on its music plate; Random is one more option); cancel takes the vote back while the others still vote;
   cancel on the grid does nothing (online the screen is not left from here). With the 4 votes in: the stage most voted
   wins, in a tie one of the tied ones is drawn, and Random winning draws one of all the stages offered (the Tag Team list:
   no 4 / 27; the stages added from outside the disc, ids >= 0x24, are never offered in the session nor voted); the music
   the same way (Random winning stays the game's own draw at the end). The draws use the game's generator (Rand_Range),
   which is shared state: slot 0's copy and the others draw the same. Then the winner is shown on every copy for
   TS_MAP_SHOW frames (its chip, name, picture or View 2 stage, music line and a line saying how it won) and the game's "VS"
   follows. SHARED state (the same on every copy, made only from the pads; in the selection hash and so in the session's
   checks): the slots' cursors, states and votes, the result. PRESENTATION (differs between copies by design, as part 191's
   reels): movie 0's clips and labels, gTeamSel->stage while voting, the stage picture loader, IconWin, the preview music;
   so the stage phase no longer waits on movie 0's "pad" mark after its first opening (TeamSel_PortMapInput). */
#define TS_MAP_GRID 0
#define TS_MAP_BGM 1
#define TS_MAP_VOTED 2
#define TS_MAP_SHOW 120 /* frames the winner is shown before the "VS" (2 s) */
#define TS_MAP_TEXT_MID 226.0f /* the vote's line: its middle, page units (512 x 448): over the stage name's plate */
/* (part 294, SELECT_SCREEN_RECON.md "Parte 294"; the user, 2026-11-26) THE TIME LIMIT and GOING BACK to the characters.
   - The vote lasts TS_MAP_TIME frames of the game (20 s) from the frame the map select takes input (sTsMap.open): counted
     in sTsMap.left, shared state (made only from the blanks: every copy counts the same frames; a slow copy cannot stretch
     the others' time, it only stalls the frames for all as any lag does). When it runs out, the slots that have not voted
     (on the grid or in the music list) count as Random for the map AND for the music, and the tally follows at once.
     Each copy shows the seconds left over the vote's line.
   - TRIANGLE on the map grid with no vote cast (the vote is taken back with TRIANGLE first, as before) = back to the
     characters: that slot's confirmation is undone (back to its END, as the select's own cancel), the vote is cancelled
     for the 4 (every copy goes back to the select, the others still confirmed, a notice "X went back to choose a
     character" for TS_MAP_NOTICE frames), and when the 4 are confirmed again a new vote starts: votes cleared, the cursors
     at the screen's first cell, 20 s again. At most TS_MAP_BACKS times a slot per select (then TRIANGLE on the grid only
     buzzes). After a cancel the select and the next vote no longer wait on movie 0's "pad" mark (each copy's movie 0 went
     through its own player's map screen, so the mark could differ between copies): they wait a fixed count of frames. */
#define TS_MAP_TIME 1200      /* frames to vote (20 s) */
#define TS_MAP_BACKS 4        /* times a slot may go back to the characters from the vote, per select (part 294b, the user
                                 2026-11-26: "dejémoslo en 4 al tope"; was 2) */
#define TS_MAP_NOTICE 180     /* frames the notice "X went back to choose a character" is shown (3 s) */
#define TS_MAP_BACK_WAIT 30   /* frames the select ignores the pads after a cancel (movie 0's way back from the map) */
#define TS_MAP_REOPEN_WAIT 30 /* frames a new vote waits before taking input (movie 0's way in to the map) */
#define TS_MAP_TIME_MID 200.0f   /* the seconds left: their middle, page units, over the vote's line */
#define TS_MAP_NOTICE_MID 224.0f /* the notice in the select: its middle (the screen's middle line) */
static struct {
    s32 on;                   /* the map vote runs (decided when the 4 are confirmed) */
    s32 open;                 /* movie 0 accepted input once since the stage select began (the same blank everywhere) */
    s32 col[TS_V1_QUADS], row[TS_V1_QUADS], stage[TS_V1_QUADS], state[TS_V1_QUADS]; /* each slot's map select */
    s32 bgmCursor[TS_V1_QUADS], bgm[TS_V1_QUADS];
    s32 show;                 /* > 0: the winner is shown for these frames more */
    s32 winStage, winBgm;     /* the result: stage id, music list index */
    s32 stageVotes, stageTied, stageDrawn; /* the winner's votes, how many options were tied, Random won (drawn of all) */
    s32 bgmVotes, bgmTied;
    s32 frame;
    s32 left;                 /* (part 294) frames left to vote (from the opening) */
    s32 timedOut;             /* (part 294) the tally came from the time limit: how many slots were made Random */
    s32 gate;                 /* (part 294) frames waited before the opening (trace) / the reopening's own wait */
    /* (part 294) kept from one vote to the next of the same select (a new vote clears the rest) */
    s32 backs[TS_V1_QUADS];   /* times each slot went back to the characters */
    s32 round;                /* votes opened before this one */
    s32 startCol, startRow, startStage, startBgm; /* the screen's first cursor (the first vote's, the same on every copy) */
    s32 regate;               /* after a cancel: the select waits `wait` frames, not movie 0's mark */
    s32 wait;
    s32 notice, noticeMask;   /* the notice's frames left and the slots that went back */
} sTsMap;
static void TeamSel_PortMapDraw(void);
static void TeamSel_PortMapMirror(s32 q);

/* (part mapafav14; the owner, 2026-12-04: "que el mapa favorito se preseleccione en la selección de mapas para votar ...
   para que empieces desde ahí la selección") The cell of the map grid where slot q's map select starts in a vote: its
   player's favourite map (Profile; sent only while he keeps "preselect" on, a setting of his PC, gs/net_relay4.c
   Port_NetSlotFavMap: the same on every copy and a spectator, so the cursors stay shared state), if the grid offers it (a
   selectable cell: not 4 / 27 nor a locked / empty one); -1 = none (the screen's first cell, Random, as before). Only the
   cursor: the player still votes himself. */
static s32 TeamSel_PortMapFavCell(s32 q) {
    extern int Port_NetSlotFavMap(int g); /* port/src/gs/net_relay4.c */
    s32 want = Port_NetSlotFavMap(q), i;
    if (want < 0 || want >= TS_STAGE_RANDOM) {
        return -1;
    }
    for (i = 0; i < gTeamSel->stageCount && i < sPortStageRows * TS_STAGE_COLS; i++) {
        if (gTeamSel->stageIds[i] == want && StgGrid_IsSelectable(gTeamSel->stageIds, i)) {
            return i;
        }
    }
    return -1;
}

/* (part 294b; the user, 2026-11-26) THE CHARACTER SELECT'S CLOCK of the online session: 45 s to choose a character, a clock
   of its own, apart from the map vote's 20 s. "la selección arranca con 45 s; si confirmás con 30 s restantes y en la
   votación de mapa apretás Triángulo, volvés a la selección con esos 30 s (no con 45)": EACH SLOT has its own count
   (sTsClk.left[q], frames of the game), which runs down while that slot has not confirmed (grid, forms, Select Color, END)
   and the select takes input (TeamSel_PortParInput: not in the map vote, not in the fixed wait after a cancelled vote);
   a confirmed slot's count stands, and goes on from there if he undoes his confirmation or goes back from the vote. A new
   select (e.g. Character Select from the end menu) starts with the full time again. When a slot's count reaches 0
   without his confirmation: the select stops taking input on every copy, the notice "<who> did not choose a character in
   time" + "The session is closed" (the select's own letters, the game's style) is shown TS_CLK_NOTICE frames, then every
   copy leaves the session (gs/net.c Port_NetSessionClose; with the meeting point slot 0's leave closes it there). Points
   or penalties: never here (the server's). SHARED state (made only from the blanks and the pads, in the selection hash
   while the clock is on). OFF BY DEFAULT: only in the session mode (BT3_NET_PEERS=4 + BT3_NET_SESSION=1) and only when
   the session's word switches it on (gs/net.c Port_NetSessionRule(10): BT3_SELECT_CLOCK=1 = 45 s, BT3_SELECT_CLOCK_S=<s>
   a short one for testing; the online menu will switch it on there). Off: nothing of this runs, the hash as before. */
#define TS_CLK_NOTICE 240        /* frames the time-up notice is shown before the session closes (4 s) */
#define TS_CLK_FADE 90           /* (part randsel) the fade's frames when the session closes (longer than the leave takes) */
#define TS_CLK_REPORT 60         /* (part randsel) frames after the time ran out who did not choose is told (gs/net.c) */
#define TS_CLK_MID 15.0f         /* my seconds left: their middle, page units: the screen's top, over the roster bar (seen:
                                    at 62 they covered the roster's middle chips) */
#define TS_CLK_K 0.9f            /* ... and their size */
static struct {
    s32 on;                  /* the clock runs in this select */
    s32 total;               /* frames each slot has (45 s = 2700) */
    s32 left[TS_V1_QUADS];   /* each slot's frames left */
    s32 over;                /* > 0: the time is up, the notice is shown for these frames more; then the session closes */
    s32 mask;                /* the slots that did not choose in time */
    s32 closing;             /* the notice is over: the session is being closed (each frame until the copy goes) */
} sTsClk;
static void TeamSel_PortClkDraw(void);

/* (part 215) VIEW 2 IN THE SELECT (SELECT_SCREEN_RECON.md "Parte 215"; the user, 2026-11-23: "ahora sí con meterlo al
   selector real"). Only where the parallel picks run (the online select: a session of 4 copies, or BT3_SEL_PAR's local
   test); the Tag Team menu's own select and every other select are untouched. SELECT (this player's own pad: his slot
   `sTsV1.me`, online Port_NetMe()) switches HIS screen between View 1 (the 4 portraits) and View 2 (the 4 models of the
   prototype approved in parts 193..212, src/menu/menu_h_b.c Port_View4Sel*); the select opens on the view used last
   (setting "sel_view", 2 the first time since part mapafav14; was 1). Each quadrant shows the model of its slot's cursor (its pick from Select Color
   on) in the costume chosen there; a new character or costume is loaded once that cursor has stayed on it for
   TS_V2_SETTLE frames (~0.2 s; until then the quadrant keeps the model it had; on entering View 2 at once). View 2 is
   only up while the characters are chosen: at the stage / music (the 4 confirmed) and after, everything is given back
   and the screen is View 1's; a cancel from the stage brings it back. Its 2D: the select's own pieces of this player
   (his roster, his Select Color, his END and team panel), not View 1's quadrant pieces (portraits, name and form bars,
   divider, "Ready") nor movie 0 (the screen's frame): the prototype's clean screen. NOTHING of it is the game's state:
   these variables are PORT_HOST, the viewer keeps everything in the port's view region, and the shared select state
   (sTsPar's st / pend / formPick, the members) is never written from here; the selection hash and the session's
   checks do not see the view, "me" or the models. */
#define TS_HOST __attribute__((section(".porthst")))
#define TS_V2_SETTLE 12
#define TS_V2_HINT_RIGHT 504.0f /* (part 224) the SELECT hint's right end and middle, page units (512 x 448) */
#define TS_V2_HINT_MID 437.0f
static struct {
    s32 avail;                 /* this select offers View 2 (the parallel picks) */
    s32 view;                  /* this player's view: 1 the portraits, 2 the models */
    s32 up;                    /* the viewer runs (Port_View4SelBegin done) */
    s32 req;                   /* asked at the next frame's start: 1 start it, -1 end it */
    s32 failed;                /* it could not start: View 1 is drawn */
    s32 tgt[TS_V1_QUADS];      /* each quadrant's cursor: character and look, and the frame it got there */
    s32 tgtLook[TS_V1_QUADS];
    s32 since[TS_V1_QUADS];
    s32 asked[TS_V1_QUADS];    /* the viewer was asked for this quadrant since it started */
    s32 frame, trace;          /* BT3_TRACE_SELV2 = 1 starts / ends with the heap and region, 2 + every load */
    s32 testEvery, testStart, testFrames, testLook; /* BT3_SEL_V2_TEST (testing) */
    s32 starts, loadsWas;
} sTsV2 TS_HOST;
/* (part randsel) "<who> took everybody to the character select" (a lobby fight's pause menu): its frames left and the name
   (this copy's screen only; gs/net.c Port_NetLobbyAskTake) */
static s32 sTsAskT TS_HOST;
static char sTsAskName[32] TS_HOST;
/* (part 231) port/src/gs/state.c: this blank is being run again (a rollback of the session with rollback, part 225; the
   BT3_SYNCTEST / BT3_TEST_ROLLBACK passes), without picture or sound. View 2 is presentation of this copy only and its
   state is the port's (sTsV2 and the viewer's: not put back by a rollback), so its steps run ONLY in a blank's real run:
   no SELECT read, no start / end, no loader step and no stage swap in a blank run again. Before, a blank run again read
   the same SELECT press a second time and switched the view back (the user's log: "SELECT: View 2 (frame 314)",
   "View 1 (frame 316)" within one blank), and the viewer's loader stepped twice.
   (part 233) The DRAWING is done in every blank: the select's frame is computed in one blank and its list goes to the
   renderer after the vertical blank (Gfx_EndFrame waits for it), so the picture of the LAST blank run again is the one
   shown at the first real blank (measured: without its 3D, a black screen behind the 2D once per rollback, the user's
   "parpadeo negro" in View 2). Drawing changes nothing of the game's state (its variables are View 2's own,
   menu_h_b.c V4_GameIn/Out; measured: every blank run again ends with the same state hash as its real run). */
extern int gPortResim;
static void TeamSel_PortV2Init(void);
static void TeamSel_PortV2Between(void);
static void TeamSel_PortV2Frame(void);
static s32 TeamSel_PortV2Shown(void);
static s32 TeamSel_PortV2Chars(void);
static void TeamSel_PortV2End(void);

/* The character under slot q's cursor (its pick from Select Color on). */
static s32 TeamSel_PortParCursor(s32 q) {
    TsMember *m = &TS_PAR_M(q);
    TsCell *c = &gTeamSel->cells[q & 1][m->row * TS_COLS + m->col];

    switch (sTsPar.st[q]) {
    case TS_PAR_GRID:
        return c->id;
    case TS_PAR_FORM:
        return m->form >= 0 && m->form < c->formCount ? c->form[m->form] : c->id;
    case TS_PAR_COLOR:
    case TS_PAR_END:
        return sTsPar.pend[q];
    default:
        return m->chara;
    }
}

/* May member `member` of side `side` confirm `chara`? Not custom; not the same person as the teammate's confirmed
   character. Also the reel's dimming (TeamSel_Draw). (part randsel) Random may always be confirmed (its character is
   drawn later, TeamSel_PortParRandDraw, under the same rule), and a teammate's Random still undrawn blocks nobody. */
static s32 TeamSel_PortParFree(s32 side, s32 member, s32 chara) {
    s32 o = side + 2 * ((member & 1) ^ 1); /* (member: the side's cur, 0 or 1 in this select) */

    if (chara == TS_CUSTOM) {
        return 0;
    }
    if (chara < 0 || chara >= TS_RANDOM) {
        return 1;
    }
    return !(sTsPar.st[o] == TS_PAR_DONE && TS_PAR_M(o).chara >= 0 && TS_PAR_M(o).chara < TS_RANDOM &&
             ChrTbl_IsRelated(chara, TS_PAR_M(o).chara));
}

/* (part randsel; the owner, 2026-11-28) RANDOM IN THE ONLINE SELECT. A slot may confirm Random (grid -> its END online, or
   confirmed in the local test: no form reel and no Select Color, the drawn character fights in its first costume). Its
   character is DRAWN when the map vote's result is decided (TeamSel_PortMapTally; without the vote, the local test, when the
   select is left), in a FIXED order: team A's leader (slot 0), its partner (2), team B's leader (1), its partner (3), so in
   each team the leader before the partner. The draw is the game's own (the offline select's Random: a cell of the side's
   grid, then one of its forms, with the game's generator Rand_Range, shared state: the same on the 4 copies, as the map
   vote's ties) and it is drawn again while the character is the same person as the teammate's (ChrTbl_IsRelated: the
   rule the select already uses for "the same person twice in a team"; the three ids it never relates, 0x4F / 0x6D / 0x80,
   may be twice in a team, so they may also come out for both). With both Random: the leader's first, then the partner's
   against it. Shared state (sTsPar.rnd, the member's chara / color): in the selection hash. */
static void TeamSel_PortParRandOne(s32 q) {
    static const char *const kName[4] = {"team A leader", "team B leader", "team A partner", "team B partner"};
    TsMember *mem = &TS_PAR_M(q), *mate = &TS_PAR_M(q ^ 2);
    s32 s = q & 1, idx, chara, tries = 0, other = mate->chara;

    if (sTsPar.st[q] != TS_PAR_DONE || mem->chara != TS_RANDOM) {
        return;
    }
    if (!(other >= 0 && other < TS_RANDOM)) {
        other = -1; /* (the teammate's still undrawn Random, or none: no rule) */
    }
    do {
        for (;;) {
            idx = Rand_Range(gTeamSel->masterCount[s]);
            if (gTeamSel->cells[s][idx].id < TS_RANDOM) {
                chara = gTeamSel->cells[s][idx].id;
                break;
            }
        }
        if (gTeamSel->cells[s][idx].formCount != 0) {
            chara = gTeamSel->cells[s][idx].form[Rand_Range(gTeamSel->cells[s][idx].formCount)];
        }
        if (tries == 0 && getenv("BT3_TEST_SELRAND") != NULL) {
            /* (testing) BT3_TEST_SELRAND=<id>: each draw's FIRST candidate is <id> (the same on every copy: each copy's
               own environment), so the teammate rule can be seen with a chosen character; later candidates as always */
            s32 f = atoi(getenv("BT3_TEST_SELRAND"));
            if (f >= 0 && f < TS_RANDOM) {
                chara = f;
            }
        }
        tries++;
    } while (other >= 0 && ChrTbl_IsRelated(chara, other));
    mem->chara = chara;
    /* the costume chosen for the Random (1 or 2: color 0 / 1) is the drawn character's costume 1 or 2, as the offline
       select's Random (its colorCount 2, the member's color kept when it draws); every character has at least 2. The
       battle-damaged one (Square) stays only if the drawn character has that model file (as any pick, TornOk). */
    if (!(mem->color >= 0 && mem->color < 2)) {
        mem->color = 0;
    }
    ChrTbl_WrapCostume(chara, &mem->color);
    sTsPar.pend[q] = chara;
    if (sTsPar.torn[q] && !TeamSel_PortParTornOk(chara, mem->color)) {
        sTsPar.torn[q] = 0;
        printf("bt3: selpar: slot %d: the drawn character %d has no battle-damaged model of costume %d: the plain one%c", (int)q,
               (int)chara, (int)mem->color + 1, 10);
    }
    sTsPar.rnd[q] = 1;
    printf("bt3: selpar: frame %d: Random of slot %d (%s) drawn: character %d, costume %d%s (teammate %d, %d draws)%c", (int)sTsPar.frame,
           (int)q, kName[q], (int)chara, (int)mem->color + 1, sTsPar.torn[q] ? " battle-damaged" : "", (int)other, (int)tries, 10);
}

static void TeamSel_PortParRandDraw(void) {
    static const s32 kOrder[TS_V1_QUADS] = {0, 2, 1, 3};
    s32 k;

    if (!sTsPar.on || gTeamSel == NULL) {
        return;
    }
    for (k = 0; k < TS_V1_QUADS; k++) {
        TeamSel_PortParRandOne(kOrder[k]);
    }
}

static s32 TeamSel_PortV1Env(const char *name, s32 def) {
    char *e = getenv(name);
    return e != NULL ? atoi(e) : def;
}

/* TeamSel_Init (PORT): BT3_SEL_TT_FIGHT=<n> (testing) opens this select as the Tag Team menu's mode n (branch * 3 + row:
   3 Players vs Players, 6 COM VS COM Team), as if it had been chosen there; with BT3_MENU_MODE=40 the game starts on it. */
static void TeamSel_PortV1TestFight(void) {
    static s32 done;
    s32 n = TeamSel_PortV1Env("BT3_SEL_TT_FIGHT", -1);

    if (done || n < 0 || n > 8) {
        return;
    }
    done = 1;
    PortTt_KeepDuelProg();
    gPortTtMenu = 1;
    gPortTtFight = n;
    gTsProgress->players = n / 3;
    gTsProgress->battleType = 1;
    printf("bt3: selv1: test: the select opens as the Tag Team menu's mode %d%c", (int)n, 10);
}

/* The character quadrant q (side q & 1, member q >> 1) shows: the one under the side's cursor while that member is being
   chosen, else the member chosen, else none. The only place that ties the quadrants to the game's select (one cursor a
   side, leader then partner): the loader, the portraits and the bars follow each quadrant's own character, so an online
   select with four independent cursors (each player his own slot, in parallel) only changes this function. */
static s32 TeamSel_PortV1WantOf(s32 q) {
    TeamSelSide *side = gTeamSel->side[q & 1];
    s32 m = q >> 1;

    if (sTsV1.testEvery > 0) {
        s32 k = sTsV1.frame / sTsV1.testEvery;
        if (sTsV1.testFrames > 0 && sTsV1.frame >= sTsV1.testFrames) {
            k = (sTsV1.testFrames - 1) / sTsV1.testEvery; /* (then it stays: the last set must be the one shown) */
        }
        return (sTsV1.testStart + k * TS_V1_QUADS + q) % 161;
    }
    if (sTsPar.on) { /* (part 181) four cursors: each quadrant its own slot's */
        s32 c = TeamSel_PortParCursor(q);
        return c >= 0 ? c : -1;
    }
    if (side->cur == m && side->state != TEAMSEL_ST_DONE) {
        return side->chara >= 0 ? side->chara : -1;
    }
    if (m < side->memberCount) {
        return side->member[m].chara;
    }
    return -1;
}

extern s32 ChrGrid_FixCursor(TsCell *cells, s32 *col, s32 *row, s32 rows);

/* TeamSel_Init, after the game's two portraits are loaded: is this select Vista 1, and its two more buffers. */
/* (fixb13, the owner: "el personaje favorito y su traje y todo debe preseleccionarse en el selector online ... se
   preseleccionaron goku inicio, y gohan kid para cada lado") Each playing slot's saved favourite (character, costume,
   battle-damaged), as the meeting point's start said it (gs/net_relay4.c Port_NetSlotLook: the same list on every copy and
   on a spectator: the cursors are the game's state). sTsFav[q]: character (-1 none), costume, battle-damaged; set once when
   the select starts, then read only. */
static s32 sTsFav[TS_V1_QUADS][3];

/* At the parallel picks' start in a session of 4 copies: the cursor of a player's slot that is still on its first place
   (its side's column, row 0: nothing chosen in this session yet; a rematch keeps the last pick) goes to his favourite: its
   cell, or the cell whose form reel has it (then on that reel, as if he had pressed X there). Its costume and battle-damaged
   version are put when he picks it (TeamSel_PortParPick). Every copy computes the same from the same data. */
static void TeamSel_PortParFavInit(void) {
    extern int Port_NetSlotLook(int g, int *c, int *cos, int *dmg); /* port/src/gs/net_relay4.c */
    s32 q, k, f;
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 s = q & 1, c = -1, cos = 0, dmg = 0, cell = -1, form = -1, n;
        TsMember *m = &TS_PAR_M(q);
        sTsFav[q][0] = -1;
        sTsFav[q][1] = sTsFav[q][2] = 0;
        if (Port_NetSlotKind(q) != 0 || !Port_NetSlotLook(q, (int *)&c, (int *)&cos, (int *)&dmg) || c < 0 || c >= TS_RANDOM) {
            continue;
        }
        sTsFav[q][0] = c;
        sTsFav[q][1] = cos;
        sTsFav[q][2] = dmg;
        if (sTsPar.st[q] != TS_PAR_GRID || m->col != s || m->row != 0) {
            printf("bt3: selpar: slot %d's favourite %d: not put (the cursor was moved already: col %d row %d)%c", (int)q, (int)c, (int)m->col, (int)m->row, 10);
            continue;
        }
        n = gTeamSel->rows[s] * TS_COLS;
        for (k = 0; k < n && cell < 0; k++) { /* its own cell first */
            if (gTeamSel->cells[s][k].id == c && ChrGrid_IsSelectable(gTeamSel->cells[s], k)) {
                cell = k;
            }
        }
        for (k = 0; k < n && cell < 0; k++) { /* else a cell whose form reel has it */
            TsCell *t = &gTeamSel->cells[s][k];
            for (f = 0; f < t->formCount && f < 7; f++) {
                if (t->id < TS_RANDOM && t->form[f] == c && ChrGrid_IsSelectable(gTeamSel->cells[s], k)) {
                    cell = k;
                    form = f;
                    break;
                }
            }
        }
        if (cell < 0) {
            printf("bt3: selpar: slot %d's favourite %d: not in this grid%c", (int)q, (int)c, 10);
            continue;
        }
        m->col = cell % TS_COLS;
        m->row = cell / TS_COLS;
        m->form = form >= 0 ? form : 0;
        if (form >= 0) {
            sTsPar.st[q] = TS_PAR_FORM; /* (as X on that cell: its reel, on the favourite's form) */
        }
        if (q >> 1 == gTeamSel->side[s]->cur) { /* (presentation: TeamSel_Init's reel and portrait were the old cursor's) */
            TeamSel_SetChips(s);
            gTeamSel->side[s]->chara = gTeamSel->side[s]->chip[0][m->col];
            sTsV1.have[s] = TS_V1_NONE;
        }
        printf("bt3: selpar: slot %d starts on its favourite: character %d (cell %d, form %d), costume %d%s%c", (int)q, (int)c, (int)cell, (int)form,
               (int)cos + 1, dmg ? " battle-damaged" : "", 10);
    }
    {   /* (fixb13b, testing only) BT3_TEST_SEL_RANDOM=<mask of game slots>: those players' cursors start on the Random cell (the
           same value on every copy of the test: it is the game's state). Only with a local meeting point (BT3_RELAY_URL
           ws://127.0.0.1:...). */
        extern int Port_ViewEnv(const char *name, int def);
        extern int Port_TestLocalRelay(void); /* port/src/gs/net_relay4.c */
        s32 mask = Port_TestLocalRelay() ? Port_ViewEnv("BT3_TEST_SEL_RANDOM", 0) : 0;
        for (q = 0; q < TS_V1_QUADS; q++) {
            s32 s = q & 1, n = gTeamSel->rows[s] * TS_COLS;
            if (!(mask & (1 << q)) || Port_NetSlotKind(q) != 0) {
                continue;
            }
            for (k = 0; k < n; k++) {
                if (gTeamSel->cells[s][k].id == TS_RANDOM) {
                    TS_PAR_M(q).col = k % TS_COLS;
                    TS_PAR_M(q).row = k / TS_COLS;
                    TS_PAR_M(q).form = 0;
                    sTsPar.st[q] = TS_PAR_GRID;
                    printf("bt3: selpar: (test) slot %d starts on the Random cell %d%c", (int)q, (int)k, 10);
                    break;
                }
            }
        }
    }
}

static void TeamSel_PortV1Init(void) {
    s32 q, need = 2 * (TS_V1_PAIR_FILE + TS_V1_PAIR_RES), free0, large0, heap;

    memset(&sTsV1, 0, sizeof(sTsV1));
    memset(&sTsPar, 0, sizeof(sTsPar));
    memset(&sTsMap, 0, sizeof(sTsMap)); /* (part 285) */
    memset(&sTsClk, 0, sizeof(sTsClk)); /* (part 294b) */
    TeamSel_PortV2End(); /* (part 215: nothing of an earlier select's View 2 can be up here; to be sure) */
    memset(&sTsV2, 0, sizeof(sTsV2));
    sTsV1.trace = TeamSel_PortV1Env("BT3_TRACE_SELV1", 0);
    if ((TeamSel_PortV1Env("BT3_SEL_V1", 0) == 0 && TeamSel_PortV1Env("BT3_SEL_PAR", 0) == 0) || !PortTt_TeamActive() ||
        PortTt_TeamFfa() ||
        PortTt_TeamMaxEver(0) > 2 || PortTt_TeamMaxEver(1) > 2) {
        return; /* (2 vs 2 only: the online select's) */
    }
    free0 = Heap_GetFreeSize();
    large0 = (s32)Heap_GetLargestFree();
    heap = large0 >= need + 0x100000; /* the game's heap while it has room (1 MB to spare), else the port's region */
    for (q = 0; q < TS_V1_QUADS; q++) {
        sTsV1.have[q] = TS_V1_NONE;
        if (q < TEAMSEL_SIDES) {
            sTsV1.file[q] = gTeamSel->faceFile[q];
            sTsV1.res[q] = gTeamSel->faceRes[q];
            sTsV1.have[q] = gTeamSel->side[q]->chara; /* (loaded just now, as the game does) */
            continue;
        }
        sTsV1.own[q] = 1;
        if (heap) {
            sTsV1.file[q] = Heap_Alloc(TS_V1_PAIR_FILE, 0x40, 0, 2);
            sTsV1.res[q] = Heap_Alloc(TS_V1_PAIR_RES, 0x20, 0, 2);
        } else {
            sTsV1.file[q] = (void *)Port_GameBigAlloc(TS_V1_PAIR_FILE);
            sTsV1.res[q] = (MTexRes *)Port_GameBigAlloc(TS_V1_PAIR_RES);
        }
        if (sTsV1.file[q] == NULL || sTsV1.res[q] == NULL) {
            printf("bt3: selv1: no memory for the portraits: Vista 1 off%c", 10);
            for (q = TEAMSEL_SIDES; q < TS_V1_QUADS; q++) {
                if (sTsV1.file[q] != NULL) {
                    Heap_Free(sTsV1.file[q]);
                }
                if (sTsV1.res[q] != NULL) {
                    Heap_Free(sTsV1.res[q]);
                }
            }
            memset(&sTsV1, 0, sizeof(sTsV1));
            return;
        }
    }
    sTsV1.on = 1;
    sTsV1.me = TeamSel_PortV1Env("BT3_SEL_V1_ME", 0) & 3;
    if (Port_NetMeshCopies() == 4) { /* (part 191) a session of 4 copies: my slot is the session's */
        sTsV1.me = Port_NetMe() & 3;
    }
    sTsV1.slot = TS_V1_QUADS - 1;
    {   /* (part 182, the user) the online select has no custom characters: the grid's last rows without a character (the
           custom characters' row, its "computer" cell, after the locked ones) are not there, so the cursor wraps from the
           first row to the last row of characters and back; a remembered cursor on such a row goes to the first one */
        s32 s, j, k;
        for (s = 0; s < TEAMSEL_SIDES; s++) {
            s32 rows = gTeamSel->rows[s], real = 0;
            while (rows > 1 && !real) {
                for (k = 0; k < TS_COLS; k++) {
                    real |= gTeamSel->cells[s][(rows - 1) * TS_COLS + k].id < TS_RANDOM;
                }
                if (!real) {
                    rows--;
                }
            }
            if (rows == gTeamSel->rows[s]) {
                continue;
            }
            printf("bt3: selv1: side %d's grid: %d rows -> %d (no row without a character)%c", (int)s, (int)gTeamSel->rows[s],
                   (int)rows, 10);
            gTeamSel->rows[s] = rows;
            for (j = 0; j < TS_MEMBER_MAX; j++) {
                TsMember *m = &gTeamSel->side[s]->member[j];
                if (m->row < rows) {
                    continue;
                }
                m->row = 0;
                m->col = s;
                ChrGrid_FixCursor(gTeamSel->cells[s], &m->col, &m->row, rows);
                if (j == gTeamSel->side[s]->cur) { /* (TeamSel_Init's reel and portrait were this cursor's) */
                    TeamSel_SetChips(s);
                    gTeamSel->side[s]->chara = gTeamSel->side[s]->chip[0][m->col];
                    sTsV1.have[s] = TS_V1_NONE;
                }
            }
        }
    }
    if (TeamSel_PortV1Env("BT3_SEL_PAR", 0) != 0) { /* (part 181) the four parallel picks */
        s32 s, k;
        sTsPar.on = 1;
        sTsPar.me = getenv("BT3_SEL_V1_ME") != NULL ? sTsV1.me : -1;
        if (Port_NetMeshCopies() == 4) { /* (part 191) the per-player view and the END step */
            extern int Port_NetSession(void), Port_NetSessionRule(int which); /* port/src/gs/net.c */
            sTsPar.net = 1;
            sTsPar.me = sTsV1.me;
            {   /* (part lobbyfull) a code lobby with CPU / empty places: an empty place is confirmed with nobody from the start
                   (its side ends with one member); the CPUs' level is the room's (the battle reads the save's CPU strength,
                   rule[1]: the session's own save, the same on every copy) */
                extern int Port_NetSlotKind(int g), Port_NetLobbyCpuLevel(void);
                for (k = 0; k < TS_V1_QUADS; k++) {
                    if (Port_NetSlotKind(k) == 2) {
                        sTsPar.st[k] = TS_PAR_DONE;
                        TS_PAR_M(k).chara = -1;
                    }
                }
                if (Port_NetLobbyCpuLevel() >= 0) {
                    gSaveData->rule[1] = Port_NetLobbyCpuLevel();
                }
                printf("bt3: selpar: places %d %d %d %d (0 a player, 1 a CPU the host chooses, 2 nobody); CPU level %d%c", (int)Port_NetSlotKind(0),
                       (int)Port_NetSlotKind(1), (int)Port_NetSlotKind(2), (int)Port_NetSlotKind(3), (int)Port_NetLobbyCpuLevel(), 10);
            }
            TeamSel_PortParFavInit(); /* (fixb13) the players' favourites preselected */
            {   /* (part randsel) a lobby fight sent everybody here: who, said on the screen for 4 s */
                extern int Port_NetLobbyAskWhat(void), Port_NetLobbyAskTake(char *name, int max);
                if (Port_NetLobbyAskWhat() == 2) {
                    Port_NetLobbyAskTake(sTsAskName, (int)sizeof(sTsAskName));
                    sTsAskT = 240;
                }
            }
            if (Port_NetSession() && Port_NetSessionRule(10) > 0) { /* (part 294b) the select's clock, when switched on */
                sTsClk.on = 1;
                sTsClk.total = Port_NetSessionRule(10) * 60;
                for (k = 0; k < TS_V1_QUADS; k++) {
                    sTsClk.left[k] = sTsClk.total;
                }
                printf("bt3: selclock: on: %d s (%d frames) for each player to choose a character%c", (int)Port_NetSessionRule(10),
                       (int)sTsClk.total, 10);
            }
        }
        sTsPar.trace = TeamSel_PortV1Env("BT3_TRACE_SELPAR", 0);
        for (s = 0; s < TEAMSEL_SIDES; s++) {
            sTsPar.shownKey[s] = gTeamSel->side[s]->member[0].row; /* (TeamSel_Init's reels: the leaders' rows) */
            for (k = 0; k < TS_COLS; k++) {
                sTsPar.chipSt[s][k] = -1;
            }
        }
        if (sTsPar.net) {
            printf("bt3: selpar: on: 4 parallel picks in a session of 4 copies: my slot %d (my controller 1), its own END; "
                   "the rival roster hidden%c", (int)sTsPar.me, 10);
        } else {
            printf("bt3: selpar: on: 4 parallel picks, slot q = controller q + 1 (my slot %d)%c", (int)sTsPar.me, 10);
        }
        TeamSel_PortV2Init(); /* (part 215: View 2, SELECT) */
    }
    {
        char *t = getenv("BT3_SEL_V1_TEST"); /* every[,start[,frames]]: the 4 quadrants show 4 new characters every
                                                `every` frames from `start`, for `frames` frames (then they stay) */
        if (t != NULL) {
            sTsV1.testEvery = atoi(t);
            while (*t != 0 && *t != ',') {
                t++;
            }
            if (*t == ',') {
                sTsV1.testStart = atoi(++t);
                while (*t != 0 && *t != ',') {
                    t++;
                }
                if (*t == ',') {
                    sTsV1.testFrames = atoi(++t);
                }
            }
        }
    }
    if (sTsV1.trace) {
        printf("bt3: selv1: on (my quadrant %d): heap free %d largest %d before; 2 more portrait pairs (%d bytes) from the %s: heap free %d "
               "largest %u after; port region %u KB%c",
               (int)sTsV1.me, (int)free0, (int)large0, (int)need, heap ? "game heap" : "port region", (int)Heap_GetFreeSize(),
               (unsigned)Heap_GetLargestFree(), Port_LowTopKB(), 10);
    }
}

/* TeamSel_Term: the two buffers of this view back; a load in progress dropped (its buffer is about to go). */
static void TeamSel_PortV1Term(void) {
    s32 q;

    TeamSel_PortV2End(); /* (part 215: View 2's viewer given back, if it is still up) */
    memset(&sTsV2, 0, sizeof(sTsV2));
    if (!sTsV1.on) {
        return;
    }
    if (gTeamSel->faceState != TEAMSEL_LOAD_IDLE) {
        File_CancelRequests();
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (sTsV1.own[q]) {
            Heap_Free(sTsV1.file[q]); /* (Heap_Free gives a port region block back to the port) */
            Heap_Free(sTsV1.res[q]);
        }
    }
    if (sTsV1.trace) {
        printf("bt3: selv1: off: heap free %d largest %u, port region %u KB%c", (int)Heap_GetFreeSize(),
               (unsigned)Heap_GetLargestFree(), Port_LowTopKB(), 10);
    }
    memset(&sTsV1, 0, sizeof(sTsV1));
    memset(&sTsPar, 0, sizeof(sTsPar));
    memset(&sTsMap, 0, sizeof(sTsMap)); /* (part 285) */
    memset(&sTsClk, 0, sizeof(sTsClk)); /* (part 294b) */
}

/* TeamSel_Run, in place of TeamSel_UpdateFaceLoad: the loader of the 4 portraits. One quadrant at a time, in turn,
   whichever has a character other than the one it holds; it shares the file queue with the stage picture's loader as
   the game's own does (faceState: neither starts while the other works). A quadrant whose character changes during
   its load starts again with the new one. A load finishes in the same frame when the file is ready (PC). */
static void TeamSel_PortV1Load(void) {
    s32 q, n, size;
    MTexRes *res;

    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 w = TeamSel_PortV1WantOf(q);
        if (w != sTsV1.want[q]) {
            sTsV1.want[q] = w;
            sTsV1.alpha[q] = 0;
            sTsV1.changeFrame = sTsV1.frame;
            sTsV1.said = 0;
        }
    }
    sTsV1.frame++;
    if (sTsV1.trace >= 3 && sTsV1.frame == 60) { /* (testing: the movies' clip names, once) */
        extern void Port_FlashDumpClips(void *flash, s32 what);
        for (n = 0; n < TEAMSEL_FLASH_NUM; n++) {
            Port_FlashDumpClips(&gTeamSel->flash[n], n);
        }
    }
    for (n = 0; n < 16; n++) {
        switch (gTeamSel->faceState) {
        case TEAMSEL_LOAD_IDLE:
            if (gTeamSel->stageState != TEAMSEL_LOAD_IDLE || (gTeamSel->flags & TEAMSEL_LEAVING) ||
                ColorFade_IsFadingOut()) {
                return;
            }
            for (q = 1; q <= TS_V1_QUADS; q++) {
                s32 k = (sTsV1.slot + q) % TS_V1_QUADS;
                if (sTsV1.want[k] != sTsV1.have[k]) {
                    break;
                }
            }
            if (q > TS_V1_QUADS) {
                if (!sTsV1.said && sTsV1.trace) {
                    sTsV1.said = 1;
                    printf("bt3: selv1: all 4 shown (%d %d %d %d), %d frames after the last change%c", (int)sTsV1.want[0],
                           (int)sTsV1.want[1], (int)sTsV1.want[2], (int)sTsV1.want[3],
                           (int)(sTsV1.frame - sTsV1.changeFrame), 10);
                }
                return;
            }
            sTsV1.slot = (sTsV1.slot + q) % TS_V1_QUADS;
            gTeamSel->faceState = TEAMSEL_LOAD_REQUEST;
            break;
        case TEAMSEL_LOAD_REQUEST:
            sTsV1.loadId = sTsV1.want[sTsV1.slot];
            if (sTsV1.loadId < 0) {
                sTsV1.have[sTsV1.slot] = sTsV1.loadId;
                gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
                break;
            }
            File_CancelRequests();
            File_Request(sTsV1.loadId + TS_FACE_FILE, sTsV1.file[sTsV1.slot], TS_V1_PAIR_FILE);
            sTsV1.reqFrame = sTsV1.frame;
            gTeamSel->faceState = TEAMSEL_LOAD_READ;
            break;
        case TEAMSEL_LOAD_READ:
            if (sTsV1.want[sTsV1.slot] != sTsV1.loadId) {
                File_CancelRequests(); /* (the cursor moved on: that portrait is not wanted any more) */
                gTeamSel->faceState = TEAMSEL_LOAD_REQUEST;
                break;
            }
            {   /* (the queue takes a step a call: open, read, close; a loose file on the PC is ready at once) */
                s32 r, done = 0;
                for (r = 0; r < 8 && !done; r++) {
                    done = File_UpdateRequests();
                }
                if (!done) {
                    return;
                }
            }
            gTeamSel->faceState = TEAMSEL_LOAD_UNPACK;
            break;
        case TEAMSEL_LOAD_UNPACK:
            size = 0;
            Sprite_Unpack(sTsV1.file[sTsV1.slot], sTsV1.res[sTsV1.slot], &size);
            if (sTsV1.trace) { /* (the unpacked picture, before its offsets become addresses: the same bytes for the
                                  same character in any buffer) */
                u32 h = 0x811C9DC5u;
                s32 i;
                const u8 *b = (const u8 *)sTsV1.res[sTsV1.slot];
                for (i = 0; i < size && i < TS_V1_PAIR_RES; i += 2) {
                    h = (h ^ b[i]) * 0x01000193u;
                }
                if (sTsV1.loadId < 0xA8 && sTsV1.sum[sTsV1.loadId] != 0 && sTsV1.sum[sTsV1.loadId] != h) {
                    printf("bt3: selv1: MISMATCH: quadrant %d character %d: its file reads other bytes than the first time%c",
                           (int)sTsV1.slot, (int)sTsV1.loadId, 10);
                } else if (sTsV1.loadId < 0xA8) {
                    sTsV1.sum[sTsV1.loadId] = h;
                }
                if (sTsV1.trace >= 2) {
                    printf("bt3: selv1: quadrant %d character %d loaded in %d frames (%d bytes unpacked)%c", (int)sTsV1.slot,
                           (int)sTsV1.loadId, (int)(sTsV1.frame - sTsV1.reqFrame), (int)size, 10);
                }
            }
            res = sTsV1.res[sTsV1.slot];
            Res_RelocateOffsets(&res, res, res);
            sTsV1.have[sTsV1.slot] = sTsV1.loadId;
            sTsV1.alpha[sTsV1.slot] = 0;
            gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
            break;
        default:
            gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
            break;
        }
    }
}

/* The crop of character `chara`'s render: the source square (u0, v0, side in texels). */
static void TeamSel_PortV1Crop(s32 chara, s32 *u0, s32 *v0, s32 *size) {
    s32 i, dy = TS_V1_DY, zoom = 100;
    static s32 envDy = -999;

    if (envDy == -999) {
        envDy = TeamSel_PortV1Env("BT3_SEL_V1_DY", -998); /* (testing: another first row for every character) */
    }
    if (envDy != -998) {
        dy = envDy;
    }

    for (i = 0; kTsV1Crop[i][0] >= 0; i++) {
        if (kTsV1Crop[i][0] == chara) {
            dy = kTsV1Crop[i][1];
            zoom = kTsV1Crop[i][2] > 0 ? kTsV1Crop[i][2] : 100;
            break;
        }
    }
    *size = 256 * 100 / zoom;
    *u0 = 128 - *size / 2;
    *v0 = dy;
}

/* TeamSel_Draw, after the stage pictures and before the movies (so the reels and bars stay on top): the 4 portraits,
   each inside its quadrant. On a wide screen they keep to the line between the two teams, as the game's two big pictures
   do there (port/src/gs_marker.c, the user's choice), and their name bars go against their side's edge as the game's. */
static void TeamSel_PortV1DrawPortraits(void) {
    TsV1Spr spr[2 * TS_V1_STRIPS + 2];
    s32 q, prev = Port_MenuPart(4); /* (PORT_MENU_CENTER_ALL) */

    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 u0, v0, size, x0, y0, dw, dh, du0, du1, dv0, dv1;

        if (sTsV1.want[q] < 0 || sTsV1.have[q] != sTsV1.want[q] || gTeamSel->faceMask != 0) {
            continue;
        }
        sTsV1.alpha[q] += 10;
        if (sTsV1.alpha[q] > 0x80) {
            sTsV1.alpha[q] = 0x80;
        }
        TeamSel_PortV1Crop(sTsV1.want[q], &u0, &v0, &size);
        /* the crop square (`size` texels) is dw pixels wide; the quadrant shows its rows from v0 down to its foot (the
           name band over the first ones) */
        dw = 256 * TS_V1_SCALE / 1000;
        dh = dw;
        x0 = (q & 1) * TS_V1_QW + (TS_V1_QW - dw) / 2;
        y0 = TS_V1_TOP + (q >> 1) * TS_V1_QH;
        du0 = u0;
        du1 = u0 + size;
        dv0 = v0;
        dv1 = v0 + TS_V1_QH * size / dh;
        /* (part 182, the user) each portrait goes on behind its roster to the screen's edge, as the game's two big
           pictures: the leaders' up to the top line, the partners' down to the bottom one (their quadrant's crop is the
           same; while the teams are chosen the rosters cover most of the new part, and the "VS" after the stage, with the
           rosters gone, shows them uncut instead of ending at the quadrant's edge) */
        {
            /* (whole steps of texels that are whole pixels too: the quadrant's part keeps its exact place) */
            s32 a = dh, b = size, t, ext;
            while (b != 0) {
                t = a % b;
                a = b;
                b = t;
            }
            t = size / a;
            if ((q >> 1) == 0) {
                ext = y0 * size / dh < dv0 ? y0 * size / dh : dv0;
                ext -= ext % t;
                if (ext > 0) {
                    dv0 -= ext;
                    y0 -= ext * dh / size;
                }
            } else {
                ext = ((TS_V1_PAGE_H - (y0 + TS_V1_QH)) * size + dh - 1) / dh;
                ext += (t - ext % t) % t; /* (rounded up: past the bottom line is off the page) */
                if (ext > 512 - dv1) {
                    ext = (512 - dv1) - (512 - dv1) % t;
                }
                if (ext > 0) {
                    dv1 += ext;
                }
            }
        }
        /* texels outside the render are not drawn: the rectangle shrinks with them */
        if (du0 < 0) {
            x0 += (0 - du0) * dw / size;
            du0 = 0;
        }
        if (du1 > 256) {
            du1 = 256;
        }
        if (dv0 < 0) {
            y0 += (0 - dv0) * dh / size;
            dv0 = 0;
        }
        if (dv1 > 512) {
            dv1 = 512;
        }
        {
            /* the picture in vertical strips: the outer TS_V1_FADE pixels of each side in TS_V1_STRIPS steps of alpha
               (a sprite has one colour: no gradient), so the sides fade out instead of ending in a hard edge */
            s32 X0 = x0, X1 = x0 + (du1 - du0) * dw / size, n = 0, k, a = sTsV1.alpha[q] > 0 ? sTsV1.alpha[q] : 1;
            s32 fade = TS_V1_FADE < (X1 - X0) / 3 ? TS_V1_FADE : (X1 - X0) / 3;

            memset(spr, 0, sizeof(spr));
            for (k = 0; k < 2 * TS_V1_STRIPS + 1; k++) {
                s32 sx0, sx1, sa;
                if (k < TS_V1_STRIPS) {
                    sx0 = X0 + fade * k / TS_V1_STRIPS;
                    sx1 = X0 + fade * (k + 1) / TS_V1_STRIPS;
                    sa = a * (2 * k + 1) / (2 * TS_V1_STRIPS);
                } else if (k == TS_V1_STRIPS) {
                    sx0 = X0 + fade;
                    sx1 = X1 - fade;
                    sa = a;
                } else {
                    s32 j = 2 * TS_V1_STRIPS - k; /* (TS_V1_STRIPS - 1 .. 0, the outermost last) */
                    sx0 = X1 - fade * (j + 1) / TS_V1_STRIPS;
                    sx1 = X1 - fade * j / TS_V1_STRIPS;
                    sa = a * (2 * j + 1) / (2 * TS_V1_STRIPS);
                }
                if (sx1 <= sx0) {
                    continue;
                }
                spr[n].flags = 1; /* LOAD_SPR_DRAW */
                spr[n].x0 = sx0;
                spr[n].x1 = sx1;
                spr[n].y0 = y0;
                spr[n].y1 = y0 + (dv1 - dv0) * dh / size;
                spr[n].u0 = du0 + (sx0 - X0) * (du1 - du0) / (X1 - X0);
                spr[n].u1 = du0 + (sx1 - X0) * (du1 - du0) / (X1 - X0);
                spr[n].v0 = dv0;
                spr[n].v1 = dv1;
                spr[n].r = spr[n].g = spr[n].b = 0x80;
                spr[n].a = sa > 0 ? sa : 1;
                n++;
            }
            spr[n].flags = 2; /* LOAD_SPR_END */
            if (n > 0) {
                Sprite_DrawList(sTsV1.res[q], 0, 0, spr);
            }
        }
    }
    Port_MenuPart(prev);
}

/* The names: the GAME'S OWN name and form bars (movie 0's mc_name_plate_l / _r, mc_form_plate_l / _r and the text clips
   on them: team A's blue ones, team B's red ones, the game's letters and lines), moved to the top of each quadrant, the
   form bar smaller (the user: keep it, smaller, the name the most visible). The movie has one pair a side: the leaders'
   are drawn with the movie (TeamSel_PortV1Bars(.., 0) before it), and the movie is drawn once more with only those
   clips shown for the partners (TeamSel_PortV1PartnerPass). */
#define TS_V1_BAR_X 0     /* the bars keep their x (against their side's edge); only their line changes */
#define TS_V1_NAME_H 29   /* the name bar's height: the form bar starts there */
#define TS_V1_FORM_K 0.6f /* the form bar and its letters at 60 % */
#define TS_V1_FORM_DX 52  /* the form bar (242 wide) at 60 % about its middle: 48 pixels back to its side's edge, + 4 past it (its
                             cut outer end off the screen, as the name bar's)  */
#define TS_V1_FORM_H 24   /* the form bar's place over the quadrant's foot (its 19 lines at 60 %, clear of the roster below) */
#define TS_V1_LINE_A 3    /* the black line between the two halves: 3 lines over the halves' border, 3 under it (the
                             movie's line between the columns is as thick); the partners' bars start under it */
#define TS_V1_LINE_B 3
extern void Flash_ClipSetScale(MFlash *flash, MFlashRef *ref, f32 x, f32 y);
extern void Flash_ClipGetPos(MFlash *flash, MFlashRef *ref, s32 *x, s32 *y);
extern void TextBox_SetMaxSize(MTextBox *box, s32 w, s32 h);
extern s32 Font_GetWidth(u16 *str);
extern s32 Font_GetHeight(u16 *str);
static const char *const kTsV1Clip[2][4] = {
    {"mc_name_plate_l", "mc_form_plate_l", "mc_name_text_l", "mc_form_text_l"},
    {"mc_name_plate_r", "mc_form_plate_r", "mc_name_text_r", "mc_form_text_r"},
};

/* The bars of side `side` for its member `member` (0 the leader, 1 the partner): shown with that quadrant's character
   (hidden with none), at the top of the quadrant. */
static void TeamSel_PortV1Bars(MFlash *flash, s32 side, s32 member) {
    MFlashRef ref;
    s32 q = side + 2 * member, chara = sTsV1.want[q], k, on, x, y;
    s32 yt = TS_V1_TOP + member * TS_V1_QH + member * TS_V1_LINE_B; /* the quadrant's top (the partners' below the line) */

    on = chara >= 0 && gTeamSel->faceMask == 0;
    if (!sTsV1.boxes) { /* (each quadrant its own boxes, set up as the game's of that side: TeamSel_Init) */
        sTsV1.boxes = 1;
        for (k = 0; k < TS_V1_QUADS; k++) {
            /* (part 179) drawn at once, where the movie draws its clip (TextBox_SetUnk80 0: no wait for the end of the
               frame's font queue): each line in its bar's layer, so a later movie's window (the Custom Select / Select
               Color panels over the leaders' quadrants) covers the bar AND its letters, as the game's other screens */
            TextBox_Init(&sTsV1.nameBox[k], gTeamSel->nameText, (k & 1) + 1);
            TextBox_SetUnk80(&sTsV1.nameBox[k], 0);
            TextBox_Init(&sTsV1.formBox[k], gTeamSel->formText, (k & 1) + 3);
            TextBox_SetUnk80(&sTsV1.formBox[k], 0);
        }
    }
    if (sTsV1.barY[0] == 0) { /* (where the movie puts them: measured once) */
        Flash_FindLabel(flash, NULL, "mc_name_plate_l", &ref);
        Flash_ClipGetPos(flash, &ref, &x, &y);
        sTsV1.barY[0] = y != 0 ? y : 291;
        Flash_FindLabel(flash, NULL, "mc_form_plate_l", &ref);
        Flash_ClipGetPos(flash, &ref, &x, &y);
        sTsV1.barY[1] = y != 0 ? y : 323;
        if (sTsV1.trace) {
            printf("bt3: selv1: the game's name bar at line %d, form bar at line %d%c", (int)sTsV1.barY[0],
                   (int)sTsV1.barY[1], 10);
        }
    }
    if (member == 0) { /* (part 179) how far the side's form line starts above its bar's middle (the clip of a bar is at
                          its middle; measured before this frame moves the bar: the movie's left side 11 lines, right
                          side 12 once its opening has played) */
        s32 py, ty;
        Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][1], &ref);
        x = py = 0;
        Flash_ClipGetPos(flash, &ref, &x, &py);
        Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][3], &ref);
        x = ty = 0;
        Flash_ClipGetPos(flash, &ref, &x, &ty);
        if (py != 0 && ty != 0 && py - ty != sTsV1.formGap[side]) {
            sTsV1.formGap[side] = py - ty;
            if (sTsV1.trace) {
                printf("bt3: selv1: side %d: form bar's middle at line %d, its line at %d%c", (int)side, (int)py, (int)ty,
                       10);
            }
        }
    }
    for (k = 0; k < 4; k++) {
        /* the name bar at the quadrant's top; the form bar (60 %, scaled about its middle) in its outer bottom corner (the
           user: left column bottom left, right column bottom right; never cut by the middle line or the screen edge) */
        s32 dy = (k & 1) ? yt + TS_V1_QH - TS_V1_FORM_H - sTsV1.barY[1] : yt - sTsV1.barY[0];
        s32 dx = (k & 1) ? (side ? TS_V1_FORM_DX : -TS_V1_FORM_DX) : 0;
        Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][k], &ref);
        Flash_ClipSetFlags(flash, &ref, 2, (u8)on);
        /* (a text clip draws its line at its own place: the line is moved instead, TextBox_AttachLine's x / y) */
        Flash_ClipSetOffset(flash, &ref, k < 2 ? dx : 0, k < 2 ? dy : 0);
        sTsV1.lineDx[k & 1] = 2 * dx; /* (its line sat at the bar's inner end: twice as far, to stay on the smaller bar) */
        sTsV1.lineDy[k & 1] = dy;
        if (k == 1) {
            Flash_ClipSetScale(flash, &ref, TS_V1_FORM_K, TS_V1_FORM_K);
        }
    }
    {
        u16 *str;
        const u32 *text = (const u32 *)gTeamSel->formText;
        s32 formDy = 0;
        Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][2], &ref);
        TextBox_AttachLine(flash, &ref, sTsV1.lineDx[0], sTsV1.lineDy[0], on ? chara : -1, &sTsV1.nameBox[q]);
        if (on && text != NULL) { /* (the form's letters at 60 % too: the box shrinks a text past its limits) */
            s32 maxH;
            str = (u16 *)((u8 *)text + ((text[chara + 1] >> 2) << 2));
            str = (u16 *)UiText_TranslateLine(text, chara, str);
            maxH = (s32)((f32)Font_GetHeight(str) * TS_V1_FORM_K);
            TextBox_SetMaxSize(&sTsV1.formBox[q], (s32)((f32)Font_GetWidth(str) * TS_V1_FORM_K), maxH);
            /* (part 179) the bar shrinks about its middle, the letters from their top line: the line's top goes to
               60 % of its distance above the bar's middle, as if the line had shrunk about the bar's middle too, so
               the letters keep the game's place in the middle of the bar (the user: they sat on its upper edge) */
            k = sTsV1.formGap[side] != 0 ? sTsV1.formGap[side] : 11;
            formDy = k - (s32)((f32)k * TS_V1_FORM_K + 0.5f);
        }
        Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][3], &ref);
        TextBox_AttachLine(flash, &ref, sTsV1.lineDx[1], sTsV1.lineDy[1] + formDy, on ? chara : -1, &sTsV1.formBox[q]);
    }
}

/* (the user) a black line between the leaders' half and the partners' half, as the movie's own line between the two
   columns: across the whole width (a backdrop's part on a wide screen), drawn after movie 0 (over the portraits and the
   leaders' bars, which end above it) and before the rosters. */
static void TeamSel_PortV1Divider(void) {
    TsV1Spr spr[2];

    memset(spr, 0, sizeof(spr));
    spr[0].flags = 1;
    spr[0].x0 = 0;
    spr[0].x1 = 512;
    spr[0].y0 = TS_V1_TOP + TS_V1_QH - TS_V1_LINE_A;
    spr[0].y1 = TS_V1_TOP + TS_V1_QH + TS_V1_LINE_B;
    spr[0].a = 0x80;
    spr[1].flags = 2;
    Port_MenuFill(1);
    Sprite_DrawList(NULL, 0, 0, spr);
    Port_MenuFill(0);
}

/* After movie 0 (part 179; part 177: after all the movies): movie 0 once more with only the bars shown, at the
   partners' quadrants; every clip's own visibility is given back after. */
static void TeamSel_PortV1PartnerPass(void) {
    MFlash *flash = &gTeamSel->flash[0];
    u8 *items = *(u8 **)((u8 *)flash->unk14[4] + 0); /* (Flash.clips: FlashClipList { items, count }) */
    u32 count = *(u32 *)((u8 *)flash->unk14[4] + 4), i;
    static u32 saved[160];
    MFlashRef ref;
    s32 side, k;

    if (gTeamSel->faceMask != 0) {
        /* (part 184, the user: the stage names sat behind their plate) while the portraits are hidden (the stage / music
           choice and the way back to the teams) every bar is off (TeamSel_PortV1Bars: faceMask), so there is nothing to
           draw; and the pass would draw again the movie's unnamed shapes, which it does not hide: the dark plate behind
           the stage's name, over the name. The leaders' places still go back for the next frame. */
        for (side = 0; side < TEAMSEL_SIDES; side++) {
            for (k = 0; k < 4; k++) {
                Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][k], &ref);
                Flash_ClipSetOffset(flash, &ref, 0, 0);
            }
        }
        return;
    }
    if (count > 160) {
        count = 160;
    }
    for (i = 0; i < count; i++) { /* (FlashClip: 0xE4 bytes, its flags at 0x44, FLASH_CLIP_VISIBLE 2; named clips only) */
        u32 *flags = (u32 *)(items + i * 0xE4 + 0x44);
        saved[i] = *flags;
        if (items[i * 0xE4] != 0) {
            *flags &= ~2u;
        }
    }
    for (side = 0; side < TEAMSEL_SIDES; side++) {
        TeamSel_PortV1Bars(flash, side, 1);
    }
    Port_MenuMovie(0);
    Flash_Draw(flash);
    for (i = 0; i < count; i++) {
        *(u32 *)(items + i * 0xE4 + 0x44) = saved[i];
    }
    for (side = 0; side < TEAMSEL_SIDES; side++) { /* (the leaders' places back for the next frame's update) */
        for (k = 0; k < 4; k++) {
            Flash_FindLabel(flash, NULL, (char *)kTsV1Clip[side][k], &ref);
            Flash_ClipSetOffset(flash, &ref, 0, 0);
        }
    }
}

/* (part 181) TeamSel_Draw, right after the partners' bars (movie 0's layer, under the Select Color panels): "Ready" in
   the inner bottom corner of each confirmed quadrant, in the duel menu's letters (port_ttmenu.c, as its "Press to
   join"). */
extern void PortTt_SelParText(f32 x, f32 mid, const char *s, f32 k, f32 alpha);
static void TeamSel_PortParDraw(void) {
    s32 q;

    if ((gTeamSel->flags & TEAMSEL_STAGE) || gTeamSel->faceMask != 0) {
        return;
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 m = q >> 1;
        f32 yt = (f32)(TS_V1_TOP + m * TS_V1_QH + m * TS_V1_LINE_B);
        if (sTsPar.net && Port_NetSlotKind(q) == 2) { /* (part lobbyfull) a lobby's empty place: no fighter there */
            PortTt_SelParText((q & 1) ? 256.0f + 64.0f : 256.0f - 64.0f, yt + (f32)TS_V1_QH * 0.5f, "No fighter", 0.8f, 0.7f);
            continue;
        }
        if (sTsPar.st[q] == TS_PAR_DONE) {
            PortTt_SelParText((q & 1) ? 256.0f + 64.0f : 256.0f - 64.0f, yt + (f32)TS_V1_QH - 24.0f, "Ready", 0.8f, 1.0f);
        }
        if (sTsPar.net && Port_NetSlotKind(q) == 1) { /* (part lobbyfull) a lobby's CPU: the host picks it, after his own */
            const char *s = sTsPar.st[q] == TS_PAR_DONE ? "CPU"
                          : sTsPar.me == Port_NetLobbyHostSlot() && sTsParDrv == q ? "CPU: you choose it" : "CPU (the leader chooses)";
            PortTt_SelParText((q & 1) ? 256.0f + 64.0f : 256.0f - 64.0f, yt + (f32)TS_V1_QH - 44.0f, s, 0.7f, 1.0f);
        }
    }
}

/* (part 244) The players' names in the select of the session, in the letters and colours of the fight HUD's names
   (port/src/bt3_hudinfo.c: the Battle font, white with the timer box's navy edge; never translated). Slot q = quadrant q
   (side q & 1, member q >> 1), the names from Bt3HudInfo_Name (the lobby's, a 2-copy match's, BT3_TEST_NAMES): no name,
   nothing drawn. Drawing only: nothing of the game's state is read but the select's own (the same on every copy) and
   nothing is written. */
extern int Bt3HudInfo_DrawName(int f, float x, float base, float cap, float maxw, int align, int alpha, float narrow);
/* (part puntos15; the owner: "en la selección de personajes, en las 2 vistas, debajo del nombre agregar el icono del rango
   del jugador, que no sea demasiado grande ... solo el rango, los puntos como tal no; y solo para Ranked") the rank icon
   (the online menu's letters, menu/port_screen.c Ps_Rank) under the player's name, small: only in a Ranked room of the
   matchmaker (gs/net_relay4.c Relay4_RankOfFighter: the Worker's start.ranks); a CPU, a guest, a player not ranked yet:
   nothing. Drawing only: nothing of the select's state is read but which name is drawn. */
extern int Relay4_RankOfFighter(int f);
extern void Ps_RankScreen(s32 rank, f32 cx, f32 cy, f32 w, f32 h, s32 alpha);
static f32 TeamSel_PortNameK(void);
#define TS_RANK_H 14.0f /* the icon's height (screen units): smaller than the names' line */
static void TeamSel_PortRank(s32 q, f32 cx, f32 cy) {
    s32 l = Relay4_RankOfFighter(q), r;
    r = l == 'Z' ? 0 : l == 'S' ? 1 : l == 'A' ? 2 : l == 'B' ? 3 : l == 'C' ? 4 : l == 'D' ? 5 : -1; /* PS_RANK_* */
    if (r >= 0) {
        Ps_RankScreen(r, cx, cy, TS_RANK_H / TeamSel_PortNameK(), TS_RANK_H, 0x80); /* (square on a stretched wide layout too) */
    }
}
extern s32 Port_View4NameAt(s32 q, f32 *x, f32 *y); /* menu_h_b.c: the feet in View 2's drawing */
extern int Port_MenusWide(void);
extern int Port_IsWide(void);
extern int Port_AspectMilli(void);
#define TS_NAME_CAP 12.0f   /* the names' capitals (page units): larger than the fight HUD's 9 on the select's big page */
#define TS_NAME_V1_GAP 8.0f /* View 1: from the middle line, as the character's name in its bar above */
#define TS_NAME_V1_BASE 44  /* View 1: the baseline under the name bar (29 high at the quadrant's top) */
#define TS_NAME_V2_DOWN 24.0f /* View 2: the baseline this far under the feet (the capitals clear of the shoes) */

/* The widescreen menu layout (menus_wide): these pieces are not narrowed by the renderer (measured on captures: they
   came out at the 4:3 page's places, stretched), so their letters are drawn at their true shape here and, in View 1,
   their place follows the name bars, which that layout keeps against their side's edge. 1 = the stretched layout. */
static f32 TeamSel_PortNameK(void) {
    return Port_MenusWide() && Port_IsWide() ? (f32)Port_AspectMilli() / 1333.333f : 1.0f;
}

/* View 1: under each quadrant's name bar, on the inner side as the character's name in it (the bar's letters end at
   the middle line on the left column, start there on the right): clear of "Ready" (inner bottom corner) and of the
   form bar (outer bottom corner). */
static void TeamSel_PortNamesV1(void) {
    s32 q;
    f32 k = TeamSel_PortNameK();

    if ((gTeamSel->flags & TEAMSEL_STAGE) || gTeamSel->faceMask != 0) {
        return;
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 m = q >> 1;
        f32 yt = (f32)(TS_V1_TOP + m * TS_V1_QH + m * TS_V1_LINE_B);
        if (q & 1) { /* (the right column's bars against the right edge: their inner end that much nearer to it) */
            Bt3HudInfo_DrawName(q, 512.0f - (256.0f - TS_NAME_V1_GAP) / k, yt + TS_NAME_V1_BASE, TS_NAME_CAP, 200.0f / k, 0, 0x80, 1.0f / k);
            TeamSel_PortRank(q, 512.0f - (256.0f - TS_NAME_V1_GAP) / k + TS_RANK_H * 0.5f / k, yt + TS_NAME_V1_BASE + 4.0f + TS_RANK_H * 0.5f); /* (part puntos15) */
        } else {
            Bt3HudInfo_DrawName(q, (256.0f - TS_NAME_V1_GAP) / k, yt + TS_NAME_V1_BASE, TS_NAME_CAP, 200.0f / k, 2, 0x80, 1.0f / k);
            TeamSel_PortRank(q, (256.0f - TS_NAME_V1_GAP) / k - TS_RANK_H * 0.5f / k, yt + TS_NAME_V1_BASE + 4.0f + TS_RANK_H * 0.5f); /* (part puntos15) */
        }
    }
}

/* View 2: centred under each model's feet, where View 2 drew it this frame (Port_View4NameAt: the 3D's own places on
   the 512 x 448 frame, which these pieces keep in either menu layout). */
static void TeamSel_PortNamesV2(void) {
    s32 q;
    f32 x, y, k = TeamSel_PortNameK();

    if ((gTeamSel->flags & TEAMSEL_STAGE) || gTeamSel->faceMask != 0) {
        return;
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (Port_View4NameAt(q, &x, &y)) {
            Bt3HudInfo_DrawName(q, x, y + TS_NAME_V2_DOWN, TS_NAME_CAP, 150.0f / k, 1, 0x80, 1.0f / k);
            TeamSel_PortRank(q, x, y + TS_NAME_V2_DOWN + 4.0f + TS_RANK_H * 0.5f); /* (part puntos15) */
        }
    }
}
#endif

#define TS_RES(n) \
    res = (MTexRes *)MPACK_AT(gTeamSel->res, n); \
    Res_RelocateOffsets(&res, res, res)

/* Loads and unpacks the screen (section `section` of archive 5), builds the grids and restores the last choices. */
void TeamSel_Init(s32 section) {
    MTexRes *res = NULL;
    s32 i;
    s32 j;

    gTeamSel = Heap_Alloc(sizeof(TeamSel), 0x20, 0, 2);
    memset(gTeamSel, 0, sizeof(TeamSel));
#ifdef PORT
    TeamSel_PortV1TestFight(); /* (part 177, testing: BT3_SEL_TT_FIGHT) */
#endif
    gTeamSel->pack = (u32 *)MPACK_AT(gMenuArc5, section);
    gTeamSel->res = Sprite_Unpack(gTeamSel->pack, NULL, NULL);
    TS_RES(47);
    gTeamSel->tex[0] = MTEX(res, 0);
    TS_RES(1);
    gTeamSel->tex[17] = MTEX(res, 0);
    gTeamSel->tex[16] = MTEX(res, 1);
    TS_RES(2);
    gTeamSel->tex[18] = MTEX(res, 1);
    TS_RES(3);
    gTeamSel->tex[20] = MTEX(res, 0);
    TS_RES(4);
    gTeamSel->tex[19] = MTEX(res, 0);
    TS_RES(5);
    gTeamSel->tex[9] = MTEX(res, 0);
    gTeamSel->tex[40] = MTEX(res, 1);
    if (gTsProgress->players == 1) {
        TS_RES(50);
        gTeamSel->tex[10] = MTEX(res, 0);
    }
    TS_RES(6);
    gTeamSel->tex[39] = MTEX(res, 0);
    TS_RES(7);
    gTeamSel->tex[38] = MTEX(res, 0);
    TS_RES(8);
    gTeamSel->tex[2] = MTEX(res, 1);
    gTeamSel->tex[4] = MTEX(res, 2);
    gTeamSel->tex[5] = MTEX(res, 4);
    gTeamSel->tex[6] = MTEX(res, 3);
    TS_RES(9);
    gTeamSel->tex[3] = MTEX(res, 1);
    gTeamSel->tex[1] = MTEX(res, 0);
    TS_RES(10);
    gTeamSel->tex[21] = MTEX(res, 0);
    TS_RES(11);
    gTeamSel->tex[24] = MTEX(res, 0);
    gTeamSel->tex[26] = MTEX(res, 1);
    gTeamSel->tex[25] = MTEX(res, 2);
    gTeamSel->tex[27] = MTEX(res, 3);
    TS_RES(12);
    gTeamSel->tex[47] = MTEX(res, 0);
    gTeamSel->tex[48] = MTEX(res, 1);
    if (gTsProgress->battleType == 2) {
        TS_RES(13);
        gTeamSel->tex[28] = MTEX(res, 0);
        gTeamSel->tex[31] = MTEX(res, 1);
        TS_RES(14);
        gTeamSel->tex[29] = MTEX(res, 0);
        gTeamSel->tex[30] = MTEX(res, 1);
    }
    Flash_Create(&gTeamSel->flash[0], MPACK_AT(gTeamSel->res, 15), gTeamSel->tex);
    Flash_Play(&gTeamSel->flash[0], 1);
    if (gTsProgress->battleType == 2) {
        TS_RES(16);
        gTeamSel->sideTex[0][9] = MTEX(res, 2);
        gTeamSel->sideTex[1][9] = MTEX(res, 2);
        gTeamSel->teamTex[0][2] = MTEX(res, 2);
        gTeamSel->teamTex[1][2] = MTEX(res, 2);
    }
    TS_RES(17);
    gTeamSel->sideTex[0][0] = MTEX(res, 0);
    gTeamSel->sideTex[0][2] = MTEX(res, 1);
    TS_RES(18);
    gTeamSel->sideTex[1][0] = MTEX(res, 0);
    gTeamSel->sideTex[1][2] = MTEX(res, 1);
    TS_RES(19);
    gTeamSel->sideTex[0][1] = MTEX(res, 1);
    gTeamSel->sideTex[0][4] = MTEX(res, 2);
    gTeamSel->sideTex[0][5] = MTEX(res, 4);
    gTeamSel->sideTex[0][6] = MTEX(res, 3);
    TS_RES(20);
    gTeamSel->sideTex[1][1] = MTEX(res, 1);
    gTeamSel->sideTex[1][4] = MTEX(res, 2);
    gTeamSel->sideTex[1][5] = MTEX(res, 4);
    gTeamSel->sideTex[1][6] = MTEX(res, 3);
    TS_RES(21);
    gTeamSel->sideTex[0][7] = MTEX(res, 0);
    gTeamSel->sideTex[1][7] = MTEX(res, 0);
    gTeamSel->tex[7] = MTEX(res, 0);
    TS_RES(22);
    gTeamSel->sideTex[0][3] = MTEX(res, 0);
    gTeamSel->sideTex[1][3] = MTEX(res, 0);
    TS_RES(23);
    gTeamSel->sideTex[0][10] = MTEX(res, 0);
    gTeamSel->sideTex[0][17] = MTEX(res, 1);
    gTeamSel->sideTex[1][10] = MTEX(res, 0);
    gTeamSel->sideTex[1][17] = MTEX(res, 1);
    gTeamSel->plateTex[0][4] = MTEX(res, 1);
    gTeamSel->plateTex[1][4] = MTEX(res, 1);
    gTeamSel->teamTex[0][3] = MTEX(res, 0);
    gTeamSel->teamTex[1][3] = MTEX(res, 0);
    Flash_Create(&gTeamSel->flash[3], MPACK_AT(gTeamSel->res, 24), gTeamSel->sideTex[0]);
    Flash_Play(&gTeamSel->flash[3], 1);
    Flash_Create(&gTeamSel->flash[4], MPACK_AT(gTeamSel->res, 25), gTeamSel->sideTex[1]);
    Flash_Play(&gTeamSel->flash[4], 1);
    TS_RES(48);
    gTeamSel->plateTex[0][9] = MTEX(res, 0);
    gTeamSel->plateTex[0][0] = MTEX(res, 1);
    TS_RES(49);
    gTeamSel->plateTex[1][9] = MTEX(res, 0);
    gTeamSel->plateTex[1][0] = MTEX(res, 1);
    TS_RES(26);
    gTeamSel->plateTex[0][7] = MTEX(res, 0);
    gTeamSel->plateTex[0][3] = MTEX(res, 1);
    TS_RES(27);
    gTeamSel->plateTex[1][7] = MTEX(res, 0);
    gTeamSel->plateTex[1][3] = MTEX(res, 1);
    TS_RES(28);
    gTeamSel->plateTex[0][2] = MTEX(res, 0);
    gTeamSel->plateTex[0][5] = MTEX(res, 1);
    gTeamSel->plateTex[1][2] = MTEX(res, 0);
    gTeamSel->plateTex[1][5] = MTEX(res, 1);
    TS_RES(29);
    gTeamSel->plateTex[0][6] = MTEX(res, 0);
    gTeamSel->plateTex[0][8] = MTEX(res, 1);
    gTeamSel->plateTex[1][6] = MTEX(res, 0);
    gTeamSel->plateTex[1][8] = MTEX(res, 1);
    TS_RES(30);
    gTeamSel->plateTex[0][10] = MTEX(res, 0);
    gTeamSel->plateTex[0][1] = MTEX(res, 1);
    TS_RES(31);
    gTeamSel->plateTex[1][10] = MTEX(res, 0);
    gTeamSel->plateTex[1][1] = MTEX(res, 1);
    Flash_Create(&gTeamSel->flash[5], MPACK_AT(gTeamSel->res, 32), gTeamSel->plateTex[0]);
    Flash_Play(&gTeamSel->flash[5], 1);
    Flash_Create(&gTeamSel->flash[6], MPACK_AT(gTeamSel->res, 33), gTeamSel->plateTex[1]);
    Flash_Play(&gTeamSel->flash[6], 1);
    TS_RES(34);
    gTeamSel->teamTex[0][0] = MTEX(res, 0);
    gTeamSel->teamTex[1][0] = MTEX(res, 0);
    TS_RES(35);
    gTeamSel->teamTex[0][8] = MTEX(res, 0);
    gTeamSel->teamTex[0][11] = MTEX(res, 1);
    gTeamSel->teamTex[0][10] = MTEX(res, 2);
    gTeamSel->teamTex[1][8] = MTEX(res, 0);
    gTeamSel->teamTex[1][11] = MTEX(res, 1);
    gTeamSel->teamTex[1][10] = MTEX(res, 2);
    TS_RES(36);
    gTeamSel->teamTex[0][9] = MTEX(res, 0);
    gTeamSel->teamTex[0][12] = MTEX(res, 1);
    gTeamSel->teamTex[1][9] = MTEX(res, 0);
    gTeamSel->teamTex[1][12] = MTEX(res, 1);
    Flash_Create(&gTeamSel->flash[1], MPACK_AT(gTeamSel->res, 37), gTeamSel->teamTex[0]);
    Flash_Play(&gTeamSel->flash[1], 1);
    Flash_Create(&gTeamSel->flash[2], MPACK_AT(gTeamSel->res, 38), gTeamSel->teamTex[1]);
    Flash_Play(&gTeamSel->flash[2], 1);
    {
        void *panel = MPACK_AT(gTeamSel->res, 53);

        ItemPanel_Init(panel, 0);
        ItemPanel_Init(panel, 1);
    }
    ItemHelp_Init(MPACK_AT(gTeamSel->res, 51));
    TS_RES(55);
    IconWin_Init(MPACK_AT(gTeamSel->res, 54), res);
    gTeamSel->unk3EA0 = MPACK_AT(gCommonRes->data[2], 2);
    gTeamSel->nameText = MPACK_AT(gTeamSel->res, 43);
    gTeamSel->formText = MPACK_AT(gTeamSel->res, 44);
    gTeamSel->chipPack = (u32 *)MPACK_AT(gTeamSel->res, 45);
    for (i = 0; i < TS_CELL_MAX; i++) {
        res = (MTexRes *)MPACK_AT(gTeamSel->chipPack, i + 1);
        Res_RelocateOffsets(&res, res, res);
    }
    gTeamSel->stagePack = (u32 *)MPACK_AT(gTeamSel->res, 46);
    for (i = 0; i < 38; i++) {
        res = (MTexRes *)MPACK_AT(gTeamSel->stagePack, i + 1);
        Res_RelocateOffsets(&res, res, res);
    }
#ifdef PORT
    {
        extern void Port_NetUnlockAll(void); /* src/battle/view_a_e.c (part 237): online, everything unlocked */
        Port_NetUnlockAll();
    }
#endif
    gTeamSel->stageIds = (s32 *)(MPACK_AT(gTeamSel->res, 39) + 0x10);
    gTeamSel->stageCount = TS_PACK_WORD(gTeamSel->res, 39);
#ifdef PORT
    sPortTsFullIds = NULL;
    if (PortTt_TeamActive()) {
        /* (part 207) the Tag Team menu's select without the stages it does not offer (port_ttmenu.c
           gPortTtStageNotOffered: World Tournament Stage - Noon / Evening). Taken out BEFORE the save's unlocks (which
           turn a locked stage's id into STGGRID_ID_LOCKED: after them a locked 4 / 27 could no longer be told apart and
           would stay as a locked cell): the list is copied without them, in the same order (its "Random" stays the
           last entry, which the draw leaves out), the cells after the last are empty (STGGRID_ID_EMPTY: the reel shows
           nothing there and the cursor never stops there), then the unlocks apply to the copy as to the game's list.
           A saved tt_stage that is one of them is not found: the select opens on "Random" (below). The full list, with
           its unlocks, is kept for the duel's remembered cell (checked below in the full list, as before). */
        extern s32 PortTt_StageOffered(s32 id);
        static s32 sTtIds[96], sTtFull[96];
        s32 n = gTeamSel->stageCount, k, m = 0, nf = n;
        for (k = 0; k < 96; k++) {
            sTtFull[k] = k < n ? gTeamSel->stageIds[k] : STGGRID_ID_EMPTY;
        }
        StgGrid_ApplyUnlocks(&nf, sTtFull);
        sPortTsFullIds = sTtFull;
        for (k = 0; k < n && k < 96; k++) {
            if (gTeamSel->stageIds[k] >= TS_STAGE_RANDOM || PortTt_StageOffered(gTeamSel->stageIds[k])) {
                sTtIds[m++] = gTeamSel->stageIds[k];
            }
        }
        for (k = m; k < 96; k++) {
            sTtIds[k] = STGGRID_ID_EMPTY;
        }
        gTeamSel->stageIds = sTtIds;
        gTeamSel->stageCount = m;
        if (getenv("BT3_TRACE_TTSTAGES") != NULL) { /* (testing) the list the Tag Team menu's select offers */
            printf("bt3: ttstages: %d entries (of %d), before the unlocks:", (int)m, (int)n);
            for (k = 0; k < m; k++) {
                printf(" %d", (int)sTtIds[k]);
            }
            printf("%c", 10);
        }
    }
#endif
    StgGrid_ApplyUnlocks(&gTeamSel->stageCount, gTeamSel->stageIds);
#ifdef PORT
    {
        /* PC build: the stages added from outside the disc, after the disc's, as in the duel's select (menu_c_e.c,
           which has the notes; this screen's list had been left without them: they were not offered in team and
           DP battles). After the save's unlocks; nothing of them is looked up in the save or written to it. Not in
           an online session. The list is ours, with whole rows: the reel reads rows of six. */
        extern int gPortStageReplaceCount, gPortReplaceOld[16], gPortReplaceNew[16];
        extern int Port_NetSession(void); /* port/src/gs/net.c */
        static s32 sAllIds[96];
        s32 extra = Port_NetSession() ? 0 : gPortExtraStageCount;
        s32 swaps = Port_NetSession() ? 0 : gPortStageReplaceCount;
        s32 n = gTeamSel->stageCount, k, r;
        sPortStageRows = TS_STAGE_COLS;
        sPortStagesAdded = extra > 0 || swaps > 0;
        if (extra > 0 || swaps > 0) {
            if (n > 64) {
                n = 64;
            }
            for (k = 0; k < 96; k++) {
                sAllIds[k] = k < n ? gTeamSel->stageIds[k] : STGGRID_ID_EMPTY;
            }
            for (k = 0; k < extra && n < 90; k++) {
                sAllIds[n++] = (s32)gPortExtraStages[k];
            }
            for (r = 0; r < swaps; r++) {
                for (k = 0; k < n; k++) {
                    if (sAllIds[k] == gPortReplaceOld[r]) {
                        sAllIds[k] = (s32)gPortReplaceNew[r];
                        break;
                    }
                }
            }
            gTeamSel->stageIds = sAllIds;
            gTeamSel->stageCount = n;
            sPortStageRows = (n + TS_STAGE_COLS - 1) / TS_STAGE_COLS;
            if (sPortStageRows < TS_STAGE_COLS) {
                sPortStageRows = TS_STAGE_COLS;
            }
        }
    }
#endif
    gTeamSel->bgmIds = (s32 *)(MPACK_AT(gTeamSel->res, 56) + 0x10);
    gTeamSel->bgmCount = TS_PACK_WORD(gTeamSel->res, 56);
    BgmList_ApplyUnlocks(&gTeamSel->bgmCount, gTeamSel->bgmIds);
    /* the last four entries of the list are not offered; the last one kept becomes "random" */
    gTeamSel->bgmCount -= 4;
    gTeamSel->bgmIds[gTeamSel->bgmCount - 1] = TS_BGM_RANDOM;
#ifdef PORT
    {
        /* PC build: the tracks added from outside the disc, after the disc's and before the "random" entry, as in
           the duel's select (menu_c_e.c; this screen's list had been left without them: they were not offered in
           team and DP battles). After the save's unlocks have been applied to the disc's list; nothing is looked up
           in the save or written to it. Not in an online session: both players must have the same list. */
        extern int Port_NetSession(void); /* port/src/gs/net.c */
        extern void Port_NameFontSheets(int stage, int song, int songLit);
        s32 added;
        PortSongs_Refresh(); /* songs converted from MP3 since the start join the list here (port/src/plat_songs.c) */
        added = Port_NetSession() ? 0 : gPortSongCount;
        sPortSongsAdded = 0;
        Port_NameFontSheets((int)(u32)gTeamSel->tex[39], (int)(u32)gTeamSel->tex[19], (int)(u32)gTeamSel->tex[20]);
        if (added > 0) {
            static s32 sBgmIds[72];
            s32 n = gTeamSel->bgmCount, k, last = gTeamSel->bgmIds[n - 1];
            if (n > 30) {
                n = 30;
            }
            if (added > PORT_SONG_MAX) {
                added = PORT_SONG_MAX;
            }
            for (k = 0; k < n - 1; k++) {
                sBgmIds[k] = gTeamSel->bgmIds[k];
            }
            for (k = 0; k < added; k++) {
                sBgmIds[n - 1 + k] = gPortSongOffsets[k];
            }
            n = n - 1 + added + 1;
            sBgmIds[n - 1] = last; /* the "random" entry stays last */
            gTeamSel->bgmIds = sBgmIds;
            gTeamSel->bgmCount = n;
            sPortSongsAdded = 1;
        }
    }
#endif
    gTeamSel->cells[0] = (TsCell *)(MPACK_AT(gTeamSel->res, 42) + 0x10);
    gTeamSel->masterCount[0] = TS_PACK_WORD(gTeamSel->res, 42);
    gTeamSel->cells[1] = gTeamSel->cells[0];
    gTeamSel->masterCount[1] = gTeamSel->masterCount[0];
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        s32 cols = TS_COLS;

        ChrGrid_Build(&gTeamSel->cellCount[i], gTeamSel->grid[i], &gTeamSel->masterCount[i], gTeamSel->cells[i],
                      &gTeamSel->customCount[i], gTeamSel->custom[i]);
        gTeamSel->masterCount[i] = gTeamSel->cellCount[i];
        gTeamSel->cells[i] = gTeamSel->grid[i];
        gTeamSel->rows[i] = gTeamSel->masterCount[i] / cols;
        if (gTeamSel->masterCount[i] % cols) {
            gTeamSel->rows[i]++;
        }
    }
    gTeamSel->faceFile[0] = Heap_Alloc(0x16800, 0x40, 0, 2);
    gTeamSel->faceFile[1] = Heap_Alloc(0x16800, 0x40, 0, 2);
    gTeamSel->faceRes[0] = Heap_Alloc(0x20800, 0x20, 0, 2);
    gTeamSel->faceRes[1] = Heap_Alloc(0x20800, 0x20, 0, 2);
    gTeamSel->stageFile = Heap_Alloc(0x3B800, 0x40, 0, 2);
    gTeamSel->stageRes[0] = Heap_Alloc(0x43000, 0x20, 0, 2);
    gTeamSel->stageRes[1] = Heap_Alloc(0x43000, 0x20, 0, 2);
    gTeamSel->side[0] = &gTeamSel->sideData[0];
    gTeamSel->side[1] = &gTeamSel->sideData[1];
    gTeamSel->stage = &gTeamSel->stageData;
    *(TsTeam *)gTeamSel->side[0] = gTsProgress->team[0];
    *(TsTeam *)gTeamSel->side[1] = gTsProgress->team[1];
#ifdef PORT
    Bt3Match_ClearRuntime(); /* (part 121: a fight of the Tag Team menu is set up again here, or the game's own is) */
    sPortTsHidden[0] = sPortTsHidden[1] = 0; /* (part 163: a new screen, every slot shown) */
    if (PortTt_TeamActive()) {
        TeamSel_PortTtLoad();
    }
#endif
    gTeamSel->players = gTsProgress->players;
    gTeamSel->battleType = gTsProgress->battleType;
    gTeamSel->dpLevel = gTsProgress->dpLevel;
    {
        /* two variables are needed to match: the original leaves a dead `li 6` beside the divisor */
        s32 cols = TS_STAGE_COLS;
        s32 rows = TS_STAGE_COLS;

        gTeamSel->stage->col = gTsProgress->stageCell % cols;
        gTeamSel->stage->row = gTsProgress->stageCell / rows;
    }
    for (i = 0; i < gTeamSel->bgmCount; i++) {
        if (gTeamSel->bgmIds[i] == gTsProgress->bgm) {
            gTeamSel->stage->bgmCursor = i;
        }
    }
    gTeamSel->faceState = TEAMSEL_LOAD_IDLE;
    if (gTeamSel->battleType == 2) {
        switch (gTeamSel->dpLevel) {
        case 0:
            gTeamSel->dpMax = 10;
            break;
        case 1:
            gTeamSel->dpMax = 15;
            break;
        case 2:
            gTeamSel->dpMax = 20;
            break;
        }
    }
    /* a remembered cursor on a cell that cannot be chosen any more goes back to column `side`, row 0 */
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        for (j = 0; j < TS_MEMBER_MAX; j++) {
            if (!ChrGrid_IsSelectable(gTeamSel->cells[i], gTeamSel->side[i]->member[j].col +
                                                           gTeamSel->side[i]->member[j].row * TS_COLS)) {
                memset(&gTeamSel->side[i]->member[j], 0, sizeof(TsMember));
                gTeamSel->side[i]->member[j].col = i;
#ifdef PORT
                if (PortTt_TeamActive()) {
                    continue; /* (the duel's remembered team is not the Tag Team menu's) */
                }
#endif
                gTsProgress->team[i].member[j] = gTeamSel->side[i]->member[j];
            }
        }
    }
#ifdef PORT
    /* (part 207) the duel's remembered cell is a cell of the full list: checked there, not in the Tag Team menu's
       shorter one (else entering the Tag Team menu would reset the duel's remembered stage) */
    if (!StgGrid_IsSelectable(PortTt_TeamActive() && sPortTsFullIds != NULL ? sPortTsFullIds : gTeamSel->stageIds,
                              gTsProgress->stageCell)) {
#else
    if (!StgGrid_IsSelectable(gTeamSel->stageIds, gTsProgress->stageCell)) {
#endif
        gTsProgress->stageCell = 0;
        gTeamSel->stage->col = 0;
        gTeamSel->stage->row = 0;
    }
#ifdef PORT
    if (PortTt_TeamActive()) {
        /* (part 148, the user) the Tag Team menu's select: its own last stage and music (tt_stage / tt_bgm in
           bt3_settings.txt, written when a fight leaves the select); with none saved (or not offered now), "Random" */
        s32 want = Port_Setting("tt_stage", TS_STAGE_RANDOM), cell = -1, rnd = -1, b;
        for (i = 0; i < gTeamSel->stageCount && i < sPortStageRows * TS_STAGE_COLS; i++) {
            if (!StgGrid_IsSelectable(gTeamSel->stageIds, i)) {
                continue;
            }
            if (gTeamSel->stageIds[i] == want && cell < 0) {
                cell = i;
            }
            if (gTeamSel->stageIds[i] == TS_STAGE_RANDOM && rnd < 0) {
                rnd = i;
            }
        }
        if (cell < 0) {
            cell = rnd;
        }
        if (cell >= 0) {
            gTeamSel->stage->col = cell % TS_STAGE_COLS;
            gTeamSel->stage->row = cell / TS_STAGE_COLS;
        }
        b = Port_Setting("tt_bgm", TS_BGM_RANDOM);
        gTeamSel->stage->bgmCursor = gTeamSel->bgmCount - 1; /* (the "random" entry is always the list's last) */
        for (i = 0; i < gTeamSel->bgmCount; i++) {
            if (gTeamSel->bgmIds[i] == b && b != TS_BGM_LOCKED) {
                gTeamSel->stage->bgmCursor = i;
                break;
            }
        }
        if (getenv("BT3_TRACE_TTMENU") != NULL) {
            printf("bt3: ttmenu: select opens on stage cell %d (id %d, saved %d) and music %d (id %d, saved %d); the duel's remembered: stage cell %d (id %d), music id %d%c", (int)cell,
                   (int)(cell >= 0 ? gTeamSel->stageIds[cell] : -1), (int)want, (int)gTeamSel->stage->bgmCursor,
                   (int)gTeamSel->bgmIds[gTeamSel->stage->bgmCursor], (int)b, (int)gTsProgress->stageCell,
                   (int)(gTsProgress->stageCell >= 0 && gTsProgress->stageCell < gTeamSel->stageCount ? gTeamSel->stageIds[gTsProgress->stageCell] : -1),
                   (int)gTsProgress->bgm, 10);
        }
    }
#endif
    TeamSel_SetChips(0);
    TeamSel_SetChips(1);
    TeamSel_SetStageChips();
    gTeamSel->side[0]->chara = gTeamSel->side[0]->chip[0][gTeamSel->side[0]->member[gTeamSel->side[0]->cur].col];
    gTeamSel->side[1]->chara = gTeamSel->side[1]->chip[0][gTeamSel->side[1]->member[gTeamSel->side[1]->cur].col];
    gTeamSel->stage->stage = gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + gTeamSel->stage->col];
    gTeamSel->stage->bgm = gTeamSel->stage->bgmCursor;
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        for (j = 0; j < TS_MEMBER_MAX; j++) {
            gTeamSel->side[i]->member[j].chara = -1;
        }
    }
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        File_LoadSync(gTeamSel->side[i]->chara + TS_FACE_FILE, gTeamSel->faceFile[i], 0x16800);
        Sprite_Unpack(gTeamSel->faceFile[i], gTeamSel->faceRes[i], NULL);
        res = gTeamSel->faceRes[i];
        Res_RelocateOffsets(&res, res, res);
        gTeamSel->tex[i ? 22 : 23] = MTEX(res, 0);
        gTeamSel->side[i]->flags |= TEAMSEL_SIDE_FACE_READY;
    }
#ifdef PORT
    TeamSel_PortV1Init(); /* (part 177: Vista 1, BT3_SEL_V1) */
    File_LoadSync(TS_STAGE_PICTURE(gTeamSel->stage->stage), gTeamSel->stageFile, 0x3B800);
#else
    File_LoadSync(gTeamSel->stage->stage + TS_STAGE_FILE, gTeamSel->stageFile, 0x3B800);
#endif
    Sprite_Unpack(gTeamSel->stageFile, gTeamSel->stageRes[gTeamSel->stageBuf], NULL);
    res = gTeamSel->stageRes[gTeamSel->stageBuf];
    Res_RelocateOffsets(&res, res, res);
    gTeamSel->bg[0] = res;
    gTeamSel->bg[1] = res;
    gTeamSel->stageState = TEAMSEL_LOAD_IDLE;
    gTeamSel->flags |= TEAMSEL_STAGE_READY;
    gTeamSel->bgAlpha[0] = 0x80;
    gTeamSel->bgAlpha[1] = 0;
    gTeamSel->stageBuf = 1;
    if (gTeamSel->bgmIds[gTeamSel->stage->bgm] == TS_BGM_RANDOM) {
        Bgm_Play(Rand_Range(9) + 0x10B1E);
    } else {
#ifdef PORT /* (a song added from outside the disc has a file id of its own) */
        Bgm_Play(PORT_BGM_FILE(gTeamSel->bgmIds[gTeamSel->stage->bgm]));
#else
        Bgm_Play(gTeamSel->bgmIds[gTeamSel->stage->bgm] + 0x10B16);
#endif
    }
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        TextBox_Init(&gTeamSel->nameBox[i], gTeamSel->nameText, i + 1);
        TextBox_SetUnk80(&gTeamSel->nameBox[i], 1);
        TextBox_Init(&gTeamSel->formBox[i], gTeamSel->formText, i + 3);
        TextBox_SetUnk80(&gTeamSel->formBox[i], 1);
    }
}

/* Frees the screen: the windows, the movies, the picture buffers and the work area. */
void TeamSel_Term(void) {
    s32 i;

#ifdef PORT
    gUiSongIdx = -1; /* drop the port's song-name and stage-name overlays */
    gUiNameIdx = -1;
    TeamSel_PortV1Term(); /* (part 177) */
#endif
    IconWin_Term();
    ItemHelp_Term();
    ItemPanel_Term(1);
    ItemPanel_Term(0);
    for (i = 0; i < TEAMSEL_FLASH_NUM; i++) {
        Flash_Destroy(&gTeamSel->flash[i]);
    }
    if (gTeamSel->stageRes[1] != NULL) {
        Heap_Free(gTeamSel->stageRes[1]);
        gTeamSel->stageRes[1] = NULL;
    }
    if (gTeamSel->stageRes[0] != NULL) {
        Heap_Free(gTeamSel->stageRes[0]);
        gTeamSel->stageRes[0] = NULL;
    }
    if (gTeamSel->stageFile != NULL) {
        Heap_Free(gTeamSel->stageFile);
        gTeamSel->stageFile = NULL;
    }
    if (gTeamSel->faceRes[1] != NULL) {
        Heap_Free(gTeamSel->faceRes[1]);
        gTeamSel->faceRes[1] = NULL;
    }
    if (gTeamSel->faceRes[0] != NULL) {
        Heap_Free(gTeamSel->faceRes[0]);
        gTeamSel->faceRes[0] = NULL;
    }
    if (gTeamSel->faceFile[1] != NULL) {
        Heap_Free(gTeamSel->faceFile[1]);
        gTeamSel->faceFile[1] = NULL;
    }
    if (gTeamSel->faceFile[0] != NULL) {
        Heap_Free(gTeamSel->faceFile[0]);
        gTeamSel->faceFile[0] = NULL;
    }
    if (gTeamSel->res != NULL) {
        Heap_Free(gTeamSel->res);
        gTeamSel->res = NULL;
    }
    if (gTeamSel != NULL) {
        Heap_Free(gTeamSel);
        gTeamSel = NULL;
    }
}

/* Draws the two stage pictures (cross fade), sets up every clip of the seven movies and draws them and the windows. */
void TeamSel_Draw(void) {
    MFlashRef ref;
    MFlashUv uv;
    char name[64];
    char name2[64];
    s32 i;
    s32 j;
    MFlash *flash;
    s32 chara;
    s32 cost;
#ifdef PORT
    /* (part 215) this player's View 2: the 4 models first (their own backdrop); then of the 2D only the select's pieces of
       this player. Everything else below is still worked out as for View 1 (the movies' clips, the alphas: the same
       game memory on every copy), only not drawn. */
    s32 v2 = TeamSel_PortV2Shown();
    extern void Port_View4SelDraw(void);

    if (v2) { /* (part 233: drawn in a blank run again too, see sTsV2) */
        Port_View4SelDraw();
    }
#endif

    for (i = 0; i < 2; i++) {
        if (gTeamSel->flags & TEAMSEL_STAGE_READY) {
            switch (i) {
            case 0:
                gTeamSel->bgAlpha[i] += 5;
                if (gTeamSel->bgAlpha[i] >= 0x80) {
                    gTeamSel->bgAlpha[i] = 0x80;
                }
                break;
            case 1:
                gTeamSel->bgAlpha[i] -= 5;
                if (gTeamSel->bgAlpha[i] < 0) {
                    gTeamSel->bgAlpha[i] = 0;
                }
                break;
            }
        } else {
            /* while the new picture loads only the old one is drawn, opaque */
            if (i == 0) {
                gTeamSel->bgAlpha[i] = 0;
                continue;
            } else if (i == 1) {
                gTeamSel->bgAlpha[i] = 0x80;
            }
        }
#ifdef PORT
        Port_MenuPage(3); /* widescreen menus: the versus character select's page (port/src/gs_marker.c), as the one-on-one
                             one: its backdrop and the stage pictures filling the width, each player's side at its edge */
        Port_MenuFill(1);
        if (!v2) { /* (part 215: View 2's backdrop is its stage) */
            Sprite_DrawPicture(gTeamSel->bg[i], 0, 0, gTeamSel->bgAlpha[i]);
        }
        Port_MenuFill(0);
#else
        Sprite_DrawPicture(gTeamSel->bg[i], 0, 0, gTeamSel->bgAlpha[i]);
#endif
    }
#ifdef PORT
    if (sTsV1.on && !v2) {
        TeamSel_PortV1DrawPortraits(); /* (part 177: under the movies) */
    }
#endif
    flash = &gTeamSel->flash[0];
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        Flash_FindLabel(flash, NULL, i ? "mc_face_mask_r" : "mc_face_mask_l", &ref);
        if (gTeamSel->faceMask != 0) {
            Flash_ClipSetFlags(flash, &ref, 0x102, 1);
        } else {
            Flash_ClipSetFlags(flash, &ref, 0x102, 0);
        }
        if ((gTeamSel->side[i]->flags & (TEAMSEL_SIDE_NO_FACE | TEAMSEL_SIDE_FACE_READY)) == TEAMSEL_SIDE_FACE_READY) {
            gTeamSel->faceAlpha[i] += 0.075f;
            if (gTeamSel->faceAlpha[i] >= 1.0f) {
                gTeamSel->faceAlpha[i] = 1.0f;
            }
        } else {
            gTeamSel->faceAlpha[i] = 0.0f;
        }
        Flash_FindLabel(flash, NULL, i ? "mc_single_chara_r" : "mc_single_chara_l", &ref);
#ifdef PORT
        /* (part 177) Vista 1 draws the 4 portraits and names itself: the game's two big portraits and their lines off */
        Flash_ClipSetAlpha(flash, &ref, sTsV1.on ? 0.0f : gTeamSel->faceAlpha[i]);
        if (sTsV1.on) { /* (and not drawn at all, nor their masks: no trace of the two big pictures) */
            Flash_ClipSetFlags(flash, &ref, 2, 0);
            Flash_FindLabel(flash, NULL, i ? "mc_face_mask_r" : "mc_face_mask_l", &ref);
            Flash_ClipSetFlags(flash, &ref, 2, 0);
            Flash_FindLabel(flash, NULL, i ? "mc_single_chara_r" : "mc_single_chara_l", &ref);
        }
        Flash_ClipSetFlags(flash, &ref, 0x80, (u8)gTeamSel->faceMask);
        Flash_FindLabel(flash, NULL, i ? "mc_name_text_r" : "mc_name_text_l", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, sTsV1.on ? -1 : gTeamSel->side[i]->chara, &gTeamSel->nameBox[i]);
        Flash_FindLabel(flash, NULL, i ? "mc_form_text_r" : "mc_form_text_l", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, sTsV1.on ? -1 : gTeamSel->side[i]->chara, &gTeamSel->formBox[i]);
        if (sTsV1.on) { /* (part 177: the bars at the top of the leaders' quadrants; the partners' after the movies) */
            TeamSel_PortV1Bars(flash, i, 0);
        }
#else
        Flash_ClipSetAlpha(flash, &ref, gTeamSel->faceAlpha[i]);
        Flash_ClipSetFlags(flash, &ref, 0x80, (u8)gTeamSel->faceMask);
        Flash_FindLabel(flash, NULL, i ? "mc_name_text_r" : "mc_name_text_l", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gTeamSel->side[i]->chara, &gTeamSel->nameBox[i]);
        Flash_FindLabel(flash, NULL, i ? "mc_form_text_r" : "mc_form_text_l", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gTeamSel->side[i]->chara, &gTeamSel->formBox[i]);
#endif
    }
    uv.x0 = 0;
    uv.x1 = 0x200;
#ifdef PORT
    gUiNameIdx = -1; /* set below only for a stage added from outside the disc */
    Flash_FindLabel(flash, NULL, "mc_map_name", &ref);
    {
        /* PC build: an added stage has no picture of its name on the disc: the port draws it at the clip's place
           (as in menu_c_e.c, which has the notes). */
        extern void Flash_ClipGetPos(MFlash *flash, MFlashRef *ref, s32 *x, s32 *y);
        s32 nameId = gTeamSel->stage->stage;

        if (nameId >= 0x24) {
            s32 nx = 0, ny = 0, idx = nameId - 0x24;
            Flash_ClipSetFlags(flash, &ref, 2, 0);
            sPortStageNameHidden = 1;
            Flash_ClipGetPos(flash, &ref, &nx, &ny);
            if (ref.id >= 0 && idx >= 0 && idx < gPortExtraStageCount) {
                if (gUiNameReady) {
                    gUiNameX = nx + 64;
                    gUiNameY = ny + 14;
                    gUiNameW = 0x180;
                    gUiNameH = 0x30;
                    gUiNameIdx = idx;
                } else {
                    extern void Font_PrintAsciiAt(s32 x, s32 y, char *str);
                    extern s32 Font_GetGlyphHeight(void);
                    extern FontStyle gFontStyle;
                    FontStyle saved = gFontStyle;
                    gFontStyle.align = FONT_ALIGN_CENTER;
                    gFontStyle.color = 0xFFFFFFFF;
                    gFontStyle.shadowMode = FONT_SHADOW_DROP;
                    gFontStyle.shadowColor = 0xC0000000;
                    gFontStyle.shadowDx = 1;
                    gFontStyle.shadowDy = 1;
                    Font_PrintAsciiAt(nx + 0x100, ny + (0x40 - Font_GetGlyphHeight()) / 2, gPortStageNames[idx]);
                    gFontStyle = saved;
                }
            }
        } else {
            uv.y0 = (nameId % 4) * 0x40;
            uv.y1 = uv.y0 + 0x40;
            uv.unk10 = nameId / 4;
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, uv.unk10);
            if (sPortStageNameHidden) {
                Flash_ClipSetFlags(flash, &ref, 2, 1);
                sPortStageNameHidden = 0;
            }
        }
    }
#else
    uv.y0 = (gTeamSel->stage->stage % 4) * 0x40;
    uv.y1 = uv.y0 + 0x40;
    uv.unk10 = gTeamSel->stage->stage / 4;
    Flash_FindLabel(flash, NULL, "mc_map_name", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    Flash_ClipSetTex(flash, &ref, uv.unk10);
#endif
    if (gTeamSel->battleType == 2) {
        for (i = 0; i < TEAMSEL_SIDES; i++) {
            uv.x0 = (gTeamSel->dpLevel % 2) * 0x40;
            uv.y0 = (gTeamSel->dpLevel / 2) * 0x20;
            uv.x1 = uv.x0 + 0x40;
            uv.y1 = uv.y0 + 0x20;
            Flash_FindLabel(flash, NULL, i ? "mc_dp_max_r" : "mc_dp_max_l", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Num_Draw(flash, i ? "mc_dp_total_r_%d" : "mc_dp_total_l_%d", 0, 2, gTeamSel->side[i]->cost, 0x20, 0x40, 1);
        }
    }
    Flash_FindLabel(flash, NULL, "mc_map_mask", &ref);
    if (gTeamSel->stage->mask != 0) {
        Flash_ClipSetFlags(flash, &ref, 0x102, 1);
    } else {
        Flash_ClipSetFlags(flash, &ref, 0x102, 0);
    }
    for (i = 0; i < 12; i++) {
        sprintf(name, "mc_map_chip_%02d", i);
        Flash_FindLabel(flash, NULL, name, &ref);
        Flash_ClipSetFlags(flash, &ref, 0x80, (u8)gTeamSel->stage->mask);
    }
    for (i = 0; i < 2; i++) {
        uv.x0 = i * 0x20;
        uv.x1 = uv.x0 + 0x20;
        uv.y0 = 0x20;
        uv.y1 = 0x40;
        Flash_FindLabel(flash, i ? "mc_yajirusi_down" : "mc_yajirusi_up",
                        i ? "mc_yajirusi_icon_down" : "mc_yajirusi_icon_up", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
    }
    uv.x0 = 0;
    uv.x1 = 0x200;
#ifdef PORT
    gUiSongIdx = -1; /* set below only for a song added from outside the disc */
    {
        /* PC build: an added song has no picture of its name on the disc: the port draws it (as in menu_c_e.c,
           which has the notes on the two name clips and their places). */
        extern void Flash_ClipGetPos(MFlash *flash, MFlashRef *ref, s32 *x, s32 *y);
        s32 bgm = gTeamSel->bgmIds[gTeamSel->stage->bgmCursor];

        if (bgm >= PORT_SONG_FIRST_OFFSET) {
            s32 idx = bgm - PORT_SONG_FIRST_OFFSET;
            s32 cx = 0, cy = 0, px, py, have = 0, shown = 0;
            Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_off", &ref);
            if (ref.id >= 0) {
                Flash_ClipGetPos(flash, &ref, &cx, &cy);
                have = 1;
            }
            Flash_ClipSetFlags(flash, &ref, 2, 0);
            Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_on", &ref);
            if (!have && ref.id >= 0) {
                Flash_ClipGetPos(flash, &ref, &cx, &cy);
                shown = 1;
            }
            shown |= have;
            Flash_ClipSetFlags(flash, &ref, 2, 0);
            sPortSongNameHidden = 1;
            Flash_FindLabel(flash, NULL, "mc_bgm_now", &ref);
            Flash_ClipGetPos(flash, &ref, &px, &py);
            if (!shown) {
                /* (no music line on this screen of the menu) */
            } else if (gUiSongReady) {
                gUiSongX = px + cx;
                gUiSongY = py + cy;
                gUiSongW = 0x200;
                gUiSongH = 0x20;
                gUiSongLit = !have;
                gUiSongIdx = idx;
            } else if (idx >= 0 && idx < gPortSongCount) {
                extern void Font_PrintAsciiAt(s32 x, s32 y, char *str);
                extern s32 Font_GetGlyphHeight(void);
                extern FontStyle gFontStyle;
                FontStyle saved = gFontStyle;
                gFontStyle.align = FONT_ALIGN_LEFT;
                gFontStyle.color = 0xFFFFFFFF;
                gFontStyle.shadowMode = FONT_SHADOW_DROP;
                gFontStyle.shadowColor = 0xC0000000;
                Font_PrintAsciiAt(px + cx, py + cy + (0x20 - Font_GetGlyphHeight()) / 2, gPortSongNames[idx]);
                gFontStyle = saved;
            }
        } else {
            uv.y0 = (bgm % 8) * 0x20;
            uv.y1 = uv.y0 + 0x20;
            uv.unk10 = bgm / 8;
            Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_off", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, uv.unk10);
            if (sPortSongNameHidden) {
                Flash_ClipSetFlags(flash, &ref, 2, 1);
            }
            Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_on", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_ClipSetTex(flash, &ref, uv.unk10);
            if (sPortSongNameHidden) {
                Flash_ClipSetFlags(flash, &ref, 2, 1);
                sPortSongNameHidden = 0;
            }
        }
    }
#else
    uv.y0 = (gTeamSel->bgmIds[gTeamSel->stage->bgmCursor] % 8) * 0x20;
    uv.y1 = uv.y0 + 0x20;
    uv.unk10 = gTeamSel->bgmIds[gTeamSel->stage->bgmCursor] / 8;
    Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_off", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    Flash_ClipSetTex(flash, &ref, uv.unk10);
    Flash_FindLabel(flash, "mc_bgm_now", "mc_bgm_now_text_on", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    Flash_ClipSetTex(flash, &ref, uv.unk10);
#endif
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        flash = &gTeamSel->flash[5 + i];
        uv.x0 = (i ^ 1) * 0x20;
        uv.x1 = uv.x0 + 0x20;
        uv.y0 = 0;
        uv.y1 = 0x20;
        Flash_FindLabel(flash, NULL, "mc_yajirusi", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        for (j = 0; j < 4; j++) {
            uv.x0 = 0;
            uv.x1 = 0x100;
            uv.y0 = j * 0x20;
            uv.y1 = uv.y0 + 0x20;
            sprintf(name, "mc_custom_plate_%d", j + 1);
            Flash_FindLabel(flash, NULL, name, &ref);
            Flash_ClipSetColor(flash, &ref, j < gTeamSel->plateCount[i] ? 1.0f : 0.3f);
            Flash_FindLabel(flash, name, "mc_custom_text_off", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            Flash_FindLabel(flash, name, "mc_custom_text_on", &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            if (j == 0) {
                Flash_FindLabel(flash, name, "mc_yajirusi", &ref);
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            } else {
                Flash_FindLabel(flash, name, "mc_yajirusi", &ref);
                Flash_ClipSetFlags(flash, &ref, 2,
                                   gTeamSel->cells[i][gTeamSel->side[i]->member[gTeamSel->side[i]->cur].col +
                                                      gTeamSel->side[i]->member[gTeamSel->side[i]->cur].row * 7].id !=
                                       TS_RANDOM);
            }
        }
        for (j = 0; j < 4; j++) {
            uv.x0 = (j % 2) * 0x40;
            uv.x1 = uv.x0 + 0x40;
            uv.y0 = (j / 2) * 0x20;
            uv.y1 = uv.y0 + 0x20;
            sprintf(name, "mc_color_plate_%d", j + 1);
            Flash_FindLabel(flash, NULL, name, &ref);
            if (j < gTeamSel->colorCount[i]) {
                Flash_ClipSetFlags(flash, &ref, 2, 1);
                switch (gTeamSel->colorCount[i]) {
                case 2:
                    Flash_ClipSetOffset(flash, &ref, 0x2D, 0);
                    break;
                case 3:
                    Flash_ClipSetOffset(flash, &ref, 0x16, 0);
                    break;
                }
                Flash_FindLabel(flash, name, "mc_color_text_off", &ref);
                Flash_ClipSetUv(flash, &ref, &uv);
                Flash_FindLabel(flash, name, "mc_color_text_on", &ref);
                Flash_ClipSetUv(flash, &ref, &uv);
            } else {
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            }
        }
#ifdef PORT
        if (sTsPar.on) { /* (part 181) no Normal / Custom in this select: its window never shows (its Select Color opens
                            from it: "fl_color_in" slides it away) */
            static const char *const kCustom[] = {"mc_custom_window", "mc_custom_text_off", "mc_custom_plate_1",
                                                  "mc_custom_plate_2", "mc_custom_plate_3", "mc_custom_plate_4"};
            for (j = 0; j < 6; j++) {
                Flash_FindLabel(flash, NULL, (char *)kCustom[j], &ref);
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            }
        }
#endif
    }
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        u32 n;

        flash = &gTeamSel->flash[3 + i];
        n = 0;
        switch (gTeamSel->players) {
        case 0:
            n = i ? 2 : 0;
            break;
        case 1:
            n = i ? 1 : 0;
            break;
        case 2:
            n = 2;
            break;
        }
        /* the cell of the "1P / 2P / COM" text; the original takes the remainder by subtraction, not `& 1` */
        uv.y0 = (n / 2) * 0x20;
        uv.x0 = (n - (n / 2) * 2) * 0x40;
        uv.y1 = uv.y0 + 0x20;
        uv.x1 = uv.x0 + 0x40;
        Flash_FindLabel(flash, NULL, "mc_plate_text", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        if (gTeamSel->rows[i] >= 2) {
            for (j = 0; j < 2; j++) {
                uv.x0 = j * 0x20;
                uv.y0 = 0x20;
                uv.x1 = uv.x0 + 0x20;
                uv.y1 = 0x40;
                Flash_FindLabel(flash, j ? "mc_yajirusi_down" : "mc_yajirusi_up",
                                j ? "mc_yajirusi_icon_down" : "mc_yajirusi_icon_up", &ref);
                Flash_ClipSetUv(flash, &ref, &uv);
                Flash_FindLabel(flash, NULL, j ? "mc_yajirusi_down" : "mc_yajirusi_up", &ref);
                if (gTeamSel->side[i]->flags & TEAMSEL_SIDE_FORM) {
                    Flash_ClipSetFlags(flash, &ref, 2, 0);
#ifdef PORT
                } else if (i == 1 && gTeamSel->players != 1 && !sTsPar.on) { /* (part 181: each side its own players) */
#else
                } else if (i == 1 && gTeamSel->players != 1) {
#endif
                    if (gTeamSel->side[0]->state != 8) {
                        Flash_ClipSetFlags(flash, &ref, 2, 0);
                    } else {
                        Flash_ClipSetFlags(flash, &ref, 2, 1);
                    }
                } else {
                    Flash_ClipSetFlags(flash, &ref, 2, 1);
                }
            }
        } else {
            for (j = 0; j < 2; j++) {
                Flash_FindLabel(flash, NULL, j ? "mc_yajirusi_down" : "mc_yajirusi_up", &ref);
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            }
        }
        Flash_FindLabel(flash, NULL, "mc_chara_mask", &ref);
        if (gTeamSel->side[i]->mask != 0) {
            Flash_ClipSetFlags(flash, &ref, 0x102, 1);
        } else {
            Flash_ClipSetFlags(flash, &ref, 0x102, 0);
        }
        for (j = 0; j < 14; j++) {
            s32 cols = TS_COLS;

            sprintf(name, "mc_chara_chip_%03d", j);
            Flash_FindLabel(flash, NULL, name, &ref);
            Flash_ClipSetFlags(flash, &ref, 0x80, (u8)gTeamSel->side[i]->mask);
            chara = gTeamSel->side[i]->chip[j / cols][j % cols];
            if (gTeamSel->battleType == 2) {
                if (chara < TS_RANDOM) {
                    cost = ChrTbl_GetCost(chara);
                } else {
                    cost = 0;
                }
                sprintf(name2, "mc_chara_%03d", j);
                Flash_FindLabel(flash, name, name2, &ref);
                if (gTeamSel->side[i]->cost + cost > gTeamSel->dpMax) {
                    Flash_ClipSetColor(flash, &ref, 0.4f);
                } else if (chara < TS_RANDOM) {
                    Flash_ClipSetColor(flash, &ref, TeamSel_IsCharaFree(i, chara) ? 1.0f : 0.4f);
                } else {
                    Flash_ClipSetColor(flash, &ref, 1.0f);
                }
                sprintf(name2, "mc_dp_num_%03d", j);
                Flash_FindLabel(flash, name, name2, &ref);
                if (chara < TS_RANDOM) {
                    uv.x0 = (cost % 4) * 0x20;
                    uv.x1 = uv.x0 + 0x20;
                    uv.y0 = (cost / 4) * 0x20;
                    uv.y1 = uv.y0 + 0x20;
                    Flash_ClipSetUv(flash, &ref, &uv);
                    Flash_ClipSetFlags(flash, &ref, 2, 1);
                } else {
                    Flash_ClipSetFlags(flash, &ref, 2, 0);
                }
            } else {
                sprintf(name2, "mc_chara_%03d", j);
                Flash_FindLabel(flash, name, name2, &ref);
#ifdef PORT
                if (sTsPar.on) { /* (part 181) dimmed: the teammate's confirmed character, Random, custom */
                    Flash_ClipSetColor(flash, &ref, TeamSel_PortParFree(i, gTeamSel->side[i]->cur, chara) ? 1.0f : 0.4f);
                } else
#endif
                if (chara < TS_RANDOM) {
                    Flash_ClipSetColor(flash, &ref, TeamSel_IsCharaFree(i, chara) ? 1.0f : 0.4f);
                } else {
                    Flash_ClipSetColor(flash, &ref, 1.0f);
                }
            }
        }
    }
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        flash = &gTeamSel->flash[1 + i];
        for (j = 0; j < TS_MEMBER_MAX; j++) {
            sprintf(name, "mc_team_%d", j);
            if (i == 0) {
                uv.x0 = (j % 4) * 0x40;
                uv.x1 = uv.x0 + 0x40;
                uv.y0 = (j / 4) * 0x48;
                uv.y1 = uv.y0 + 0x48;
            } else {
                uv.x0 = ((j + 5) % 4) * 0x40;
                uv.x1 = uv.x0 + 0x40;
                uv.y0 = ((j + 5) / 4) * 0x48;
                uv.y1 = uv.y0 + 0x48;
            }
            sprintf(name2, "mc_team_plate_%d", j);
            Flash_FindLabel(flash, name, name2, &ref);
            Flash_ClipSetUv(flash, &ref, &uv);
            sprintf(name2, "mc_dp_num_%03d", j);
            Flash_FindLabel(flash, name, name2, &ref);
            if (j < gTeamSel->side[i]->memberCount) {
                cost = ChrTbl_GetCost(gTeamSel->side[i]->member[j].chara);
                uv.x0 = (cost % 4) * 0x20;
                uv.x1 = uv.x0 + 0x20;
                uv.y0 = (cost / 4) * 0x20;
                uv.y1 = uv.y0 + 0x20;
                Flash_ClipSetFlags(flash, &ref, 2, 1);
                Flash_ClipSetUv(flash, &ref, &uv);
            } else {
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            }
            sprintf(name2, "mc_dp_plate_%03d", j);
            Flash_FindLabel(flash, name, name2, &ref);
            if (j < gTeamSel->side[i]->memberCount) {
                Flash_ClipSetFlags(flash, &ref, 2, 1);
            } else {
                Flash_ClipSetFlags(flash, &ref, 2, 0);
            }
        }
    }
#ifdef PORT
    /* (part 121) the Tag Team menu's fights: only the slots the side's fighters use are drawn */
    if (PortTt_TeamActive()) {
        for (i = 0; i < TEAMSEL_SIDES; i++) {
            flash = &gTeamSel->flash[1 + i];
            for (j = PortTt_TeamMax(i); j < TS_MEMBER_MAX; j++) {
                sprintf(name, "mc_team_%d", j);
                Flash_FindLabel(flash, NULL, name, &ref);
                Flash_ClipSetFlags(flash, &ref, 2, 0);
                sPortTsHidden[i] |= 1 << j; /* (part 163) */
            }
            for (j = 0; j < PortTt_TeamMax(i) && j < TS_MEMBER_MAX; j++) {
                if (sPortTsHidden[i] & (1 << j)) { /* (part 163, MV3) a slot hidden before and shown now (team B's 4th / 5th
                                                      once team A is confirmed with 1 / 2 fighters): visible again */
                    sprintf(name, "mc_team_%d", j);
                    Flash_FindLabel(flash, NULL, name, &ref);
                    Flash_ClipSetFlags(flash, &ref, 2, 1);
                    sPortTsHidden[i] &= ~(1 << j);
                }
            }
        }
    }
    Port_MenuPage(3); /* (also when no backdrop was drawn above) */
    if (v2 && sTsPar.on) {
        Port_MenuMovie(0); /* (CENTER_ALL: the page's middle) */
        TeamSel_PortNamesV2(); /* (part 244: the players' names over their models, under the 2D: rosters and panels over them) */
    }
    for (i = 0; i < TEAMSEL_FLASH_NUM; i++) {
        Port_MenuMovie(i == 3 || i == 4 ? i | 0x100 : i); /* (its movies as the one-on-one select's: 1, 3 and 5 the first
                                                             player's, 2, 4, 6 the other's; 3 and 4 the rosters) */
        if (!(sTsPar.net && i >= 1 && ((i - 1) & 1) != (TeamSel_PortParMine() & 1)) && !(v2 && i == 0 && TeamSel_PortV2Chars())) {
            /* (part 191: online the rival side's team panel, roster and Select Color are hidden; part 215: in View 2 the
               screen's frame, movie 0, is not drawn either) */
            s32 vs = v2 && i == 0 && (gTeamSel->flags & TEAMSEL_LEAVING); /* (part 218: View 2's "VS", its lettering only) */
            if (vs) {
                extern s32 gPortFlashNoLines; /* src/sys/gfxm_c.c: the dividing lines (shapes, not clips) left out */
                gPortFlashNoLines = 1;
            }
            Flash_Draw(&gTeamSel->flash[i]);
            if (vs) {
                extern s32 gPortFlashNoLines;
                gPortFlashNoLines = 0;
            }
        }
        if (i == 0 && sTsV1.on && !v2) {
            if (!(gTeamSel->flags & TEAMSEL_STAGE) || gTeamSel->faceMask == 0) {
                /* (part 177: over the portraits and the leaders' bars, under the rosters; part 182, the user: not while
                   the stage and the music are chosen, when the portraits are hidden; back with them for the "VS") */
                TeamSel_PortV1Divider();
            }
            /* (part 179) the partners' bars right after movie 0 too (part 177 drew them after all the movies): in movie
               0's layer as the leaders', under the later movies' Custom Select / Select Color panels (the user: the
               names and their bars go behind those) */
            TeamSel_PortV1PartnerPass();
            if (sTsPar.on) {
                TeamSel_PortParDraw(); /* (part 181: "Ready" on the confirmed quadrants) */
                TeamSel_PortNamesV1(); /* (part 244: the players' names) */
            }
        }
    }
    Port_MenuMovie(0);
    if (!(gTeamSel->flags & TEAMSEL_STAGE) && !sTsV1.on) { /* (part 177: Vista 1 is the online select's: no "Press START to join" over its bars; START still joins) */
        PortTt_TeamOverlay(); /* (part 122: "Press START to join", "Player 3 joined!") */
    }
#else
    for (i = 0; i < TEAMSEL_FLASH_NUM; i++) {
        Flash_Draw(&gTeamSel->flash[i]);
    }
#endif
    Font_FlushAll();
#ifdef PORT
    if (!(v2 && (gTeamSel->flags & TEAMSEL_LEAVING))) { /* (part 218: View 2's "VS": only its lettering, not the title
                                                          window of the map select going away) */
        IconWin_Draw();
    }
#else
    IconWin_Draw();
#endif
    ItemPanel_Draw(0);
    ItemPanel_Draw(1);
    ItemHelp_Draw(gTeamSel->help);
#ifdef PORT
    if (sTsV2.avail && !(gTeamSel->flags & TEAMSEL_LEAVING)) {
        /* (part 224) the hint that SELECT switches the view, at the bottom right, wherever the switch works: the characters,
           the stage and the music (not the final "VS", already left). Under the rosters' and the map's bars, over nothing
           of this player's (measured with captures). Drawing only. */
        extern void PortTt_SelViewHint(f32 right, f32 mid, f32 alpha);
        Port_MenuPage(3);
        PortTt_SelViewHint(TS_V2_HINT_RIGHT, TS_V2_HINT_MID, 1.0f);
    }
    if (sTsPar.on && sTsPar.me >= 0 && sTsPar.st[TeamSel_PortParMine()] == TS_PAR_COLOR && !(gTeamSel->flags & TEAMSEL_LEAVING)) {
        /* (part 243) while this player's Select Color is open: what Square does, in the same letters and place as the SELECT
           hint, one line above it (the game's square button picture, as the port's other prompts) */
        extern void Ps_Align(s32 align);
        extern void Ps_PageIdentity(void);
        extern f32 Ps_Label(f32 x, f32 mid, char *str, f32 k, f32 width, s32 kind, u32 tint, s32 alpha);
        extern void Ps_Button(s32 kind, f32 cx, f32 cy, f32 size);
        /* (inside the bottom of this player's Select Color window, under its plates: the window is on his side's half) */
        char *line = sTsPar.torn[TeamSel_PortParMine()] ? "Normal costumes" : "Battle damage";
        s32 kind = sTsPar.torn[TeamSel_PortParMine()] ? 4 : 3;
        f32 w, mid = 212.0f;
        Port_MenuPage(3);
        Ps_PageIdentity();
        if ((TeamSel_PortParMine() & 1) == 0) {
            Ps_Button(1, 20.0f, mid, 13.0f);
            Ps_Align(0);
            Ps_Label(30.0f, mid, line, 0.58f, 0.0f, kind, 0x808080, 0x80);
        } else {
            Ps_Align(2);
            w = Ps_Label(500.0f, mid, line, 0.58f, 0.0f, kind, 0x808080, 0x80);
            Ps_Align(0);
            Ps_Button(1, 500.0f - (w > 0.0f ? w : 0.0f) - 10.0f, mid, 13.0f);
        }
    }
    TeamSel_PortMapDraw(); /* (part 285: how the map vote goes) */
    TeamSel_PortClkDraw(); /* (part 294b: the select's clock and its notice) */
    Port_MenuPage(0);
#endif
}

/* ======== 0x34D368: the per-frame update, the pad handler and the main loop ======== */

/* ---- ItemPanel (the next object, src/menu/menu_g.c) ---- */
extern void ItemPanel_Update(s32 side);
extern s32 ItemPanel_Input(s32 side, s32 pad);   /* > 0: item row + 1 whose help was asked for; < 0: closed */
extern void ItemPanel_SetChara(s32 side, s32 chara, s32 slot, s32 set, s32 fromRec);
extern void ItemPanel_Show(s32 side);
extern void ItemPanel_Hide(s32 side);
extern void ItemHelp_Open(void);                 /* opens the help window over the item panel */
extern void ItemHelp_Close(void);                 /* closes it */

/* ---- main executable ---- */
extern void IconWin_SetIcon(s32 icon);
extern s32 ChrTbl_WrapCostume(s32 chara, s32 *costume);
extern s32 CpuLevel_FromSetting(u32 setting);
extern s32 ChrGrid_MoveRight(TsCell *cells, s32 *col, s32 row);
extern s32 ChrGrid_MoveLeft(TsCell *cells, s32 *col, s32 row);
extern void ChrGrid_MoveDown(TsCell *cells, s32 *col, s32 *row, s32 rows);
extern void ChrGrid_MoveUp(TsCell *cells, s32 *col, s32 *row, s32 rows);
extern void ChrGrid_NextForm(s32 *forms, s32 *index);
extern void ChrGrid_PrevForm(s32 *forms, s32 *index);
extern s32 ChrGrid_FixCursor(TsCell *cells, s32 *col, s32 *row, s32 rows);
extern void StgGrid_MoveRight(s32 *ids, s32 *col, s32 row);
extern void StgGrid_MoveLeft(s32 *ids, s32 *col, s32 row);
extern void StgGrid_MoveDown(s32 *ids, s32 *col, s32 *row, s32 rows);
extern void StgGrid_MoveUp(s32 *ids, s32 *col, s32 *row, s32 rows);
extern void Battle_ClearWork(void);
extern void BattleSetup_SetRule(s32 screenMode, s32 mode, s32 bgm, s32 timeLimit, s32 announcer, s32 stage, s32 unk10);
extern void BattleSetup_SetSide(s32 sideNo, s32 control, s32 pad, s32 memberCount, s32 unk1FC, s32 unk200, s32 lead,
                                void *bits);
extern void BattleSetup_SetMember(s32 sideNo, s32 idx, s32 chara, s32 costume, s32 variant, s32 cpuLevel, f32 health,
                                  void *items);
extern void BattleSetup_Finish(void);

/* Advances the movies and the two item panels, and drops the "hidden" marks once the movies say so. */
void TeamSel_Update(void) {
    s32 i;

    for (i = 0; i < TEAMSEL_FLASH_NUM; i++) {
        Flash_Advance(&gTeamSel->flash[i]);
    }
    ItemPanel_Update(0);
    ItemPanel_Update(1);
    for (i = 0; i < TEAMSEL_SIDES; i++) {
        if (gTeamSel->side[i]->mask != 0) {
            if ((&gTeamSel->flash[3])[i].trig & 1) {
                gTeamSel->side[i]->mask = 0;
            }
        }
    }
    if (gTeamSel->stage->mask != 0) {
        if (gTeamSel->flash[0].trig & 1) {
            gTeamSel->stage->mask = 0;
        }
    }
    if (gTeamSel->faceMask != 0) {
        if ((s32)gTeamSel->flash[0].trig < 0) {
            gTeamSel->faceMask = 0;
        }
    }
}

/* The side pad i is choosing for, that side's work, and the member under its cursor. */
#ifdef PORT
/* (part 122) Whose buttons drive a side in the Tag Team menu's team select: the side's pad as in the game, except for its
   second slot when a player of its own plays it (the mode's, or one who joined with START): that player picks it
   (grid, form, plates), and on the slot bar with the cursor on that slot both that player and the side's own pad
   answer. Out of the Tag Team menu: the game's pad, always. */
static Pad sPortTsMix;

static Pad *TeamSel_PortPad(s32 i) {
    s32 s = i + gTeamSel->base;
    s32 k;

    if (!PortTt_TeamActive() || s < 0 || s > 1 || gTeamSel->side[s]->cur < 1 || gTeamSel->side[s]->cur > 2) {
        return &gPad[i];
    }
    k = PortTt_SlotCtrl(s + 2 * gTeamSel->side[s]->cur); /* (part 139: member 2 = slot s + 4, the COM until E1) */
    if (k < 0 || k >= PORT_PAD_COUNT || k == i) {
        return &gPad[i];
    }
    if (gTeamSel->side[s]->state != TEAMSEL_ST_TEAM) {
        return PAD_AT(k);
    }
    sPortTsMix = gPad[i];
    sPortTsMix.gameHeld |= PAD_AT(k)->gameHeld;
    sPortTsMix.gamePressed |= PAD_AT(k)->gamePressed;
    sPortTsMix.gameRepeat |= PAD_AT(k)->gameRepeat;
    return &sPortTsMix;
}
#define TS_PAD(i) (*TeamSel_PortPad(i))
#else
#define TS_PAD(i) gPad[i]
#endif
#define CUR_N (i + gTeamSel->base)
#define CUR_SIDE (gTeamSel->side[i + gTeamSel->base])
#define CUR_MEMBER (gTeamSel->side[i + gTeamSel->base]->member[gTeamSel->side[i + gTeamSel->base]->cur])
/* The same member's items (one object, copied whole). */
#define CUR_ITEMS (CUR_MEMBER.items)
#define CUR_CELL                                                                                                        \
    (gTeamSel->cells[i + gTeamSel->base][CUR_MEMBER.row * TS_COLS + CUR_MEMBER.col])
#define CUR_CUSTOM_CELL                                                                                                 \
    (gTeamSel->custom[i + gTeamSel->base][CUR_MEMBER.customCol + CUR_MEMBER.customRow * TS_COLS])

#ifdef PORT
/* ---- (part 181) the four parallel picks (BT3_SEL_PAR; the notes are over sTsPar) ---- */

/* The pad that drives slot q. Testing: pad q (controller q + 1: 1 / 2 the leaders of team A / B, 3 / 4 their partners,
   as the Tag Team fights number them). Online it will be: the local player's slot his pad, the other 3 slots the
   buttons the network brings (nothing else here changes). */
/* (part lobbyfull) In a code lobby with CPU places the HOST chooses the CPUs (the owner, 2026-11-28): the host's pad drives,
   in turn, its own slot and then each CPU slot (lowest first): the first of them not confirmed yet, or the last one once all
   are (so that its cancel undoes the last confirmation). Cancel on a CPU's grid goes back to the one before it (undoing
   its confirmation). The pads are the network's, the same on every copy: game state, as any press. */
static s32 TeamSel_PortParDriver(s32 *prev) {
    s32 seq[TS_V1_QUADS], n = 0, q, host = Port_NetLobbyHostSlot();
    if (host < 0) {
        return -1;
    }
    seq[n++] = host;
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (Port_NetSlotKind(q) == 1) {
            seq[n++] = q;
        }
    }
    if (n == 1) {
        return -1; /* (no CPU: every slot its own pad, as before) */
    }
    for (q = 0; q < n - 1 && sTsPar.st[seq[q]] == TS_PAR_DONE; q++) {
    }
    if (prev != NULL) {
        *prev = q > 0 ? seq[q - 1] : -1;
    }
    return seq[q];
}

static s32 TeamSel_PortParMine(void) {
    return sTsPar.net && sTsParDrv >= 0 && sTsPar.me >= 0 && sTsPar.me == Port_NetLobbyHostSlot() ? sTsParDrv : sTsPar.me;
}

static s32 sTsMapPeople = 4; /* (drawing only: the players who vote for the map) */
extern char *strstr(const char *s, const char *find);
static Pad *TeamSel_PortParPad(s32 q) {
    static Pad none; /* (nothing pressed) */
    s32 drv;
    if (!sTsPar.net || (Port_NetSlotKind(q) != 1 && q != Port_NetLobbyHostSlot())) {
        return PAD_AT(q);
    }
    drv = sTsParDrv;
    if (drv < 0) {
        return PAD_AT(q);
    }
    return drv == q ? PAD_AT(Port_NetLobbyHostSlot()) : &none;
}

/* ---- (part 215) View 2 in the select (the notes are over sTsV2) ---- */
extern s32 Port_View4SelBegin(s32 me, s32 trace);
extern void Port_View4SelEnd(s32 trace);
extern void Port_View4SelWant(s32 q, s32 chara, s32 look);
extern void Port_View4SelFrame(f32 turn);
extern s32 Port_View4SelShown(s32 q, s32 *look, s32 *loads);
static s32 TeamSel_PortParCursor(s32 q);

/* TeamSel_PortV1Init, with the parallel picks: View 2 offered; the view this player used last (BT3_SEL_VIEW=1|2,
   testing, wins over the setting). BT3_SEL_V2_TEST=every[,start[,frames[,look]]] (testing): the 4 quadrants ask for 4 new
   characters every `every` frames from `start` (as BT3_SEL_V1_TEST), in look `look` (0). */
static void TeamSel_PortV2Init(void) {
    extern int Port_ViewEnvList(const char *name, int *out, int max); /* port/src/plat_mem.c (the environment's strings
                                                                         lie above 4 GB: read by the port) */
    s32 v = TeamSel_PortV1Env("BT3_SEL_VIEW", 0);
    s32 n[4] = {0, 0, 0, 0};

    memset(&sTsV2, 0, sizeof(sTsV2));
    sTsV2.avail = 1;
    sTsV2.trace = TeamSel_PortV1Env("BT3_TRACE_SELV2", 0);
    /* (part mapafav14; the owner, 2026-12-04: "que la vista por defecto del modo online sea la vista 2, la de modelos") with
       no "sel_view" saved (it is written only by SELECT, so only a player's own choice is kept) View 2; was View 1 */
    sTsV2.view = v == 1 || v == 2 ? v : (Port_Setting("sel_view", 2) == 1 ? 1 : 2);
    if (Port_ViewEnvList("BT3_SEL_V2_TEST", n, 4) > 0) {
        sTsV2.testEvery = n[0];
        sTsV2.testStart = n[1];
        sTsV2.testFrames = n[2];
        sTsV2.testLook = n[3];
    }
    printf("bt3: selv2: View 2 offered (SELECT switches); this player (slot %d) starts on View %d%c", (int)sTsV1.me,
           (int)sTsV2.view, 10);
}

/* (part 218) View 2 is up for the whole select: the characters, the stage and music (its stage behind the four follows
   the map cursor) and the final "VS" (the stage chosen); it ends with the screen (TeamSel_Term). */
static s32 TeamSel_PortV2Phase(void) {
    return gTeamSel != NULL;
}

/* (part 218) The characters are being chosen (not the stage / music, not leaving). */
static s32 TeamSel_PortV2Chars(void) {
    return gTeamSel != NULL && !(gTeamSel->flags & (TEAMSEL_STAGE | TEAMSEL_LEAVING));
}

static s32 TeamSel_PortV2Shown(void) {
    return sTsV2.up && TeamSel_PortV2Phase();
}

/* (part randsel; the owner's crash: a lobby, a fight, back to the character select, the leader's Triangle = everybody back to
   the room) The session of 4 ends from INSIDE the select (gs/net.c mesh_menu_end, just before the game's state goes back to
   the menu's): View 2's viewer is ended here, with the session's state still in, as TeamSel_Term would have ended it. Every
   Port_View4SelBegin keeps its own End: before, the viewer stayed up across the state's swap and the next Begin (the online
   menu's model) ended it then (part fix11's V4_LeftOver) with the menu's state in: its stage effects (made in the second
   select's stage, StgFx) were freed from a heap that was not theirs any more = 0xC0000005 in Heap_FreeBlock. */
void TeamSel_PortSessionEnds(void) {
    if (sTsV2.up) {
        printf("bt3: selv2: the session ends inside the select: its viewer ended now (with the session's state)%c", 10);
    }
    TeamSel_PortV2End();
}

static void TeamSel_PortV2End(void) {
    if (sTsV2.up) {
        Port_View4SelEnd(sTsV2.trace);
        sTsV2.up = 0;
        if (sTsV2.trace) {
            printf("bt3: selv2: viewer ended (frame %d)%c", (int)sTsV2.frame, 10);
        }
    }
}

/* TeamSel_Run, at a frame's start (before Gfx_BeginFrame): what the last frame asked. */
static void TeamSel_PortV2Between(void) {
    s32 q;

    if (sTsV2.req > 0 && !sTsV2.up && !sTsV2.failed) {
        if (Port_View4SelBegin(sTsV1.me, sTsV2.trace)) {
            sTsV2.up = 1;
            sTsV2.starts++;
            for (q = 0; q < TS_V1_QUADS; q++) {
                sTsV2.tgt[q] = -1;
                sTsV2.asked[q] = 0;
            }
            if (sTsV2.trace) {
                printf("bt3: selv2: viewer started (frame %d, start %d)%c", (int)sTsV2.frame, (int)sTsV2.starts, 10);
            }
        } else {
            sTsV2.failed = 1; /* (View 1 is drawn) */
        }
    } else if (sTsV2.req < 0) {
        TeamSel_PortV2End();
    }
    sTsV2.req = 0;
}

/* (part randsel; the owner: "en la vista 2 hagamos un 'paseo' que vaya mostrando varios personajes en bucle, como si el
   jugador estuviera cambiando el personaje en el selector") While quadrant q's character is Random (the cursor on the
   Random cell, its END, confirmed and not drawn yet), View 2 shows the characters of its side's grid one after the other,
   in the grid's order (each cell's own character, not its forms), a new one every TS_V2_TOUR frames, in a loop; each
   quadrant starts at its own place so the four do not show the same one. Only drawing: this copy's frame count (sTsV2,
   PORT_HOST), no random numbers, nothing of the game's state; the drawn character replaces it the frame it is known. */
#define TS_V2_TOUR 40 /* frames each character of the walk is asked for (~0.67 s; a model is asked at once and loads in a few) */
static s32 TeamSel_PortV2Tour(s32 q) {
    s32 s = q & 1, n = 0, k, step, want;
    TsCell *c = gTeamSel->cells[s];

    for (k = 0; k < gTeamSel->masterCount[s]; k++) {
        n += c[k].id >= 0 && c[k].id < TS_RANDOM;
    }
    if (n == 0) {
        return -1;
    }
    step = sTsV2.frame / TS_V2_TOUR + q * 5;
    want = step % n;
    for (k = 0; k < gTeamSel->masterCount[s]; k++) {
        if (c[k].id >= 0 && c[k].id < TS_RANDOM && want-- == 0) {
            return c[k].id;
        }
    }
    return -1;
}

/* TeamSel_Run, after TeamSel_Update: this player's SELECT, then what each quadrant asks for and the loader. */
static void TeamSel_PortV2Frame(void) {
    Pad *pad = PAD_AT(sTsV1.me); /* (part randsel: my own pad, also while the lobby host drives a CPU) */
    s32 want, q;

    sTsV2.frame++;
    if (pad->gamePressed & PADG_SELECT) {
        sTsV2.view = sTsV2.view == 2 ? 1 : 2;
        sTsV2.failed = 0;
        Port_SettingSave("sel_view", sTsV2.view); /* (this player's, not the game's state; not a tt_ key: kept online too) */
        Port_SettingsWrite();
        printf("bt3: selv2: SELECT: View %d (frame %d)%c", (int)sTsV2.view, (int)sTsV2.frame, 10);
    }
    want = sTsV2.view == 2 && TeamSel_PortV2Phase();
    if (want != sTsV2.up) {
        sTsV2.req = want ? 1 : -1;
    }
    if (!sTsV2.up) {
        return;
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 chara, look;
        if (sTsV2.testEvery > 0) {
            s32 k = sTsV2.frame / sTsV2.testEvery;
            if (sTsV2.testFrames > 0 && sTsV2.frame >= sTsV2.testFrames) {
                k = (sTsV2.testFrames - 1) / sTsV2.testEvery;
            }
            chara = (sTsV2.testStart + k * TS_V1_QUADS + q) % 161;
            look = sTsV2.testLook;
        } else {
            chara = TeamSel_PortParCursor(q);
            look = sTsPar.st[q] >= TS_PAR_COLOR ? TS_PAR_M(q).color + (sTsPar.torn[q] ? 4 : 0) : 0; /* (the costume from Select Color on; part 243: 4..7 battle-damaged) */
            if (chara == TS_RANDOM) {
                chara = TeamSel_PortV2Tour(q); /* (part randsel) Random not drawn yet: the "walk" through the roster */
                look = sTsPar.st[q] >= TS_PAR_COLOR && TS_PAR_M(q).color >= 0 && TS_PAR_M(q).color < 2 ? TS_PAR_M(q).color : 0;
                /* (the costume chosen for the Random, 1 or 2, on every model of the walk; the battle-damaged look only once
                   drawn: not every character has it) */
                if (chara >= 0 && (chara != sTsV2.tgt[q] || look != sTsV2.tgtLook[q])) {
                    sTsV2.tgt[q] = chara;
                    sTsV2.tgtLook[q] = look;
                    sTsV2.since[q] = sTsV2.frame;
                    Port_View4SelWant(q, chara, look); /* (at once: the walk's own pace is slower than the settle) */
                    sTsV2.asked[q] = 1;
                }
                continue;
            }
        }
        if (chara < 0 || chara >= 161) {
            continue; /* (Random, custom, a locked or empty cell: the quadrant keeps what it shows) */
        }
        if (sTsPar.net && sTsV2.testEvery <= 0) {
            /* (fixb13, the owner: "las skins no se ven en el selector de personajes en la vista 2 ... se deben ver ahí, si alguno
               no la tiene descargada aún ... la descarga en segundo plano y se muestra en esa vista al cargarla") the skin this
               place's player wears on that character and costume (the session's manifests), once its file is checked; its
               download is asked in the background meanwhile. Only drawing (the look this copy shows), nothing of the game's state. */
            extern int PortShop_SelLook(int q, int slot, int chara, int look);    /* port/src/gs/net_shop.c */
            extern int Relay4_CosmSlotOfFighter(int f);                           /* port/src/gs/net_relay4.c: game slot -> meeting point slot */
            look = PortShop_SelLook(q, Relay4_CosmSlotOfFighter(q), chara, look);
        }
        if (chara != sTsV2.tgt[q] || look != sTsV2.tgtLook[q]) {
            sTsV2.tgt[q] = chara;
            sTsV2.tgtLook[q] = look;
            sTsV2.since[q] = sTsV2.frame;
        }
        if (!sTsV2.asked[q] || sTsV2.frame - sTsV2.since[q] >= TS_V2_SETTLE || sTsV2.testEvery > 0) {
            Port_View4SelWant(q, chara, look);
            sTsV2.asked[q] = 1;
        }
    }
    {   /* (part 218) the stage behind the four: the map cursor's from the stage select on (Random and the stages added from
           outside the disc: the viewer's own backdrop); while the characters are chosen, the viewer's own backdrop */
        extern void Port_View4SelMap(s32 stage);
        s32 id = gTeamSel->stage->stage;
        if (TeamSel_PortV2Chars()) {
            Port_View4SelMap(-1);
        } else if (id < STGGRID_ID_LOCKED) { /* (a locked or empty cell: the stage shown stays) */
            Port_View4SelMap(id);
        }
    }
    Port_View4SelFrame(pad->gameRight[0]);
    if (sTsV2.trace >= 2) {
        s32 loads;
        Port_View4SelShown(0, NULL, &loads);
        if (loads != sTsV2.loadsWas) {
            s32 lk[4], c[4];
            sTsV2.loadsWas = loads;
            for (q = 0; q < 4; q++) {
                c[q] = Port_View4SelShown(q, &lk[q], NULL);
            }
            printf("bt3: selv2: frame %d shown: %d/%d %d/%d %d/%d %d/%d (loads %d)%c", (int)sTsV2.frame, (int)c[0], (int)lk[0],
                   (int)c[1], (int)lk[1], (int)c[2], (int)lk[2], (int)c[3], (int)lk[3], (int)loads, 10);
        }
    }
}

/* A hash (FNV-1a) of the state the network carries: each slot's st, pend, formPick and TsMember (col, row, form, color,
   chara). Made only from the pads: copies given the same presses have the same. (part 186) Also for gs/net.c's session of
   4 copies (BT3_TRACE_NETSEL, its check values: headless.c Port_NetDigest); 0 while the parallel picks are not on. */
u32 TeamSel_PortParHash(void) {
    u32 h = 2166136261u;
    s32 k, v[8];

    if (!sTsPar.on || gTeamSel == NULL) {
        return 0;
    }
    for (k = 0; k < TS_V1_QUADS; k++) {
        s32 n;
        TsMember *m = &TS_PAR_M(k);
        v[0] = sTsPar.st[k];
        v[1] = sTsPar.pend[k];
        v[2] = sTsPar.formPick[k];
        v[3] = m->col;
        v[4] = m->row;
        v[5] = m->form;
        v[6] = m->color;
        v[7] = m->chara ^ (sTsPar.torn[k] << 16) ^ (sTsPar.rnd[k] << 20); /* (part 243: the battle-damaged costume too;
                                                                              part randsel: drawn for its Random) */
        for (n = 0; n < 8; n++) {
            h = (h ^ (u32)v[n]) * 16777619u;
        }
    }
    if (sTsMap.on) { /* (part 285) the map vote: each slot's map select and vote, and the result (shared state) */
        for (k = 0; k < TS_V1_QUADS; k++) {
            s32 n;
            v[0] = sTsMap.col[k];
            v[1] = sTsMap.row[k];
            v[2] = sTsMap.stage[k];
            v[3] = sTsMap.state[k];
            v[4] = sTsMap.bgmCursor[k];
            v[5] = sTsMap.bgm[k];
            v[6] = k == 0 ? sTsMap.show | (sTsMap.open << 16) : k == 1 ? sTsMap.left ^ (sTsMap.timedOut << 16) : k == 2 ? sTsMap.round ^ (sTsMap.regate << 8) ^ (sTsMap.wait << 16) : sTsMap.notice ^ (sTsMap.noticeMask << 16);
            v[7] = (k == 0 ? sTsMap.winStage ^ (sTsMap.winBgm << 8) : 0) ^ (sTsMap.backs[k] << 24); /* (part 294: the time, the backs) */
            for (n = 0; n < 8; n++) {
                h = (h ^ (u32)v[n]) * 16777619u;
            }
        }
    }
    if (sTsClk.on) { /* (part 294b) the select's clock (only while switched on: off, the hash as before) */
        for (k = 0; k < TS_V1_QUADS; k++) {
            h = (h ^ (u32)sTsClk.left[k]) * 16777619u;
        }
        h = (h ^ (u32)(sTsClk.over | sTsClk.mask << 16 | sTsClk.closing << 20)) * 16777619u;
    }
    if (sTsPar.hostBack != 0) { /* (part randsel) */
        h = (h ^ (u32)sTsPar.hostBack ^ 0x484B0000u) * 16777619u;
    }
    return h;
}

/* (part 186) The parallel picks' frame count while they are on (the teams being chosen or the stage after), -1 off. */
s32 TeamSel_PortParFrame(void) {
    return sTsPar.on && gTeamSel != NULL ? sTsPar.frame : -1;
}

/* (BT3_TRACE_SELPAR=1, testing) an event of slot q, with a hash of the state the network would carry (made only from the
   pads: two runs with the same presses print the same hashes). */
static void TeamSel_PortParTrace(s32 q, const char *what) {
    u32 h;

    if (!sTsPar.trace) {
        return;
    }
    h = TeamSel_PortParHash();
    printf("bt3: selpar: frame %d slot %d %s: state %d cursor %d pick %d | states %d %d %d %d | hash %08x%c", (int)sTsPar.frame,
           (int)q, what, (int)sTsPar.st[q], (int)TeamSel_PortParCursor(q), (int)TS_PAR_M(q).chara, (int)sTsPar.st[0],
           (int)sTsPar.st[1], (int)sTsPar.st[2], (int)sTsPar.st[3], (unsigned)h, 10);
}

/* What slot q's view of its side's reel is: a grid row, or the forms of the cell it chose. */
static void TeamSel_PortParView(s32 q, s32 *mode, s32 *key) {
    TsMember *m = &TS_PAR_M(q);

    if (sTsPar.st[q] == TS_PAR_FORM || (sTsPar.st[q] >= TS_PAR_COLOR && sTsPar.formPick[q])) {
        *mode = 1;
        *key = m->row * TS_COLS + m->col;
    } else {
        *mode = 0;
        *key = m->row;
    }
}

/* Chip k of side s's reel to clip state `want` (0 off, 1 the cursor, 2 picked: the game's fl_off_start / fl_on_start /
   fl_ok), only when it changes. */
static void TeamSel_PortParChip(s32 s, s32 k, s32 want) {
    static char *const kLabel[3] = {"fl_off_start", "fl_on_start", "fl_ok"};
    MFlash *f = &gTeamSel->flash[3 + s];
    MFlashRef ref;
    char name[24];

    if (sTsPar.chipSt[s][k] == want) {
        return;
    }
    sTsPar.chipSt[s][k] = want;
    sprintf(name, "mc_chara_chip_%03d", k);
    Flash_FindLabel(f, NULL, name, &ref);
    Flash_ClipGotoLabel(f, &ref, kLabel[want]);
}

/* Member `member`'s costume plate of side s's Select Color panel to a label (TeamSel_ClipGoto reads the side's cur). */
static void TeamSel_PortParColor(s32 s, s32 member, char *label) {
    s32 cur = gTeamSel->side[s]->cur;

    gTeamSel->side[s]->cur = member;
    TeamSel_ClipGoto(5 + s, s, TEAMSEL_CLIP_COLOR_PLATE, label);
    gTeamSel->side[s]->cur = cur;
}

/* (part 191, session of 4 copies) The chips of side s's team panel (the game's team movie, its member plates over the END
   plate): member i = slot s + 2 i: his confirmed character; mine also at my END; else empty (the game's empty plate). */
static void TeamSel_PortParTeamTex(s32 s) {
    static const s32 kSlot[2] = {1, 4}; /* (TeamSel_SetTeamTex's places of members 0 and 1) */
    s32 i;

    for (i = 0; i < 2; i++) {
        s32 q = s + 2 * i, c = -1;
        if (sTsPar.st[q] == TS_PAR_DONE) {
            c = TS_PAR_M(q).chara;
        } else if (q == TeamSel_PortParMine() && sTsPar.st[q] == TS_PAR_END) {
            c = sTsPar.pend[q];
        }
        gTeamSel->teamTex[s][kSlot[i]] = c >= 0 && c < TS_RANDOM ? ((MTexRes *)MPACK_AT(gTeamSel->chipPack, c + 1))->tex : NULL;
    }
}

/* (part 191, session of 4 copies) My side's END: from Select Color on (END, confirmed) the reel goes out and the team panel
   comes in with the cursor on its END plate ("fl_on_start"; "fl_ok" once confirmed), as the game's after a member's
   Select Color; back to Select Color the panel goes out and the reel comes back. endShown 3: both out (the stage). */
static void TeamSel_PortParEndView(s32 s, s32 q) {
    static char *const kPlate[3] = {"fl_off_start", "fl_on_start", "fl_ok"};
    MFlash *team = &gTeamSel->flash[1 + s];
    MFlashRef ref;
    s32 want = sTsPar.st[q] == TS_PAR_END ? 1 : (sTsPar.st[q] == TS_PAR_DONE ? 2 : 0), k;

    TeamSel_PortParTeamTex(s);
    if (want == sTsPar.endShown[s]) {
        return;
    }
    if (want != 0 && (sTsPar.endShown[s] == 0 || sTsPar.endShown[s] == 3)) {
        if (sTsPar.endShown[s] == 0) {
            Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_out", 1);
        }
        Flash_GotoLabel(team, "fl_in", 1);
    } else if (want == 0) {
        if (sTsPar.endShown[s] != 3) {
            Flash_GotoLabel(team, "fl_out", 1);
        }
        Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_in", 1);
        for (k = 0; k < TS_COLS; k++) {
            sTsPar.chipSt[s][k] = -1; /* (relit by the chips below) */
        }
    }
    Flash_FindLabel(team, NULL, "mc_menu_plate", &ref);
    Flash_ClipGotoLabel(team, &ref, kPlate[want]);
    if (sTsPar.trace) {
        printf("bt3: selpar: frame %d my END view %d -> %d%c", (int)sTsPar.frame, (int)sTsPar.endShown[s], (int)want, 10);
    }
    sTsPar.endShown[s] = want;
}

/* Side s's movies follow its focus member: the reel's chips (its row, or its cell's forms: the game's reel animations),
   the lit chips of both members on that view, the Select Color panel of the focus member. (part 191) In a session of 4
   copies only my side's, with only my cursor, and my END. */
static void TeamSel_PortParSync(s32 s) {
    TeamSelSide *side = gTeamSel->side[s];
    s32 m = sTsPar.focus[s], q, mode, key, k, o, want[TS_COLS];

    if (sTsPar.net && (TeamSel_PortParMine() & 1) != s) {
        return; /* (part 191) the rival side's reel, panel and team panel are not drawn: nothing to follow */
    }
    if (sTsPar.me >= 0 && (TeamSel_PortParMine() & 1) == s) {
        m = TeamSel_PortParMine() >> 1; /* (online: my side's reel is always mine; part randsel: or the CPU the host drives) */
    } else if (sTsPar.st[s + 2 * m] == TS_PAR_DONE && sTsPar.st[s + 2 * (m ^ 1)] != TS_PAR_DONE) {
        m ^= 1; /* (a confirmed member leaves the reel to the one still choosing) */
    }
    sTsPar.focus[s] = m;
    q = s + 2 * m;
    side->cur = m;
    TeamSel_PortParView(q, &mode, &key);
    if (mode != sTsPar.shownMode[s] || key != sTsPar.shownKey[s]) {
        for (k = 0; k < TS_COLS; k++) {
            TeamSel_PortParChip(s, k, 0);
        }
        if (mode != sTsPar.shownMode[s] || mode == 1) {
            Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_form", 1);
        } else {
            /* (part 182, the user) the reel turns the way the player pressed, as the game's (up: "fl_reel_down"), also when
               the cursor wraps from the first row to the last or back; without a press of his this frame (the other
               member's view shown) by the rows */
            s32 up = sTsPar.vdir[q] != 0 ? sTsPar.vdir[q] < 0 : key < sTsPar.shownKey[s];
            const char *reel = up ? "fl_reel_down" : "fl_reel_up";
            Flash_GotoLabel(&gTeamSel->flash[3 + s], (char *)reel, 1);
            if (sTsPar.trace) {
                printf("bt3: selpar: frame %d side %d reel: row %d -> %d, %s%c", (int)sTsPar.frame, (int)s,
                       (int)sTsPar.shownKey[s], (int)key, reel, 10);
            }
        }
        side->mask = 1;
        if (mode) {
            side->flags |= TEAMSEL_SIDE_FORM;
            TeamSel_SetGridFormChips(s);
        } else {
            side->flags &= ~TEAMSEL_SIDE_FORM;
            TeamSel_SetChips(s);
        }
        sTsPar.shownMode[s] = mode;
        sTsPar.shownKey[s] = key;
    }
    side->chara = TeamSel_PortParCursor(q);
    if (sTsPar.net) {
        TeamSel_PortParEndView(s, q); /* (part 191) */
    }
    for (k = 0; k < TS_COLS; k++) {
        want[k] = 0;
    }
    for (o = 0; o < 2; o++) { /* (both members' cursors, when on the view shown) */
        s32 qo = s + 2 * o, mo, ko, idx;
        if (sTsPar.st[qo] == TS_PAR_DONE || (sTsPar.net && qo != TeamSel_PortParMine())) { /* (part 191: online only mine) */
            continue;
        }
        TeamSel_PortParView(qo, &mo, &ko);
        if (mo != mode || ko != key) {
            continue;
        }
        idx = mode ? TS_PAR_M(qo).form : TS_PAR_M(qo).col;
        if (idx < 0 || idx >= TS_COLS) {
            continue;
        }
        if (sTsPar.st[qo] <= TS_PAR_FORM) {
            want[idx] = 1;
        } else if (want[idx] == 0) {
            want[idx] = 2;
        }
    }
    for (k = 0; k < TS_COLS; k++) {
        TeamSel_PortParChip(s, k, want[k]);
    }
    if (sTsPar.st[q] == TS_PAR_COLOR) { /* (the focus member's Select Color) */
        gTeamSel->colorCount[s] = sTsPar.colors[q];
        if (sTsPar.panel[s] == 0) {
            Flash_GotoLabel(&gTeamSel->flash[5 + s], "fl_color_in", 1);
            TeamSel_PortParColor(s, m, "fl_on_start");
        } else if (sTsPar.panel[s] != m + 1) {
            TeamSel_PortParColor(s, sTsPar.panel[s] - 1, "fl_off_start");
            TeamSel_PortParColor(s, m, "fl_on_start");
        }
        sTsPar.panel[s] = m + 1;
    } else if (sTsPar.panel[s] != 0) {
        TeamSel_PortParColor(s, sTsPar.panel[s] - 1, "fl_off_start");
        /* (closes it; "fl_color_cansel" would go back to the Custom Select plates) */
        Flash_GotoLabel(&gTeamSel->flash[5 + s], "fl_color_ok", 1);
        sTsPar.panel[s] = 0;
    }
}

/* (part 243) The battle-damaged model of `chara`'s costume `color` is on the disc (file chara * 10 + 0x594 + costume: the
   one a fight swaps in when the clothes tear, battle_load.c; the plain ones are 0x590 + costume). Read from the disc,
   the same on every copy. */
static s32 TeamSel_PortParTornOk(s32 chara, s32 color) {
    extern long Port_GameFileSize(int id); /* port/src/plat_file.c */
    return chara >= 0 && chara < 161 && color >= 0 && color < 4 && Port_GameFileSize((int)(chara * 10 + 0x594 + color)) > 0;
}

/* Slot q picked `chara` (from the form reel or not): on to its Select Color. */
static void TeamSel_PortParPick(s32 q, s32 chara, s32 fromForm) {
    sTsPar.torn[q] = 0; /* (part 243: a new pick starts on the plain costumes) */
    sTsPar.pend[q] = chara;
    sTsPar.formPick[q] = fromForm;
    if (sTsPar.net && chara >= 0 && chara == sTsFav[q][0]) { /* (fixb13) his favourite: its saved costume (and battle-damaged version) */
        TS_PAR_M(q).color = sTsFav[q][1];
    }
    sTsPar.colors[q] = ChrTbl_WrapCostume(chara, &TS_PAR_M(q).color);
    if (sTsPar.net && chara >= 0 && chara == sTsFav[q][0] && sTsFav[q][2] && TS_PAR_M(q).color == sTsFav[q][1] &&
        TeamSel_PortParTornOk(chara, TS_PAR_M(q).color)) {
        sTsPar.torn[q] = 1;
    }
    sTsPar.st[q] = TS_PAR_COLOR;
    Snd_PlaySe(1, 1);
    TeamSel_PortParTrace(q, "picked");
}

/* One slot's buttons (its own pad only). */
static void TeamSel_PortParSlot(s32 q) {
    Pad *pad = TeamSel_PortParPad(q);
    s32 s = q & 1, m = q >> 1, k;
    TsMember *mem = &TS_PAR_M(q);
    TsCell *cell;
    u32 rep = pad->gameRepeat, prs = pad->gamePressed;

    if (!(rep & 0xF) && !(prs & 0xE00)) { /* (part 243: Square too) */
        return;
    }
    if (!sTsPar.net && sTsPar.focus[s] != m) { /* (the side's reel shows this player's view before his move: its chips, its
                                                  panel; part 191: online the reel is always mine) */
        sTsPar.focus[s] = m;
        TeamSel_PortParSync(s);
    }
    cell = &gTeamSel->cells[s][mem->row * TS_COLS + mem->col];
    switch (sTsPar.st[q]) {
    case TS_PAR_GRID:
        if (rep & 1) {
            ChrGrid_MoveLeft(gTeamSel->cells[s], &mem->col, mem->row);
            Snd_PlaySe(2, 0);
        } else if (rep & 2) {
            ChrGrid_MoveRight(gTeamSel->cells[s], &mem->col, mem->row);
            Snd_PlaySe(2, 0);
        } else if (rep & 8) {
            if (gTeamSel->rows[s] >= 2) {
                ChrGrid_MoveUp(gTeamSel->cells[s], &mem->col, &mem->row, gTeamSel->rows[s]);
                sTsPar.vdir[q] = -1; /* (part 182: the reel's way, TeamSel_PortParSync) */
                Snd_PlaySe(2, 2);
            }
        } else if (rep & 4) {
            if (gTeamSel->rows[s] >= 2) {
                ChrGrid_MoveDown(gTeamSel->cells[s], &mem->col, &mem->row, gTeamSel->rows[s]);
                sTsPar.vdir[q] = 1;
                Snd_PlaySe(2, 1);
            }
        } else if ((prs & 0x400) && sTsPar.net && q == Port_NetLobbyLeaderSlot() && q >= 0 && Port_NetLobbySession() && sTsPar.hostBack == 0) {
            /* (part espect12) the LEADER's own grid only: with the leader watching nobody's Triangle takes everybody back */
            /* (part randsel; the owner: "en lobbies el lider deberia en la seleccion de personajes volver hacia atras, devolviendo
               a todos a la lobby denuevo") Triangle on the HOST's own grid (nothing of his left to undo): every copy fades out
               (the same frame: this press is the network's, game state) and TS_PAR_HOSTBACK frames later leaves the session,
               back to the lobby; no penalty (a lobby). Tied to the room's host slot, not to playing (spectators: later). */
            extern void Port_NetSessionLeaveLobby(void); /* gs/net.c: every copy leaves (once its blank is sure) */
            extern void Port_NetLobbyAskNote(int slot, int what);
            sTsPar.hostBack = sTsPar.frame > 0 ? sTsPar.frame : 1;
            Port_NetSessionLeaveLobby(); /* (back to the SAME room) */
            ColorFade_StartOut(0, 0, 0, TS_PAR_HOSTBACK); /* (longer than the leave takes: the select never ends by it) */
            Snd_PlaySe(1, 2);
            TeamSel_PortParTrace(q, "the lobby's host went back: everybody back to the lobby");
        } else if ((prs & 0x400) && sTsPar.net && Port_NetSlotKind(q) == 1) { /* (part lobbyfull) cancel on a CPU's grid: back to
                                                                                  the slot the host chose before it */
            s32 prev = -1;
            if (TeamSel_PortParDriver(&prev) == q && prev >= 0 && sTsPar.st[prev] == TS_PAR_DONE) {
                TS_PAR_M(prev).chara = -1;
                sTsPar.st[prev] = TS_PAR_END;
                Snd_PlaySe(1, 2);
                TeamSel_PortParTrace(prev, "confirmation undone (the host went back from a CPU)");
            }
        } else if (prs & 0x200) {
            if (cell->id == TS_CUSTOM) {
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused (custom: not in this select)");
            } else if (cell->id == TS_RANDOM) { /* (part randsel; the owner: "se deberia poder elegir como en el juego original
                                                   el traje 1 o 2 del aleatorio, y tambien ... el destruido con cuadrado") no
                                                   forms: its Select Color with 2 costumes, as the offline select's Random
                                                   (colorCount 2); the character is drawn with the map vote's result */
                sTsPar.torn[q] = 0;
                sTsPar.pend[q] = TS_RANDOM;
                sTsPar.formPick[q] = 0;
                sTsPar.colors[q] = 2;
                if (!(mem->color >= 0 && mem->color < 2)) {
                    mem->color = 0;
                }
                sTsPar.st[q] = TS_PAR_COLOR;
                Snd_PlaySe(1, 1);
                TeamSel_PortParTrace(q, "Random: its Select Color (costume 1 or 2)");
            } else if (cell->formCount != 0) {
                if (!(mem->form < cell->formCount) || mem->form < 0) {
                    mem->form = 0;
                }
                sTsPar.st[q] = TS_PAR_FORM;
                Snd_PlaySe(2, 0x29);
                TeamSel_PortParTrace(q, "forms");
            } else if (TeamSel_PortParFree(s, m, cell->id)) {
                TeamSel_PortParPick(q, cell->id, 0);
            } else {
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused (the teammate has him)");
            }
        }
        break;
    case TS_PAR_FORM: {
        s32 forms[TS_COLS];
        for (k = 0; k < TS_COLS; k++) { /* (the reel's chips of this cell, as TeamSel_SetGridFormChips makes them) */
            forms[k] = k < cell->formCount ? cell->form[k] : TS_EMPTY;
        }
        if (rep & 1) {
            ChrGrid_PrevForm(forms, &mem->form);
            Snd_PlaySe(2, 0);
        } else if (rep & 2) {
            ChrGrid_NextForm(forms, &mem->form);
            Snd_PlaySe(2, 0);
        } else if (prs & 0x200) {
            if (TeamSel_PortParFree(s, m, TeamSel_PortParCursor(q))) {
                TeamSel_PortParPick(q, TeamSel_PortParCursor(q), 1);
            } else {
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused (the teammate has him)");
            }
        } else if (prs & 0x400) {
            sTsPar.st[q] = TS_PAR_GRID;
            Snd_PlaySe(2, 0x29);
            TeamSel_PortParTrace(q, "back to the grid");
        }
        break;
    }
    case TS_PAR_COLOR:
        if (rep & 3) {
            if (sTsPar.panel[s] == m + 1) {
                TeamSel_PortParColor(s, m, "fl_off_start");
            }
            mem->color += (rep & 1) ? -1 : 1;
            if (mem->color < 0) {
                mem->color = sTsPar.colors[q] - 1;
            } else if (!(mem->color < sTsPar.colors[q])) {
                mem->color = 0;
            }
            if (sTsPar.panel[s] == m + 1) {
                TeamSel_PortParColor(s, m, "fl_on_start");
            }
            Snd_PlaySe(1, 0);
        } else if (prs & 0x800) { /* (part 243) Square: the costumes' battle-damaged versions, and back */
            if (sTsPar.pend[q] == TS_RANDOM || TeamSel_PortParTornOk(sTsPar.pend[q], mem->color)) { /* (part randsel: Random's
                                                                                                    is checked once drawn) */
                sTsPar.torn[q] ^= 1;
                Snd_PlaySe(1, 0);
                TeamSel_PortParTrace(q, sTsPar.torn[q] ? "battle-damaged costumes" : "plain costumes");
            } else {
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused (no battle-damaged model file)");
            }
        } else if (prs & 0x200) {
            if (!TeamSel_PortParFree(s, m, sTsPar.pend[q])) { /* (the teammate confirmed him meanwhile) */
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused (the teammate has him)");
                break;
            }
            if (sTsPar.net) { /* (part 191) on to this player's own END: the confirmation is there */
                sTsPar.st[q] = TS_PAR_END;
                if (sTsPar.panel[s] == m + 1) {
                    Flash_GotoLabel(&gTeamSel->flash[5 + s], "fl_color_ok", 1);
                    TeamSel_PortParColor(s, m, "fl_ok");
                    sTsPar.panel[s] = 0;
                }
                Snd_PlaySe(1, 1);
                TeamSel_PortParTrace(q, "on to END");
                break;
            }
            mem->chara = sTsPar.pend[q];
            mem->plate = 0; /* (always the plain set: no Z Items) */
            memset(&mem->items, 0, sizeof(TsItemSet));
            sTsPar.st[q] = TS_PAR_DONE;
            if (sTsPar.panel[s] == m + 1) {
                Flash_GotoLabel(&gTeamSel->flash[5 + s], "fl_color_ok", 1);
                TeamSel_PortParColor(s, m, "fl_ok");
                sTsPar.panel[s] = 0;
            }
            Snd_PlaySe(1, 1);
            TeamSel_PortParTrace(q, "confirmed");
        } else if (prs & 0x400) {
            sTsPar.st[q] = sTsPar.formPick[q] ? TS_PAR_FORM : TS_PAR_GRID;
            Snd_PlaySe(1, 2);
            TeamSel_PortParTrace(q, "back from Select Color");
        }
        break;
    case TS_PAR_END: /* (part 191, session of 4 copies) */
        if (prs & 0x200) {
            if (!TeamSel_PortParFree(s, m, sTsPar.pend[q])) { /* (the teammate confirmed him meanwhile: the first to confirm
                                                                  keeps him; in one frame the leader, handled first) */
                Snd_PlaySe(1, 7);
                TeamSel_PortParTrace(q, "refused at END (the teammate has him)");
                break;
            }
            mem->chara = sTsPar.pend[q];
            mem->plate = 0; /* (always the plain set: no Z Items) */
            memset(&mem->items, 0, sizeof(TsItemSet));
            sTsPar.st[q] = TS_PAR_DONE;
            Snd_PlaySe(1, 1);
            TeamSel_PortParTrace(q, "confirmed (END)");
        } else if (prs & 0x400) {
            sTsPar.st[q] = TS_PAR_COLOR;
            Snd_PlaySe(1, 2);
            TeamSel_PortParTrace(q, "back from END");
        }
        break;
    case TS_PAR_DONE:
        if (prs & 0x400) {
            mem->chara = -1;
            sTsPar.st[q] = sTsPar.net ? TS_PAR_END : TS_PAR_COLOR; /* (part 191: online back to the END) */
            Snd_PlaySe(1, 2);
            TeamSel_PortParTrace(q, "confirmation undone");
        }
        break;
    }
}

/* (part 294b) The select's clock while the time is up: the notice's frames, then the session's close (every frame, until
   this copy goes). 1 = the select takes no input. */
static s32 TeamSel_PortClkOver(void) {
    extern void Port_NetSessionClose(void); /* port/src/gs/net.c */

    if (sTsClk.over == 0 && !sTsClk.closing) {
        return 0;
    }
    if (sTsClk.over > 0 && --sTsClk.over == TS_CLK_NOTICE - TS_CLK_REPORT) {
        /* (part randsel, R5) who did not choose, told to the meeting point BEFORE this copy leaves (so the leave is not
           taken as going back): TS_CLK_REPORT frames after the time ran out, far past any rollback (the frame is sure), and
           TS_CLK_NOTICE - TS_CLK_REPORT frames before every copy leaves. Every copy tells the same slots (game state). */
        extern void Port_NetSelectTimeout(int gameSlots); /* port/src/gs/net.c */
        Port_NetSelectTimeout(sTsClk.mask);
    }
    if (sTsClk.over == 0 && !sTsClk.closing) {
        sTsClk.closing = 1;
        /* (part randsel) a soft end, not a cut: the screen fades out (every copy at the same frame) while the session closes
           (the close is told at once below; the fade is longer than the leave takes, so the select never ends by it) */
        ColorFade_StartOut(0, 0, 0, TS_CLK_FADE);
        printf("bt3: selclock: frame %d: the notice is over: the session is closed%c", (int)sTsPar.frame, 10);
    }
    if (sTsClk.closing) {
        Port_NetSessionClose();
    }
    return 1;
}

/* (part 294b) The select's clock after this frame's presses: each slot not confirmed loses a frame; a slot at 0 without
   its confirmation = the time is up for everybody (the notice, then the close). */
static void TeamSel_PortClkTick(void) {
    s32 q;

    for (q = 0; q < TS_V1_QUADS; q++) {
        if (sTsPar.st[q] != TS_PAR_DONE && sTsClk.left[q] > 0) {
            sTsClk.left[q]--;
        }
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (sTsPar.st[q] != TS_PAR_DONE && sTsClk.left[q] == 0) {
            sTsClk.mask |= 1 << q;
        }
    }
    if (sTsClk.mask != 0) {
        sTsClk.over = TS_CLK_NOTICE;
        Snd_PlaySe(1, 7); /* (the game's buzzer, as a refused press) */
        printf("bt3: selclock: frame %d: the time is up: slots %s%s%s%sdid not choose a character (left %d %d %d %d) | hash %08x%c",
               (int)sTsPar.frame, (sTsClk.mask & 1) ? "0 " : "", (sTsClk.mask & 2) ? "1 " : "", (sTsClk.mask & 4) ? "2 " : "",
               (sTsClk.mask & 8) ? "3 " : "", (int)sTsClk.left[0], (int)sTsClk.left[1], (int)sTsClk.left[2], (int)sTsClk.left[3],
               (unsigned)TeamSel_PortParHash(), 10);
    }
}

/* TeamSel_Input while the teams are chosen: the 4 slots in turn (the leaders first: in one frame the leader wins), each
   side's movies after, and with the 4 confirmed on to the stage (the game's step: pad 0 chooses it). */
static void TeamSel_PortParInput(void) {
    s32 q, s, k;

    sTsPar.frame++;
    if (sTsClk.on && TeamSel_PortClkOver()) {
        return; /* (part 294b) the time is up */
    }
    if (sTsPar.hostBack != 0) { /* (part randsel) the lobby's host went back: no more input (the copies are leaving) */
        return;
    }
    sTsParDrv = sTsPar.net ? TeamSel_PortParDriver(NULL) : -1; /* (part lobbyfull: one press drives one slot) */
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 silent = gPortSeSilent;
        if (sTsPar.net && q != TeamSel_PortParMine()) {
            gPortSeSilent = 1; /* (part 191: the others' sounds asked for as on their copies, with no volume) */
        }
        TeamSel_PortParSlot(q);
        gPortSeSilent = silent;
    }
    for (s = 0; s < TEAMSEL_SIDES; s++) {
        TeamSel_PortParSync(s);
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        sTsPar.vdir[q] = 0; /* (part 182: this frame's presses only) */
    }
    if (sTsClk.on) {
        TeamSel_PortClkTick(); /* (part 294b) */
        if (sTsClk.over > 0) {
            return;
        }
    }
    for (q = 0; q < TS_V1_QUADS && sTsPar.st[q] == TS_PAR_DONE; q++) {
    }
    if (q < TS_V1_QUADS) {
        return;
    }
    for (s = 0; s < TEAMSEL_SIDES; s++) {
        gTeamSel->side[s]->memberCount = sTsPar.net && Port_NetSlotKind(s + 2) == 2 ? 1 : 2; /* (part lobbyfull: an empty partner place) */
        gTeamSel->side[s]->state = TEAMSEL_ST_DONE;
        for (k = 0; k < TS_COLS; k++) {
            TeamSel_PortParChip(s, k, 0);
        }
        if (sTsPar.net) { /* (part 191: my reel is out already; my team panel goes; part randsel: per side) */
            if (sTsPar.endShown[s] != 0 && sTsPar.endShown[s] != 3) {
                Flash_GotoLabel(&gTeamSel->flash[1 + s], "fl_out", 1);
            }
            if (sTsPar.endShown[s] == 0) {
                Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_out", 1);
            }
            sTsPar.endShown[s] = 3;
            continue;
        }
        Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_out", 1);
    }
    Flash_GotoLabel(&gTeamSel->flash[0], "fl_map", 1);
    IconWin_Open();
    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
    gTeamSel->flags |= TEAMSEL_STAGE;
    gTeamSel->faceMask = 1;
    gTeamSel->stage->state = TEAMSEL_STAGE_GRID;
    printf("bt3: selpar: frame %d: all 4 confirmed (%d %d / %d %d, costumes %d %d / %d %d): on to the stage%c",
           (int)sTsPar.frame, (int)TS_PAR_M(0).chara, (int)TS_PAR_M(2).chara, (int)TS_PAR_M(1).chara, (int)TS_PAR_M(3).chara,
           (int)TS_PAR_M(0).color, (int)TS_PAR_M(2).color, (int)TS_PAR_M(1).color, (int)TS_PAR_M(3).color, 10);
    {   /* (part 285) the session's map vote: each slot its own map select from the screen's first cursor (the same on every
           copy: the session reads the tt_ keys as their defaults, Random) */
        extern int Port_NetSession(void); /* port/src/gs/net.c */
        if (sTsPar.net && Port_NetSession()) {
            s32 q, again = sTsMap.on; /* (part 294: a vote again after a cancel; gTeamSel->stage is then my own cursor's) */
            s32 backs[TS_V1_QUADS], round = sTsMap.round + 1;
            s32 col = sTsMap.startCol, row = sTsMap.startRow, stage = sTsMap.startStage, bgm = sTsMap.startBgm;
            memcpy(backs, sTsMap.backs, sizeof(backs));
            memset(&sTsMap, 0, sizeof(sTsMap));
            sTsMap.on = 1;
            if (again) {
                memcpy(sTsMap.backs, backs, sizeof(backs));
                sTsMap.round = round;
                sTsMap.gate = TS_MAP_REOPEN_WAIT;
            } else {
                col = gTeamSel->stage->col;
                row = gTeamSel->stage->row;
                stage = gTeamSel->stage->stage;
                bgm = gTeamSel->stage->bgm;
            }
            sTsMap.startCol = col;
            sTsMap.startRow = row;
            sTsMap.startStage = stage;
            sTsMap.startBgm = bgm;
            for (q = 0; q < TS_V1_QUADS; q++) {
                s32 fav = Port_NetSlotKind(q) > 0 ? -1 : TeamSel_PortMapFavCell(q); /* (part mapafav14) */
                sTsMap.col[q] = fav >= 0 ? fav % TS_STAGE_COLS : col;
                sTsMap.row[q] = fav >= 0 ? fav / TS_STAGE_COLS : row;
                sTsMap.stage[q] = fav >= 0 ? gTeamSel->stageIds[fav] : stage;
                sTsMap.bgmCursor[q] = bgm;
                sTsMap.bgm[q] = bgm;
                sTsMap.state[q] = Port_NetSlotKind(q) > 0 ? TS_MAP_VOTED : TS_MAP_GRID; /* (part lobbyfull: no vote from a CPU / empty place) */
                if (fav >= 0) {
                    printf("bt3: mapvote: slot %d starts on its favourite map: stage %d (cell %d)%c", (int)q, (int)sTsMap.stage[q], (int)fav, 10);
                }
            }
            if (sTsPar.me >= 0 && sTsPar.me < TS_V1_QUADS) { /* (part mapafav14) my screen on my own first cursor (presentation) */
                TeamSelStage *ms = gTeamSel->stage;
                s32 me = sTsPar.me, oldRow = ms->row, oldStage = ms->stage;
                if (sTsMap.col[me] != ms->col || sTsMap.row[me] != ms->row) {
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
                    TeamSel_PortMapMirror(me);
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                    if (ms->row != oldRow) {
                        TeamSel_SetStageChips();
                    }
                    if (ms->stage != oldStage) {
                        TeamSel_RequestStage();
                    }
                }
            }
            printf("bt3: mapvote: frame %d: each player chooses his own map and music (my slot %d); cursor on stage %d, music %d; "
                   "vote %d, backs %d %d %d %d%c", (int)sTsPar.frame, (int)sTsPar.me, (int)stage, (int)gTeamSel->bgmIds[bgm],
                   (int)sTsMap.round + 1, (int)sTsMap.backs[0], (int)sTsMap.backs[1], (int)sTsMap.backs[2], (int)sTsMap.backs[3], 10);
        }
    }
}

/* The stage's cancel (pad 0): back to the teams; slot 0's confirmation undone (pad 0's own), the others stay. (part 294) The
   slots of `mask` (bit q = slot q) have theirs undone: the map vote's going back (1 = slot 0, the stage's cancel as before). */
static void TeamSel_PortParStageBack(s32 mask) {
    s32 s, k, q;

    for (s = 0; s < TEAMSEL_SIDES; s++) {
        gTeamSel->side[s]->memberCount = 0;
        gTeamSel->side[s]->cur = sTsPar.focus[s];
        gTeamSel->side[s]->state = TEAMSEL_ST_GRID;
        if (!sTsPar.net || s != (TeamSel_PortParMine() & 1)) { /* (part 191: my side's comes back with my END view, the next sync) */
            Flash_GotoLabel(&gTeamSel->flash[3 + s], "fl_in", 1);
            sTsPar.endShown[s] = 0; /* (part randsel) */
        }
        for (k = 0; k < TS_COLS; k++) {
            sTsPar.chipSt[s][k] = -1; /* (relit by the next sync) */
        }
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (mask & (1 << q)) {
            TS_PAR_M(q).chara = -1;
            sTsPar.st[q] = sTsPar.net ? TS_PAR_END : TS_PAR_COLOR; /* (part 191: online back to the slot's END) */
            TeamSel_PortParTrace(q, "back from the stage: confirmation undone");
        }
    }
}

/* ---- (part 285) the session's map vote (the notes are over sTsMap) ---- */

/* My slot's map select into the screen's own (what the movie, the picture loader, View 2 and the drawing read). */
static void TeamSel_PortMapMirror(s32 q) {
    TeamSelStage *m = gTeamSel->stage;

    m->col = sTsMap.col[q];
    m->row = sTsMap.row[q];
    m->stage = sTsMap.stage[q];
    m->state = sTsMap.state[q] == TS_MAP_BGM ? TEAMSEL_STAGE_BGM : TEAMSEL_STAGE_GRID;
    m->bgmCursor = sTsMap.bgmCursor[q];
    m->bgm = sTsMap.bgm[q];
}

/* A stage a slot may vote for: a stage of the disc or Random (not a locked / empty cell, not a stage added from outside). */
static s32 TeamSel_PortMapVotable(s32 id) {
    return id >= 0 && id <= TS_STAGE_RANDOM;
}

static void TeamSel_PortMapTrace(s32 q, const char *what) {
    printf("bt3: mapvote: frame %d slot %d %s: stage %d music %d (cell %d) | states %d %d %d %d | hash %08x%c", (int)sTsMap.frame,
           (int)q, what, (int)sTsMap.stage[q], (int)gTeamSel->bgmIds[sTsMap.bgm[q]], (int)(sTsMap.row[q] * TS_STAGE_COLS + sTsMap.col[q]),
           (int)sTsMap.state[0], (int)sTsMap.state[1], (int)sTsMap.state[2], (int)sTsMap.state[3], (unsigned)TeamSel_PortParHash(), 10);
}

/* Slot q's pad on its own map / music select: the game's steps of TeamSel_Input (pad 0's there) on the slot's own cursor;
   the movie, the picture and the preview music only for my slot. (part 294) 1 = the slot goes back to the characters. */
static s32 TeamSel_PortMapSlot(s32 q) {
    Pad *pad = PAD_AT(q); /* (part lobbyfull: each player's own pad, never the CPUs' driver of the characters) */
    s32 mine = q == sTsPar.me;
    s32 *ids = gTeamSel->stageIds;
    s32 back = 0;

    if (Port_NetSlotKind(q) > 0) {
        return 0; /* (part lobbyfull) a CPU / empty place does not vote (it is counted as voted, with no vote) */
    }
    switch (sTsMap.state[q]) {
    case TS_MAP_GRID:
        if ((pad->gameRepeat & 1) || (pad->gameRepeat & 2)) {
            if (mine) {
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
            }
            if (pad->gameRepeat & 1) {
                StgGrid_MoveLeft(ids, &sTsMap.col[q], sTsMap.row[q]);
            } else {
                StgGrid_MoveRight(ids, &sTsMap.col[q], sTsMap.row[q]);
            }
            if (sTsMap.col[q] != TS_STAGE_COLS) {
                sTsMap.stage[q] = ids[sTsMap.row[q] * TS_STAGE_COLS + sTsMap.col[q]];
            }
            if (mine) {
                TeamSel_PortMapMirror(q);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                if (sTsMap.col[q] != TS_STAGE_COLS) {
                    TeamSel_RequestStage();
                }
            }
            Snd_PlaySe(2, 0);
        } else if (((pad->gameRepeat & 8) || (pad->gameRepeat & 4)) && sTsMap.col[q] != TS_STAGE_COLS) {
            s32 up = (pad->gameRepeat & 8) != 0;
            if (mine) {
                Flash_GotoLabel(&gTeamSel->flash[0], up ? "fl_reel_down" : "fl_reel_up", 1);
                gTeamSel->stage->mask = 1;
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
            }
            if (up) {
                StgGrid_MoveUp(ids, &sTsMap.col[q], &sTsMap.row[q], sPortStageRows);
            } else {
                StgGrid_MoveDown(ids, &sTsMap.col[q], &sTsMap.row[q], sPortStageRows);
            }
            sTsMap.stage[q] = ids[sTsMap.row[q] * TS_STAGE_COLS + sTsMap.col[q]];
            if (mine) {
                TeamSel_PortMapMirror(q);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                TeamSel_SetStageChips();
                TeamSel_RequestStage();
            }
            Snd_PlaySe(2, up ? 2 : 1);
        } else if (pad->gamePressed & 0x200) {
            if (sTsMap.col[q] == TS_STAGE_COLS) { /* the music plate: its list */
                sTsMap.bgmCursor[q] = sTsMap.bgm[q];
                sTsMap.state[q] = TS_MAP_BGM;
                if (mine) {
                    gTeamSel->stage->mask = 0;
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_ok");
                    Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm", 1);
                    IconWin_SetIcon(1);
                    TeamSel_PortMapMirror(q);
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_on_start");
                }
                Snd_PlaySe(1, 1);
            } else if (TeamSel_PortMapVotable(sTsMap.stage[q])) { /* the vote */
                sTsMap.state[q] = TS_MAP_VOTED;
                if (mine) {
                    gTeamSel->stage->mask = 0;
                    TeamSel_PortMapMirror(q);
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_ok");
                }
                Snd_PlaySe(1, 1);
                TeamSel_PortMapTrace(q, "votes");
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pad->gamePressed & 0x400) { /* (part 294) no vote cast: back to the characters, while it may */
            if (sTsMap.backs[q] < TS_MAP_BACKS) {
                back = 1;
                Snd_PlaySe(1, 2);
            } else {
                Snd_PlaySe(1, 7);
                TeamSel_PortMapTrace(q, "may not go back any more");
            }
        }
        break;
    case TS_MAP_BGM:
        if (pad->gameRepeat & 8) {
            if (--sTsMap.bgmCursor[q] < 0) {
                sTsMap.bgmCursor[q] = gTeamSel->bgmCount - 1;
            }
            Snd_PlaySe(1, 0);
        } else if (pad->gameRepeat & 4) {
            if (++sTsMap.bgmCursor[q] > gTeamSel->bgmCount - 1) {
                sTsMap.bgmCursor[q] = 0;
            }
            Snd_PlaySe(1, 0);
        } else if ((pad->gamePressed & 0x200) || (pad->gamePressed & 0x400)) {
            s32 ok = (pad->gamePressed & 0x200) != 0;
            if (ok && gTeamSel->bgmIds[sTsMap.bgmCursor[q]] == TS_BGM_LOCKED) {
                Snd_PlaySe(1, 7);
                break;
            }
            if (ok) {
                sTsMap.bgm[q] = sTsMap.bgmCursor[q];
            } else {
                sTsMap.bgmCursor[q] = sTsMap.bgm[q];
            }
            sTsMap.state[q] = TS_MAP_GRID;
            if (mine) {
                s32 id = gTeamSel->bgmIds[sTsMap.bgm[q]];
                Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm_cansel", 1);
                IconWin_SetIcon(0);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_off_start");
                TeamSel_PortMapMirror(q);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                if (ok && id != TS_BGM_RANDOM) {
                    Bgm_Play(PORT_BGM_FILE(id)); /* (my preview of my song only) */
                }
            }
            Snd_PlaySe(1, ok ? 1 : 2);
            if (ok) {
                TeamSel_PortMapTrace(q, "chooses music");
            }
        }
        break;
    case TS_MAP_VOTED:
        if (pad->gamePressed & 0x400) { /* the vote taken back, while the others still vote */
            sTsMap.state[q] = TS_MAP_GRID;
            if (mine) {
                TeamSel_PortMapMirror(q);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
            }
            Snd_PlaySe(1, 2);
            TeamSel_PortMapTrace(q, "takes the vote back");
        }
        break;
    }
    if (mine) {
        TeamSel_PortMapMirror(q); /* (the list cursor and the rest, for the drawing) */
    }
    return back;
}

/* (part 294) The time is up: slot q has not voted, its vote is Random for the map and for the music. */
static void TeamSel_PortMapForceRandom(s32 q) {
    s32 i;

    if (q == sTsPar.me && sTsMap.state[q] == TS_MAP_BGM) { /* (my music list closes, as its cancel) */
        Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm_cansel", 1);
        IconWin_SetIcon(0);
        TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_off_start");
    }
    sTsMap.stage[q] = TS_STAGE_RANDOM;
    for (i = 0; i < gTeamSel->bgmCount; i++) {
        if (gTeamSel->bgmIds[i] == TS_BGM_RANDOM) {
            sTsMap.bgm[q] = i;
            sTsMap.bgmCursor[q] = i;
            break;
        }
    }
    sTsMap.state[q] = TS_MAP_VOTED;
    sTsMap.timedOut++;
    TeamSel_PortMapTrace(q, "time up: counts as Random");
}

/* (part 294) The slots of `mask` go back to the characters: the vote is cancelled for the 4 and every copy goes back to the
   select (the game's own cancel of the stage, TeamSel_Input), the screen's map cursor back at its first cell. */
static void TeamSel_PortMapCancel(s32 mask) {
    TeamSelStage *m = gTeamSel->stage;
    s32 q, row = m->row, stage = m->stage;

    if (sTsPar.me >= 0 && sTsMap.state[sTsPar.me] == TS_MAP_BGM) {
        IconWin_SetIcon(0);
        TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_off_start");
    }
    m->mask = 0;
    gTeamSel->flags &= ~TEAMSEL_STAGE;
    Flash_GotoLabel(&gTeamSel->flash[0], "fl_map_cansel", 1);
    IconWin_Close();
    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
    m->col = sTsMap.startCol;
    m->row = sTsMap.startRow;
    m->stage = sTsMap.startStage;
    m->bgm = sTsMap.startBgm;
    m->bgmCursor = sTsMap.startBgm;
    m->state = TEAMSEL_STAGE_GRID;
    if (m->row != row) {
        TeamSel_SetStageChips();
    }
    if (m->stage != stage) {
        TeamSel_RequestStage();
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        if (mask & (1 << q)) {
            sTsMap.backs[q]++;
        }
    }
    sTsMap.regate = 1;
    sTsMap.wait = TS_MAP_BACK_WAIT;
    sTsMap.notice = TS_MAP_NOTICE;
    sTsMap.noticeMask = mask;
    printf("bt3: mapvote: frame %d: slots %s%s%s%s go back to the characters: the vote is cancelled (backs %d %d %d %d)%c",
           (int)sTsMap.frame, (mask & 1) ? "0 " : "", (mask & 2) ? "1 " : "", (mask & 4) ? "2 " : "", (mask & 8) ? "3 " : "",
           (int)sTsMap.backs[0], (int)sTsMap.backs[1], (int)sTsMap.backs[2], (int)sTsMap.backs[3], 10);
    TeamSel_PortParStageBack(mask);
}

/* The option most voted among v[0..3]; a tie drawn among the tied ones (in the order of the slots' first votes) with the game's
   generator. *tied = how many options had the most votes. */
static s32 TeamSel_PortMapPick(const s32 *v, s32 *votes, s32 *tied) {
    s32 opt[TS_V1_QUADS], cnt[TS_V1_QUADS], list[TS_V1_QUADS];
    s32 n = 0, k, j, best = 0, t = 0;

    for (k = 0; k < TS_V1_QUADS; k++) {
        if (Port_NetSlotKind(k) > 0) {
            continue; /* (part lobbyfull) a CPU / empty place has no vote */
        }
        for (j = 0; j < n && opt[j] != v[k]; j++) {
        }
        if (j < n) {
            cnt[j]++;
        } else {
            opt[n] = v[k];
            cnt[n++] = 1;
        }
    }
    for (j = 0; j < n; j++) {
        if (cnt[j] > best) {
            best = cnt[j];
        }
    }
    for (j = 0; j < n; j++) {
        if (cnt[j] == best) {
            list[t++] = opt[j];
        }
    }
    *votes = best;
    *tied = t;
    return t == 1 ? list[0] : list[Rand_Range(t)];
}

/* The 4 votes are in: the result, the same on every copy, and every screen goes to the winner. */
static void TeamSel_PortMapTally(void) {
    s32 v[TS_V1_QUADS], q, i, cell = -1, bgmId;
    s32 *ids = gTeamSel->stageIds;
    TeamSelStage *m = gTeamSel->stage;

    for (q = 0; q < TS_V1_QUADS; q++) {
        v[q] = sTsMap.stage[q];
    }
    sTsMap.winStage = TeamSel_PortMapPick(v, &sTsMap.stageVotes, &sTsMap.stageTied);
    if (sTsMap.winStage == TS_STAGE_RANDOM) { /* Random won: one of all the stages offered (the game's own draw) */
        sTsMap.stageDrawn = 1;
        do {
            sTsMap.winStage = ids[Rand_Range(gTeamSel->stageCount - 1)];
        } while (sTsMap.winStage >= TS_STAGE_RANDOM);
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        v[q] = gTeamSel->bgmIds[sTsMap.bgm[q]];
    }
    bgmId = TeamSel_PortMapPick(v, &sTsMap.bgmVotes, &sTsMap.bgmTied);
    sTsMap.winBgm = 0;
    for (i = 0; i < gTeamSel->bgmCount; i++) {
        if (gTeamSel->bgmIds[i] == bgmId) {
            sTsMap.winBgm = i;
            break;
        }
    }
    for (i = 0; i < gTeamSel->stageCount && i < sPortStageRows * TS_STAGE_COLS; i++) {
        if (ids[i] == sTsMap.winStage) {
            cell = i;
            break;
        }
    }
    TeamSel_PortParRandDraw(); /* (part randsel) the Randoms are drawn with the vote's result: leaders first in each team */
    sTsMap.show = TS_MAP_SHOW;
    printf("bt3: mapvote: frame %d: votes stage %d %d %d %d, music %d %d %d %d -> stage %d (%d votes, %d tied%s), music %d (%d votes, "
           "%d tied) | hash %08x%c", (int)sTsMap.frame, (int)sTsMap.stage[0], (int)sTsMap.stage[1], (int)sTsMap.stage[2],
           (int)sTsMap.stage[3], (int)gTeamSel->bgmIds[sTsMap.bgm[0]], (int)gTeamSel->bgmIds[sTsMap.bgm[1]],
           (int)gTeamSel->bgmIds[sTsMap.bgm[2]], (int)gTeamSel->bgmIds[sTsMap.bgm[3]], (int)sTsMap.winStage,
           (int)sTsMap.stageVotes, (int)sTsMap.stageTied, sTsMap.stageDrawn ? ", Random won: drawn of all" : "",
           (int)gTeamSel->bgmIds[sTsMap.winBgm], (int)sTsMap.bgmVotes, (int)sTsMap.bgmTied, (unsigned)TeamSel_PortParHash(), 10);
    /* every screen: the winner's chip, name and picture (View 2: its stage), the music chosen; the same from here on */
    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
    if (cell >= 0) {
        s32 row = m->row;
        m->col = cell % TS_STAGE_COLS;
        m->row = cell / TS_STAGE_COLS;
        if (m->row != row) {
            TeamSel_SetStageChips();
        }
    }
    m->stage = sTsMap.winStage;
    m->state = TEAMSEL_STAGE_GRID;
    m->bgm = sTsMap.winBgm;
    m->bgmCursor = sTsMap.winBgm;
    m->mask = 0;
    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
    TeamSel_RequestStage();
    Snd_PlaySe(1, 1);
}

/* TeamSel_Input in the stage select while the map vote runs. Its own gate: movie 0's "pad" mark only for the first opening
   (until then every copy's movie 0 is the same), then every frame: each slot's pad, the tally, the winner shown, the "VS". */
static void TeamSel_PortMapInput(void) {
    s32 q, back = 0;

    if (!sTsMap.open) {
        if (sTsMap.round == 0 ? !(gTeamSel->flash[0].flags & MFLASH_PAD) : sTsMap.gate > 0) {
            sTsMap.gate += sTsMap.round == 0 ? 1 : -1; /* (part 294: a vote again waits its fixed count, not movie 0) */
            return;
        }
        sTsMap.open = 1;
        sTsMap.left = TS_MAP_TIME; /* (part 294) */
        printf("bt3: mapvote: vote %d takes input (%s %d frames): %d frames to vote%c", (int)sTsMap.round + 1,
               sTsMap.round == 0 ? "movie 0 after" : "after its fixed", sTsMap.round == 0 ? (int)sTsMap.gate : TS_MAP_REOPEN_WAIT,
               TS_MAP_TIME, 10);
    }
    sTsMap.frame++;
    if (sTsMap.show > 0) {
        if (--sTsMap.show == 0) { /* the stage is chosen: the game's "VS", the battle after 60 frames */
            Flash_GotoLabel(&gTeamSel->flash[0], "fl_vs", 1);
            IconWin_Close();
            gTeamSel->faceMask = 0;
            gTeamSel->flags |= TEAMSEL_DECIDED;
            gTeamSel->flags |= TEAMSEL_LEAVING;
            gTeamSel->timer = 0x3C;
            printf("bt3: mapvote: frame %d: the fight: stage %d, music %d%c", (int)sTsMap.frame, (int)gTeamSel->stage->stage,
                   (int)gTeamSel->bgmIds[gTeamSel->stage->bgm], 10);
        }
        return;
    }
    for (q = 0; q < TS_V1_QUADS; q++) {
        s32 silent = gPortSeSilent;
        if (q != sTsPar.me) {
            gPortSeSilent = 1; /* (the others' sounds asked for as on their copies, with no volume: part 191) */
        }
        if (TeamSel_PortMapSlot(q)) {
            back |= 1 << q;
        }
        gPortSeSilent = silent;
    }
    if (back) { /* (part 294) someone goes back to the characters: the vote is cancelled for the 4 */
        TeamSel_PortMapCancel(back);
        return;
    }
    if (sTsMap.left > 0) {
        sTsMap.left--;
    }
    for (q = 0; q < TS_V1_QUADS && sTsMap.state[q] == TS_MAP_VOTED; q++) {
    }
    if (q < TS_V1_QUADS && sTsMap.left == 0) { /* (part 294) the time is up: who has not voted counts as Random */
        printf("bt3: mapvote: frame %d: the time is up (%d frames)%c", (int)sTsMap.frame, TS_MAP_TIME, 10);
        for (q = 0; q < TS_V1_QUADS; q++) {
            if (sTsMap.state[q] != TS_MAP_VOTED) {
                TeamSel_PortMapForceRandom(q);
            }
        }
    }
    if (q == TS_V1_QUADS) {
        TeamSel_PortMapTally();
    }
}

/* (part 294b) TeamSel_Draw, last: while the characters are chosen, MY seconds left to choose (the select's letters, as the
   vote's seconds; standing, dimmed, once I confirmed); the time up, on every copy the notice who did not choose and that
   the session is closed. Drawing only. */
static void TeamSel_PortClkDraw(void) {
    extern int Port_TrLine(const char *original, char *out, int size);
    extern const char *Bt3HudInfo_Name(int f);
    char line[96], tr[128], who[48];
    const char *tmpl;
    s32 q, me = sTsPar.me;

    if (!sTsClk.on || me < 0 || me >= TS_V1_QUADS || (gTeamSel->flags & (TEAMSEL_STAGE | TEAMSEL_LEAVING))) {
        return;
    }
    Port_MenuPage(3);
    if (sTsClk.over > 0 || sTsClk.closing) {
        for (q = 0; q < TS_V1_QUADS && !(sTsClk.mask & (1 << q)); q++) {
        }
        if (q >= TS_V1_QUADS) {
            return;
        }
        {
            const char *name = Bt3HudInfo_Name(q);
            if (name != NULL && name[0] != '\0') {
                sprintf(who, "%.24s", name);
            } else {
                sprintf(who, "P%d", (int)q + 1);
            }
        }
        tmpl = (sTsClk.mask & ~(1 << q)) ? "%s and others did not choose a character in time" : "%s did not choose a character in time";
        if (!Port_TrLine(tmpl, tr, sizeof(tr)) || strlen(tr) > 60) {
            strcpy(tr, tmpl);
        }
        sprintf(line, tr, who);
        PortTt_SelParText(256.0f, TS_MAP_NOTICE_MID - 12.0f, line, 0.7f, 1.0f);
        tmpl = "The session is closed";
        PortTt_SelParText(256.0f, TS_MAP_NOTICE_MID + 12.0f, Port_TrLine(tmpl, tr, sizeof(tr)) ? tr : tmpl, 0.7f, 1.0f);
        return;
    }
    sprintf(line, "%d", (int)((sTsClk.left[me] + 59) / 60));
    PortTt_SelParText(256.0f, TS_CLK_MID, line, TS_CLK_K, sTsPar.st[me] == TS_PAR_DONE ? 0.5f : 1.0f);
}

/* TeamSel_Draw, last: how the vote goes, under the map's bars, in the select's letters ("Ready", the SELECT hint). Drawing
   only. */
static void TeamSel_PortMapDraw(void) {
    extern int Port_TrLine(const char *original, char *out, int size);
    extern void PortTt_SelParText(f32 x, f32 mid, const char *s, f32 k, f32 alpha);
    extern const char *Bt3HudInfo_Name(int f);
    char line[96], tr[128];
    const char *tmpl;
    s32 q, n = 0;

    if (sTsAskT > 0 && !(gTeamSel->flags & (TEAMSEL_STAGE | TEAMSEL_LEAVING))) { /* (part randsel) who sent everybody here */
        const char *t = "%s took everybody to the character select";
        if (!Port_TrLine(t, tr, sizeof(tr)) || strlen(tr) > 60) {
            strcpy(tr, t);
        }
        sprintf(line, tr, sTsAskName);
        Port_MenuPage(3);
        PortTt_SelParText(256.0f, TS_MAP_NOTICE_MID, line, 0.7f, sTsAskT < 30 ? (f32)sTsAskT / 30.0f : 1.0f);
        if (!gPortResim) {
            sTsAskT--;
        }
    }
    if (sTsMap.on && sTsMap.notice > 0 && !(gTeamSel->flags & (TEAMSEL_STAGE | TEAMSEL_LEAVING)) && sTsPar.me >= 0) {
        /* (part 294) on every copy, back in the select: who went back to the characters (the lobby's name, else the slot) */
        char who[48];
        for (q = 0; q < TS_V1_QUADS && !(sTsMap.noticeMask & (1 << q)); q++) {
        }
        if (q < TS_V1_QUADS) {
            const char *name = Bt3HudInfo_Name(q);
            if (name != NULL && name[0] != '\0') {
                sprintf(who, "%.24s", name);
            } else {
                sprintf(who, "P%d", (int)q + 1);
            }
            tmpl = (sTsMap.noticeMask & ~(1 << q)) ? "%s and others went back to choose a character" : "%s went back to choose a character";
            if (!Port_TrLine(tmpl, tr, sizeof(tr)) || strlen(tr) > 60) {
                strcpy(tr, tmpl);
            }
            sprintf(line, tr, who);
            Port_MenuPage(3);
            PortTt_SelParText(256.0f, TS_MAP_NOTICE_MID, line, 0.7f, sTsMap.notice < 30 ? (f32)sTsMap.notice / 30.0f : 1.0f);
        }
    }
    if (!sTsMap.on || !(gTeamSel->flags & TEAMSEL_STAGE) || (gTeamSel->flags & TEAMSEL_LEAVING) || sTsPar.me < 0) {
        return;
    }
    {   /* (part lobbyfull) only the players' votes: "n / <players>" (a CPU / empty place has none) */
        s32 people = 0;
        for (q = 0; q < TS_V1_QUADS; q++) {
            if (Port_NetSlotKind(q) <= 0) {
                people++;
                n += sTsMap.state[q] == TS_MAP_VOTED;
            }
        }
        sTsMapPeople = people;
    }
    if (sTsMap.show > 0) {
        tmpl = sTsMap.stageTied > 1 ? "Tie: drawn among the most voted" : "Most voted map (%d votes)";
        if (sTsMap.stageDrawn) {
            tmpl = sTsMap.stageTied > 1 ? "Tie: Random drawn, then a map" : "Random won: a map drawn";
        }
        sprintf(line, Port_TrLine(tmpl, tr, sizeof(tr)) ? tr : tmpl, (int)sTsMap.stageVotes);
    } else {
        tmpl = sTsMap.state[sTsPar.me] == TS_MAP_VOTED ? "Vote cast  -  %d / 4 voted" : "Vote for a map  -  %d / 4 voted";
        sprintf(line, Port_TrLine(tmpl, tr, sizeof(tr)) ? tr : tmpl, (int)n);
        if (sTsMapPeople != 4) { /* (part lobbyfull) the line's "/ 4" (the translated line keeps it as well) */
            char *four = strstr(line, "/ 4");
            if (four != NULL) {
                four[2] = (char)('0' + sTsMapPeople);
            }
        }
    }
    Port_MenuPage(3);
    PortTt_SelParText(256.0f, TS_MAP_TEXT_MID, line, 0.7f, 1.0f);
    if (sTsMap.show <= 0) { /* (part 294) the seconds left to vote, over the vote's line */
        s32 left = sTsMap.open ? sTsMap.left : TS_MAP_TIME;
        sprintf(line, "%d", (int)((left + 59) / 60));
        PortTt_SelParText(256.0f, TS_MAP_TIME_MID, line, 1.2f, 1.0f);
    }
}
#endif

/*
 * The pad handler, once per frame while no fade runs and the screen is not frozen. Does nothing until the
 * background movie accepts input. While TEAMSEL_STAGE is set pad 0 chooses the stage and the music; before
 * that each pad drives its side's state machine (TeamSelSide.state). `*result` is cleared when the screen is
 * left with cancel (TeamSel_Run then returns 0 and writes no battle setup).
 *
 * The return type is a matching device: the original makes no tail calls (so it is not `void`) and treats
 * $v0 as dead at the exit (so it does not return an integer); a function declared `f32` that returns nothing
 * reproduces both. The caller ignores the value.
 */
f32 TeamSel_Input(s32 *result) {
    s32 i;
    s32 pads = 0;
    s32 r;
    s32 chara;
    s32 idx;

#ifdef PORT
    if (sTsMap.on && (gTeamSel->flags & TEAMSEL_STAGE)) {
        TeamSel_PortMapInput(); /* (part 285: the session's map vote; its own gate, see there) */
        return;
    }
    if (sTsMap.on && sTsMap.regate && sTsPar.on) { /* (part 294) back from a cancelled vote: a fixed wait, not movie 0's mark */
        if (sTsMap.notice > 0) {
            sTsMap.notice--;
        }
        if (sTsMap.wait > 0) {
            if (--sTsMap.wait == 0) {
                printf("bt3: mapvote: the characters take input again (movie 0's pad mark on this copy: %d)%c",
                       (gTeamSel->flash[0].flags & MFLASH_PAD) ? 1 : 0, 10);
            }
            return;
        }
    } else
#endif
    if (!(gTeamSel->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    switch (gTeamSel->players) {
    case TEAMSEL_PLAYERS_VS_CPU:
    case TEAMSEL_PLAYERS_CPU_CPU:
        pads = 1;
        break;
    case TEAMSEL_PLAYERS_TWO:
        pads = 2;
        break;
    }
    if (!(gTeamSel->flags & TEAMSEL_STARTED)) {
        for (i = 0; i < pads; i++) {
            TeamSel_ClipGoto(i + 3, i, TEAMSEL_CLIP_CHIP, "fl_on_start");
        }
        gTeamSel->flags |= TEAMSEL_STARTED;
    }
#ifdef PORT
    if (!(gTeamSel->flags & TEAMSEL_STAGE)) {
        PortTt_TeamJoinPoll(); /* (part 122: START to join) */
    }
    {   /* (part 156, BT3_TRACE_TTMENU=2, testing) the grid of side 0 once: each cell's character and its forms */
        static TeamSel *dumped;
        if (dumped != gTeamSel && getenv("BT3_TRACE_TTMENU") != NULL && atoi(getenv("BT3_TRACE_TTMENU")) == 2) {
            s32 k, f;
            dumped = gTeamSel;
            for (k = 0; k < gTeamSel->rows[0] * TS_COLS && k < TS_CELL_MAX; k++) {
                printf("bt3: ttmenu: grid cell %d (row %d col %d) id %d forms %d:", (int)k, (int)(k / TS_COLS), (int)(k % TS_COLS),
                       (int)gTeamSel->cells[0][k].id, (int)gTeamSel->cells[0][k].formCount);
                for (f = 0; f < gTeamSel->cells[0][k].formCount && f < 7; f++) {
                    printf(" %d", (int)gTeamSel->cells[0][k].form[f]);
                }
                printf("%c", 10);
            }
        }
    }
    if (sTsPar.on && !(gTeamSel->flags & TEAMSEL_STAGE)) {
        TeamSel_PortParInput(); /* (part 181: the four parallel picks, BT3_SEL_PAR) */
        return;
    }
#endif

    if (gTeamSel->flags & TEAMSEL_STAGE) {
        switch (gTeamSel->stage->state) {
        case TEAMSEL_STAGE_GRID:
            if (gPad[0].gameRepeat & 1) {
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
                StgGrid_MoveLeft(gTeamSel->stageIds, &gTeamSel->stage->col, gTeamSel->stage->row);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                if (gTeamSel->stage->col != TS_STAGE_COLS) {
                    gTeamSel->stage->stage =
                        gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + gTeamSel->stage->col];
                    TeamSel_RequestStage();
                }
                Snd_PlaySe(2, 0);
            } else if (gPad[0].gameRepeat & 2) {
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
                StgGrid_MoveRight(gTeamSel->stageIds, &gTeamSel->stage->col, gTeamSel->stage->row);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                if (gTeamSel->stage->col != TS_STAGE_COLS) {
                    gTeamSel->stage->stage =
                        gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + gTeamSel->stage->col];
                    TeamSel_RequestStage();
                }
                Snd_PlaySe(2, 0);
            } else if ((gPad[0].gameRepeat & 8) && gTeamSel->stage->col != TS_STAGE_COLS) {
                Flash_GotoLabel(&gTeamSel->flash[0], "fl_reel_down", 1);
                gTeamSel->stage->mask = 1;
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
#ifdef PORT
                StgGrid_MoveUp(gTeamSel->stageIds, &gTeamSel->stage->col, &gTeamSel->stage->row, sPortStageRows);
#else
                StgGrid_MoveUp(gTeamSel->stageIds, &gTeamSel->stage->col, &gTeamSel->stage->row, TS_STAGE_COLS);
#endif
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                TeamSel_SetStageChips();
                gTeamSel->stage->stage = gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + gTeamSel->stage->col];
                TeamSel_RequestStage();
                Snd_PlaySe(2, 2);
            } else if ((gPad[0].gameRepeat & 4) && gTeamSel->stage->col != TS_STAGE_COLS) {
                Flash_GotoLabel(&gTeamSel->flash[0], "fl_reel_up", 1);
                gTeamSel->stage->mask = 1;
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
#ifdef PORT
                StgGrid_MoveDown(gTeamSel->stageIds, &gTeamSel->stage->col, &gTeamSel->stage->row, sPortStageRows);
#else
                StgGrid_MoveDown(gTeamSel->stageIds, &gTeamSel->stage->col, &gTeamSel->stage->row, TS_STAGE_COLS);
#endif
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                TeamSel_SetStageChips();
                gTeamSel->stage->stage = gTeamSel->stageIds[gTeamSel->stage->row * TS_STAGE_COLS + gTeamSel->stage->col];
                TeamSel_RequestStage();
                Snd_PlaySe(2, 1);
            } else if (gPad[0].gamePressed & 0x200) {
                gTeamSel->stage->mask = 0;
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_ok");
                if (gTeamSel->stage->col == TS_STAGE_COLS) {
                    /* the music chip: open the music list */
                    Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm", 1);
                    IconWin_SetIcon(1);
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_on_start");
                    gTeamSel->stage->bgmCursor = gTeamSel->stage->bgm;
                    gTeamSel->stage->state = TEAMSEL_STAGE_BGM;
                } else {
                    /* the stage is chosen: the battle starts after 60 frames */
                    Flash_GotoLabel(&gTeamSel->flash[0], "fl_vs", 1);
                    IconWin_Close();
                    gTeamSel->faceMask = 0;
                    gTeamSel->flags |= TEAMSEL_DECIDED;
                    gTeamSel->flags |= TEAMSEL_LEAVING;
                    gTeamSel->timer = 0x3C;
                }
                Snd_PlaySe(1, 1);
            } else if (gPad[0].gamePressed & 0x400) {
                /* back to the teams */
                gTeamSel->stage->mask = 0;
                gTeamSel->flags ^= TEAMSEL_STAGE;
                Flash_GotoLabel(&gTeamSel->flash[0], "fl_map_cansel", 1);
                IconWin_Close();
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_off_start");
#ifdef PORT
                if (sTsPar.on) {
                    TeamSel_PortParStageBack(1); /* (part 181) */
                } else
#endif
                if (gTeamSel->players != TEAMSEL_PLAYERS_TWO) {
                    Flash_GotoLabel(&gTeamSel->flash[2], "fl_fast_in", 1);
                    TeamSel_ClipGoto(2, 1, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    gTeamSel->side[1]->state = TEAMSEL_ST_TEAM;
                } else {
                    Flash_GotoLabel(&gTeamSel->flash[1], "fl_fast_in", 1);
                    Flash_GotoLabel(&gTeamSel->flash[2], "fl_fast_in", 1);
                    TeamSel_ClipGoto(1, 0, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    TeamSel_ClipGoto(2, 1, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    gTeamSel->side[0]->state = TEAMSEL_ST_TEAM;
                    gTeamSel->side[1]->state = TEAMSEL_ST_TEAM;
                }
                Snd_PlaySe(1, 2);
            }
            break;
        case TEAMSEL_STAGE_BGM:
            if (gPad[0].gameRepeat & 8) {
                gTeamSel->stage->bgmCursor--;
                if (gTeamSel->stage->bgmCursor < 0) {
                    gTeamSel->stage->bgmCursor = gTeamSel->bgmCount - 1;
                }
                Snd_PlaySe(1, 0);
            } else if (gPad[0].gameRepeat & 4) {
                gTeamSel->stage->bgmCursor++;
                if (gTeamSel->stage->bgmCursor > gTeamSel->bgmCount - 1) {
                    gTeamSel->stage->bgmCursor = 0;
                }
                Snd_PlaySe(1, 0);
            } else if (gPad[0].gamePressed & 0x200) {
                if (gTeamSel->bgmIds[gTeamSel->stage->bgmCursor] != TS_BGM_LOCKED) {
                    Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm_cansel", 1);
                    IconWin_SetIcon(0);
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_off_start");
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                    gTeamSel->stage->bgm = gTeamSel->stage->bgmCursor;
                    if (gTeamSel->bgmIds[gTeamSel->stage->bgm] != TS_BGM_RANDOM) {
#ifdef PORT /* (a song added from outside the disc has a file id of its own) */
                        Bgm_Play(PORT_BGM_FILE(gTeamSel->bgmIds[gTeamSel->stage->bgm]));
#else
                        Bgm_Play(gTeamSel->bgmIds[gTeamSel->stage->bgm] + TS_BGM_FILE);
#endif
                    }
                    gTeamSel->stage->state = TEAMSEL_STAGE_GRID;
                    Snd_PlaySe(1, 1);
                } else {
                    Snd_PlaySe(1, 7);
                }
            } else if (gPad[0].gamePressed & 0x400) {
                Flash_GotoLabel(&gTeamSel->flash[0], "fl_bgm_cansel", 1);
                IconWin_SetIcon(0);
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_BGM, "fl_off_start");
                TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                gTeamSel->stage->bgmCursor = gTeamSel->stage->bgm;
                gTeamSel->stage->state = TEAMSEL_STAGE_GRID;
                Snd_PlaySe(1, 2);
            }
            break;
        }
    } else {
        for (i = 0; i < pads; i++) {
            /* while the other side's item panel is open this pad is ignored */
            if (gTeamSel->side[(i + gTeamSel->base) ^ 1]->flags & TEAMSEL_SIDE_PANEL) {
                continue;
            }
            switch (CUR_SIDE->state) {
            case TEAMSEL_ST_GRID:
                if (TS_PAD(i).gameRepeat & 1) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                    ChrGrid_MoveLeft(gTeamSel->cells[CUR_N], &CUR_MEMBER.col, CUR_MEMBER.row);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gameRepeat & 2) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                    ChrGrid_MoveRight(gTeamSel->cells[CUR_N], &CUR_MEMBER.col, CUR_MEMBER.row);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gameRepeat & 8) {
                    if (gTeamSel->rows[CUR_N] < 2) {
                        continue;
                    }
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_reel_down", 1);
                    CUR_SIDE->mask = 1;
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                    ChrGrid_MoveUp(gTeamSel->cells[CUR_N], &CUR_MEMBER.col, &CUR_MEMBER.row, gTeamSel->rows[CUR_N]);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                    TeamSel_SetChips(CUR_N);
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 2);
                } else if (TS_PAD(i).gameRepeat & 4) {
                    if (gTeamSel->rows[CUR_N] < 2) {
                        continue;
                    }
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_reel_up", 1);
                    CUR_SIDE->mask = 1;
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                    ChrGrid_MoveDown(gTeamSel->cells[CUR_N], &CUR_MEMBER.col, &CUR_MEMBER.row, gTeamSel->rows[CUR_N]);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                    TeamSel_SetChips(CUR_N);
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 1);
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    if (CUR_CELL.id == TS_RANDOM) {
                        /* random: straight to the plates; the character is drawn when the costume is confirmed */
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_custom_in", 1);
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_ok");
                        gTeamSel->plateCount[CUR_N] = (gTeamSel->battleType == 2) ? 1 : 4;
                        if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                            CUR_MEMBER.plate = 0;
                        }
                        TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                        gTeamSel->colorCount[CUR_N] = 2;
                        if (!(CUR_MEMBER.color < gTeamSel->colorCount[CUR_N])) {
                            CUR_MEMBER.color = 0;
                        }
                        CUR_SIDE->state = TEAMSEL_ST_PLATE;
                        Snd_PlaySe(1, 1);
                    } else if (CUR_CELL.id == TS_CUSTOM) {
                        /* the list of saved custom characters, if there is one */
                        if (gTeamSel->customCount[CUR_N] != 0) {
                            ChrGrid_FixCursor(gTeamSel->custom[CUR_N], &CUR_MEMBER.customCol, &CUR_MEMBER.customRow,
                                              TS_CUSTOM_ROWS);
                            CUR_SIDE->flags |= TEAMSEL_SIDE_CUSTOM;
                            Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_form", 1);
                            CUR_SIDE->mask = 1;
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                            TeamSel_SetCustomChips(CUR_N);
                            CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                            TeamSel_RequestFace(CUR_N);
                            CUR_SIDE->state = TEAMSEL_ST_CUSTOM;
                            Snd_PlaySe(2, 0x29);
                        } else {
                            Snd_PlaySe(1, 7);
                        }
                    } else if (TeamSel_FitsDp(CUR_N, CUR_SIDE->chara)) {
                        if (CUR_CELL.formCount != 0) {
                            CUR_SIDE->flags |= TEAMSEL_SIDE_FORM;
                            if (!(CUR_MEMBER.form < CUR_CELL.formCount)) {
                                CUR_MEMBER.form = 0;
                            }
                            Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_form", 1);
                            CUR_SIDE->mask = 1;
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_on_start");
                            TeamSel_SetGridFormChips(CUR_N);
                            CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.form];
                            TeamSel_RequestFace(CUR_N);
                            CUR_SIDE->state = TEAMSEL_ST_FORM;
                            Snd_PlaySe(2, 0x29);
                        } else if (TeamSel_IsCharaFree(CUR_N, CUR_SIDE->chara)) {
                            Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_custom_in", 1);
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_ok");
                            gTeamSel->plateCount[CUR_N] = (gTeamSel->battleType == 2) ? 1 : 4;
                            if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                                CUR_MEMBER.plate = 0;
                            }
                            TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                            gTeamSel->colorCount[CUR_N] = ChrTbl_WrapCostume(CUR_SIDE->chara, &CUR_MEMBER.color);
                            CUR_SIDE->state = TEAMSEL_ST_PLATE;
                            Snd_PlaySe(1, 1);
                        } else {
                            Snd_PlaySe(1, 7);
                        }
                    } else {
                        Snd_PlaySe(1, 7);
                    }
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    CUR_SIDE->mask = 0;
                    if (CUR_SIDE->memberCount != 0) {
                        /* back to the member list; the member is as it was */
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_out", 1);
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_in", 1);
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                        CUR_MEMBER = gTeamSel->backup[CUR_N];
                        CUR_SIDE->chara = CUR_MEMBER.chara;
                        TeamSel_RequestFace(CUR_N);
                        TeamSel_SumCost(CUR_N, 0);
                        CUR_SIDE->state = TEAMSEL_ST_TEAM;
                    } else if (gTeamSel->players != TEAMSEL_PLAYERS_TWO) {
                        switch (gTeamSel->base) {
                        case 0:
                            /* leave the screen */
                            ColorFade_StartOut(0, 0, 0, 0x14);
                            *result = 0;
                            break;
                        case 1:
                            /* back to the first team */
                            TeamSel_ClipGoto(i + 4, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                            gTeamSel->base = 0;
                            Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_fast_in", 1);
                            TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                            CUR_SIDE->state = TEAMSEL_ST_TEAM;
                            break;
                        }
                    } else {
                        ColorFade_StartOut(0, 0, 0, 0x14);
                        *result = 0;
                    }
                    Snd_PlaySe(1, 2);
                }
                break;

            case TEAMSEL_ST_FORM:
                if (TS_PAD(i).gameRepeat & 1) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_off_start");
                    ChrGrid_PrevForm(CUR_SIDE->chip[0], &CUR_MEMBER.form);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.form];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gameRepeat & 2) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_off_start");
                    ChrGrid_NextForm(CUR_SIDE->chip[0], &CUR_MEMBER.form);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.form];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    if (!TeamSel_FitsDp(CUR_N, CUR_SIDE->chara)) {
                        Snd_PlaySe(1, 7);
                    } else if (!TeamSel_IsCharaFree(CUR_N, CUR_SIDE->chara)) {
                        Snd_PlaySe(1, 7);
#ifdef PORT
                        if (getenv("BT3_TRACE_TTMENU") != NULL) { /* (part 156, testing) */
                            printf("bt3: ttmenu: select: side %d form pick of chara %d refused (the same person is in the team)%c",
                                   (int)CUR_N, (int)CUR_SIDE->chara, 10);
                        }
#endif
                    } else {
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_custom_in", 1);
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_ok");
                        if (CUR_SIDE->flags & TEAMSEL_SIDE_CUSTOM) {
                            gTeamSel->plateCount[CUR_N] = (gTeamSel->battleType == 2) ? 1 : 2;
                            if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                                CUR_MEMBER.plate = 0;
                            }
                        } else {
                            gTeamSel->plateCount[CUR_N] = (gTeamSel->battleType == 2) ? 1 : 4;
                            if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                                CUR_MEMBER.plate = 0;
                            }
                        }
                        TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                        gTeamSel->colorCount[CUR_N] = ChrTbl_WrapCostume(CUR_SIDE->chara, &CUR_MEMBER.color);
                        CUR_SIDE->state = TEAMSEL_ST_PLATE;
                        Snd_PlaySe(1, 1);
                    }
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    CUR_SIDE->flags ^= TEAMSEL_SIDE_FORM;
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_form", 1);
                    CUR_SIDE->mask = 1;
                    if (CUR_SIDE->flags & TEAMSEL_SIDE_CUSTOM) {
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_off_start");
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                        TeamSel_SetCustomChips(CUR_N);
                        CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                        TeamSel_RequestFace(CUR_N);
                        CUR_SIDE->state = TEAMSEL_ST_CUSTOM;
                    } else {
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_off_start");
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                        TeamSel_SetChips(CUR_N);
                        CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                        TeamSel_RequestFace(CUR_N);
                        CUR_SIDE->state = TEAMSEL_ST_GRID;
                    }
                    Snd_PlaySe(2, 0x29);
                }
                break;

            case TEAMSEL_ST_PLATE:
                if (TS_PAD(i).gameRepeat & 8) {
                    if (gTeamSel->plateCount[CUR_N] < 2) {
                        continue;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_off_start");
                    CUR_MEMBER.plate--;
                    if (CUR_MEMBER.plate < 0) {
                        CUR_MEMBER.plate = gTeamSel->plateCount[CUR_N] - 1;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gameRepeat & 4) {
                    if (gTeamSel->plateCount[CUR_N] < 2) {
                        continue;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_off_start");
                    CUR_MEMBER.plate++;
                    if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                        CUR_MEMBER.plate = 0;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gamePressed & ((CUR_N == 0) ? 2 : 1)) {
                    /* towards the middle of the screen: look at the item set of the plate */
                    if (CUR_MEMBER.plate <= 0) {
                        continue;
                    }
                    if (CUR_CELL.id != TS_RANDOM) {
                        TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_ok");
                        if (CUR_CELL.id == TS_CUSTOM) {
                            ItemPanel_SetChara(CUR_N, CUR_SIDE->chara, CUR_MEMBER.customCol + CUR_MEMBER.customRow * TS_COLS, 0, 1);
                        } else {
                            ItemPanel_SetChara(CUR_N, CUR_SIDE->chara, CUR_MEMBER.row * TS_COLS + CUR_MEMBER.col,
                                          CUR_MEMBER.plate - 1, 0);
                        }
                        ItemPanel_Show(CUR_N);
                        CUR_SIDE->flags |= TEAMSEL_SIDE_PANEL;
                        CUR_SIDE->state = TEAMSEL_ST_PANEL;
                    }
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_color_in", 1);
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_ok");
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_on_start");
                    CUR_SIDE->state = TEAMSEL_ST_COLOR;
                    Snd_PlaySe(1, 1);
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_custom_cansel", 1);
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_off_start");
                    if (CUR_SIDE->flags & TEAMSEL_SIDE_FORM) {
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_on_start");
                        CUR_SIDE->state = TEAMSEL_ST_FORM;
                    } else if (CUR_SIDE->flags & TEAMSEL_SIDE_CUSTOM) {
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                        CUR_SIDE->state = TEAMSEL_ST_CUSTOM;
                    } else {
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                        CUR_SIDE->state = TEAMSEL_ST_GRID;
                    }
                    Snd_PlaySe(1, 2);
                }
                break;

            case TEAMSEL_ST_PANEL:
                r = ItemPanel_Input(CUR_N, i);
                if (r > 0) {
                    ItemHelp_Open();
                    gTeamSel->help = r - 1;
                    CUR_SIDE->state = TEAMSEL_ST_PANEL_HELP;
                } else if (r < 0) {
                    ItemPanel_Hide(CUR_N);
                    CUR_SIDE->flags &= ~TEAMSEL_SIDE_PANEL;
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                    CUR_SIDE->state = TEAMSEL_ST_PLATE;
                }
                break;

            case TEAMSEL_ST_PANEL_HELP:
                if (TS_PAD(i).gamePressed & 0x600) {
                    ItemHelp_Close();
                    CUR_SIDE->state = TEAMSEL_ST_PANEL;
                    Snd_PlaySe(1, 2);
                }
                break;

            case TEAMSEL_ST_COLOR:
                if (TS_PAD(i).gameRepeat & 1) {
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_off_start");
                    CUR_MEMBER.color--;
                    if (CUR_MEMBER.color < 0) {
                        CUR_MEMBER.color = gTeamSel->colorCount[CUR_N] - 1;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_on_start");
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gameRepeat & 2) {
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_off_start");
                    CUR_MEMBER.color++;
                    if (!(CUR_MEMBER.color < gTeamSel->colorCount[CUR_N])) {
                        CUR_MEMBER.color = 0;
                    }
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_on_start");
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    /* the member is complete: fix the character and its item set */
                    CUR_SIDE->mask = 0;
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_color_ok", 1);
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_out", 1);
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_in", 1);
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_ok");
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_off_start");
                    if (CUR_SIDE->flags & TEAMSEL_SIDE_FORM) {
                        CUR_MEMBER.chara = CUR_SIDE->chip[0][CUR_MEMBER.form];
                        if (CUR_MEMBER.plate != 0) {
                            if (CUR_CELL.id == TS_CUSTOM) {
                                CUR_ITEMS = TS_SAVE->rec[CUR_MEMBER.customCol + CUR_MEMBER.customRow * TS_COLS].items;
                            } else {
                                CUR_ITEMS = TS_SAVE->custom[CUR_MEMBER.row * TS_COLS + CUR_MEMBER.col].set[CUR_MEMBER.plate - 1];
                            }
                        } else {
                            memset(&CUR_ITEMS, 0, sizeof(TsItemSet));
                        }
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_off_start");
                    } else if (CUR_SIDE->flags & TEAMSEL_SIDE_CUSTOM) {
                        CUR_MEMBER.chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                        if (CUR_MEMBER.plate != 0) {
                            CUR_ITEMS = TS_SAVE->rec[CUR_MEMBER.customCol + CUR_MEMBER.customRow * TS_COLS].items;
                        } else {
                            memset(&CUR_ITEMS, 0, sizeof(TsItemSet));
                        }
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    } else {
                        if (CUR_CELL.id == TS_RANDOM) {
                            /* draw a character (and one of its forms) until one is not related to another member */
                            do {
                                for (;;) {
                                    idx = Rand_Range(gTeamSel->masterCount[CUR_N]);
                                    if (gTeamSel->cells[CUR_N][idx].id < TS_RANDOM) {
                                        chara = gTeamSel->cells[CUR_N][idx].id;
                                        break;
                                    }
                                }
                                if (gTeamSel->cells[CUR_N][idx].formCount != 0) {
                                    chara = gTeamSel->cells[CUR_N][idx]
                                                .form[Rand_Range(gTeamSel->cells[CUR_N][idx].formCount)];
                                }
                            } while (!TeamSel_IsCharaFree(CUR_N, chara));
                            CUR_MEMBER.chara = chara;
                        } else {
                            CUR_MEMBER.chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                            idx = CUR_MEMBER.col + CUR_MEMBER.row * TS_COLS;
                        }
                        if (CUR_MEMBER.plate != 0) {
                            CUR_ITEMS = TS_SAVE->custom[idx].set[CUR_MEMBER.plate - 1];
                        } else {
                            memset(&CUR_ITEMS, 0, sizeof(TsItemSet));
                        }
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_off_start");
                    }
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_off_start");
                    if (CUR_SIDE->cur == CUR_SIDE->memberCount) {
                        /* it was a new member: the cursor goes to the next free slot */
                        CUR_SIDE->memberCount = CUR_SIDE->cur + 1;
                        CUR_SIDE->cur = CUR_SIDE->memberCount;
#ifdef PORT
                        if (CUR_SIDE->cur >= PortTt_TeamMax(CUR_N)) {
                            CUR_SIDE->cur = TS_CUR_MENU; /* (part 121: the side is full: on to END) */
                        }
#endif
                    }
                    TeamSel_SetTeamTex(CUR_N);
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
#ifdef PORT
                    if (PortTt_TeamActive() && getenv("BT3_TRACE_TTMENU") != NULL) { /* (part 139, testing) */
                        printf("bt3: ttmenu: select: side %d has %d members (last chara %d), cursor %d%c", (int)CUR_N,
                               (int)CUR_SIDE->memberCount, (int)CUR_SIDE->member[CUR_SIDE->memberCount - 1].chara, (int)CUR_SIDE->cur, 10);
                        {   /* (part 141) the Z Item plate of the member just completed and its items */
                            u16 *it = (u16 *)&CUR_SIDE->member[CUR_SIDE->memberCount - 1].items;
                            printf("bt3: ttmenu: select: side %d member %d plate %d items %d %d %d %d %d %d %d %d%c", (int)CUR_N,
                                   (int)CUR_SIDE->memberCount - 1, (int)CUR_SIDE->member[CUR_SIDE->memberCount - 1].plate,
                                   it[0], it[1], it[2], it[3], it[4], it[5], it[6], it[7], 10);
                        }
                    }
#endif
                    if (CUR_SIDE->cur == TS_CUR_MENU) {
                        CUR_SIDE->chara = CUR_SIDE->member[0].chara;
                        TeamSel_RequestFace(CUR_N);
                    }
                    if (CUR_SIDE->flags & TEAMSEL_SIDE_FORM) {
                        CUR_SIDE->flags ^= TEAMSEL_SIDE_FORM;
                    }
                    if (CUR_SIDE->flags & TEAMSEL_SIDE_CUSTOM) {
                        CUR_SIDE->flags ^= TEAMSEL_SIDE_CUSTOM;
                    }
                    CUR_SIDE->state = TEAMSEL_ST_TEAM;
                    Snd_PlaySe(1, 1);
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_color_cansel", 1);
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_COLOR_PLATE, "fl_off_start");
                    TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                    CUR_SIDE->state = TEAMSEL_ST_PLATE;
                    Snd_PlaySe(1, 2);
                }
                break;

            case TEAMSEL_ST_TEAM:
                if (TS_PAD(i).gameRepeat & 1) {
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_off_start");
                    CUR_SIDE->cur--;
                    if (CUR_SIDE->cur < 0) {
                        CUR_SIDE->cur = TS_CUR_MENU;
                    } else if (CUR_SIDE->cur > CUR_SIDE->memberCount) {
                        CUR_SIDE->cur = CUR_SIDE->memberCount;
                    }
#ifdef PORT
                    if (CUR_SIDE->cur != TS_CUR_MENU && CUR_SIDE->cur >= PortTt_TeamMax(CUR_N)) {
                        CUR_SIDE->cur = PortTt_TeamMax(CUR_N) - 1; /* (part 121: no slot past the side's fighters) */
                    }
#endif
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    if (CUR_SIDE->cur == TS_CUR_MENU) {
                        CUR_SIDE->chara = CUR_SIDE->member[0].chara;
                    } else {
                        CUR_SIDE->chara = CUR_MEMBER.chara;
                    }
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gameRepeat & 2) {
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_off_start");
                    CUR_SIDE->cur++;
                    if (CUR_SIDE->cur > TS_CUR_MENU) {
                        CUR_SIDE->cur = 0;
                    } else if (CUR_SIDE->cur > CUR_SIDE->memberCount) {
                        CUR_SIDE->cur = TS_CUR_MENU;
                    }
#ifdef PORT
                    if (CUR_SIDE->cur != TS_CUR_MENU && CUR_SIDE->cur >= PortTt_TeamMax(CUR_N)) {
                        CUR_SIDE->cur = TS_CUR_MENU; /* (part 121: no slot past the side's fighters) */
                    }
#endif
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    if (CUR_SIDE->cur == TS_CUR_MENU) {
                        CUR_SIDE->chara = CUR_SIDE->member[0].chara;
                    } else {
                        CUR_SIDE->chara = CUR_MEMBER.chara;
                    }
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(1, 0);
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    if (CUR_SIDE->cur != TS_CUR_MENU) {
                        /* choose (or change) the member under the cursor */
                        TeamSel_SumCost(CUR_N, 1);
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_out", 1);
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_in", 1);
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_ok");
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                        TeamSel_SetChips(CUR_N);
                        CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                        TeamSel_RequestFace(CUR_N);
                        gTeamSel->backup[CUR_N] = CUR_MEMBER;
                        CUR_SIDE->state = TEAMSEL_ST_GRID;
                        Snd_PlaySe(1, 1);
#ifdef PORT
                    } else if (CUR_SIDE->memberCount >= PortTt_TeamMin(CUR_N)) { /* (part 121: 1, or the mode's) */
#else
                    } else if (CUR_SIDE->memberCount != 0) {
#endif
                        /* the team is complete */
#ifdef PORT
                        if (PortTt_TeamActive() && getenv("BT3_TRACE_TTMENU") != NULL) { /* (part 139, testing) */
                            printf("bt3: ttmenu: select: side %d complete with %d members%c", (int)CUR_N, (int)CUR_SIDE->memberCount, 10);
                        }
#endif
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_out", 1);
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_ok");
                        CUR_SIDE->state = TEAMSEL_ST_DONE;
                        if (gTeamSel->players != TEAMSEL_PLAYERS_TWO && gTeamSel->base == 0) {
                            /* one pad: it goes on to the second team */
                            gTeamSel->base = 1;
                            TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                            CUR_SIDE->state = TEAMSEL_ST_GRID;
                        }
                        Snd_PlaySe(1, 1);
                    } else {
                        Snd_PlaySe(1, 7);
                    }
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    /* remove a member */
                    if (CUR_SIDE->memberCount == 1) {
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_out", 1);
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_in", 1);
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_ok");
                        CUR_SIDE->cur = 0;
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                        TeamSel_SetChips(CUR_N);
                        CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                        TeamSel_RequestFace(CUR_N);
                        CUR_SIDE->state = TEAMSEL_ST_GRID;
                    } else if (CUR_SIDE->cur == TS_CUR_MENU) {
                        TeamSel_RemoveMember(CUR_N, CUR_SIDE->memberCount - 1);
                    } else if (CUR_SIDE->cur == CUR_SIDE->memberCount) {
                        TeamSel_RemoveMember(CUR_N, CUR_SIDE->cur - 1);
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_off_start");
                        CUR_SIDE->cur--;
                        TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                        CUR_SIDE->chara = CUR_MEMBER.chara;
                        TeamSel_RequestFace(CUR_N);
                    } else {
                        TeamSel_RemoveMember(CUR_N, CUR_SIDE->cur);
                        CUR_SIDE->chara = CUR_MEMBER.chara;
                        TeamSel_RequestFace(CUR_N);
                    }
                    CUR_SIDE->memberCount--;
                    TeamSel_SetTeamTex(CUR_N);
                    Snd_PlaySe(1, 2);
                }
                break;

            case TEAMSEL_ST_CUSTOM:
                if (TS_PAD(i).gameRepeat & 1) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    ChrGrid_MoveLeft(gTeamSel->custom[CUR_N], &CUR_MEMBER.customCol, CUR_MEMBER.customRow);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gameRepeat & 2) {
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    ChrGrid_MoveRight(gTeamSel->custom[CUR_N], &CUR_MEMBER.customCol, CUR_MEMBER.customRow);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 0);
                } else if (TS_PAD(i).gameRepeat & 8) {
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_reel_down", 1);
                    CUR_SIDE->mask = 1;
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    ChrGrid_MoveUp(gTeamSel->custom[CUR_N], &CUR_MEMBER.customCol, &CUR_MEMBER.customRow, TS_CUSTOM_ROWS);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                    TeamSel_SetCustomChips(CUR_N);
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 2);
                } else if (TS_PAD(i).gameRepeat & 4) {
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_reel_up", 1);
                    CUR_SIDE->mask = 1;
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    ChrGrid_MoveDown(gTeamSel->custom[CUR_N], &CUR_MEMBER.customCol, &CUR_MEMBER.customRow, TS_CUSTOM_ROWS);
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_on_start");
                    TeamSel_SetCustomChips(CUR_N);
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.customCol];
                    TeamSel_RequestFace(CUR_N);
                    Snd_PlaySe(2, 1);
                } else if (TS_PAD(i).gamePressed & 0x200) {
                    if (!TeamSel_FitsDp(CUR_N, CUR_SIDE->chara)) {
                        Snd_PlaySe(1, 7);
                    } else if (CUR_CUSTOM_CELL.formCount != 0) {
                        CUR_SIDE->flags |= TEAMSEL_SIDE_FORM;
                        if (!(CUR_MEMBER.form < CUR_CUSTOM_CELL.formCount)) {
                            CUR_MEMBER.form = 0;
                        }
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_form", 1);
                        CUR_SIDE->mask = 1;
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_FORM_CHIP, "fl_on_start");
                        TeamSel_SetFormChips(CUR_N);
                        CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.form];
                        TeamSel_RequestFace(CUR_N);
                        CUR_SIDE->state = TEAMSEL_ST_FORM;
                        Snd_PlaySe(2, 0x29);
                    } else if (TeamSel_IsCharaFree(CUR_N, CUR_SIDE->chara)) {
                        Flash_GotoLabel(&gTeamSel->flash[CUR_N + 5], "fl_custom_in", 1);
                        TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_ok");
                        gTeamSel->plateCount[CUR_N] = (gTeamSel->battleType == 2) ? 1 : 2;
                        if (!(CUR_MEMBER.plate < gTeamSel->plateCount[CUR_N])) {
                            CUR_MEMBER.plate = 0;
                        }
                        TeamSel_ClipGoto(CUR_N + 5, CUR_N, TEAMSEL_CLIP_CUSTOM_PLATE, "fl_on_start");
                        gTeamSel->colorCount[CUR_N] = ChrTbl_WrapCostume(CUR_SIDE->chara, &CUR_MEMBER.color);
                        CUR_SIDE->state = TEAMSEL_ST_PLATE;
                        Snd_PlaySe(1, 1);
                    } else {
                        Snd_PlaySe(1, 7);
                    }
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    CUR_SIDE->flags ^= TEAMSEL_SIDE_CUSTOM;
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 3], "fl_form", 1);
                    CUR_SIDE->mask = 1;
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CUSTOM_CHIP, "fl_off_start");
                    TeamSel_ClipGoto(CUR_N + 3, CUR_N, TEAMSEL_CLIP_CHIP, "fl_on_start");
                    TeamSel_SetChips(CUR_N);
                    CUR_SIDE->chara = CUR_SIDE->chip[0][CUR_MEMBER.col];
                    TeamSel_RequestFace(CUR_N);
                    CUR_SIDE->state = TEAMSEL_ST_GRID;
                    Snd_PlaySe(2, 0x29);
                }
                break;

            case TEAMSEL_ST_DONE:
                if (gTeamSel->flags & TEAMSEL_STAGE) {
                    continue;
                }
                if (gTeamSel->side[(i + gTeamSel->base) ^ 1]->state == TEAMSEL_ST_DONE) {
                    /* both teams are complete: on to the stage */
                    Flash_GotoLabel(&gTeamSel->flash[0], "fl_map", 1);
                    IconWin_Open();
                    TeamSel_ClipGoto(0, 0, TEAMSEL_CLIP_STAGE_CHIP, "fl_on_start");
                    gTeamSel->flags |= TEAMSEL_STAGE;
                    gTeamSel->faceMask = 1;
                    gTeamSel->stage->state = TEAMSEL_STAGE_GRID;
                } else if (TS_PAD(i).gamePressed & 0x400) {
                    /* two pads: reopen this side's team while the other is still choosing */
                    Flash_GotoLabel(&gTeamSel->flash[CUR_N + 1], "fl_fast_in", 1);
                    TeamSel_ClipGoto(CUR_N + 1, CUR_N, TEAMSEL_CLIP_TEAM, "fl_on_start");
                    CUR_SIDE->state = TEAMSEL_ST_TEAM;
                    Snd_PlaySe(1, 2);
                }
                break;
            }
        }
    }
}

/* The song a chosen "random" stands for: one of the nine battle songs. PC build, with songs added from outside
   the disc: any entry of the music list before "random", the disc's and the added ones alike. */
#ifdef PORT
#define TS_RANDOM_BGM() (sPortSongsAdded ? gTeamSel->bgmIds[Rand_Range(gTeamSel->bgmCount - 1)] : Rand_Range(9) + 8)
#else
#define TS_RANDOM_BGM() (Rand_Range(9) + 8)
#endif

/*
 * The team select screen: its own frame loop until the fade out is done and both picture loaders are idle.
 * Returns 0 when the screen was left with cancel; otherwise the battle setup has been written (mode 0,
 * the versus battle) and 1 is returned.
 */
s32 TeamSel_Run(s32 section) {
    s32 result = 1;
    s32 i;
    s32 j;
    s32 bgm;
    s32 timeLimit;
    s32 cpuLevel;

    TeamSel_Init(section);
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
#ifdef PORT
        if (sTsV2.avail && !gPortResim) {
            TeamSel_PortV2Between(); /* (part 215: View 2's viewer started / ended between two frames) */
        }
#endif
        Gfx_BeginFrame();
#ifdef PORT
        if (sTsV1.on) {
            TeamSel_PortV1Load(); /* (part 177: Vista 1's 4 portraits) */
        } else {
            TeamSel_UpdateFaceLoad();
        }
#else
        TeamSel_UpdateFaceLoad();
#endif
        TeamSel_UpdateStageLoad();
        Pad_Update();
        Snd_Update();
        ColorFade_Update();
        if (!(gProgress->flags & MPROG_FREEZE)) {
            TeamSel_Update();
#ifdef PORT
            if (sTsV2.avail && !gPortResim) {
                TeamSel_PortV2Frame(); /* (part 215: SELECT, the models each quadrant asks for, the loader) */
            }
#endif
        }
        TeamSel_Draw();
        Font_FlushAll();
        ColorFade_Draw();
        Gfx_EndFrame(1);
        Dma_Flush();
        File_Stub264D90();
        if (gProgress->flags & MPROG_FREEZE) {
            continue;
        }
#ifdef PORT
        if (sTsPar.on && sTsPar.net) { /* (part randsel) while the screen fades out for a lobby host's going back or the clock's
                                          close (the select takes no input then), every frame asks this copy's leave: the first
                                          frame run for real after it is in the state does it (a frame run again does nothing) */
            extern void Port_NetSessionLeaveLobby(void), Port_NetSessionClose(void);
            if (sTsPar.hostBack != 0) {
                extern void Port_NetLobbyAskNote(int slot, int what);
                Port_NetLobbyAskNote(Port_NetLobbyLeaderSlot(), 3); /* (who: noted on a frame run for real) */
                Port_NetSessionLeaveLobby();
            }
            if (sTsClk.closing) {
                Port_NetSessionClose();
            }
        }
#endif
        if (ColorFade_IsFadingOut()) {
            Bgm_FadeOutStep();
            continue;
        }
        if (ColorFade_IsOutDone()) {
            if (gTeamSel->faceState == TEAMSEL_LOAD_IDLE || gTeamSel->stageState == TEAMSEL_LOAD_IDLE) {
                break;
            }
            continue;
        }
        if (gTeamSel->flags & TEAMSEL_LEAVING) {
            if (--gTeamSel->timer == -1) {
                /* the stage was chosen 60 frames ago: fade out and remember the choices for the next visit */
                ColorFade_StartOut(0, 0, 0, 0x14);
#ifdef PORT
                if (PortTt_TeamActive()) {
                    TeamSel_PortTtSave(); /* (part 121: the Tag Team menu's, not the duel's remembered team; part 148: its stage / music too) */
                } else
#endif
                {
                    gTsProgress->team[0] = *(TsTeam *)gTeamSel->side[0];
                    gTsProgress->team[1] = *(TsTeam *)gTeamSel->side[1];
                    gTsProgress->stageCell = gTeamSel->stage->col + gTeamSel->stage->row * TS_STAGE_COLS;
                    gTsProgress->bgm = gTeamSel->bgmIds[gTeamSel->stage->bgm];
                }
            }
            continue;
        }
        TeamSel_Input(&result);
    }

    if (result != 0) {
        s32 handicap[2] = { 1, 1 };

#ifdef PORT
        /* PC build: "random" also draws the added stages, as in the duel's select (menu_c_e.c has the note). */
        if (gTeamSel->stage->stage == TS_STAGE_RANDOM && sPortStagesAdded) {
            do {
                gTeamSel->stage->stage = gTeamSel->stageIds[Rand_Range(gTeamSel->stageCount)];
            } while (gTeamSel->stage->stage == TS_STAGE_RANDOM || gTeamSel->stage->stage >= STGGRID_ID_LOCKED);
        }
#endif
        if (gTeamSel->stage->stage == TS_STAGE_RANDOM) {
            do {
                gTeamSel->stage->stage = gTeamSel->stageIds[Rand_Range(gTeamSel->stageCount - 1)];
            } while (gTeamSel->stage->stage >= TS_STAGE_RANDOM);
        }
        bgm = gTeamSel->bgmIds[gTeamSel->stage->bgm];
        if (bgm == TS_BGM_RANDOM) {
            bgm = TS_RANDOM_BGM();
        }
        switch (gSaveData->rule[0]) {
        case 0:
            timeLimit = 1;
            break;
        case 1:
            timeLimit = 2;
            break;
        case 2:
            timeLimit = 3;
            break;
        case 3:
            timeLimit = 4;
            break;
        case 4:
            timeLimit = 0;
            break;
        default:
            timeLimit = 5;
            break;
        }
        handicap[0] = gSaveData->rule[3] ^ 1;
        handicap[1] = gSaveData->rule[4] ^ 1;
        cpuLevel = CpuLevel_FromSetting(gSaveData->rule[1]);
        Battle_ClearWork();
#ifdef PORT
        if (PortTt_TeamActive()) {
            /* (part 121) the Tag Team menu's fight: split screen (the views by who is human, bt3_tagteam.c), each
               side's leader on its pad or the CPU, its partner (member 1) the match setup's slot 2 / 3 */
            /* (part 139) members 1 / 2 = fighters 2..5 (index f - 2; fighter f = side f % 2, member f / 2); count up to
               the side's slots (PortTt_TeamMax: 3 in "3 vs 3") */
            /* (part 163, MV3) each side's members, up to 5 (index side * 5 + member): team B's members 3 / 4 in 1P VS COM
               (port_ttmenu.c PortTt_TeamBattle gives each fighter slot its member) */
            s32 count[2], memChara[TEAMSEL_SIDES * TS_MEMBER_MAX], memCostume[TEAMSEL_SIDES * TS_MEMBER_MAX];

            {   /* (part randsel) a Random still undrawn (the parallel picks without the map vote: the local test) is drawn
                   here, in the same order; and the match summary's "rnd" learns which slots got their character so */
                extern void Bt3MatchStats_SetRandom(int mask); /* port/src/bt3_matchstats.c */
                s32 mask = 0, q;
                TeamSel_PortParRandDraw();
                for (q = 0; sTsPar.on && q < TS_V1_QUADS; q++) {
                    mask |= sTsPar.rnd[q] ? 1 << q : 0;
                }
                Bt3MatchStats_SetRandom(mask);
            }
            for (i = 0; i < TEAMSEL_SIDES; i++) {
                count[i] = gTeamSel->side[i]->memberCount < PortTt_TeamMax(i) ? gTeamSel->side[i]->memberCount : PortTt_TeamMax(i);
            }
            for (i = 0; i < TEAMSEL_SIDES; i++) {
                for (j = 0; j < TS_MEMBER_MAX; j++) {
                    memChara[i * TS_MEMBER_MAX + j] = count[i] > j ? gTeamSel->side[i]->member[j].chara : -1;
                    memCostume[i * TS_MEMBER_MAX + j] = count[i] > j ? gTeamSel->side[i]->member[j].color : 0;
                }
            }
            if (getenv("BT3_TRACE_TTMENU") != NULL) { /* (part 163, testing) what the select shows, side by side */
                for (i = 0; i < TEAMSEL_SIDES; i++) {
                    printf("bt3: ttmenu: select result: side %d %d of %d:", (int)i, (int)count[i], (int)PortTt_TeamMax(i));
                    for (j = 0; j < count[i]; j++) {
                        printf(" m%d chara %d color %d slot %d", (int)j, (int)gTeamSel->side[i]->member[j].chara,
                               (int)gTeamSel->side[i]->member[j].color, (int)PortTt_LayoutSlot(count, i, j));
                    }
                    printf("%c", 10);
                }
            }
            {   /* (part 148, the user) the Tag Team time list (180 / 240 / 360 / 480 / infinite, tt_time), not the duel's */
                extern s32 PortTt_TimeRule(void);
                timeLimit = PortTt_TimeRule();
                if (getenv("BT3_TRACE_TTMENU") != NULL) {
                    printf("bt3: ttmenu: fight stage %d music %d%c", (int)gTeamSel->stage->stage, (int)bgm, 10);
                }
            }
            BattleSetup_SetRule(1, 0, bgm, timeLimit, gSaveData->rule[2], gTeamSel->stage->stage,
                                gSaveData->rule[5] ^ 1);
            PortTt_TeamBattle(count, memChara, memCostume, gSaveData->rule[1], handicap);
            for (i = 0; i < TEAMSEL_SIDES; i++) {
                for (j = 0; j < count[i]; j++) {
                    {   /* (part 141, testing) BT3_TEST_ZITEM<f>=id,id,... (1-based item ids, up to 8): fighter f's member gets
                           these items as if its plate had them (a save without item sets can test fighters 2..5's Z Items) */
                        extern int Bt3Match_TestItems(int f, unsigned short *out); /* port/src/bt3_match.c (host strings) */
                        s32 tf = PortTt_LayoutSlot(count, i, j); /* (part 163: the member's fighter slot; i + 2j by parity) */
                        if (tf < 0) {
                            tf = i + 2 * j;
                        }
                        if (Bt3Match_TestItems(tf, (unsigned short *)&gTeamSel->side[i]->member[j].items) >= 0) {
                            printf("bt3: zitem: test: fighter %d (side %d member %d) items set from BT3_TEST_ZITEM%d%c",
                                   (int)tf, (int)i, (int)j, (int)tf, 10);
                        }
                    }
                    {   /* (part 243) the parallel picks' battle-damaged costume (Square in Select Color): variant 1, the
                           torn model from the start (battle_load.c: file 0x594 + costume) */
                        s32 q = i + 2 * j, variant = 0;
                        {   /* (part 274, testing) BT3_TEST_TORN=<mask>: slot q's pick as if Square had been pressed (bit q),
                               set the same on every copy (each copy's own environment: a test of the fight's side only) */
                            extern char *getenv(const char *);
                            extern int atoi(const char *);
                            if (sTsPar.on && getenv("BT3_TEST_TORN") != NULL && (atoi(getenv("BT3_TEST_TORN")) >> q & 1)) {
                                sTsPar.torn[q] = 1;
                            }
                        }
                        if (sTsPar.on && j < 2 && sTsPar.torn[q] &&
                            TeamSel_PortParTornOk(gTeamSel->side[i]->member[j].chara, gTeamSel->side[i]->member[j].color)) {
                            variant = 1;
                            printf("bt3: selpar: slot %d fights in its battle-damaged costume %d%c", (int)q,
                                   (int)gTeamSel->side[i]->member[j].color, 10);
                        }
                        BattleSetup_SetMember(i, j, gTeamSel->side[i]->member[j].chara, gTeamSel->side[i]->member[j].color,
                                              variant, cpuLevel, 100.0f, gTeamSel->side[i]->member[j].items.id);
                    }
                }
            }
            BattleSetup_Finish();
            goto port_tt_done;
        }
#endif
        BattleSetup_SetRule(gTeamSel->players == TEAMSEL_PLAYERS_TWO, 0, bgm, timeLimit, gSaveData->rule[2],
                            gTeamSel->stage->stage, gSaveData->rule[5] ^ 1);
        switch (gTeamSel->players) {
        case TEAMSEL_PLAYERS_VS_CPU:
            BattleSetup_SetSide(0, 0, 0, gTeamSel->side[0]->memberCount, 1, 1, 0, NULL);
            BattleSetup_SetSide(1, 2, 1, gTeamSel->side[1]->memberCount, handicap[1], 1, 0, NULL);
            break;
        case TEAMSEL_PLAYERS_TWO:
            BattleSetup_SetSide(0, 0, 0, gTeamSel->side[0]->memberCount, 1, 1, 0, NULL);
            BattleSetup_SetSide(1, 0, 1, gTeamSel->side[1]->memberCount, 1, 1, 0, NULL);
            break;
        case TEAMSEL_PLAYERS_CPU_CPU:
            BattleSetup_SetSide(0, 2, 0, gTeamSel->side[0]->memberCount, handicap[0], 1, 0, NULL);
            BattleSetup_SetSide(1, 2, 1, gTeamSel->side[1]->memberCount, handicap[1], 1, 0, NULL);
            break;
        }
        for (i = 0; i < TEAMSEL_SIDES; i++) {
            for (j = 0; j < gTeamSel->side[i]->memberCount; j++) {
                BattleSetup_SetMember(i, j, gTeamSel->side[i]->member[j].chara, gTeamSel->side[i]->member[j].color,
                                      0, cpuLevel, 100.0f, gTeamSel->side[i]->member[j].items.id);
            }
        }
        BattleSetup_Finish();
#ifdef PORT
    port_tt_done:;
#endif
    }
    TeamSel_Term();
    Dma_ResetBuffers();
    return result;
}

#include "common.h"
#include "battle/hud_a.h"
#include "battle/battle.h"
#include "sys/heap.h"

/*
 * Battle HUD manager. Source range 0x2187E0-0x219EB0.
 *
 * Owns the seven HUD parts (see battle/hud_a.h), copies the fighters' state into them once per frame
 * (Hud_PreUpdate, from BtlGame_PreUpdate) and updates / draws their node trees (Hud_Draw, from BtlGame_Draw).
 */

typedef f32 HudMtx[4][4];

/* Local view of gCommonRes: the word at +0x28 is the file that holds the five HUD sprite sheets. */
typedef struct HudCommonRes {
    /* 0x00 */ u8 unk0[0x28];
    /* 0x28 */ u32 *hudFile; /* [1], [2], [3], [4], [5]: byte offsets of the sheets */
} HudCommonRes;

extern HudCommonRes *gCommonRes;

/* The manager; NULL outside a battle. Defined here: this object's .sdata (0x2FEB3C). */
Hud *gHud = NULL;

extern void *memset(void *dst, s32 c, u32 n);
extern void Res_RelocateOffsets(void *out, void *base, void *hdr);
extern void Mtx_StoreIdentity(HudMtx m);
extern void Mtx_Translate(HudMtx dst, HudMtx src, f32 *v);
extern void Mtx_RotateZ(HudMtx dst, HudMtx src, f32 angle);
extern void Vu0Cur_LoadIdentity(void);
extern void Vu0Cur_Push(void);
extern void Vu0Cur_Pop(void);
extern void Vu0Cur_ResetStack(void);
extern void Vu0Cur_MulMtx(HudMtx m);
extern void Vu0Cur_MulMtxRev(HudMtx m);
extern s32 BtlSeq_GetTimeLeft(void);
extern s32 BtlGame_IsReplay(void); /* returns gBtlGameReplayActive */

/* The by-side queries of btl_tech_a.c / btl_capi_b.c. */
extern s32 BtlCtrl_GetWork5A8Count(void);
extern s32 BtlSide_GetHp(s32 side);
extern s32 BtlSide_GetKi(s32 side);
extern s32 BtlSide_GetParamUnk2C(s32 side);
extern s32 BtlSide_TestFlagBE(s32 side);
extern s32 BtlCtrl_GetStatMod0(s32 side);
extern s32 BtlCtrl_GetStatMod1(s32 side);
extern s32 BtlCtrl_GetStatMod2(s32 side);
extern s32 BtlCtrl_GetStatMod3(s32 side);
extern s32 BtlSide_GetBlast(s32 side);
extern s32 BtlSide_GetMaxPower(s32 side);
extern void *BtlCtrl_GetObj(s32 side);
extern s32 BtlSide_IsComboHitNew(s32 side);
extern s32 BtlCtrl_GetClashCount(s32 side);
extern s32 BtlSide_GetComboHits(s32 side);
extern s32 BtlCtrl_GetOppUnkD50(s32 side);
extern s32 BtlSide_GetComboDamage(s32 side);
extern s32 BtlSide_IsComboShown(s32 side);
extern s32 BtlCtrl_GetFlagDEtoE2(s32 side);
extern s32 BtlCtrl_IsFlag6Raised(s32 side);
extern s32 BtlCtrl_TestFlag71(s32 side);
extern s32 BtlCtrl_IsFlag5RaisedInFight(s32 side);
extern s32 BtlCtrl_TestFlagE3(s32 side);
extern s32 BtlCtrl_IsFlag9CRaised(s32 side);
extern s32 BtlCtrl_GetChangePrompt(s32 side, s32 *button, s32 *kind, s32 *padStatus);
extern s32 BtlCtrl_TestFlagE6Pad1(s32 side);
extern s32 BtlCtrl_TestFlagE6Pad(s32 side, s32 *padStatus);
extern s32 BtlCtrl_IsFlag9ERaised(s32 side);
extern s32 BtlCtrl_GetTechPromptPad1(s32 side, s32 *row, s32 *kind, s32 *idx);
extern s32 BtlCtrl_GetSwitchPrompt(s32 side, s32 *buttons, s32 *count, s32 *kind, s32 *padStatus, s32 *idx);
extern s32 BtlCtrl_TestFlagE4(s32 side);
extern s32 BtlCtrl_TestFlagE5(s32 side);
extern s32 BtlSide_CountAlive(s32 side);
extern s32 BtlSide_GetSwitchGauge(s32 side);
extern s32 BtlSide_GetSwitchTargetHp(s32 side);
extern s32 BtlSide_GetSwitchTargetHpMax(s32 side);
extern s32 BtlSide_GetSwitchTarget(s32 side);
extern s32 BtlCtrl_IsSwitching(s32 side);
extern s32 BtlCtrl_TestProgressFrameBit(void);

/* Gauge part (0x21C0E0..0x2224C8 and on). */
extern void HudGauge_Init(HudNode **out, HudRes *res); /* init */
extern void HudGauge_Term(void);                       /* term */
extern void HudGauge_Reset(void);                       /* reset */
extern void HudGauge_SelectSide(s32 side);                   /* select the side to update / draw */
extern void HudGfx_ClearAlpha(void);
extern void HudGauge_SetHp(s32 side, s32 hp);
extern void HudGauge_SetKi(s32 side, s32 ki);
extern void HudGauge_SetKiReserve(s32 side, s32 value);
extern void HudGauge_SetStatIcons(s32 side, s32 mask, s32 up);  /* stat modifier icons: which of 4, and which are raises */
extern void HudGauge_SetBlast(s32 side, s32 blast);
extern void HudGauge_SetMaxPower(s32 side, s32 maxPower);
extern void HudGauge_SetFighter(s32 side, void *obj);
extern void HudGauge_ShakeHp(s32 side, u16 count, u16 amp);
extern void HudGauge_ShakeKi(s32 side, u16 count, u16 amp);
extern void HudGauge_SlideOut(f32 seconds);
extern void HudGauge_SlideIn(f32 seconds);
extern void HudGauge_SetSwitching(s32 side, s32 switching);
/* Timer part. */
extern void HudTimer_Init(HudNode **out, HudRes *res);
extern void HudTimer_Term(void);
extern void HudTimer_Reset(void);
extern void HudTimer_SetTime(s32 timeLeft);
extern void HudTimer_SetCount(s32 count);
extern void HudTimer_SlideOut(f32 seconds);
extern void HudTimer_SlideIn(f32 seconds);
/* Notice part. */
extern void HudNotice_Init(HudNode **out, HudRes *res);
extern void HudNotice_Term(void);
extern void HudNotice_Reset(void);
extern void HudNotice_ShowReplayMark(s32 on);
extern void HudNotice_Show(s32 id);
/* Combo part. */
extern void HudCombo_Init(HudNode **out, HudRes *res);
extern void HudCombo_Term(void);
extern void HudCombo_Reset(void);
extern void HudCombo_SelectSide(s32 side);                    /* select the side */
extern void HudCombo_SetHits(s32 side, s32 hits);
extern void HudCombo_SetDamage(s32 side, s32 damage, s32 isNew);
extern void HudCombo_SetText(s32 side, s32 value);
extern void HudCombo_SetMessage(s32 side, s32 message);
extern void HudCombo_SlideOut(f32 seconds);
extern void HudCombo_SlideIn(f32 seconds);
extern void HudCombo_DrawText(void);
/* Prompt part. */
extern void HudPrompt_Init(HudNode **out, HudRes *res);
extern void HudPrompt_Term(void);
extern void HudPrompt_Reset(void);
extern void HudPrompt_SelectSide(s32 side);                    /* select the side */
extern void HudPrompt_SetButton(s32 side, s32 button, s32 arg);
#ifdef PORT
extern int Port_ClashSquare(void), Port_NetActive(void), Port_NetMe(void); /* port/src/gs */
#endif
extern void HudPrompt_SetCommand(s32 side, s32 count, s32 *buttons, s32 *kinds, s32 idx);
extern void HudPrompt_ClearCommand(s32 side);
extern void HudPrompt_AcceptCommand(s32 side);
extern void HudPrompt_ClearButton(s32 side);
extern void HudPrompt_SlideOut(f32 seconds);
extern void HudPrompt_SlideIn(f32 seconds);
extern void HudPrompt_DrawNames(void);
extern void HudGfx_SetEnv(void);

/* Clears the mark of every texture entry of the five sheets. */
void Hud_ClearTexMarks(void) {
    s32 i;
    s32 j;

    for (i = 0; i < HUD_RES_COUNT; i++) {
        s32 n = gHud->res[i]->texCount;

        for (j = 0; j < n; j++) {
            HudTex *t = &gHud->res[i]->tex[j];

            t->mark = 0;
        }
    }
}

/* Calls the update callback of a node and of all nodes under it. */
void HudNode_Update(HudNode *node) {
    u32 i;

    if (node->update != NULL) {
        node->update(node);
    }
    for (i = 0; i < node->childCount; i++) {
        HudNode_Update(node->children[i]);
    }
}

/* Draws a node tree. The node's position and rotation are multiplied into the current VU0 matrix; with `mirror`
   (or HUD_NODE_MIRROR, inherited by the children) the draw callback runs under x' = 511 - x. */
#ifdef PORT
/* Widescreen on PC: tells the renderer where the 2D pieces that follow belong (port/src/gs_marker.c). */
#define PORT_2D_LEFT 0x10
#define PORT_2D_RIGHT 0x11
#define PORT_2D_CENTER 0x12
#define PORT_2D_END 0x13
#define PORT_2D_BY_POS 0x14
#define PORT_2D_NOTICE 0x18
/* the gauges with the faces, the timer, the combo counter with its messages: begin / end, so that a HUD drawn by the
   port (the script mods' hud.hide_game, port/src/gs/mods.c) can stand in for them; the renderer then leaves them out
   of the picture (port/src/gs/gs_draw.c). The game builds and runs its HUD as ever. */
#define PORT_HUD_GAUGE_BEGIN 0x72
#define PORT_HUD_GAUGE_END 0x73
#define PORT_HUD_TIMER_BEGIN 0x74
#define PORT_HUD_TIMER_END 0x75
#define PORT_HUD_COMBO_BEGIN 0x76
#define PORT_HUD_COMBO_END 0x77
extern void Port_GsMarker(s32 effect);
/* (part 238) the online fight HUD's names and series score (port/src/bt3_hudinfo.c) */
extern int Bt3HudInfo_Wanted(void);
extern void Bt3HudInfo_Gauge(int place, int f, float away);
extern void Bt3HudInfo_Timer(int left);
extern void Bt3HudInfo_SetMini(int on);
extern void Bt3HudInfo_Begin(void);
extern void Bt3HudInfo_Flush(void);
extern s32 HudGauge_PortSide(f32 *away); /* hud_b.c */
s32 Hud_PortSideFighter(s32 side);       /* (below) */

/* Phase 1 sub-step 6 (PHASE1_PLAN.md): the Tag Team quadrant HUD. With 4 views in quadrants each quadrant gets the
   whole battle HUD (both gauge panels, team panel, timer, prompts, combo) shrunk into it: x' = ox + s * x,
   y' = oy + s * y, about the quadrant's centre (Hud_PortQuadBegin). While such a pass is drawn:
     - the current VU0 matrix starts as that transform instead of the identity, so every node and sprite lands in
       the quadrant (HudNode_Draw multiplies the nodes onto it);
     - side 1's mirror, which the game applies in screen space after everything (Vu0Cur_MulMtxRev, x' = 511 - x),
       mirrors about the quadrant instead: x' = (2 * ox + 511 * s) - x is the screen-space form of 511 - x
       before the transform;
     - the widescreen anchors keep the art at its true shape like the ordinary HUD's, but about the QUADRANT's left
       edge, right edge or middle instead of the window's (Hud_PortMarker2D; the renderer narrows each piece
       about that point, port/src/gs/gs_draw.c, marker 0x51......);
     - the technique / name texts are moved and scaled the same way (BtlText_DrawEntryName, btl_seq.c), the
       combo part keeping its text position in HUD coordinates (HudCombo_StoreTextPos, hud_c_b.c). */
s32 gPortHudQuadPass;
f32 gPortHudQuadS = 1.0f;
f32 gPortHudQuadOx;
f32 gPortHudQuadOy;

/* The last placement the HUD asked for: a part's SelectSide asks before its quadrant draws begin, so each quadrant
   (Hud_PortQuadBegin) asks again for that placement in its own coordinates. */
static s32 sPortHud2D = PORT_2D_CENTER;

/* A widescreen placement marker of the HUD (PORT_2D_*, and the life bar's 0x15 / 0x16). While a quadrant pass is
   drawn: the same placement about the quadrant -- the point the ordinary HUD would use (x 0, 512 or 256 of the
   frame), put through the quadrant's transform, sent as marker 0x51000000 | (16 * x + 0x10000). */
void Hud_PortMarker2D(s32 effect) {
    if (effect >= 0x10 && effect <= 0x18 && effect != 0x13) {
        sPortHud2D = effect;
    }
    /* (part espect12b; the owner: the HUD "no está respetando la configuración del usuario" in a pre-cinematic) a quadrant
       pass that fills the whole screen (one view full screen: a session of 4's own view, a match setup's only view) is
       the ordinary HUD's place and size: its plain markers, so the player's HUD style (hud_layout: edges, long bars, the
       middle; gs/gs_draw.c) applies as in every other full-screen frame. Before, it always went to the edges, and the
       ordinary HUD of a pre-cinematic followed the setting: the HUD jumped. Drawing only. */
    if (gPortHudQuadPass && gPortHudQuadS == 1.0f && gPortHudQuadOx == 0.0f && gPortHudQuadOy == 0.0f) {
        Port_GsMarker(effect);
        return;
    }
    if (gPortHudQuadPass && effect >= 0x10 && effect <= 0x18 && effect != 0x13) {
        f32 at = (effect == PORT_2D_LEFT || effect == 0x15) ? 0.0f : (effect == PORT_2D_RIGHT || effect == 0x16) ? 512.0f
                                                                                                               : 256.0f;
        s32 x16 = (s32)((gPortHudQuadOx + gPortHudQuadS * at) * 16.0f);
        effect = (s32)(0x51000000u | (u32)((x16 + 0x10000) & 0x1FFFF));
    }
    Port_GsMarker(effect);
}
#endif

void HudNode_Draw(HudNode *node, s32 mirror) {
    f32 pos[4];
    HudMtx m;
    HudMtx flip;
    u32 i;

    if (node->flags & HUD_NODE_HIDDEN) {
        return;
    }
#ifdef PORT
    if (node == gHud->timer) {
        Hud_PortMarker2D(PORT_2D_CENTER);
    }
    if (node == gHud->notice) {
        Hud_PortMarker2D(PORT_2D_NOTICE); /* the announcement's word, mask, streak and fragments share one scale */
    }
    if (node == gHud->caption) {
        Hud_PortMarker2D(PORT_2D_BY_POS); /* captions (technique names) appear on either side: the side they are on */
    }
    if (node == gHud->gauge) {
        Port_GsMarker(PORT_HUD_GAUGE_BEGIN);
    }
    if (node == gHud->timer) {
        Port_GsMarker(PORT_HUD_TIMER_BEGIN);
    }
    if (node == gHud->combo) {
        Port_GsMarker(PORT_HUD_COMBO_BEGIN);
    }
#endif
    Vu0Cur_Push();
    pos[0] = node->x + node->ofsX;
    pos[1] = node->y + node->ofsY;
    pos[2] = 0.0f;
    pos[3] = 1.0f;
    Mtx_StoreIdentity(m);
    Mtx_Translate(m, m, pos);
    Vu0Cur_MulMtx(m);
    Mtx_StoreIdentity(m);
    Mtx_RotateZ(m, m, node->rot);
    Vu0Cur_MulMtx(m);
    if (node->draw != NULL) {
        Vu0Cur_Push();
        if (mirror || (node->flags & HUD_NODE_MIRROR)) {
            Mtx_StoreIdentity(flip);
            flip[0][0] = -1.0f;
            flip[3][0] = 511.0f;
#ifdef PORT
            if (gPortHudQuadPass) {
                flip[3][0] = 2.0f * gPortHudQuadOx + 511.0f * gPortHudQuadS; /* (about the quadrant: see above) */
            }
#endif
            Vu0Cur_MulMtxRev(flip);
        }
        node->draw(node);
        Vu0Cur_Pop();
    }
    for (i = 0; i < node->childCount; i++) {
        HudNode_Draw(node->children[i], (mirror || (node->flags & HUD_NODE_MIRROR)) ? 1 : 0);
    }
    Vu0Cur_Pop();
#ifdef PORT
    if (node == gHud->notice) {
        Hud_PortMarker2D(PORT_2D_CENTER);
    }
    if (node == gHud->gauge) {
        Port_GsMarker(PORT_HUD_GAUGE_END);
    }
    if (node == gHud->timer) {
        Port_GsMarker(PORT_HUD_TIMER_END);
    }
    if ((node == gHud->gauge || node == gHud->timer) && Bt3HudInfo_Wanted()) {
        /* (part 238) the online fight HUD: the panel's player name / the series score under the timer, queued in this
           place's transform and drawn at the end of Hud_Draw (port/src/bt3_hudinfo.c; draw only, reads the game) */
        extern int Port_HudSwap(void);
        if (node == gHud->gauge) {
            f32 away;
            s32 side = HudGauge_PortSide(&away);
            Bt3HudInfo_Gauge(side ^ Port_HudSwap(), Hud_PortSideFighter(side), away);
        } else {
            Bt3HudInfo_Timer(Hud_PortSideFighter(Port_HudSwap()));
        }
    }
    if (node == gHud->combo) {
        Port_GsMarker(PORT_HUD_COMBO_END);
    }
#endif
}

/* Sets how a replay shows the HUD (see Hud_Draw). */
void Hud_SetReplayMode(s32 mode) {
    gHud->replayMode = mode;
}

/* Shows or hides all five switchable parts. */
void Hud_ShowAll(s32 on) {
    gHud->showGauges = on;
    gHud->showTimer = on;
    gHud->showNotice = on;
    gHud->showCombo = on;
    gHud->showPrompt = on;
}

/* Shows or hides the gauges and the team panel. */
void Hud_ShowGauges(s32 on) {
    gHud->showGauges = on;
}

/* Shows or hides the timer. */
void Hud_ShowTimer(s32 on) {
    gHud->showTimer = on;
}

/* Shows or hides the notice part. */
void Hud_ShowNotice(s32 on) {
    gHud->showNotice = on;
}

/* Shows or hides the combo counter. */
void Hud_ShowCombo(s32 on) {
    gHud->showCombo = on;
}

/* Shows or hides the button prompts. */
void Hud_ShowPrompt(s32 on) {
    gHud->showPrompt = on;
}

#ifdef PORT
static void Hud_PortPhudInit(void); /* (part 126: the partner mini HUD, below) */
#endif

/* Battle start: allocates the manager, relocates the five sprite sheets of the common HUD file and builds the
   seven parts. */
void Hud_Init(void) {
    u32 *file;

    gHud = Heap_Alloc(sizeof(Hud), 0x20, 0, 2);
    memset(gHud, 0, sizeof(Hud));
    file = gCommonRes->hudFile;
    gHud->res[0] = (HudRes *)((u8 *)file + ((file[1] >> 2) << 2));
    Res_RelocateOffsets(&gHud->res[0], gHud->res[0], gHud->res[0]);
    gHud->res[3] = (HudRes *)((u8 *)file + ((file[2] >> 2) << 2));
    Res_RelocateOffsets(&gHud->res[3], gHud->res[3], gHud->res[3]);
    gHud->res[1] = (HudRes *)((u8 *)file + ((file[4] >> 2) << 2));
    Res_RelocateOffsets(&gHud->res[1], gHud->res[1], gHud->res[1]);
    gHud->res[2] = (HudRes *)((u8 *)file + ((file[5] >> 2) << 2));
    Res_RelocateOffsets(&gHud->res[2], gHud->res[2], gHud->res[2]);
    gHud->res[4] = (HudRes *)((u8 *)file + ((file[3] >> 2) << 2));
    Res_RelocateOffsets(&gHud->res[4], gHud->res[4], gHud->res[4]);
    HudGauge_Init(&gHud->gauge, gHud->res[0]);
    HudTimer_Init(&gHud->timer, gHud->res[0]);
    HudTeam_Init(&gHud->team, gHud->res[0]);
    HudNotice_Init(&gHud->notice, gHud->res[1]);
    HudCombo_Init(&gHud->combo, gHud->res[2]);
    HudPrompt_Init(&gHud->prompt, gHud->res[3]);
    HudCaption_Init(&gHud->caption, gHud->res[4]);
#ifdef PORT
    Hud_PortPhudInit(); /* (part 126, below) */
#endif
}

#ifdef PORT
static void Hud_PortBankFree(void); /* (below) */
#endif

/* Battle end: frees the parts and the manager. */
void Hud_Term(void) {
    HudGauge_Term();
    HudTimer_Term();
    HudTeam_Term();
    HudNotice_Term();
    HudCombo_Term();
    HudPrompt_Term();
    HudCaption_Term();
#ifdef PORT
    Hud_PortBankFree();
#endif
    Heap_Free(gHud);
}

#ifdef PORT
/* Phase 1, sub-step 6b: a second bank of HUD state for Tag Team's fighters 2 / 3 (the bottom quadrants). The four
   parts that keep per-side state (gauges, combo, prompts, team panel) hold everything of theirs in one work block
   each, their node trees and sprites included; the second bank is a copy of those blocks in the port's memory
   (Port_GameBigAlloc: part of the game's state), and Hud_PortBankSwap exchanges the contents in place, so every
   pointer into a block stays valid. Fed with fighters 2 / 3 as sides 0 / 1 (Hud_PreUpdate), updated and drawn in
   the bottom quadrants (Hud_PortDrawQuads); round resets and slides go to both banks. */
extern int Bt3TagTeam_Enabled(void);
extern int Bt3TagTeam_FighterCount(void);
extern unsigned Port_GameBigAlloc(int size);
extern void *HudGauge_PortWork(u32 *size);
extern void *HudCombo_PortWork(u32 *size);
extern void *HudPrompt_PortWork(u32 *size);
extern void *HudTeam_PortWork(u32 *size);
/* (One bank per quadrant: bank q is quadrant q's, the live blocks are bank 0's. Its own team's side shows the
   quadrant's fighter, the other side the fighter it has targeted: Bt3TagTeam_GetOpponent, so the panel follows L3.) */
/* (part 133, the 3 vs 3 watched: banks 4 / 5 are fighters 4 / 5's panels -- they have no view, so they are drawn only
   when the COM spectator follows them (or their pre-cinematic takes the screen); fed and ticked every frame like the
   others. Only a fight of more than 4 fighters has them: Hud_PortBankCount() is 4 in every other fight, as before.) */
#define HUD_PORT_BANK_MAX 6
#define HUD_PORT_BANKS (Hud_PortBankCount())
static s32 Hud_PortBankCount(void) {
    extern int Bt3TagTeam_RealFighterCount(void); /* (fixed for the run; safe before / after the fighters exist) */
    return Bt3TagTeam_RealFighterCount() > 4 ? HUD_PORT_BANK_MAX : 4;
}
extern int Bt3TagTeam_GetOpponent(int fighterIndex);
static u8 *sPortHudB[HUD_PORT_BANK_MAX][4];
static s8 sPortHudSideFighter[HUD_PORT_BANK_MAX][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}}; /* who each side shows */
static s32 sPortHudBank; /* the bank in place (Hud_PreUpdate: its quadrant's fighter and target are its sides) */
/* (playtest 2026-11-09i #3, the owner's rule: in every quadrant the quadrant's own fighter on the LEFT panel (side 0)
   and its target on the right (side 1); the right-hand quadrants had their own fighter on the right, by team) */
static s32 Hud_PortBankFighter(s32 bank, s32 side) {
    /* (part 73: the game's own view fighter, not the COM spectator's choice: each bank stays its fighter's panel; part 74
       shows the followed fighter's bank instead) */
    extern int Bt3TagTeam_FighterWatches(int f); /* (part 145: by fighter -- bank b is fighter b's, whatever view shows it) */
    if (side != 0 && Bt3TagTeam_FighterWatches(bank) != bank) {
        return Bt3TagTeam_FighterWatches(bank); /* (a knocked-out fighter: its other panel shows the fighter it watches) */
    }
    return side == 0 ? bank : Bt3TagTeam_GetOpponent(bank);
}
#define HUD_FS (Hud_PortBankOn() ? Hud_PortBankFighter(sPortHudBank, side) : side)
static s32 Hud_PortBankOn(void);
/* The bank being drawn (Hud_PortDrawQuads). The parts read some of a side's values while they draw (the powered-up
   aura, the low-health warning, the blast stock's maximum, the face's mirror flag, the names of the technique and of
   the prompt): from the fighter that side of the panel shows (playtest 2026-11-09d #5 / #6: fighters 2 / 3's panels
   showed fighters 0 / 1's technique names and powered-up aura). */
static s32 sPortHudDrawBank;
s32 Hud_PortSideFighter(s32 side) {
    return Hud_PortBankOn() ? Hud_PortBankFighter(sPortHudDrawBank, side) : side;
}

static s32 Hud_PortBankOn(void) {
    return Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4;
}

/* (part 79, user's decision) The team panel under the health bar -- the reserve member a switch would bring in, its
   health and the switch gauge -- belongs to the member switch, which Tag Team has no more (btl_act_j.c
   BtlAct_CanSwitch): with Tag Team it is not drawn (still updated, as before, so nothing else changes).
   BT3_TEST_TEAMPANEL_OLD=1 (testing): drawn as before, to compare. */
static s32 Hud_PortTeamPanelShown(void) {
    extern char *getenv(const char *);
    static s32 old = -1;
    if (old < 0) {
        old = getenv("BT3_TEST_TEAMPANEL_OLD") != NULL;
    }
    return old || !Bt3TagTeam_Enabled();
}

static void Hud_PortBankSwap(s32 bank) {
    s32 k;

    if (bank <= 0 || bank >= HUD_PORT_BANKS) {
        return;
    }

    for (k = 0; k < 4; k++) {
        u32 n, i;
        u8 *w = (u8 *)(k == 0 ? HudGauge_PortWork(&n) : k == 1 ? HudCombo_PortWork(&n) : k == 2 ? HudPrompt_PortWork(&n) : HudTeam_PortWork(&n));

        if (w == NULL) {
            continue;
        }
        if (sPortHudB[bank][k] == NULL) {
            sPortHudB[bank][k] = (u8 *)Port_GameBigAlloc((int)n);
            memcpy(sPortHudB[bank][k], w, n); /* (a bank starts as the first is) */
        }
        for (i = 0; i < n; i++) {
            u8 t = w[i];
            w[i] = sPortHudB[bank][k][i];
            sPortHudB[bank][k][i] = t;
        }
    }
}

static void Hud_PortBankFree(void) {
    s32 b, k;

    for (b = 0; b < HUD_PORT_BANK_MAX; b++) {
        sPortHudSideFighter[b][0] = sPortHudSideFighter[b][1] = -1;
    }

    for (b = 0; b < HUD_PORT_BANK_MAX; b++) {
        for (k = 0; k < 4; k++) {
            if (sPortHudB[b][k] != NULL) {
                Heap_Free(sPortHudB[b][k]);
                sPortHudB[b][k] = NULL;
            }
        }
    }
}
#else
#define HUD_FS side
#endif

/* Once per frame, before the fighters update: hands the fighters' state to the parts.
   Per side: health, ki, the +0x2C parameter (0 unless flag 0xBE), the four stat modifiers as two masks (which
   are not zero, which are positive; bit order StatMod0, 3, 1, 2), blast stock, max power, the fighter object;
   the combo counter (new hit: the clash count if there is one, else the combo hits) and combo damage, which
   also shakes the OTHER side's gauge (0x21FA38: 15 / 3 from 9999 damage, 10 / 2 from 1000, else 5 / 2);
   five event messages for the combo part; the button prompt; and the team panel's values.
   Everything that starts an animation is skipped while BATTLE_FLAG_PAUSE is set. */
void Hud_PreUpdate(void) {
    s32 side;

    if (Battle_GetMode() == 3) {
        HudTimer_SetCount(BtlCtrl_GetWork5A8Count());
    } else {
        HudTimer_SetTime(BtlSeq_GetTimeLeft());
    }
    if (BtlGame_IsReplay()) {
        if (gHud->replayMode != 1) {
            HudNotice_ShowReplayMark(0);
        } else {
            HudNotice_ShowReplayMark(1);
        }
    } else {
        HudNotice_ShowReplayMark(0);
    }
#ifdef PORT
    /* Phase 1, sub-step 6b: with Tag Team's four fighters the parts keep a second bank of state (Hud_PortBankSwap),
       fed here from fighters 2 / 3 as sides 0 / 1, for the bottom quadrants. */
    for (sPortHudBank = 0; sPortHudBank < (Hud_PortBankOn() ? HUD_PORT_BANKS : 1); sPortHudBank++) {
        if (sPortHudBank) {
            Hud_PortBankSwap(sPortHudBank);
        }
#endif
    for (side = 0; side < 2; side++) {
        s32 v;
        s32 i;
        s32 mask;
        s32 up;
        s32 isNew;

        HudGauge_SetHp(side, BtlSide_GetHp(HUD_FS));
        HudGauge_SetKi(side, BtlSide_GetKi(HUD_FS));
#ifdef PORT
        if (Hud_PortBankOn()) { /* (a new fighter on this side of the panel: no damage animation, HudGauge_PortSnap) */
            extern void HudGauge_PortSnap(s32 side);
            s32 f = HUD_FS;
            if (sPortHudSideFighter[sPortHudBank][side] != f) {
                if (sPortHudSideFighter[sPortHudBank][side] >= 0) {
                    HudGauge_PortSnap(side);
                }
                sPortHudSideFighter[sPortHudBank][side] = f;
            }
        }
#endif
        v = BtlSide_GetParamUnk2C(HUD_FS);
        if (BtlSide_TestFlagBE(HUD_FS)) {
            HudGauge_SetKiReserve(side, v);
        } else {
            HudGauge_SetKiReserve(side, 0);
        }
        mask = 0;
        up = 0;
        for (i = 0; i < 4; i++) {
            switch (i) {
                case 0:
                    v = BtlCtrl_GetStatMod0(HUD_FS);
                    break;
                case 1:
                    v = BtlCtrl_GetStatMod3(HUD_FS);
                    break;
                case 2:
                    v = BtlCtrl_GetStatMod1(HUD_FS);
                    break;
                case 3:
                    v = BtlCtrl_GetStatMod2(HUD_FS);
                    break;
                default:
                    continue;
            }
            if (v != 0) {
                mask |= 1 << i;
                if (v > 0) {
                    up |= 1 << i;
                }
            }
        }
        HudGauge_SetStatIcons(side, mask, up);
        HudGauge_SetBlast(side, BtlSide_GetBlast(HUD_FS));
        HudGauge_SetMaxPower(side, BtlSide_GetMaxPower(HUD_FS));
        HudGauge_SetFighter(side, BtlCtrl_GetObj(HUD_FS));
        if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
            isNew = BtlSide_IsComboHitNew(HUD_FS);
            if (isNew == 1) {
                v = BtlCtrl_GetClashCount(HUD_FS);
                if (v != 0) {
                    HudCombo_SetHits(side, v);
                } else {
                    HudCombo_SetHits(side, BtlSide_GetComboHits(HUD_FS));
                }
            }
            if (BtlCtrl_GetOppUnkD50(HUD_FS)) {
                v = BtlSide_GetComboDamage(HUD_FS);
                if (v >= 0) {
                    HudCombo_SetDamage(side, v, isNew);
                }
                if (v >= 9999) {
                    HudGauge_ShakeHp(side == 0, 15, 3);
                } else if (v >= 1000) {
                    HudGauge_ShakeHp(side == 0, 10, 2);
                } else {
                    HudGauge_ShakeHp(side == 0, 5, 2);
                }
            }
            if (!BtlSide_IsComboShown(HUD_FS)) {
                HudCombo_SetHits(side, 0);
                HudCombo_SetDamage(side, -1, isNew);
            }
        }
        v = BtlCtrl_GetFlagDEtoE2(HUD_FS);
        if (v >= 0) {
            HudCombo_SetText(side, v);
#ifdef PORT
            {   /* BT3_TRACE_HUDTEXT (testing, part 73): a technique name given to a HUD bank's side */
                extern char *getenv(const char *);
                extern int printf(const char *, ...);
                extern s32 BtlChar_GetFrame(void);
                static s32 on = -1;
                if (on < 0) {
                    on = getenv("BT3_TRACE_HUDTEXT") != NULL;
                }
                if (on) {
                    printf("bt3: hudtext: frame %d bank %d side %d fighter %d text %d%c", (int)BtlChar_GetFrame(),
                           (int)sPortHudBank, (int)side, (int)HUD_FS, (int)v, 10);
                }
            }
#endif
        }
        if (BtlCtrl_IsFlag6Raised(HUD_FS)) {
            HudCombo_SetMessage(side, 1);
            HudGauge_ShakeKi(side, 8, 2);
        }
        if (BtlCtrl_TestFlag71(HUD_FS)) {
            HudCombo_SetMessage(side, 0);
        }
        if (BtlCtrl_IsFlag5RaisedInFight(HUD_FS)) {
            HudCombo_SetMessage(side, 2);
        }
        if (BtlCtrl_TestFlagE3(HUD_FS)) {
            HudCombo_SetMessage(side, 3);
        }
        if (BtlCtrl_IsFlag9CRaised(HUD_FS)) {
            HudCombo_SetMessage(side, 4);
        }
#ifdef PORT
        if (Hud_PortBankOn() && side != 0) {
            goto portRivalPrompts; /* (the rival panel never takes a prompt: below) */
        }
#endif
        /* Single button prompt (flags 0xE7..0xEC through BtlCtrl_GetChangePrompt, else flag 0xE6). The icon
           number is remapped through tbl (identity within each group of four) and moved by kindOfs[kind]
           groups; the third argument is the icon's group. */
        {
            s32 tbl[16] = { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 };
            s32 kindOfs[4] = { 0, 0, 1, 2 };
            s32 button;
            s32 kind;
            s32 pad;

            if (BtlCtrl_GetChangePrompt(HUD_FS, &button, &kind, &pad)) {
                s32 n = button;

                button = tbl[button];
                button += kindOfs[kind] * 4;
                HudPrompt_SetButton(side, button, n / 4);
#ifdef PORT
            /* PC build, "Clashes: Square counts as a direction": the prompt of a clash is then the game's own
               "press this button again and again" (as when ki has run out) with Square, not the turning stick.
               In an online match only on this player's own side. */
            } else if (Port_ClashSquare() && (!Port_NetActive() || Port_NetMe() == side) &&
                       (BtlCtrl_TestFlagE6Pad1(HUD_FS) || BtlCtrl_TestFlagE6Pad(HUD_FS, &pad))) {
                HudPrompt_SetButton(side, 1, 0); /* icon 1 = Square, style 0 = pressed and released */
#endif
            } else if (BtlCtrl_TestFlagE6Pad1(HUD_FS)) {
                HudPrompt_SetButton(side, 12, 1);
            } else if (BtlCtrl_TestFlagE6Pad(HUD_FS, &pad)) {
                HudPrompt_SetButton(side, 12, pad);
            } else {
                HudPrompt_ClearButton(side);
            }
        }
        /* Technique prompt: a row of icons (buttons[]) with a kind per icon (kinds[]). On pad status 1 it is
           one icon: 5 for kind 3, else the row + 0x47. Otherwise the 1 or 2 button icons are spread to the
           even slots with icon 0x20 (kind 2) between them; icons 0x10..0x13 are moved by 4 * pad status, and
           icons below 0x10 get the kind map[kind]. */
#ifdef PORT
        {   /* (part 96) a teammate asks this fighter for a fusion: the game's command row, with the skill list's own icons
               -- the row's yellow arrow, "+", R3 being pressed -- as the Transformation page shows the row's command; the
               game's "accepted" animation when it answers (btl_char_action.c BtlFuse_PortPrompt). Only in the fighter's
               own panel. */
            extern s32 BtlFuse_PortPrompt(s32 f, s32 *accepted);
            extern s32 FontIcon_PortIndex(const u16 *name);
            static const u16 kArrow[3][2] = {{0x2190, 0}, {0x2191, 0}, {0x2192, 0}};
            static const u16 kPlus[2] = {0xFF0B, 0};
            static const u16 kR3[4] = {0xFF32, 0xFF13, 0x2642, 0};
            s32 accepted, row = BtlFuse_PortPrompt(HUD_FS, &accepted);
            if (accepted && (!Hud_PortBankOn() || side == 0)) {
                HudPrompt_AcceptCommand(side);
                goto portFusionPrompt;
            }
            if (row >= 0 && row < 3 && (!Hud_PortBankOn() || side == 0)) {
                s32 b[3], k[3] = {2, 2, 2};
                b[0] = 0x100 + FontIcon_PortIndex(kArrow[row]);
                b[1] = 0x100 + FontIcon_PortIndex(kPlus);
                b[2] = 0x100 + FontIcon_PortIndex(kR3);
                if (b[0] >= 0x100 && b[1] >= 0x100 && b[2] >= 0x100) {
                    HudPrompt_SetCommand(side, 3, b, k, -1);
                    goto portFusionPrompt;
                }
            }
        }
#endif
        if (BtlCtrl_IsFlag9ERaised(HUD_FS)) {
            HudPrompt_AcceptCommand(side);
        } else {
            s32 buttons[4];
            s32 kinds[4];
            s32 kind;
            s32 idx;
            s32 count;
            s32 pad;

            if (BtlCtrl_GetTechPromptPad1(HUD_FS, buttons, &kind, &idx)) {
                if (kind == 3) {
                    kinds[0] = kind;
                    buttons[0] = 5;
                } else {
                    kinds[0] = kind;
                    buttons[0] = buttons[0] + 0x47;
                }
                if (kind == 1) {
                    idx = -1;
                }
                if (kind == 3) {
                    idx = -1;
                }
                HudPrompt_SetCommand(side, 1, buttons, kinds, idx);
            } else if (BtlCtrl_GetSwitchPrompt(HUD_FS, buttons, &count, &kind, &pad, &idx)) {
                s32 map[4] = { 3, 2, 1, 0 };

                for (i = count - 1; i >= 0; i--) {
                    buttons[i * 2] = buttons[i];
                }
                for (i = 0; i < count * 2 - 1; i++) {
                    if (i & 1) {
                        buttons[i] = 0x20;
                        kinds[i] = 2;
                    } else if ((u32)(buttons[i] - 0x10) < 4) {
                        buttons[i] = buttons[i] + pad * 4;
                        kinds[i] = 2;
                    } else if ((u32)buttons[i] < 0x10) {
                        kinds[i] = map[kind];
                    } else {
                        kinds[i] = 2;
                    }
                }
                HudPrompt_SetCommand(side, count * 2 - 1, buttons, kinds, -1);
            } else if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
                HudPrompt_ClearCommand(side);
            }
        }
#ifdef PORT
    portFusionPrompt:
    portRivalPrompts:
        if (Hud_PortBankOn() && side != 0) {
            /* (playtest 2026-11-09i #2: a button prompt -- mash Circle to recover, a technique's command -- is the
               fighter's own: only in its own panel (side 0 of its quadrant), never in the rival panel of a quadrant
               that targets it) */
            HudPrompt_ClearButton(side);
            if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
                HudPrompt_ClearCommand(side);
            }
        }
#endif
        if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
            if (BtlCtrl_TestFlagE4(HUD_FS)) {
                HudTeam_StartFlipNext(side);
            }
            if (BtlCtrl_TestFlagE5(HUD_FS)) {
                HudTeam_StartFlipPrev(side);
            }
            v = BtlSide_CountAlive(HUD_FS);
            HudTeam_SetReserveCount(side, v - (v > 0));
            HudTeam_SetSwitchGauge(side, BtlSide_GetSwitchGauge(HUD_FS));
            HudTeam_SetTargetHp(side, BtlSide_GetSwitchTargetHp(HUD_FS));
            HudTeam_SetTargetHpMax(side, BtlSide_GetSwitchTargetHpMax(HUD_FS));
            HudTeam_SetTarget(side, BtlSide_GetSwitchTarget(HUD_FS));
            v = BtlCtrl_IsSwitching(HUD_FS);
            HudGauge_SetSwitching(side, v);
            HudTeam_SetSwitching(side, v);
        }
    }
#ifdef PORT
        if (sPortHudBank) {
            Hud_PortBankSwap(sPortHudBank);
        }
    }
    sPortHudBank = 0;
#endif
    if (BtlCtrl_TestProgressFrameBit()) {
        HudNotice_Show(8);
    }
}

/* Round reset: resets the parts and hides them all. */
void Hud_Reset(void) {
    HudGauge_Reset();
    HudTeam_Reset();
    HudCombo_Reset();
    HudNotice_Reset();
    HudTimer_Reset();
    HudPrompt_Reset();
    Hud_ShowAll(0);
#ifdef PORT
    if (Hud_PortBankOn()) { /* (the other banks too) */
        s32 b;
        for (b = 1; b < HUD_PORT_BANKS; b++) {
        if (sPortHudB[b][0] == NULL) {
            continue;
        }
        Hud_PortBankSwap(b);
        HudGauge_Reset();
        HudTeam_Reset();
        HudCombo_Reset();
        HudPrompt_Reset();
        Hud_PortBankSwap(b);
        }
    }
#endif
}

/* Moves the gauges, team panel, timer, prompts and combo counter off the screen over `seconds`. */
void Hud_SlideOut(f32 seconds) {
    HudGauge_SlideOut(seconds);
    HudTeam_SlideOut(seconds);
    HudTimer_SlideOut(seconds);
    HudPrompt_SlideOut(seconds);
    HudCombo_SlideOut(seconds);
#ifdef PORT
    if (Hud_PortBankOn()) { /* (the other banks too) */
        s32 b;
        for (b = 1; b < HUD_PORT_BANKS; b++) {
        if (sPortHudB[b][0] == NULL) {
            continue;
        }
        Hud_PortBankSwap(b);
        HudGauge_SlideOut(seconds);
        HudTeam_SlideOut(seconds);
        HudPrompt_SlideOut(seconds);
        HudCombo_SlideOut(seconds);
        Hud_PortBankSwap(b);
        }
    }
#endif
}

/* Brings them back over `seconds`. */
void Hud_SlideIn(f32 seconds) {
    HudGauge_SlideIn(seconds);
    HudTeam_SlideIn(seconds);
    HudTimer_SlideIn(seconds);
    HudPrompt_SlideIn(seconds);
    HudCombo_SlideIn(seconds);
#ifdef PORT
    if (Hud_PortBankOn()) { /* (the other banks too) */
        s32 b;
        for (b = 1; b < HUD_PORT_BANKS; b++) {
        if (sPortHudB[b][0] == NULL) {
            continue;
        }
        Hud_PortBankSwap(b);
        HudGauge_SlideIn(seconds);
        HudTeam_SlideIn(seconds);
        HudPrompt_SlideIn(seconds);
        HudCombo_SlideIn(seconds);
        Hud_PortBankSwap(b);
        }
    }
#endif
}

#ifdef PORT
/* The quadrant HUD (see gPortHudQuadPass above): scale of the whole HUD in a quadrant. 0.5 fits the full HUD
   exactly into a quarter (confirmed by the owner in a live-tuning playtest, no extra shift). */
#define HUD_QUAD_SCALE 0.5f

extern int Bt3TagTeam_Enabled(void);
extern int Bt3TagTeam_FighterCount(void);
extern s32 BtlScene_IsSingleView(void);
extern void Vu0Cur_LoadMtx(HudMtx m);

/* Quadrant HUD: Tag Team on with its 4 views in quadrants, and not a cinematic (those show one full-screen view,
   and with it the ordinary HUD). */
static s32 Hud_PortQuadOn(void) {
    return Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen() &&
           !BtlScene_IsSingleView();
}

/* Which side of the parts' state a panel shows: 0 / 1. In the bottom quadrants the second bank is in place, whose
   sides 0 / 1 are fighters 2 / 3 (Hud_PortBankSwap). */
static s32 Hud_PortFighterDataSide(s32 fighter) {
    return fighter & 1;
}

/* (match setup, 2 vs 1 / 1 vs 2: the one fighter of a side of one has a full-height half, bt3_tagteam.c
   Bt3TagTeam_ViewIsHalf. Its HUD is the quadrant HUD, the same size (the half is a quadrant's width), with the parts at
   the top of the screen (gauges, team panel, timer, combo) in the half's upper quarter and the button prompts, made for
   the screen's bottom, in its lower quarter: nothing stretched, nothing in the middle of the picture, nothing over the
   other half. sPortHudLow: the part being drawn belongs to the bottom of the screen.) */
extern int Bt3TagTeam_ViewIsHalf(int v), Bt3TagTeam_ViewShown(int v), Bt3TagTeam_ViewIsFull(int v), Bt3TagTeam_ViewCol(int v);
static s32 sPortHudLow;
static s32 sPortHudTicked; /* (part 67 C, Hud_PortTickRest) */

/* Starts drawing into quadrant q (0 top left, 1 top right, 2 bottom left, 3 bottom right). */
static s32 sPortHudPlace = -1; /* (part 74: the view whose place a bank is drawn in, when not its own) */
static void Hud_PortQuadBegin(s32 q) {
    HudMtx m;
    f32 s = HUD_QUAD_SCALE;
    s32 low;

    if (sPortHudPlace >= 0) {
        q = sPortHudPlace;
    }
    low = Bt3TagTeam_ViewIsHalf(q) ? sPortHudLow : (q & 2) != 0;

    /* about the quadrant's centre (128 / 384, 112 / 336): at 0.5 the frame's (0, 0) .. (512, 448) is the quarter */
    gPortHudQuadS = s;
    gPortHudQuadOx = (Bt3TagTeam_ViewCol(q) == 1 ? 384.0f : 128.0f) - 256.0f * s;
    gPortHudQuadOy = (low ? 336.0f : 112.0f) - 224.0f * s;
    if (Bt3TagTeam_ViewIsFull(q)) { /* (match setup: the only view shown, the whole screen: the ordinary HUD's size) */
        s = 1.0f;
        gPortHudQuadS = s;
        gPortHudQuadOx = 0.0f;
        gPortHudQuadOy = 0.0f;
    }
    gPortHudQuadPass = 1;
    Mtx_StoreIdentity(m);
    m[0][0] = s;
    m[1][1] = s;
    m[3][0] = gPortHudQuadOx;
    m[3][1] = gPortHudQuadOy;
    Vu0Cur_ResetStack();
    Vu0Cur_LoadMtx(m);
    Hud_PortMarker2D(sPortHud2D); /* the part's placement, about this quadrant */
}

static void Hud_PortQuadEnd(void) {
    gPortHudQuadPass = 0;
    Vu0Cur_ResetStack();
    Vu0Cur_LoadIdentity();
}

/* (part 114, the user: the revive prompt with the game's own controller icons, small, at the bottom centre of the view)
   L2 + Down + Circle drawn with the game's font and its icon tags (the skill list's own button pictures, as the fusion
   prompt's command row, part 96), ending just left of the view's centre; the word "REVIVE" is the overlay's, in the
   Battle font, just right of it (gs/ui.cpp). Drawn in the quadrant HUD pass only: never while one view fills the
   screen (a cinematic, a dance, a transformation), as the HUD itself. BT3_TRACE_REVIVE prints the icons found once. */
/* (part 114, the user: the notice "breathes": its opacity goes smoothly from invisible to visible and back, a 1.75 s
   cycle (52 fight frames), a smoothed triangle wave. Presentation only (it reads the frame count, writes nothing); the
   overlay's word uses the same (gs/ui.cpp, through Hud_PortReviveBreath). */
static f32 sPortBreathDrawn; /* (the value the last drawn prompt used: the overlay's word follows it, not its own clock) */
float Hud_PortReviveBreath(void) {
    return sPortBreathDrawn;
}
static f32 Hud_PortBreathNow(void) {
    extern s32 BtlChar_GetFrame(void);
    f32 t = (f32)(BtlChar_GetFrame() % 52) / 52.0f;
    f32 tri = t < 0.5f ? 2.0f * t : 2.0f - 2.0f * t;
    return tri * tri * (3.0f - 2.0f * tri);
}

#define HUD_PORT_ASSIST_W 50.0f /* (part 279) the L3 + R3 row's width at scale 1, frame units */
static void Hud_PortRevivePrompt(s32 q) {
    extern const char *Bt3TagTeam_RevivePromptView(int v, int *warn);
    extern s32 FontIcon_PortIndex(const u16 *name);
    extern s32 Font_GetCmdCount(void);
    extern void Font_Flush(s32 first);
    extern void Font_PushStyle(void);
    extern void Font_PopStyle(void);
    extern void Font_SetFlags(s32 flags);
    extern void Font_SetScale(f32 scale);
    extern void Font_SetAlign(s32 align);
    extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
    extern void Font_SetShadowMode(s32 mode);
    extern void Font_SetShadowColorRGBA(s32 r, s32 g, s32 b, s32 a);
    extern void Font_PrintAt(s32 x, s32 y, u16 *str);
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    /* "<PAD=L2><PAD=+><PAD=down><PAD=+><PAD=circle>": the skill list's tag names (fullwidth letters, the arrow, the
       white circle) */
    static u16 sStr[] = {'<', 'P', 'A', 'D', '=', 0xFF2C, 0xFF12, '>', '<', 'P', 'A', 'D', '=', 0xFF0B, '>',
                         '<', 'P', 'A', 'D', '=', 0x2193, '>', '<', 'P', 'A', 'D', '=', 0xFF0B, '>',
                         '<', 'P', 'A', 'D', '=', 0x25CB, '>', 0};
    /* (part 279, the user: "cambiemos el aviso de asistir en choque al companero con los iconos del juego, abajo de la
       pantalla, y con el + de los iconos del juego") the clash assist prompt the same way: "<PAD=L3><PAD=+><PAD=R3>", the
       game's own L3 / R3 pictures with its "+" between them; the word ASSIST is the overlay's, right of them (gs/ui.cpp) */
    static u16 sAssist[] = {'<', 'P', 'A', 'D', '=', 0xFF2C, 0xFF13, '>', '<', 'P', 'A', 'D', '=', 0xFF0B, '>',
                            '<', 'P', 'A', 'D', '=', 0xFF32, 0xFF13, '>', 0};
    extern int Bt3TagTeam_AssistPromptView(int v);
    static s32 said;
    int warn = 0;
    const char *t = Bt3TagTeam_RevivePromptView(q, &warn);
    s32 font, x, y, assist = 0;
    if (t == NULL && Bt3TagTeam_AssistPromptView(q)) { /* (part 279: the overlay shows the assist prompt only without a revive text) */
        assist = 1;
    } else if (t == NULL || warn || t[0] != 'L' || t[1] != '2') { /* (the revive prompt only: "L2 + DOWN + CIRCLE  REVIVE") */
        return;
    }
    if (!said && getenv("BT3_TRACE_REVIVE") != NULL) {
        static const u16 kL2[3] = {0xFF2C, 0xFF12, 0}, kPlus[2] = {0xFF0B, 0}, kDown[2] = {0x2193, 0}, kCircle[2] = {0x25CB, 0};
        said = 1;
        static const u16 kL3[3] = {0xFF2C, 0xFF13, 0}, kR3[3] = {0xFF32, 0xFF13, 0};
        printf("bt3: revive: prompt icons L2 %d, + %d, down %d, circle %d; assist L3 %d, R3 %d (-1: not found)%c", (int)FontIcon_PortIndex(kL2),
               (int)FontIcon_PortIndex(kPlus), (int)FontIcon_PortIndex(kDown), (int)FontIcon_PortIndex(kCircle),
               (int)FontIcon_PortIndex(kL3), (int)FontIcon_PortIndex(kR3), 10);
    }
    /* (the frame's 512 x 448, moved and scaled into the quadrant as the other parts: the bottom centre, a small margin) */
    /* (measured on a capture: at scale 0.5 the five icons are about 90 units of the 512 wide frame; the font measures
       the tags as text, so the row is placed from its left end, not right-aligned) */
    /* (measured on captures in 4 quadrants and in one view: the row lands 99 x the view's scale frame units right of the
       x given, and is 83 x the scale wide: so it ends 8 units (x the scale) left of the view's centre) */
    /* (part 279: the assist row, three pictures, ends at the same place: measured, see SELECT / ONLINE docs) */
    x = (s32)(gPortHudQuadOx + gPortHudQuadS * (256.0f - 8.0f - (assist ? HUD_PORT_ASSIST_W : 83.0f) - 99.0f));
    y = (s32)(gPortHudQuadOy + gPortHudQuadS * 404.0f);
    sPortBreathDrawn = Hud_PortBreathNow();
    font = Font_GetCmdCount();
    Font_PushStyle();
    Font_SetFlags(1);
    Font_SetScale(0.2f * gPortHudQuadS); /* (part 114, the user: much smaller: a discreet notice) */
    Font_SetAlign(0);
    Font_SetColorRGBA(0x80, 0x80, 0x80, (s32)(128.0f * Hud_PortReviveBreath()));
    {   /* (the icons are drawn with the second colour) */
        extern void Font_SetColor2RGBA(s32 r, s32 g, s32 b, s32 a);
        Font_SetColor2RGBA(0x80, 0x80, 0x80, (s32)(128.0f * Hud_PortReviveBreath()));
    }
    Font_SetShadowMode(0);
    Font_PrintAt(x, y, assist ? sAssist : sStr);
    Font_PopStyle();
    {   /* (the icons at 45 % of their size: a discreet notice, about 13 % of the view's width) */
        extern f32 gFontIconPortScale;
        gFontIconPortScale = 0.9f * gPortHudQuadS;
        Font_Flush(font);
        gFontIconPortScale = 1.0f;
    }
}

/* The parts of Hud_Draw's ordinary path, each quadrant getting the whole HUD. A part's tree is shared by the two
   sides, so each side is updated once a frame, as ever (its animations, and the combo digits' rand() calls, run at
   the game's pace), and then drawn in the four quadrants before the other side is selected. The notice part
   (announcements) stays full screen, once. */
/* (Phase 1, sub-step 6b: in two passes, the top quadrants with the first bank of the parts' state, fighters 0 / 1, then
   the bottom ones with the second, fighters 2 / 3: Hud_PortBankSwap. The timer and the notice are shared.) */
static void Hud_PortDrawQuadsBank(s32 q0) {
    s32 s;
    s32 q;
    s32 q1 = q0 + (Hud_PortBankOn() ? 1 : 4);

    if (Battle_GetMode() != 1 && (gHud->flags & HUD_SHOW_GAUGES)) {
        for (s = 0; s < 2; s++) {
            HudTeam_SelectSide(Hud_PortFighterDataSide(s));
            HudNode_Update(gHud->team);
            for (q = q0; q < q1 && Hud_PortTeamPanelShown(); q++) { /* (part 79) */
                Hud_PortQuadBegin(q);
                HudNode_Draw(gHud->team, 0);
            }
            Hud_PortQuadEnd();
        }
    }
    if (gHud->flags & HUD_SHOW_GAUGES) {
        sPortHudTicked |= 1 << q0; /* (this bank's gauges are updated here this frame) */
        for (s = 0; s < 2; s++) {
            HudGfx_ClearAlpha();
            HudGauge_SelectSide(Hud_PortFighterDataSide(s));
            HudNode_Update(gHud->gauge);
            for (q = q0; q < q1; q++) {
                HudGfx_ClearAlpha();
                Hud_PortQuadBegin(q);
                HudNode_Draw(gHud->gauge, 0);
            }
            Hud_PortQuadEnd();
        }
    }
    if (gHud->flags & HUD_SHOW_TIMER) {
        if (q0 == 0 || sPortHudPlace == 0) { /* (part 74: the spectator draws one bank, maybe not bank 0, in view 0's
                                                place; part 145: an owner table's bank in view 1 / 3's place is not the
                                                first drawn -- bank 0 updated it this frame) */
            HudNode_Update(gHud->timer); /* (once a frame: its state is not banked) */
        }
        for (q = q0; q < q1; q++) {
            Hud_PortQuadBegin(q);
            HudNode_Draw(gHud->timer, 0);
        }
        Hud_PortQuadEnd();
    }
    if (gHud->flags & HUD_SHOW_PROMPT) {
        for (s = 0; s < 2; s++) {
            HudPrompt_SelectSide(Hud_PortFighterDataSide(s));
            HudNode_Update(gHud->prompt);
            sPortHudLow = 1; /* (the prompts: the bottom of the screen) */
            for (q = q0; q < q1; q++) {
                Hud_PortQuadBegin(q);
                HudNode_Draw(gHud->prompt, 0);
            }
            sPortHudLow = 0;
            Hud_PortQuadEnd();
        }
    }
    if (gHud->flags & HUD_SHOW_COMBO) {
        for (s = 0; s < 2; s++) {
            HudCombo_SelectSide(Hud_PortFighterDataSide(s));
            HudNode_Update(gHud->combo);
            for (q = q0; q < q1; q++) {
                Hud_PortQuadBegin(q);
                HudNode_Draw(gHud->combo, 0);
            }
            Hud_PortQuadEnd();
        }
    }
    /* the texts (prompt names, technique names) of both sides, in each quadrant */
    for (q = q0; q < q1; q++) {
        if (Bt3TagTeam_ViewIsHalf(sPortHudPlace >= 0 ? sPortHudPlace : q)) { /* (a half: the prompts' names low, the combo's text high; part 133: the place drawn in -- bank 4 / 5 has no view) */
            if (gHud->flags & HUD_SHOW_PROMPT) {
                sPortHudLow = 1;
                Hud_PortQuadBegin(q);
                HudPrompt_DrawNames();
                sPortHudLow = 0;
            }
            Hud_PortQuadBegin(q);
            if (gHud->flags & HUD_SHOW_COMBO) {
                HudCombo_DrawText();
            }
            continue;
        }
        Hud_PortQuadBegin(q);
        if (gHud->flags & HUD_SHOW_PROMPT) {
            HudPrompt_DrawNames();
        }
        if (gHud->flags & HUD_SHOW_COMBO) {
            HudCombo_DrawText();
        }
    }
    if (gHud->flags & HUD_SHOW_GAUGES) { /* (part 114) */
        for (q = q0; q < q1; q++) {
            sPortHudLow = 1;
            Hud_PortQuadBegin(q);
            Hud_PortRevivePrompt(sPortHudPlace >= 0 ? sPortHudPlace : q);
            sPortHudLow = 0;
        }
    }
    Hud_PortQuadEnd();
}

/* (part 126, MINI_HUD_PROPOSAL.md, the user's design B) THE PARTNER MINI HUD. With one view filling the screen the HUD
   shows the view's fighter (left) and its target (right): the teammate is not seen. Its own panel -- bank b's left side,
   the game's gauge part of fighter b, face, health, ki, blast stock and stat icons, kept up to date every frame whether
   drawn or not (Hud_PortTickRest) -- is drawn a second time, small, under the player's own panel: the game's look, the
   same pictures, nothing of the game's state written (the panel's state is the bank's own, updated as ever; this only
   draws it once more). One panel per teammate, stacked (3 vs 3 later: two), each of a fighter of the view's team present
   in the fight. Shown only:
     - for a single view (one view filling the screen: Bt3TagTeam_ViewIsFull), not in split screen / quadrants (the
       teammate has its own view there);
     - in a team fight with a teammate (not 1 vs 1, not the free-for-all, not the lone fighter of a 1 vs 2);
     - with the HUD's gauges shown, never while one view takes the screen for a cinematic, a dance or a transformation
       (Hud_PortQuadOn: the HUD's own rule), nor under the pause menu.
   A knocked-out teammate: its panel as the game draws it (health 0, its knocked-out look); no text of any kind on the
   mini HUD (part 126b, the user). A teammate merged into a fusion: no panel.
   Settings (TAG TEAM OPTIONS "Partner mini HUD" = partner_hud 1 / 0; the look, plat settings file / environment):
   partner_hud_scale (percent of the HUD's size, 45; BT3_PHUD_SCALE), partner_hud_x / partner_hud_y (where its top left
   is, in the 512 x 448 frame's units: 0 / 70 (part 126b: a gap under the player's panel); BT3_PHUD_X / BT3_PHUD_Y), partner_hud_alpha (percent, 100;
   BT3_PHUD_ALPHA). L1 + Up shows / hides it during the fight (part 126b, the user's choice; BtlInput_PortPhudCombo: a
   player's own pad; part 126's SELECT is the camera's again), kept for the rest of the fight; the next fight starts again from the setting. Presentation only. BT3_TRACE_PHUD: what it shows. */
static s32 sPortPhudOn = 1;        /* shown (the setting, then L1 + Up) */
static s32 sPortPhudFrame = -1;    /* the last picture whose L1 + Up was looked at (gGsFrame) */
static s32 sPortPhudOwner = -1;    /* the fighter whose teammates are shown this frame, -1 none */
static s32 sPortPhudScale = 45, sPortPhudX = 0, sPortPhudY = 70, sPortPhudAlpha = 100, sPortPhudTrace;
static s32 sPortPhudSaid = -2;     /* (BT3_TRACE_PHUD: the last owner said) */
static s32 sPortPhudSaidTo[6];     /* (part 143, BT3_TRACE_PHUD: the teammates said per owner, bits) */
static s32 sPortPhudSplit;         /* (part 143) sPortPhudOwner is a mask of split-screen views, not a fighter */
static s32 sPortPhudSplitOff = -1; /* (part 143, BT3_PHUD_SPLIT=0: no mini HUD in split screen, the old rule) */
static s32 sPortPhudOnView[4] = {1, 1, 1, 1}; /* (part 144) split screen: each view's own L1 + Up switch (HUD drawing only) */

static s32 Hud_PortPhudNum(const char *key, const char *env, s32 def, s32 lo, s32 hi) {
    extern int Port_Setting(const char *name, int def);
    extern char *getenv(const char *);
    extern int atoi(const char *);
    s32 v = getenv(env) != NULL ? atoi(getenv(env)) : Port_Setting(key, def);
    return v < lo ? lo : v > hi ? hi : v;
}

/* Hud_Init: a new fight starts from the settings. */
static void Hud_PortPhudInit(void) {
    extern char *getenv(const char *);
    sPortPhudOn = Hud_PortPhudNum("partner_hud", "BT3_PARTNER_HUD", 1, 0, 1);
    sPortPhudScale = Hud_PortPhudNum("partner_hud_scale", "BT3_PHUD_SCALE", 45, 20, 100);
    sPortPhudX = Hud_PortPhudNum("partner_hud_x", "BT3_PHUD_X", 0, -256, 512);
    sPortPhudY = Hud_PortPhudNum("partner_hud_y", "BT3_PHUD_Y", 70, -224, 448);
    sPortPhudAlpha = Hud_PortPhudNum("partner_hud_alpha", "BT3_PHUD_ALPHA", 100, 10, 100);
    sPortPhudTrace = getenv("BT3_TRACE_PHUD") != NULL;
    sPortPhudFrame = -1;
    sPortPhudOwner = -1;
    sPortPhudSaid = -2;
    {
        s32 i;
        for (i = 0; i < 6; i++) {
            sPortPhudSaidTo[i] = 0;
        }
        for (i = 0; i < 4; i++) {
            sPortPhudOnView[i] = sPortPhudOn; /* (part 144: every view starts from the setting, as the shared switch) */
        }
    }
    sPortPhudSplit = 0;
}

/* (part 145) the view owner table (bt3_tagteam.c): view v's owner fighter, the view fighter f owns (-1 none). 1 when
   fighter f has a view of its own on the screen (b < 4 && shown, without the owner table). */
extern int Bt3TagTeam_ViewOwner(int v), Bt3TagTeam_FighterView(int f);
static s32 Hud_PortHasOwnView(s32 f) {
    s32 v = Bt3TagTeam_FighterView(f);
    return v >= 0 && Bt3TagTeam_ViewShown(v);
}

/* Once a drawn frame (Hud_Draw): L1 + Up, then whose teammates the single view shows (-1: no mini HUD now). */
static s32 Hud_PortPhudOwner(void) {
    extern int Bt3TagTeam_PortFollowed(void);
    extern int Bt3TagTeam_HasTeammate(int f);
    extern s32 BtlInput_PortPhudCombo(void);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    extern unsigned gGsFrame;
    s32 v, full = -1, frame = BtlChar_GetFrame();

    sPortPhudSplit = 0;
    if (!Hud_PortBankOn()) {
        return -1;
    }
    if ((s32)gGsFrame != sPortPhudFrame) { /* (once a picture shown: the pictures' count is never rewound, so a frame run
                                             again after a rewind does not toggle again; it goes on under the fight's
                                             freezes too, where the fight frame stands still and a press was missed) */
        s32 hit;
        sPortPhudFrame = (s32)gGsFrame;
        hit = BtlInput_PortPhudCombo();
        if (hit) {
            /* (part 144, the user) in split screen each player's L1 + Up toggles only its own view's mini HUD
               (sPortPhudOnView); the single view keeps the one switch sPortPhudOn */
            s32 f, global = 0;
            for (f = 0; f < 4; f++) {
                s32 fv = Bt3TagTeam_FighterView(f); /* (part 145: the view fighter f owns; f without the owner table) */
                if (!(hit & (1 << f))) {
                    continue;
                }
                if (fv >= 0 && Bt3TagTeam_ViewShown(fv) && !Bt3TagTeam_ViewIsFull(fv)) {
                    sPortPhudOnView[fv] = !sPortPhudOnView[fv];
                    if (sPortPhudTrace) {
                        printf("bt3: partner hud: L1 + Up: view %d %s, fight frame %d%c", (int)fv, sPortPhudOnView[fv] ? "shown" : "hidden",
                               (int)frame, 10);
                    }
                } else {
                    global = 1;
                }
            }
            if (global) {
                sPortPhudOn = !sPortPhudOn;
                if (sPortPhudTrace) {
                    printf("bt3: partner hud: L1 + Up: %s, fight frame %d%c", sPortPhudOn ? "shown" : "hidden", (int)frame, 10);
                }
            }
        }
    }
    if (Battle_GetMode() == 7 || BtlGame_IsReplay() || !Hud_PortQuadOn() || !(gHud->flags & HUD_SHOW_GAUGES) ||
        (Battle_GetWork()->flags & (BATTLE_FLAG_PAUSE | BATTLE_FLAG_PAUSE_MENU))) {
        return -1;
    }
    for (v = 0; v < 4; v++) { /* (the views: 4) */
        if (Bt3TagTeam_ViewShown(v)) {
            if (!Bt3TagTeam_ViewIsFull(v) || full >= 0) {
                full = -2; /* (split screen: every view is a part of the screen) */
                break;
            }
            full = v;
        }
    }
    if (full == -2) {
        /* (part 143, the user: split screen with a team of 2 humans + 1 CPU) each shown view (a human's) owns a mini
           HUD of its CPU teammates: the teammates without a view of their own (Hud_PortPhudSlot); a human teammate is
           in its own view, never in a mini panel. The owners are kept as a mask of views (= their fighters, 0..3),
           sPortPhudSplit = 1. BT3_PHUD_SPLIT=0 (testing): the old rule, no mini HUD in split screen. */
        s32 mask = 0;
        if (sPortPhudSplitOff < 0) {
            extern char *getenv(const char *);
            sPortPhudSplitOff = getenv("BT3_PHUD_SPLIT") != NULL && getenv("BT3_PHUD_SPLIT")[0] == '0';
        }
        if (sPortPhudSplitOff) {
            return -1;
        }
        for (v = 0; v < 4; v++) {
            if (Bt3TagTeam_ViewShown(v) && v < HUD_PORT_BANKS && sPortPhudOnView[v] && Bt3TagTeam_HasTeammate(Bt3TagTeam_ViewOwner(v)) /* (part 145: its owner) */) {
                mask |= 1 << v;
            }
        }
        sPortPhudSplit = mask != 0;
        return mask != 0 ? mask : -1;
    }
    if (full < 0 || !sPortPhudOn) {
        return -1;
    }
    v = Bt3TagTeam_PortFollowed();
    v = v >= 0 && v < HUD_PORT_BANKS && full == 0 ? v : full; /* (the COM spectator: the followed fighter's, as its HUD) */
    return Bt3TagTeam_HasTeammate(v) ? v : -1;
}

/* Bank b's place in the stack of owner o's teammates (0 first), -1 when it is not shown. In split screen (part 143) only
   the teammates without a view of their own are stacked (a view shown = a human's, with its own HUD). */
static s32 Hud_PortPhudSlotOf(s32 o, s32 b) {
    extern int Bt3TagTeam_Absent(int f);
    extern int Bt3TagTeam_Team(int f); /* (part 160) */
    extern s32 BtlFuse_PortMerged(s32 f);
    s32 g, k = 0;

    if (o < 0 || b == o || Bt3TagTeam_Team(b) != Bt3TagTeam_Team(o) /* (part 160) */ || Bt3TagTeam_Absent(b) || BtlFuse_PortMerged(b) || BtlFuse_PortMerged(o) ||
        (sPortPhudSplit && Hud_PortHasOwnView(b))) {
        return -1;
    }
    for (g = 0; g < b; g++) { /* (part 160: o's team, team table) */
        if (Bt3TagTeam_Team(g) != Bt3TagTeam_Team(o)) {
            continue;
        }
        if (g != o && !Bt3TagTeam_Absent(g) && !BtlFuse_PortMerged(g) && !(sPortPhudSplit && Hud_PortHasOwnView(g))) {
            k++;
        }
    }
    return k;
}

static void Hud_PortPhudDrawFor(s32 b, s32 o, s32 view);

/* Draws bank b's own panel (its gauge part, side 0: in place, just updated) small, at its place in the stack: in the single
   view, or (part 143, split screen) in the view of every owner whose CPU teammate b is. */
static void Hud_PortPhudDraw(s32 b) {
    s32 v;

    if (sPortPhudOwner < 0) {
        return;
    }
    if (!sPortPhudSplit) {
        Hud_PortPhudDrawFor(b, sPortPhudOwner, -1);
        return;
    }
    for (v = 0; v < 4; v++) {
        if (sPortPhudOwner & (1 << v)) {
            Hud_PortPhudDrawFor(b, Bt3TagTeam_ViewOwner(v), v); /* (part 145: the owner fighter of view v) */
        }
    }
}

/* Owner o's mini panel of bank b; view >= 0: placed in that view's part of the screen (its quadrant HUD's place and size,
   Hud_PortQuadBegin), -1: the single view (the whole frame). */
static void Hud_PortPhudDrawFor(s32 b, s32 o, s32 view) {
    extern s32 gPortHudAlpha;
    extern int printf(const char *, ...);
    HudMtx m;
    s32 k = Hud_PortPhudSlotOf(o, b);
    s32 sPortPhudOwner = o; /* (the traces below say this owner) */
    f32 s = (f32)sPortPhudScale / 100.0f;
    f32 vs = 1.0f, vx = 0.0f, vy = 0.0f;

    if (k < 0) {
        return;
    }
    if (view >= 0) { /* (the view's HUD: HUD_QUAD_SCALE about its quadrant / the upper quarter of its half) */
        s32 low = Bt3TagTeam_ViewIsHalf(view) ? 0 : (view & 2) != 0;
        vs = HUD_QUAD_SCALE;
        vx = (Bt3TagTeam_ViewCol(view) == 1 ? 384.0f : 128.0f) - 256.0f * vs;
        vy = (low ? 336.0f : 112.0f) - 224.0f * vs;
    }
    if (sPortPhudTrace) { /* (part 136) the max-power aura drawn on this mini panel, on each change */
        extern s32 HudGauge_PortAura(s32 side);
        extern int BtlSide_IsPoweredUp(int side);
        extern s32 BtlChar_GetFrame(void);
        static s32 lastAura[HUD_PORT_BANK_MAX] = {-1, -1, -1, -1, -1, -1};
        s32 au = HudGauge_PortAura(0);
        if ((au > 0) != (lastAura[b] > 0) && b < HUD_PORT_BANK_MAX) {
            printf("bt3: partner hud: mini panel of fighter %d: max-power aura %d (fighter %d at max power: %d; owner %d at max power: %d), fight frame %d%c",
                   (int)b, (int)au, (int)b, BtlSide_IsPoweredUp(b), (int)sPortPhudOwner, BtlSide_IsPoweredUp(sPortPhudOwner),
                   (int)BtlChar_GetFrame(), 10);
        }
        lastAura[b] = au;
    }
    if (sPortPhudTrace && o < 6 && (sPortPhudSaidTo[o] >> b & 1) == 0) { /* (part 143: once per owner / teammate pair) */
        sPortPhudSaidTo[o] |= 1 << b;
        printf("bt3: partner hud: view of fighter %d shows teammate %d (panel %d), scale %d%%, at %d %d, opacity %d%%%s%c",
               (int)sPortPhudOwner, (int)b, (int)k, (int)sPortPhudScale, (int)sPortPhudX, (int)sPortPhudY, (int)sPortPhudAlpha,
               view >= 0 ? (Bt3TagTeam_ViewIsHalf(view) ? ", split screen (half)" : ", split screen (quadrant)") : "", 10);
    }
    sPortHudDrawBank = b; /* (the parts' values read while drawing: fighter b's, Hud_PortSideFighter) */
    Hud_ClearTexMarks(); /* (fighter b's face goes to the GS again: Hud_PortDrawQuads) */
    s *= vs;
    gPortHudQuadS = s;
    gPortHudQuadOx = vx + (f32)sPortPhudX * vs;
    gPortHudQuadOy = vy + (f32)sPortPhudY * vs + (f32)k * 92.0f * s; /* (a panel's height, 92 frame units at full size) */
    gPortHudQuadPass = 1;
    Mtx_StoreIdentity(m);
    m[0][0] = s;
    m[1][1] = s;
    m[3][0] = gPortHudQuadOx;
    m[3][1] = gPortHudQuadOy;
    Vu0Cur_ResetStack();
    Vu0Cur_LoadMtx(m);
    Hud_PortMarker2D(PORT_2D_LEFT);
    gPortHudAlpha = sPortPhudAlpha * 128 / 100;
    HudGfx_ClearAlpha();
    Bt3HudInfo_SetMini(1); /* (part 238: its teammate's name, small) */
    HudNode_Draw(gHud->gauge, 0);
    Bt3HudInfo_SetMini(0);
    gPortHudAlpha = 128;
    Hud_PortQuadEnd();
    sPortHudDrawBank = 0;
    Hud_ClearTexMarks();
}

/* (playtest 2026-11-11, part 67 C: a bank whose HUD was not drawn for a while -- a hidden CPU's, or every bank but the
   full-screen one during a cinematic -- had its gauges' animation stopped while their health went on changing: when it
   was shown again, the life bar played the red damage trail for all of it at once. Every bank's gauges now run every
   frame, drawn or not. sPortHudTicked: banks whose gauges this frame's drawing already updated.) */
static s32 sPortNoPhudFix = -1; /* (part 136, BT3_NO_PHUDFIX) */
static void Hud_PortTickRest(void) {
    s32 b, s;

    if (!Hud_PortBankOn() || Battle_GetMode() == 7 || BtlGame_IsReplay() || !(gHud->flags & HUD_SHOW_GAUGES)) {
        return;
    }
    for (b = 0; b < HUD_PORT_BANKS; b++) {
        if (sPortHudTicked & (1 << b)) {
            continue;
        }
        Hud_PortBankSwap(b);
        for (s = 0; s < 2; s++) {
            extern void HudCombo_PortTickText(s32 side);
            /* (part 136, playtest: the partner mini HUD showed the max-power aura of fighter 0 on teammates that were not at
               max power) the parts read a side's fighter while they update (the powered-up aura, the low-health blink, the
               blast stock's maximum, the technique names: Hud_PortSideFighter), by sPortHudDrawBank: this bank's, not bank
               0's (it was left at 0 here, so every bank ticked here took fighter 0's / 1's values) */
            {   /* BT3_NO_PHUDFIX=1 (testing): the old behaviour, to compare */
                extern char *getenv(const char *);
                if (sPortNoPhudFix < 0) {
                    sPortNoPhudFix = getenv("BT3_NO_PHUDFIX") != NULL;
                }
                sPortHudDrawBank = sPortNoPhudFix ? 0 : b;
            }
            HudGauge_SelectSide(Hud_PortFighterDataSide(s));
            HudNode_Update(gHud->gauge);
            if (s == 0) {
                Hud_PortPhudDraw(b); /* (part 126: a teammate's own panel, small, in a single view; else nothing) */
                sPortHudDrawBank = sPortNoPhudFix ? 0 : b; /* (Hud_PortPhudDraw leaves it at 0) */
            }
            HudCombo_PortTickText(s); /* (part 73: its technique names run out too, hud_c_b.c) */
            if (Battle_GetMode() != 1) { /* (part 74: the team panel too: no catch-up when the spectator shows it) */
                HudTeam_SelectSide(Hud_PortFighterDataSide(s));
                HudNode_Update(gHud->team);
            }
        }
        sPortHudDrawBank = 0;
        Hud_PortBankSwap(b);
    }
}

/* (part espect12b) A spectator of a session of 4 running ahead without picture (src/battle/battle.c: the frame's drawing is
   skipped): every bank's gauges and team panel are updated as when they are not shown (Hud_PortTickRest), and the timer, so
   that the bars are where the fight is when the picture comes back (no damage trail for all of it at once). Nothing drawn. */
void Hud_PortAheadTick(void) {
    s32 b, s;
    if (gHud == NULL) {
        return;
    }
    sPortHudTicked = 0;
    Hud_PortTickRest();
    if (gHud->flags & HUD_SHOW_TIMER) {
        HudNode_Update(gHud->timer);
    }
    /* the parts that show something for a while (combo counters, button prompts) of each bank, and the announcements and
       captions: run out too, else the picture came back with an old "Fight!" and an old combo count */
    for (b = 0; b < (Hud_PortBankOn() ? HUD_PORT_BANKS : 1); b++) {
        if (Hud_PortBankOn()) {
            Hud_PortBankSwap(b);
            sPortHudDrawBank = b;
        }
        for (s = 0; s < 2; s++) {
            if (gHud->flags & HUD_SHOW_COMBO) {
                HudCombo_SelectSide(Hud_PortFighterDataSide(s));
                HudNode_Update(gHud->combo);
            }
            if (gHud->flags & HUD_SHOW_PROMPT) {
                HudPrompt_SelectSide(Hud_PortFighterDataSide(s));
                HudNode_Update(gHud->prompt);
            }
        }
        if (Hud_PortBankOn()) {
            sPortHudDrawBank = 0;
            Hud_PortBankSwap(b);
        }
    }
    if (gHud->flags & HUD_SHOW_NOTICE) {
        HudNode_Update(gHud->notice);
    }
    HudNode_Update(gHud->caption);
}

static void Hud_PortDrawQuads(void) {
    extern int Bt3TagTeam_PortFollowed(void);
    s32 follow = Bt3TagTeam_PortFollowed();

    sPortHudDrawBank = 0;
    if (follow >= 0 && follow < HUD_PORT_BANKS && Bt3TagTeam_ViewShown(0)) {
        /* (part 74, playtest 2026-11-12: the COM spectator's one view shows the HUD of the fighter it follows -- that
           fighter's own panel left, its target right, as its own view would -- drawn in view 0's place. Every bank's
           parts run every frame (Hud_PortTickRest), so a switch shows settled gauges, no damage trail.) */
        if (follow > 0) {
            Hud_PortBankSwap(follow);
            Hud_ClearTexMarks();
        }
        sPortHudDrawBank = follow;
        sPortHudPlace = 0;
        Hud_PortDrawQuadsBank(follow);
        sPortHudPlace = -1;
        sPortHudDrawBank = 0;
        if (follow > 0) {
            Hud_PortBankSwap(follow);
        }
        goto notice;
    }
    if (Bt3TagTeam_ViewShown(0)) { /* (match setup: fighter 0 always has a view today; guarded all the same) */
        Hud_PortDrawQuadsBank(0);
    }
    if (Hud_PortBankOn()) {
        s32 b, v;
        extern int Bt3TagTeam_ViewOwner(int v);
        for (v = 1; v < 4; v++) { /* (the views: 4; banks 4 / 5 have none, unless the view owner table gives one) */
        if (!Bt3TagTeam_ViewShown(v)) { /* (match setup: an absent fighter has no view, so no HUD) */
            continue;
        }
        /* (part 145: the bank of the view's OWNER fighter, drawn in the view's place -- the view owner table, bt3_tagteam.c;
           b = v without it) */
        b = Bt3TagTeam_ViewOwner(v);
        if (b < 1 || b >= HUD_PORT_BANKS) {
            continue;
        }
        Hud_PortBankSwap(b);
        sPortHudDrawBank = b;
        /* The sheets' pictures go to the GS once a frame (a mark per picture). Fighters 2 / 3's face pictures, sent
           in this pass, land where the gauge sheet's palettes were sent in the top pass: with the marks left set,
           the bottom gauges were drawn through overwritten palettes (black bars, garbled icons). Everything is
           sent again for this pass. */
        Hud_ClearTexMarks();
        sPortHudPlace = b != v ? v : -1;
        Hud_PortDrawQuadsBank(b);
        sPortHudPlace = -1;
        Hud_PortBankSwap(b);
        }
        sPortHudDrawBank = 0;
    }
notice:
    if (gHud->flags & HUD_SHOW_NOTICE) {
        Port_GsMarker(PORT_2D_CENTER);
        HudNode_Update(gHud->notice);
        HudNode_Draw(gHud->notice, 0);
    }
}
#endif

/* Updates and draws the parts that are switched on. Mode 7 shows only the caption part. While a replay is played
   gHud->replayMode picks what happens: 0 updates everything and draws only the caption part, 1 draws everything
   but the caption part, 2 only updates. */
void Hud_Draw(void) {
#ifdef PORT
    sPortHudTicked = 0;
    Bt3HudInfo_Begin(); /* (part 238) */
#endif
    Vu0Cur_ResetStack();
    Vu0Cur_LoadIdentity();
    HudGfx_SetEnv();
#ifdef PORT
    Port_GsMarker(PORT_2D_CENTER);
#endif
    if (Battle_GetMode() == 7) {
        HudNode_Update(gHud->caption);
        HudNode_Draw(gHud->caption, 0);
    } else if (BtlGame_IsReplay()) {
        switch (gHud->replayMode) {
            case 0:
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudTeam_SelectSide(0);
                    HudNode_Update(gHud->team);
                    HudTeam_SelectSide(1);
                    HudNode_Update(gHud->team);
                }
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(0);
                    HudNode_Update(gHud->gauge);
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(1);
                    HudNode_Update(gHud->gauge);
                } else {
                    HudNotice_ShowReplayMark(0);
                }
                if (gHud->flags & HUD_SHOW_TIMER) {
                    HudNode_Update(gHud->timer);
                }
                if (gHud->flags & HUD_SHOW_PROMPT) {
                    HudPrompt_SelectSide(0);
                    HudNode_Update(gHud->prompt);
                    if (Battle_IsSplitScreen()) {
                        HudPrompt_SelectSide(1);
                        HudNode_Update(gHud->prompt);
                    }
                }
                if (gHud->flags & HUD_SHOW_COMBO) {
                    HudCombo_SelectSide(0);
                    HudNode_Update(gHud->combo);
                    HudCombo_SelectSide(1);
                    HudNode_Update(gHud->combo);
                }
                if (gHud->flags & HUD_SHOW_NOTICE) {
                    HudNode_Update(gHud->notice);
                }
                HudNode_Update(gHud->caption);
                HudNode_Draw(gHud->caption, 0);
                break;
            case 1:
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudTeam_SelectSide(0);
                    HudNode_Update(gHud->team);
#ifdef PORT
                    if (Hud_PortTeamPanelShown()) /* (part 79) */
#endif
                        HudNode_Draw(gHud->team, 0);
                    HudTeam_SelectSide(1);
                    HudNode_Update(gHud->team);
#ifdef PORT
                    if (Hud_PortTeamPanelShown()) /* (part 79) */
#endif
                        HudNode_Draw(gHud->team, 0);
                }
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(0);
                    HudNode_Update(gHud->gauge);
                    HudNode_Draw(gHud->gauge, 0);
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(1);
                    HudNode_Update(gHud->gauge);
                    HudNode_Draw(gHud->gauge, 0);
                } else {
                    HudNotice_ShowReplayMark(0);
                }
                if (gHud->flags & HUD_SHOW_TIMER) {
                    HudNode_Update(gHud->timer);
                    HudNode_Draw(gHud->timer, 0);
                }
                if (gHud->flags & HUD_SHOW_PROMPT) {
                    HudPrompt_SelectSide(0);
                    HudNode_Update(gHud->prompt);
                    HudNode_Draw(gHud->prompt, 0);
                    if (Battle_IsSplitScreen()) {
                        HudPrompt_SelectSide(1);
                        HudNode_Update(gHud->prompt);
                        HudNode_Draw(gHud->prompt, 0);
                    }
                    HudPrompt_DrawNames();
                }
                if (gHud->flags & HUD_SHOW_COMBO) {
                    HudCombo_SelectSide(0);
                    HudNode_Update(gHud->combo);
                    HudNode_Draw(gHud->combo, 0);
                    HudCombo_SelectSide(1);
                    HudNode_Update(gHud->combo);
                    HudNode_Draw(gHud->combo, 0);
                    HudCombo_DrawText();
                }
                if (gHud->flags & HUD_SHOW_NOTICE) {
                    HudNode_Update(gHud->notice);
                    HudNode_Draw(gHud->notice, 0);
                }
                HudNode_Update(gHud->caption);
                break;
            case 2:
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudTeam_SelectSide(0);
                    HudNode_Update(gHud->team);
                    HudTeam_SelectSide(1);
                    HudNode_Update(gHud->team);
                }
                if (gHud->flags & HUD_SHOW_GAUGES) {
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(0);
                    HudNode_Update(gHud->gauge);
                    HudGfx_ClearAlpha();
                    HudGauge_SelectSide(1);
                    HudNode_Update(gHud->gauge);
                } else {
                    HudNotice_ShowReplayMark(0);
                }
                if (gHud->flags & HUD_SHOW_TIMER) {
                    HudNode_Update(gHud->timer);
                }
                if (gHud->flags & HUD_SHOW_PROMPT) {
                    HudPrompt_SelectSide(0);
                    HudNode_Update(gHud->prompt);
                    if (Battle_IsSplitScreen()) {
                        HudPrompt_SelectSide(1);
                        HudNode_Update(gHud->prompt);
                    }
                }
                if (gHud->flags & HUD_SHOW_COMBO) {
                    HudCombo_SelectSide(0);
                    HudNode_Update(gHud->combo);
                    HudCombo_SelectSide(1);
                    HudNode_Update(gHud->combo);
                }
                if (gHud->flags & HUD_SHOW_NOTICE) {
                    HudNode_Update(gHud->notice);
                }
                HudNode_Update(gHud->caption);
                break;
        }
    } else
#ifdef PORT
    if (Hud_PortQuadOn()) {
        Hud_PortDrawQuads();
    } else
#endif
    {
#ifdef PORT
        /* (playtest 2026-11-09i #4: a full-screen cinematic shows the HUD of the fighter whose view it is -- its own panel
           left, its target right -- not always bank 0, fighter 0's) */
        s32 fullBank = 0;
        if (Hud_PortBankOn() && Battle_IsSplitScreen() && BtlScene_IsSingleView()) {
            extern s32 BtlCam_GetPriorityView(void);
            extern s32 BtlCam_PortCamOther(void);
            extern int Bt3TagTeam_ViewOwner(int v);
            s32 v = BtlCam_GetPriorityView();
            if (v == 0 && BtlCam_PortCamOther() > 0) { /* (part 133: view 0 shows fighter 4 / 5's pre-cinematic: its bank) */
                v = BtlCam_PortCamOther();
            } else if (v > 0 && v < 4) {
                v = Bt3TagTeam_ViewOwner(v); /* (part 145: the view's owner fighter's bank; v without the owner table) */
            }
            if (v > 0 && v < HUD_PORT_BANKS) {
                fullBank = v;
                Hud_PortBankSwap(fullBank);
                sPortHudDrawBank = fullBank;
                Hud_ClearTexMarks();
            }
        }
#endif
        if (Battle_GetMode() != 1) {
            if (gHud->flags & HUD_SHOW_GAUGES) {
                HudTeam_SelectSide(0);
                HudNode_Update(gHud->team);
#ifdef PORT
                if (Hud_PortTeamPanelShown()) /* (part 79) */
#endif
                    HudNode_Draw(gHud->team, 0);
                HudTeam_SelectSide(1);
                HudNode_Update(gHud->team);
#ifdef PORT
                if (Hud_PortTeamPanelShown()) /* (part 79) */
#endif
                    HudNode_Draw(gHud->team, 0);
            }
        }
        if (gHud->flags & HUD_SHOW_GAUGES) {
            HudGfx_ClearAlpha();
            HudGauge_SelectSide(0);
            HudNode_Update(gHud->gauge);
            HudNode_Draw(gHud->gauge, 0);
            HudGfx_ClearAlpha();
            HudGauge_SelectSide(1);
            HudNode_Update(gHud->gauge);
            HudNode_Draw(gHud->gauge, 0);
        }
        if (gHud->flags & HUD_SHOW_TIMER) {
            HudNode_Update(gHud->timer);
            HudNode_Draw(gHud->timer, 0);
        }
        if (gHud->flags & HUD_SHOW_PROMPT) {
            HudPrompt_SelectSide(0);
            HudNode_Update(gHud->prompt);
            HudNode_Draw(gHud->prompt, 0);
            if (Battle_IsSplitScreen()) {
                HudPrompt_SelectSide(1);
                HudNode_Update(gHud->prompt);
                HudNode_Draw(gHud->prompt, 0);
            }
            HudPrompt_DrawNames();
        }
        if (gHud->flags & HUD_SHOW_COMBO) {
            HudCombo_SelectSide(0);
            HudNode_Update(gHud->combo);
            HudNode_Draw(gHud->combo, 0);
            HudCombo_SelectSide(1);
            HudNode_Update(gHud->combo);
            HudNode_Draw(gHud->combo, 0);
            HudCombo_DrawText();
        }
        if (gHud->flags & HUD_SHOW_NOTICE) {
            HudNode_Update(gHud->notice);
            HudNode_Draw(gHud->notice, 0);
        }
#ifdef PORT
        if (fullBank > 0) {
            Hud_PortBankSwap(fullBank);
            sPortHudDrawBank = 0;
        }
        sPortHudTicked |= 1 << fullBank;
#endif
    }
#ifdef PORT
    sPortPhudOwner = Hud_PortPhudOwner(); /* (part 126: the partner mini HUD, drawn by Hud_PortTickRest) */
    Hud_PortTickRest();
    sPortPhudOwner = -1;
    sPortPhudSplit = 0;
    {
        extern void PortTbo_SparSign(void); /* menu/port_tbo.c: Train While Waiting's sign over its sparring fight */

        PortTbo_SparSign();
    }
    Bt3HudInfo_Flush(); /* (part 238: the names and the series score queued by the parts above, over the HUD) */
#endif
    Hud_ClearTexMarks();
}

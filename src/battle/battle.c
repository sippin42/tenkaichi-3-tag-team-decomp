#include "common.h"
#include "battle/battle.h"
#include "sys/adx.h"
#include "sys/dma.h"
#include "sys/job.h"
#include "sys/pad.h"
#ifdef PORT
#include "bt3_tagteam.h"
#endif

/*
 * Battle scene top level, 0x12B570..0x12BD58. The frame order, the pause/restart/exit protocol and the
 * split-screen differences are described in include/battle/battle.h.
 *
 * Everything this file calls is another module; the ones still called func_XXXXXXXX are described here
 * from a first read of their code (not decompiled):
 *
 *   sound       Snd_StopBankAndResume(n)   two sound-driver commands (0xA, then 6 with (n, 0)); n = 0x3C at restart
 *               Snd_SendFighters      per-frame, walks both sides' fighters through 0x207460 / 0x2074B8
 *   scene mgr   BtlScene_Init(0) init / BtlScene_Term term / BtlScene_Reset(0) reset / BtlScene_Update and
 *               BtlScene_PostUpdate the two per-frame updates / BtlScene_Draw(first) draw / BtlScene_SetSingleView(v)
 *               stores v in mgr+0x24. Next module (0x12C9F0..), state at gp 0x2FE9A0 (0x34 bytes); its
 *               init also runs BtlPool_Init.
 *               BtlScene_CheckStageChange      per-frame, not in modes 4..7: walks a table of that module (count at +0x6400)
 *   loader      BtlLoad_PollCharaRequest / BtlLoad_PollObjectRequest   per side: poll 0x20B200 / 0x20B248 for a pending request and
 *               push a loader Job (step functions 0x1278B0 / 0x127680), i.e. in-battle streaming
 *               BattleResult_Finish      at Term: fills the BattleResult block (calls 0x128BC8)
 *   fighters    BtlChars_CheckStart, BtlChars_SampleInput, BtlChars_UpdateInput, BtlChars_UpdateMain, BtlChars_PostScene, BtlChars_EndFrame:
 *               each is a loop "for every BtlChar_Get(i): per-fighter step", skipped under
 *               BATTLE_FLAG_PAUSE and/or BATTLE_FLAG_LOADING. They are the phases of the fighter update.
 *               BtlAiMgr_Init init / BtlAiMgr_Term term / BtlAiMgr_Update update: 0xA60-byte block at gp
 *               0x2FEB10 holding two 0x520-byte entries (one per side)
 *               StgNav_Init init / StgNav_Term term: 0x14-byte manager at gp 0x2FEB0C with two 0xC00 buffers
 *               EftDet_Update      four sub-updates (0x1AF8D8, 0x1B0910, 0x1B10F0, 0x1B0030), skipped when paused
 *   stage       StgModel_InitStage binds the stage data from gCommonRes->0x24; BtlStage_Reset reset,
 *               BtlStage_Term term (state at gp 0x2FEBE0); StgModel_Cull(view) and StgModel_Draw(view)
 *               draw the stage for one view (skipped under BATTLE_FLAG_LOADING)
 *               BtlStage_Update      per-frame update of the 0x24xxxx stage-side systems (skipped when LOADING)
 *   effects     StgFx_Init init / StgFx_Term term / StgFx_Reset reset of a group of a dozen
 *               subsystems (0x105F30..0x109848 and 0x244000..0x248000), enable word at gp 0x2FF208;
 *               StgFx_DrawPre, StgFx_DrawNop, StgFx_DrawPost, StgFx_DrawOverlay are its four draw passes
 *   objects     BtlObj_UpdateAll per-frame update of the object list (lighting colour, list walk);
 *               BtlObj_UpdateVisibility(view) builds the visibility data of every listed object for one view;
 *               BtlObj_FinishVisibility(split) finishes it for 1 (split == 0) or 2 views
 *   gfx         Ot_Init init / Ot_Term term of a 0x48-byte block at gp 0x2FE8A0;
 *               Gfx_AddDefaultEnv emits a direct GS packet (0x102208) before the fighter pass;
 *               Ot_Draw ends the fighter pass; Gfx_MarkPass(n) is an empty stub taking a pass id
 *               BtlObjDraw_Draw      a full-screen pass between the first two effect passes
 *   overlays    Font_FlushAll (0x23A2D0(0)); FontIcon_Stub23D1E0 is an empty stub
 *   menu side   Gsc_Update walks the list at 0x333B80; BtlScript_Update acts in sequence states 3 and 5 only
 */

extern s32 gBtlCamView;    /* current view, set by BtlCam_SelectView / BtlCam_ApplyView */
extern s32 gBattleProf[];  /* argument of the stripped profiler stubs */

extern void Gfx_BeginFrame(void);
extern void Gfx_EndFrame(s32 vsyncs);
extern void Snd_Update(void);
extern void Fade_Start(s32 idx, s32 dir, f32 seconds);
extern void Fade_ResetAll(void);
extern void Dbg_ProfMark(s32 *prof);
extern void Dbg_ProfColor(s32 *prof, u32 rgba);

extern void Battle_ResetWork(void);
extern void Battle_Load(void);
extern void Battle_Unload(void);
extern void Battle_UpdateWork(void);

extern void BtlChar_AllocAll(s32 sides);
extern void BtlChar_FreeAll(void);
extern void BtlChar_ResetAll(void);

extern void BtlCam_Init(void);
extern void BtlCam_Term(void);
extern void BtlCam_SelectView(s32 view);
extern void BtlCam_ApplyView(s32 setScissor);
extern void BtlCam_UpdateView(s32 view);
extern s32 BtlCam_UpdateOverride(void);

extern void BtlGame_Reset(void);
extern void BtlGame_Init(void);
extern void BtlGame_Term(void);
extern void BtlGame_PreUpdate(void);
extern s32 BtlGame_Update(void);
extern void BtlGame_Draw(void);

extern void Gfx_AddDefaultEnv(void);
extern void Gfx_MarkPass(s32 pass);
extern void Ot_Init(void);
extern void Ot_Term(void);
extern void Ot_Draw(void);
extern void BtlObjDraw_Draw(void);
extern void StgModel_InitStage(void);
extern void StgModel_Cull(s32 view);
extern void StgModel_Draw(s32 view);
extern void Snd_StopBankAndResume(s32 arg);
extern void Snd_SendFighters(void);
extern void BtlLoad_PollObjectRequest(void);
extern void BtlLoad_PollCharaRequest(void);
extern void BattleResult_Finish(void);
extern void BtlScene_Init(s32 arg);
extern void BtlScene_Term(void);
extern void BtlScene_Update(void);
extern void BtlScene_PostUpdate(void);
extern void BtlScene_Reset(s32 arg);
extern void BtlScene_Draw(s32 first);
extern void BtlScene_SetSingleView(s32 singleView);
extern void BtlScene_CheckStageChange(void);
extern void EftDet_Update(void);
extern void StgNav_Term(void);
extern void StgNav_Init(void);
extern void BtlAiMgr_Init(void);
extern void BtlAiMgr_Term(void);
extern void BtlAiMgr_Update(void);
extern void BtlChars_SampleInput(void);
extern void BtlChars_CheckStart(void);
extern void BtlChars_UpdateInput(void);
extern void BtlChars_UpdateMain(void);
extern void BtlChars_PostScene(void);
extern void BtlChars_EndFrame(void);
extern void Font_FlushAll(void);
extern void FontIcon_Stub23D1E0(void);
extern void BtlStage_Reset(void);
extern void BtlStage_Term(void);
extern void BtlStage_Update(void);
extern void StgFx_Reset(void);
extern void StgFx_Init(void);
extern void StgFx_Term(void);
extern void StgFx_DrawPre(void);
extern void StgFx_DrawNop(void);
extern void StgFx_DrawPost(void);
extern void StgFx_DrawOverlay(void);
extern void BtlObj_UpdateAll(void);
extern void BtlObj_UpdateVisibility(s32 view);
extern void BtlObj_FinishVisibility(s32 split);
extern void Gsc_Update(void);
extern void BtlScript_Update(void);
/* Puts every battle subsystem back to the start of a match (first start and rematch) and fades in over 1 s. */
s32 Battle_Restart(void) {
    Snd_StopBankAndResume(0x3C);
    Battle_ResetWork();
    BtlScene_Reset(0);
    StgFx_Reset();
    BtlGame_Reset();
    BtlStage_Reset();
    BtlChar_ResetAll();
    Fade_ResetAll();
    Fade_Start(0, 1, 1.0f);
    return 0;
}

/* Loads the battle data, creates every battle subsystem, then starts the first match. */
s32 Battle_Init(void) {
    Battle_Load();
    StgFx_Init();
    StgModel_InitStage();
#ifdef PORT
    extern int Bt3TagTeam_RealFighterCount(void); /* bt3_tagteam.c: Phase 1 sub-step 2; (part 130) 6 in a 3 vs 3 */
    {   /* (part 130, BT3_HEAP_CHECK: the game heap walked after each step of the battle's creation) */
        extern void Port_HeapCheck(const char *where);
        Port_HeapCheck("Battle_Load / StgFx_Init / StgModel_InitStage");
        BtlChar_AllocAll(Bt3TagTeam_RealFighterCount());
        Port_HeapCheck("BtlChar_AllocAll");
        BtlAiMgr_Init();
        Port_HeapCheck("BtlAiMgr_Init");
        BtlCam_Init();
        StgNav_Init();
        BtlGame_Init();
        Ot_Init();
        Port_HeapCheck("BtlCam / StgNav / BtlGame / Ot init");
        BtlScene_Init(0);
        Port_HeapCheck("BtlScene_Init");
        Battle_Restart();
        Port_HeapCheck("Battle_Restart");
    }
#else
    BtlChar_AllocAll(2);
    BtlAiMgr_Init();
    BtlCam_Init();
    StgNav_Init();
    BtlGame_Init();
    Ot_Init();
    BtlScene_Init(0);
    Battle_Restart();
#endif
    return 0;
}

/* Stores the result and destroys every battle subsystem. */
s32 Battle_Term(void) {
    BattleResult_Finish();
    Adx_StopAll();
    BtlChar_FreeAll();
    BtlCam_Term();
    BtlScene_Term();
    Ot_Term();
    StgFx_Term();
    BtlStage_Term();
    BtlAiMgr_Term();
    StgNav_Term();
    BtlGame_Term();
    Battle_Unload();
    Fade_ResetAll();
    Dma_ResetBuffers();
    Job_Clear();
    return 0;
}

#ifdef PORT
extern void Port_ObjCheck(const char *where); /* btl_obj.c: BT3_OBJ_CHECK (testing) */
extern void Port_HeapCheck(const char *where); /* heap.c: BT3_HEAP_CHECK (testing; part 130: also at these points) */
#define OBJ_CHECK(s) (Port_ObjCheck(s), Port_HeapCheck(s))
#else
#define OBJ_CHECK(s)
#endif

/* One frame of simulation: fighters, scene, loaders, cameras, visibility. Returns 0 when one full-screen view is forced. */
s32 Battle_Update(void) {
    s32 i;
    s32 singleView;

    OBJ_CHECK("the frame's start");
    BtlChars_UpdateInput();
    OBJ_CHECK("BtlChars_UpdateInput");
    BtlChars_UpdateMain();
    OBJ_CHECK("BtlChars_UpdateMain");
    BtlScene_Update();
    OBJ_CHECK("BtlScene_Update");
    EftDet_Update();
    OBJ_CHECK("EftDet_Update");
    BtlScene_PostUpdate();
    OBJ_CHECK("BtlScene_PostUpdate");
    BtlChars_PostScene();
    OBJ_CHECK("BtlChars_PostScene");
    BtlScene_CheckStageChange();
    BtlLoad_PollCharaRequest();
    BtlLoad_PollObjectRequest();
    BtlStage_Update();
    OBJ_CHECK("BtlStage_Update");
#ifdef PORT
    { extern void Port_ProfMark(int slot); Port_ProfMark(2); }
#endif
    /* Phase 1 sub-step 6 (PHASE1_PLAN.md): up to 4 independent local views with Tag Team on, instead
       of the vanilla fixed pair -- Bt3TagTeam_FighterCount() is 2 when disabled, byte-identical to the
       two calls below. */
#ifdef PORT
    {
        /* (part modos14, the owner: "si la CPU lanza un super, hace un agarre o lo que sea, no se ve en pantalla completa
           su animacion, la camara se queda en la de seguimiento del actor propio") Without Tag Team the console updates
           BOTH views every frame, also with one screen (1P VS COM, Story, Ultimate Battle): view 1 is the opponent's
           camera, and its priority (a pre-cinematic, a throw's cut) is what gives it the whole screen
           (BtlCam_UpdateOverride). Updating view 0 alone left view 1's priority at 0: the CPU's cuts never reached the
           screen. Tag Team keeps its own rule (1 view without split screen: views are lent there, part 128 / 133). */
        s32 viewCount = Battle_IsSplitScreen() ? Bt3TagTeam_FighterCount() : Bt3TagTeam_Enabled() ? 1 : 2;
        { extern void Bt3TagTeam_PortUpdateFollow(void); Bt3TagTeam_PortUpdateFollow(); } /* (part 73: COM spectator, drawing) */
        for (i = 0; i < viewCount; i++) {
            BtlCam_SelectView(i);
            BtlCam_UpdateView(i);
        }
    }
#else
    BtlCam_SelectView(0);
    BtlCam_UpdateView(0);
    BtlCam_SelectView(1);
    BtlCam_UpdateView(1);
#endif
    singleView = BtlCam_UpdateOverride();
#ifdef PORT
    { extern void BtlCam_PortTracePrecine(s32 singleView); BtlCam_PortTracePrecine(singleView); } /* (BT3_TRACE_PRECINE) */
#endif
    OBJ_CHECK("cameras");
    BtlChars_EndFrame();
    OBJ_CHECK("BtlChars_EndFrame");
    BtlObj_UpdateAll();
    OBJ_CHECK("BtlObj_UpdateAll");
    if (Battle_IsSplitScreen() && !singleView) {
#ifdef PORT
        s32 viewCount = Bt3TagTeam_FighterCount();
        extern void BtlObj_PortSetSplitVis(s32 on); /* (part 111, btl_obj.c) */
        BtlObj_PortSetSplitVis(1);
        for (i = 0; i < viewCount; i++) {
            BtlCam_SelectView(i);
            BtlCam_ApplyView(0);
            BtlObj_UpdateVisibility(i);
        }
        BtlObj_PortSetSplitVis(0);
        BtlObj_FinishVisibility(1);
#else
        for (i = 0; i < 2; i++) {
            BtlCam_SelectView(i);
            BtlCam_ApplyView(0);
            BtlObj_UpdateVisibility(i);
        }
        BtlObj_FinishVisibility(1);
#endif
    } else {
        BtlObj_UpdateVisibility(0);
        BtlObj_FinishVisibility(0);
    }
    OBJ_CHECK("visibility");
    BtlScene_SetSingleView(singleView);
#ifdef PORT
    { extern void Port_ProfMark(int slot); Port_ProfMark(3); }
#endif
    return singleView == 0;
}

/* Draws the frame with one view: stage, effects, fighters, effects, HUD, overlays. */
s32 Battle_Draw(void) {
    s32 *prof = gBattleProf;
    s32 view = gBtlCamView;

    Dbg_ProfMark(prof);
    Gfx_MarkPass(1);
    StgModel_Cull(view);
    StgModel_Draw(view);
    Dbg_ProfColor(prof, 0x80FF4040);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(3);
    StgFx_DrawPre();
    Dbg_ProfColor(prof, 0x80FFFFFF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(2);
    BtlObjDraw_Draw();
    Dbg_ProfColor(prof, 0x8040FF40);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(3);
    StgFx_DrawNop();
    Dbg_ProfColor(prof, 0x80FFFFFF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(4);
    Gfx_AddDefaultEnv();
    BtlScene_Draw(1);
    Ot_Draw();
    Dbg_ProfColor(prof, 0x804040FF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(3);
    StgFx_DrawPost();
    Dbg_ProfColor(prof, 0x80FFFFFF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(0);
    BtlGame_Draw();
    Dbg_ProfColor(prof, 0x80FF40FF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(0);
    Font_FlushAll();
    FontIcon_Stub23D1E0();
    Dbg_ProfColor(prof, 0x80FF40FF);
    Dbg_ProfMark(prof);
    Gfx_MarkPass(3);
    StgFx_DrawOverlay();
    Dbg_ProfColor(prof, 0x80FFFFFF);
    Gfx_MarkPass(0);
    return 0;
}

/* Draws the frame with up to 4 views: the stage pass and the fighter pass run once per view, the rest once. */
s32 Battle_DrawSplit(void) {
    s32 i;
#ifdef PORT
    s32 viewCount = Bt3TagTeam_FighterCount();
#else
    const s32 viewCount = 2;
#endif

    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(1);
    for (i = 0; i < viewCount; i++) {
#ifdef PORT
        if (!Bt3TagTeam_ViewShown(i)) { /* (match setup: an absent fighter's view is not on screen) */
            continue;
        }
#endif
        BtlCam_SelectView(i);
        BtlCam_ApplyView(1);
        StgModel_Cull(gBtlCamView);
        StgModel_Draw(gBtlCamView);
    }
    Dbg_ProfColor(gBattleProf, 0x80FF4040);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(3);
    StgFx_DrawPre();
    Dbg_ProfColor(gBattleProf, 0x80FFFFFF);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(2);
    BtlObjDraw_Draw();
    Dbg_ProfColor(gBattleProf, 0x8040FF40);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(3);
    StgFx_DrawNop();
    Dbg_ProfColor(gBattleProf, 0x80FFFFFF);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(4);
    OBJ_CHECK("draw: stage and objects");
    Gfx_AddDefaultEnv();
    for (i = 0; i < viewCount; i++) {
#ifdef PORT
        if (!Bt3TagTeam_ViewShown(i)) {
            continue;
        }
#endif
        BtlCam_SelectView(i);
        BtlCam_ApplyView(1);
#ifdef PORT
        {   /* (part 111, the user's "no fighters in the entry intro, blocks of colour all over the stage, crash in
               EftVram_Upload": a match where only fighter 1's side has a human -- slot 0 a CPU, e.g. mode_dodge,
               mode_assist_cpu -- shows view 1 only, so view 0 was never drawn and BtlScene_Draw(1) never ran: the
               frame's shared effect work (EftSurf_BuildPalettes, EftVram_UploadAll, EftVram_Reset) was skipped every
               frame. The effects' VRAM cursors then grew without end -- each effect drawn with a TEX0 pointing farther
               into the GS memory (the stage's and the fighters' textures, garbage bits above the 14-bit field) -- and
               the first single-view frame (a cinematic) uploaded that whole list over the stage and the fighters. The
               shared work now runs with the FIRST SHOWN view; the view's own "second view" answer stays its number
               (i != 0), as before. With every view shown (tagteam=0, both teams with a human) the first shown view is
               view 0: unchanged.) */
            extern void BtlScene_PortDrawView(s32 shared, s32 notFirstView);
            s32 firstShown = 0;
            while (firstShown < viewCount - 1 && !Bt3TagTeam_ViewShown(firstShown)) {
                firstShown++;
            }
            BtlScene_PortDrawView(i == firstShown, i != 0);
        }
#else
        BtlScene_Draw(i == 0);
#endif
        OBJ_CHECK(i == 0 ? "draw: effects of view 0" : i == 1 ? "draw: effects of view 1" : i == 2 ? "draw: effects of view 2" : "draw: effects of view 3");
        Ot_Draw();
        OBJ_CHECK("draw: Ot_Draw");
    }
    Dbg_ProfColor(gBattleProf, 0x804040FF);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(3);
    StgFx_DrawPost();
    Dbg_ProfColor(gBattleProf, 0x80FFFFFF);
    Dbg_ProfMark(gBattleProf);
    OBJ_CHECK("draw: StgFx_DrawPost");
    Gfx_MarkPass(0);
    BtlGame_Draw();
    OBJ_CHECK("draw: HUD");
    Dbg_ProfColor(gBattleProf, 0x80FF40FF);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(0);
    Font_FlushAll();
    FontIcon_Stub23D1E0();
    Dbg_ProfColor(gBattleProf, 0x80FF40FF);
    Dbg_ProfMark(gBattleProf);
    Gfx_MarkPass(3);
    StgFx_DrawOverlay();
    OBJ_CHECK("draw: overlay");
    Dbg_ProfColor(gBattleProf, 0x80FFFFFF);
    Gfx_MarkPass(0);
    return 0;
}

#ifdef PORT
/* (part 221) The generators the drawing draws from: the C library's (port/src/plat_sys.c gPortRandNext), VU0 R
   (gPortVu0R) and the twister (sys/rand.c). They are the game's state, and a frame's drawing takes numbers from them --
   the models' blink and look (bobj_a.c, found in part 215), the effects -- as many as what it draws: in a session of 4
   copies each copy draws its own player's view (below), so each took a different count and the next numbers the fight
   drew (a CPU's choices) were different on each copy (measured: the C library's generator apart from fight frame 182,
   a CPU fighter's position from frame 2937, and the copies' check of the fight from blank 10496). In a session the
   drawing draws from generators of its own, swapped in around it and out again: the game's are never moved by what a
   copy draws. Nothing changes anywhere else (offline, 2 copies). */
extern unsigned long long gPortRandNext;
extern u32 gPortVu0R;
extern u32 gRandState[624];
extern s32 gRandIndex;
extern u32 gPortMtDraws;
#define BATTLE_PORT_HOST __attribute__((section(".porthst")))
static unsigned long long sPortDrawRand BATTLE_PORT_HOST = 0x221221221ull;
static u32 sPortDrawVu0 BATTLE_PORT_HOST = 0x3F800221u;
static u32 sPortDrawMt[624] BATTLE_PORT_HOST;
static s32 sPortDrawMtIdx BATTLE_PORT_HOST = 625; /* (625: seeded on its first use, as the game's) */
static unsigned long long sPortGameRand BATTLE_PORT_HOST;
static u32 sPortGameVu0 BATTLE_PORT_HOST, sPortGameMt[624] BATTLE_PORT_HOST, sPortGameMtDraws BATTLE_PORT_HOST;
static s32 sPortGameMtIdx BATTLE_PORT_HOST;
static void Battle_PortDrawRng(s32 in) {
    if (in) {
        sPortGameRand = gPortRandNext;
        sPortGameVu0 = gPortVu0R;
        memcpy(sPortGameMt, gRandState, sizeof(sPortGameMt));
        sPortGameMtIdx = gRandIndex;
        sPortGameMtDraws = gPortMtDraws;
        gPortRandNext = sPortDrawRand;
        gPortVu0R = sPortDrawVu0;
        memcpy(gRandState, sPortDrawMt, sizeof(sPortDrawMt));
        gRandIndex = sPortDrawMtIdx;
    } else {
        sPortDrawRand = gPortRandNext;
        sPortDrawVu0 = gPortVu0R;
        memcpy(sPortDrawMt, gRandState, sizeof(sPortDrawMt));
        sPortDrawMtIdx = gRandIndex;
        gPortRandNext = sPortGameRand;
        gPortVu0R = sPortGameVu0;
        memcpy(gRandState, sPortGameMt, sizeof(sPortGameMt));
        gRandIndex = sPortGameMtIdx;
        gPortMtDraws = sPortGameMtDraws;
    }
}
#endif

/* Runs battle frames until the sequence reports the end; restarts the match when BATTLE_FLAG_RESTART is raised. */
void Battle_Loop(void) {
    s32 draw;
    s32 done;
#ifdef PORT
    extern s32 Bt3TtRec_ViewerOn(void), Bt3TtRec_ViewerFighter(void);
    extern void Bt3TtRec_ViewerKeys(void), BtlCam_PortViewerDraw(s32 f);
    extern int Bt3Trainer_Box(int *x, int *y, int *w, int *h);
    extern int Bt3Trainer_LeadFast(void); /* (part 250) bt3_trainer.c */
    extern void PortTrainPage_Frame(s32 split, s32 bx, s32 by, s32 bw, s32 bh);
    int box[4];
    extern int Port_NetOwnFighter(void); /* (part 221) gs/net.c */
    s32 portRng = 0;
    draw = 0;
    done = 0;
#endif

    do {
        if (Battle_GetWork()->flags & BATTLE_FLAG_RESTART) {
            Battle_Restart();
            Battle_GetWork()->flags &= ~BATTLE_FLAG_RESTART;
        }
#ifdef PORT
        { extern void Port_ProfMark(int slot); Port_ProfMark(0); } /* (BT3_G0_PROF: where a battle tick's time goes) */
        { extern void Port_TasLoopTop(void); Port_TasLoopTop(); } /* (part 174: TAS savestates S1, gs/tas.c; nothing with the option off) */
        { extern void Bt3Trainer_LoopTop(void); Bt3Trainer_LoopTop(); } /* (part 213: the training scenario runner, bt3_trainer.c; nothing without a scenario) */
        { extern void Bt3TtRec_LoopTop(void); Bt3TtRec_LoopTop(); } /* (part 149: the Tag Team replay recorder, BT3_TTREC) */
#endif
        Job_Run();
        OBJ_CHECK("Job_Run");
        Gfx_BeginFrame();
        if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
            Gsc_Update();
            BtlScript_Update();
        }
        BtlChars_CheckStart();
        Pad_Update();
#ifdef PORT
        Bt3TtRec_ViewerKeys(); /* (part 151: the replay viewer's buttons, only while a recording is played back) */
#endif
        Snd_Update();
        Snd_SendFighters();
        BtlGame_PreUpdate();
        Battle_UpdateWork();
        BtlAiMgr_Update();
        BtlChars_SampleInput();
#ifdef PORT
        { extern void Bt3TtRec_AfterInput(void); Bt3TtRec_AfterInput(); } /* (part 149) */
        { extern void Port_ProfMark(int slot); Port_ProfMark(1); }
#endif
        draw = Battle_Update();
        done = BtlGame_Update();
#ifdef PORT
        { extern void Port_ProfMark(int slot); Port_ProfMark(4); }
#endif
#ifdef PORT
        portRng = Port_NetOwnFighter() >= 0; /* (part 221: the drawing's own generators in a session, above) */
        if (portRng) {
            Battle_PortDrawRng(1);
        }
#endif
#ifdef PORT
        if (({ extern int Port_NetSpec4Ahead(void); Port_NetSpec4Ahead(); })) {
            /* (part espect12b, the owner's choice: a spectator who joins a fight already begun gets there faster) the
               spectator of a session of 4 running ahead without picture (gs/net.c) skips the scene's preparation (stage,
               effects, fighters, HUD: none of it is shown, and it drew from the drawing's own generators, part 221, never the
               fight's); the HUD's gauges are only updated (hud_a.c Hud_PortAheadTick), so they are where the fight is when
               the picture comes back (no damage trail played at once). Measured: the fight's blanks, their digest and the
               game's three generators the same as the 4 players' copies. Nothing here runs on a player's copy. */
            extern void Hud_PortAheadTick(void);
            extern void EftVram_Reset(void);
            Hud_PortAheadTick();
            /* (part espect12g, the owner's "hit effects gone, then blocks of colour" after a late entry) the effects still
               queue their textures every blank (eft_u_b.c EftPtcl_UploadTexture, in their update); the frame's rewind of
               that queue ran only in the skipped scene drawing (btl_scene.c BtlScene_Draw), so its cursors grew past the
               effects' VRAM during the catch-up -- the bug of part 111 -- and the first pictures drew effects with TEX0s
               into the stage's and fighters' textures. The rewind runs here too; nothing is uploaded (nothing is shown). */
            EftVram_Reset();
            Font_FlushAll();
        } else if (Bt3Trainer_LeadFast()) {
            /* (part 250) a clip's hidden lead-in after its first (frozen) picture: none of its pictures is ever shown, so
               the game's drawing is not even prepared (about half of each hidden tick's time); the fight's steps are all
               computed as always, checked tick by tick against the clip (BT3_TRAINER_POSLOG: "lead-in: N of N ticks equal") */
            /* (part trainer15, the owner's "está bugueada la textura": rainbow blocks in the page's box) the effects still
               queue their textures every blank (eft_u_b.c EftPtcl_UploadTexture, in their update); the queue's rewind ran
               only in the skipped scene drawing (btl_scene.c BtlScene_Draw), so over a long hidden lead-in (an SSJ3 aura:
               the clip goku_end_ssj3_vs_kid_buu, 1382 ticks) its cursors went past the effects' VRAM ("CHECK effect VRAM
               cursors past the effects' area", fight frame 0), the loop start's snapshot kept that queue, and every cycle's
               first picture uploaded it over the stage's and fighters' textures. The rewind runs here too, as the
               spectator's catch-up does (part espect12g); nothing is uploaded (nothing is shown). */
            extern void EftVram_Reset(void);
            EftVram_Reset();
        } else if (Bt3Trainer_Box(&box[0], &box[1], &box[2], &box[3])) {
            /* (part 219) a training scenario in WATCH drawn small in a box, and (part 220) the technique's page around
               it, drawing only (btl_cam.c, port_trainpage.c) */
            PortTrainPage_Frame(Battle_IsSplitScreen() && draw, box[0], box[1], box[2], box[3]);
        } else if (Bt3TtRec_ViewerOn() && Battle_IsSplitScreen() && draw) {
            /* (part 151) a recording played back: one full-screen view of the followed fighter, drawing only (btl_cam.c) */
            BtlCam_PortViewerDraw(Bt3TtRec_ViewerFighter());
        } else if (Port_NetOwnFighter() >= 0 && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen() && draw) {
            /* (part 221) a session of 4 copies: this player's own view alone, full screen, the same way (drawing only;
               the fight keeps its four views on every copy: gs/net.c Port_NetView) */
            { extern int Port_NetDrawFighter(void); BtlCam_PortViewerDraw(Port_NetDrawFighter()); } /* (part espect12b: a spectator's followed fighter) */
        } else
#endif
        if (Battle_IsSplitScreen() && draw) {
            Battle_DrawSplit();
        } else {
            Battle_Draw();
        }
#ifdef PORT
        if (portRng) {
            Battle_PortDrawRng(0);
        }
#endif
#ifdef PORT
        {   /* (part 223) a menu technique's practice: its timing cue and "Success!" (drawing only, port_trainpage.c) */
            extern int Bt3Trainer_TryPause(void);
            extern void PortTrainPage_TryFrame(void);
            if (Bt3Trainer_TryPause() && !(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE_MENU)) {
                PortTrainPage_TryFrame();
            }
        }
        {   /* (part 232) the recording mode's notice: recording, start marked, saved (drawing only, port_trainpage.c) */
            extern void PortTrainPage_RecFrame(void);
            if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE_MENU)) {
                PortTrainPage_RecFrame();
            }
        }
        { extern void Port_ProfMark(int slot); Port_ProfMark(5); }
#endif
        Gfx_EndFrame(2);
        Dma_Flush();
#ifdef PORT
        { extern void Port_ProfMark(int slot); Port_ProfMark(6); }
#endif
    } while (!done);
}

/* Runs one whole battle scene; called by Game_Main after the menu overlay returns. */
s32 Battle_Main(void) {
    Battle_GetWork()->running = 1;
    Battle_Init();
    Battle_Loop();
#ifdef PORT
    { extern void Bt3TtRec_BattleEnd(void); Bt3TtRec_BattleEnd(); } /* (part 154: a Tag Team replay's viewer ends with its battle) */
#endif
    Battle_Term();
    Battle_GetWork()->running = 0;
    return 1;
}

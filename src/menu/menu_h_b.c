#include "common.h"
#include "menu/menu_h.h"
#include "sys/pad.h"
#include "sys/save.h"
#ifdef PORT
extern void Port_MenuPage(int screen); /* port/src/gs_marker.c: widescreen menus */
extern void Port_MenuFill(int on);
#endif

CharRef *gCharRef = NULL; /* 0x3B4854 */

/*
 * CharRef: the character reference (progress mode 60), 0x3562B8..0x3590A8. Chi-Chi guides: a scrolling list of
 * the unlocked characters; for each one a large picture (loaded in the background), a profile text, a voice
 * sample, the guide's spoken comment and the model viewer (ChrView) with a costume choice.
 */

void CharRef_StateIntro(void);
void CharRef_StateList(void);
void CharRef_StateDetails(void);
void CharRef_StateProfile(void);
void CharRef_StateVoice(void);
void CharRef_StateComment(void);
void CharRef_StateCostume(void);
void CharRef_StateView(void);
void CharRef_StateViewWait(void);
void CharRef_ClipGoto(s32 unused, s32 kind, char *label);
void CharRef_BuildList(void);
void CharRef_MeasureText(void);
void CharRef_UpdateImage(void);
void CharRef_ChangeImage(void);
void CharRef_ScissorOn(void);
void CharRef_ScissorOff(void);
void CharRef_Term(void);
void CharRef_Draw(void);

#define CHARREF_IMAGE_FILE 0x2F9     /* file id of character 0's large picture */
#define CHARREF_IMAGE_SIZE 0x16800

#define CR_RES(n) \
    res = (MTexRes *)MPACK_AT(gCharRef->res, n); \
    Res_RelocateOffsets(&res, res, res)

/* Loads and unpacks the screen (section `section` of archive 9) and builds the character list. */
void CharRef_Init(s32 section) {
    MTexRes *res = NULL;
    s32 *table;
    s32 i;

    gCharRef = Heap_Alloc(0x1638, 0x20, 0, 2);
    memset(gCharRef, 0, 0x1638);
    gCharRef->pack = (u32 *)MPACK_AT(gMenuArc9, section);
    gCharRef->res = Sprite_Unpack(gCharRef->pack, NULL, NULL);
    CR_RES(15);
    gCharRef->bg = res;
    CR_RES(13);
    gCharRef->tex[3] = MTEX(res, 0);
    gCharRef->tex[4] = MTEX(res, 1);
    gCharRef->tex[5] = MTEX(res, 2);
    gCharRef->tex[6] = MTEX(res, 3);
    CR_RES(16);
    gCharRef->tex[0] = MTEX(res, 0);
    gCharRef->tex[14] = MTEX(res, 3);
    gCharRef->tex[15] = MTEX(res, 2);
    gCharRef->tex[26] = MTEX(res, 1);
    gCharRef->tex[39] = MTEX(res, 4);
    gCharRef->tex[1] = MTEX(res, 5);
    CR_RES(12);
    gCharRef->tex[32] = MTEX(res, 0);
    gCharRef->tex[42] = MTEX(res, 0);
    gCharRef->tex[43] = MTEX(res, 5);
    gCharRef->tex[33] = MTEX(res, 6);
    gCharRef->tex[34] = MTEX(res, 8);
    gCharRef->tex[35] = MTEX(res, 1);
    gCharRef->tex[36] = MTEX(res, 3);
    CR_RES(9);
    gCharRef->tex[7] = MTEX(res, 0);
    gCharRef->tex[10] = MTEX(res, 1);
    gCharRef->tex[16] = MTEX(res, 2);
    gCharRef->tex[20] = MTEX(res, 3);
    gCharRef->tex[9] = MTEX(res, 5);
    gCharRef->tex[19] = MTEX(res, 4);
    CR_RES(11);
    gCharRef->tex[28] = MTEX(res, 0);
    gCharRef->tex[29] = MTEX(res, 1);
    gCharRef->tex[30] = MTEX(res, 2);
    CR_RES(5);
    gCharRef->tex[22] = MTEX(res, 0);
    gCharRef->tex[23] = MTEX(res, 1);
    gCharRef->tex[21] = MTEX(res, 2);
    gCharRef->tex[24] = MTEX(res, 3);
    CR_RES(10);
    gCharRef->tex[40] = MTEX(res, 0);
    CR_RES(8);
    gCharRef->tex[8] = MTEX(res, 0);
    gCharRef->tex[12] = MTEX(res, 1);
    CR_RES(3);
    gCharRef->tex[37] = MTEX(res, 0);
    gCharRef->tex[38] = MTEX(res, 1);
    CR_RES(14);
    gCharRef->tex[11] = MTEX(res, 0);
    CR_RES(2);
    gCharRef->tex[41] = MTEX(res, 0);
    CR_RES(24);
    gCharRef->tex[25] = MTEX(res, 0);
    CR_RES(7);
    gCharRef->tex[13] = MTEX(res, 0);
    /* One variable carries every table pointer: with the pointers stored directly the four additions come out
       as `addu v1,v1,v0` instead of `addu v0,v1,v0`, and the store to `total` has to sit between the last
       computation and its store. */
    table = (s32 *)MPACK_AT(gCharRef->res, 26);
    gCharRef->commentTbl = table;
    table = (s32 *)MPACK_AT(gCharRef->res, 28);
    gCharRef->commentNumTbl = table;
    table = (s32 *)MPACK_AT(gCharRef->res, 27);
    gCharRef->poseTbl = table;
    table = (s32 *)MPACK_AT(gCharRef->res, 17);
    gCharRef->total = CHARREF_CHARA_MAX;
    gCharRef->charaTbl = table;
    gCharRef->imageFile = Heap_Alloc(CHARREF_IMAGE_SIZE, 0x40, 0, 2);
    gCharRef->imageRes = Heap_Alloc(0x20800, 0x20, 0, 2);
    File_LoadSync(CHARREF_IMAGE_FILE, gCharRef->imageFile, CHARREF_IMAGE_SIZE);
    Sprite_Unpack(gCharRef->imageFile, gCharRef->imageRes, NULL);
    res = gCharRef->imageRes;
    Res_RelocateOffsets(&res, res, res);
    gCharRef->tex[2] = MTEX(res, 0);
    for (i = 0; i < 5; i++) {
        gCharRef->nameText[i] = MPACK_AT(gCharRef->res, 22);
        gCharRef->formText[i] = MPACK_AT(gCharRef->res, 23);
    }
    gCharRef->text[0] = MPACK_AT(gCharRef->res, 22);
    gCharRef->text[1] = MPACK_AT(gCharRef->res, 23);
    gCharRef->text[2] = MPACK_AT(gCharRef->res, 25);
    gCharRef->text[3] = MPACK_AT(gCharRef->res, 25);
    TextBox_Init(&gCharRef->box[CHARREF_BOX_NAME], gCharRef->text[0], 2);
    TextBox_Init(&gCharRef->box[CHARREF_BOX_FORM], gCharRef->text[1], 4);
    TextBox_Init(&gCharRef->box[CHARREF_BOX_VOICE], gCharRef->text[2], 2);
    TextBox_Init(&gCharRef->box[CHARREF_BOX_PROFILE], gCharRef->text[3], 0);
    TextBox_SetRect(&gCharRef->box[CHARREF_BOX_PROFILE], 0, 0x200, 0x128, 0x198);
    for (i = 0; i < 5; i++) {
        TextBox_Init(&gCharRef->box[CHARREF_BOX_LIST_NAME + i], gCharRef->nameText[i], 2);
        TextBox_SetRect(&gCharRef->box[CHARREF_BOX_LIST_NAME + i], 0, 0x200, 0x49, 0x135);
        TextBox_Init(&gCharRef->box[CHARREF_BOX_LIST_FORM + i], gCharRef->formText[i], 4);
        TextBox_SetRect(&gCharRef->box[CHARREF_BOX_LIST_FORM + i], 0, 0x200, 0x49, 0x135);
    }
    for (i = 0; i < CHARREF_BOX_NUM; i++) {
        TextBox_SetUnk80(&gCharRef->box[i], 1);
    }
    gCharRef->subtitles = MPACK_AT(gCharRef->res, 20);
    Flash_Create(&gCharRef->flash[0], MPACK_AT(gCharRef->res, 1), gCharRef->tex);
    Flash_Play(&gCharRef->flash[0], 1);
    Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_list_in", 1);
    CR_RES(4);
    IconWin_Init(MPACK_AT(gCharRef->res, 19), res);
    IconWin_Open();
    gCharRef->msgText = MPACK_AT(gCharRef->res, 21);
    MsgWin_Init(MPACK_AT(gCharRef->res, 18), gCharRef->msgText, 0, (s32)gCharRef->unk150);
    MsgWin_Open();
    ChrView_Init();
    gCharRef->state = CHARREF_ST_INTRO;
    gCharRef->loadState = CHARREF_LOAD_SHOWN;
    gCharRef->imageAlpha = 1.0f;
    gCharRef->commentBase = 9;
    gCharRef->voiceLine = -1;
    gCharRefState[CHARREF_ST_INTRO] = CharRef_StateIntro;
    gCharRefState[CHARREF_ST_LIST] = CharRef_StateList;
    gCharRefState[CHARREF_ST_DETAILS] = CharRef_StateDetails;
    gCharRefState[CHARREF_ST_PROFILE] = CharRef_StateProfile;
    gCharRefState[CHARREF_ST_VOICE] = CharRef_StateVoice;
    gCharRefState[CHARREF_ST_COMMENT] = CharRef_StateComment;
    gCharRefState[CHARREF_ST_COSTUME] = CharRef_StateCostume;
    gCharRefState[CHARREF_ST_VIEW] = CharRef_StateView;
    gCharRefState[CHARREF_ST_VIEW_WAIT] = CharRef_StateViewWait;
    CharRef_BuildList();
}

#ifdef PORT
extern void Port_MenuScene3D(int on); /* port/src/headless.c */
s32 Port_View4On(void); /* (part 193, testing: BT3_VIEW4, the 4-model viewer prototype at the end of this file) */
s32 Port_View4Run(s32 section);
#endif

/* Runs the screen until its fade out is over and the picture loader is idle; returns 0. */
s32 CharRef_Run(s32 section) {
#ifdef PORT
    if (Port_View4On()) {
        return Port_View4Run(section);
    }
#endif
    CharRef_Init(section);
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        CharRef_UpdateImage();
        Gfx_BeginFrame();
        Pad_Update();
        Snd_Update();
        ColorFade_Update();
#ifdef PORT
        /* The model viewer is a 3D scene, not a page composed for 4:3: in a picture wider than 4:3 it is shown as a
           fight is, with the wider view, and not stretched like the menus around it. */
        Port_MenuScene3D(gCharRef->state == CHARREF_ST_VIEW);
#endif
        if (gCharRef->state == CHARREF_ST_VIEW) {
            ChrView_Update();
        } else {
            CharRef_Draw();
        }
        File_Stub264D90();
        Gfx_EndFrame(1);
        Dma_Flush();
        switch (gCharRef->state) {
        case CHARREF_ST_LEAVE:
            if (ColorFade_IsFadingOut()) {
                Voice_FadeOutStep(0);
                Bgm_FadeOutStep();
            } else if (ColorFade_IsOutDone()) {
                if (gCharRef->loadState == CHARREF_LOAD_SHOWN) {
                    goto done;
                }
                CharRef_UpdateImage();
            }
            break;
        default:
            if (!(gProgress->flags & MPROG_FREEZE)) {
                gCharRefState[gCharRef->state]();
            }
            break;
        }
    }
done:
#ifdef PORT
    Port_MenuScene3D(0);
#endif
    Dma_ResetBuffers();
    CharRef_Term();
    return 0;
}

/* The clip of list row / details plate `n` + 1. */
#define CR_PLATE2(n) sprintf(name, "mc_menu_plate2_%d", n)

/* Draws the background and the movie with everything that depends on the state, the windows and the fade. */
void CharRef_Draw(void) {
    MFlashRef ref;
    MFlashRef refEye;
    MFlashRef refMouth;
    char name[64];
    MFlashUv uv;
    MFlash *flash = &gCharRef->flash[0];
    s32 state = gCharRef->state;
    s32 pose = gCharRef->pose;
    s32 chara = gCharRef->entry[gCharRef->cursor].chara;
    s32 line;
    s32 next;
    s32 c;
    s32 i;
    s32 n;
    s32 y;
    s16 tex;   /* s16: as s32 the `& 1` is followed by a 16-bit zero extension */
    f32 scale;
    MChrTblEntry *tbl;

    Job_Run();
#ifdef PORT
    /* widescreen menus: this screen's page, its backdrop filling the width; a character's own pages (53) as one
       page in the middle, the picture, the panel and the window of the introduction together */
    Port_MenuPage(state == CHARREF_ST_INTRO || state == CHARREF_ST_LIST || state == CHARREF_ST_LEAVE ? 17 : 53);
    Port_MenuFill(1);
    Sprite_DrawPicture(gCharRef->bg, 0, 0, 0x80);
    Port_MenuFill(0);
#else
    Sprite_DrawPicture(gCharRef->bg, 0, 0, 0x80);
#endif
    Flash_Advance(&gCharRef->flash[0]);
    if (pose) {
        gCharRef->tex[32] = gCharRef->tex[43];
    } else {
        gCharRef->tex[32] = gCharRef->tex[42];
    }
    Flash_FindLabel(flash, NULL, pose ? "mc_guide_b_chichi_eye" : "mc_guide_a_chichi_eye", &refEye);
    FlashAnim_Blink(flash, &refEye, &gCharRef->blink, 0);
    Flash_FindLabel(flash, NULL, pose ? "mc_guide_b_chichi_mouth" : "mc_guide_a_chichi_mouth", &refMouth);
    FlashAnim_Talk(flash, &refMouth, &gCharRef->talk, 0);
    Flash_FindLabel(flash, NULL, !pose ? "mc_guide_b_chichi_mouth" : "mc_guide_a_chichi_mouth", &ref);
    Flash_ClipSetFlags(flash, &ref, 2, 0);
    Flash_FindLabel(flash, NULL, !pose ? "mc_guide_b_chichi_eye" : "mc_guide_a_chichi_eye", &ref);
    Flash_ClipSetFlags(flash, &ref, 2, 0);
    Flash_FindLabel(flash, NULL, "mc_name_text_1", &ref);
    TextBox_AttachLine(flash, &ref, 0, 0, chara, &gCharRef->box[CHARREF_BOX_NAME]);
    Flash_FindLabel(flash, NULL, "mc_form_text_1", &ref);
    TextBox_AttachLine(flash, &ref, 0, 0, chara, &gCharRef->box[CHARREF_BOX_FORM]);
    Flash_FindLabel(flash, NULL, "mc_voice_text_1", &ref);
    line = chara * 2;
    TextBox_AttachLine(flash, &ref, 0, 0, line, &gCharRef->box[CHARREF_BOX_VOICE]);
    CR_PLATE2(1);
    Flash_FindLabel(flash, NULL, name, &ref);
    Flash_ClipSetCallbackA(flash, &ref, state == CHARREF_ST_LIST ? CharRef_ScissorOn : NULL, NULL);
    Flash_ClipSetCallbackB(flash, &ref, CharRef_ScissorOff, NULL);
    CR_PLATE2(4);
    Flash_FindLabel(flash, NULL, name, &ref);
    Flash_ClipSetCallbackA(flash, &ref, state == CHARREF_ST_LIST ? CharRef_ScissorOn : NULL, NULL);
    Flash_ClipSetCallbackB(flash, &ref, CharRef_ScissorOff, NULL);
    CR_PLATE2(5);
    Flash_FindLabel(flash, NULL, name, &ref);
    Flash_ClipSetCallbackA(flash, &ref, state == CHARREF_ST_LIST ? CharRef_ScissorOn : NULL, NULL);
    Flash_ClipSetCallbackB(flash, &ref, CharRef_ScissorOff, NULL);
    for (i = 0; i < 5; i++) {
        n = gCharRef->cursor - gCharRef->row + i;
        if (n > gCharRef->count - 1) {
            n -= gCharRef->count;
        } else {
            n += (n < 0) * gCharRef->count;
        }
        CR_PLATE2(i + 1);
        Flash_FindLabel(flash, name, "mc_name_text", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gCharRef->entry[n].chara, &gCharRef->box[CHARREF_BOX_LIST_NAME + i]);
        CR_PLATE2(i + 1);
        Flash_FindLabel(flash, name, "mc_form_text", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gCharRef->entry[n].chara, &gCharRef->box[CHARREF_BOX_LIST_FORM + i]);
    }
    if (gCharRef->scrollDir == 4) {
        n = gCharRef->cursor - gCharRef->row - 1;
        if (gCharRef->cursor < 3) {
            n = gCharRef->count + gCharRef->cursor - 4;
        }
        CR_PLATE2(i);
        Flash_FindLabel(flash, name, "mc_name_text", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gCharRef->entry[n].chara, &gCharRef->box[CHARREF_BOX_LIST_NAME + 4]);
        CR_PLATE2(i);
        Flash_FindLabel(flash, name, "mc_form_text", &ref);
        TextBox_AttachLine(flash, &ref, 0, 0, gCharRef->entry[n].chara, &gCharRef->box[CHARREF_BOX_LIST_FORM + 4]);
    }
    uv.x0 = 0;
    uv.x1 = 0x100;
    for (i = 0; i < 5; i++) {
        uv.y0 = i * 0x20;
        uv.y1 = i * 0x20 + 0x20;
        sprintf(name, "mc_menu_plate_%d", i + 1);
        Flash_FindLabel(flash, name, "mc_menu_text_off", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_FindLabel(flash, name, "mc_menu_text_on", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
    }
    if (gCharRef->flags & CHARREF_IMAGE_READY) {
        gCharRef->imageAlpha += 0.075f;
        if (gCharRef->imageAlpha >= 1.0f) {
            gCharRef->imageAlpha = 1.0f;
        }
    } else {
        gCharRef->imageAlpha = 0.0f;
    }
    Flash_FindLabel(flash, NULL, "mc_single_chara_l", &ref);
    Flash_ClipSetAlpha(flash, &ref, gCharRef->imageAlpha);
    uv.y0 = 0;
    uv.x0 = 0x20;
    uv.y1 = 0x20;
    uv.x1 = 0x40;
    Flash_FindLabel(flash, NULL, "mc_yajirusi_icon_right", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    uv.y0 = 0x20;
    uv.y1 = 0x40;
    Flash_FindLabel(flash, NULL, "mc_yajirusi_icon_down", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    uv.x0 = 0;
    uv.x1 = 0x20;
    Flash_FindLabel(flash, NULL, "mc_yajirusi_icon_up", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    scale = 4.0f / (f32)gCharRef->count * 7.0f;
    y = (gCharRef->cursor - gCharRef->row) * 0xE0 / gCharRef->count;
    if (y < 0) {
        y = 0;
    } else if (y > 0xDA) {
        y = 0xDA;
    }
    Flash_FindLabel(flash, NULL, "mc_scroll_bar_point", &ref);
    Flash_ClipSetScale(flash, &ref, 1.0f, scale);
    Flash_ClipSetOffset(flash, &ref, 0, y);
    c = gCharRef->costume + 1;
    switch (c) {
    case 0:
        uv.y0 = 0;
        uv.y1 = c + 0x20;
        uv.x0 = 0;
        uv.x1 = c + 0x20;
        break;
    case 1:
        uv.y0 = 0;
        uv.y1 = 0x20;
        uv.x0 = 0x20;
        uv.x1 = 0x40;
        break;
    case 2:
        uv.y0 = 0;
        uv.y1 = 0x20;
        uv.x0 = 0x40;
        uv.x1 = 0x60;
        break;
    case 3:
        uv.y0 = 0;
        uv.y1 = 0x20;
        uv.x0 = 0x60;
        uv.x1 = 0x80;
        break;
    }
    sprintf(name, "mc_menu_plate_%d", 5);
    Flash_FindLabel(flash, name, "mc_num", &ref);
    Flash_ClipSetUv(flash, &ref, &uv);
    tbl = (MChrTblEntry *)MPACK_AT(gCommonRes->data[2], 1);
    tex = (tbl[gCharRef->entry[gCharRef->cursor].chara].flags ^ 1) & 1;
    Flash_FindLabel(flash, NULL, "mc_ch_base_1", &ref);
    Flash_ClipSetTex(flash, &ref, tex);
    if (gCharRef->pageDir) {
        y = gCharRef->cursor - 1;
    } else {
        y = gCharRef->cursor + 1;
    }
    next = gCharRef->entry[y].chara;
    if (y >= gCharRef->count) {
        next = gCharRef->entry[0].chara;
    } else if (y < 0) {
        next = gCharRef->entry[gCharRef->count - 1].chara;
    }
    tex = (tbl[next].flags ^ 1) & 1;
    Flash_FindLabel(flash, NULL, "mc_ch_base_2", &ref);
    Flash_ClipSetTex(flash, &ref, tex);
    Flash_FindLabel(flash, NULL, "mc_ch_base_3", &ref);
    Flash_ClipSetTex(flash, &ref, tex);
    if (state == CHARREF_ST_PROFILE) {
        Flash_FindLabel(flash, NULL, "mc_yajirusi_icon_up", &ref);
        Flash_ClipSetFlags(flash, &ref, 2, gCharRef->scroll > 0);
        Flash_FindLabel(flash, NULL, "mc_yajirusi_icon_down", &ref);
        Flash_ClipSetFlags(flash, &ref, 2, gCharRef->scroll < gCharRef->textHeight - 0x6E);
    }
    for (i = 0; i < CHARREF_FLASH_NUM; i++) {
        Flash_Draw(&gCharRef->flash[i]);
    }
    Flash_FindLabel(flash, NULL, "mc_dammy_text", &ref);
    TextBox_AttachLine(flash, &ref, 0, -gCharRef->scroll, line + 1, &gCharRef->box[CHARREF_BOX_PROFILE]);
    IconWin_Draw();
    if (state == CHARREF_ST_INTRO || state == CHARREF_ST_LIST || state == CHARREF_ST_LEAVE) {
        MsgWin_Draw(0, 0, gCharRef->voiceLine);
    } else if (state == CHARREF_ST_DETAILS) {
        if (gCharRef->prevState == CHARREF_ST_LIST) {
            MsgWin_Draw(0, 0, gCharRef->voiceLine);
        } else {
            MsgWin_Draw(0, 0, gCharRef->voiceLine + gCharRef->commentBase + gCharRef->comment);
        }
    } else {
        MsgWin_Draw(0, 0, gCharRef->voiceLine + gCharRef->commentBase + gCharRef->comment);
    }
    ColorFade_Draw();
#ifdef PORT
    Port_MenuPage(0);
#endif
}

/* State 0: waits for the movie's intro, then lights the cursor row and greets. */
void CharRef_StateIntro(void) {
    if (gCharRef->flash[0].flags & MFLASH_PAD) {
        CharRef_ClipGoto(0, 0, "fl_on_start");
        gCharRef->state = CHARREF_ST_LIST;
        gCharRef->voiceLine = 0;
        Voice_PlayWithSubtitle(gCharRef->subtitles, CHARREF_VOICE_BASE, gCharRef->voiceLine);
    }
}

/* State 1, the list: up / down one character, left / right four, confirm opens the details, cancel leaves. */
void CharRef_StateList(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gameRepeat & PADG_UP) {
        CharRef_ClipGoto(0, 0, "fl_off_start");
        if (--gCharRef->row < 0) {
            gCharRef->row = 0;
            gCharRef->scrollDir = 8;
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_list_down", 1);
        }
        if (--gCharRef->cursor < 0) {
            gCharRef->cursor = gCharRef->count - 1;
        }
        CharRef_ClipGoto(0, 0, "fl_on_start");
        Snd_PlaySe(1, 0);
        gCharRef->idle = 0;
    } else if (gPad[0].gameRepeat & PADG_DOWN) {
        CharRef_ClipGoto(0, 0, "fl_off_start");
        if (++gCharRef->row >= CHARREF_ROWS) {
            gCharRef->row = CHARREF_ROWS - 1;
            gCharRef->scrollDir = 4;
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_list_up", 1);
        }
        if (++gCharRef->cursor > gCharRef->count - 1) {
            gCharRef->cursor = 0;
        }
        CharRef_ClipGoto(0, 0, "fl_on_start");
        Snd_PlaySe(1, 0);
        gCharRef->idle = 0;
    } else if (gPad[0].gameRepeat & PADG_LEFT) {
        gCharRef->cursor -= 4;
        if (gCharRef->cursor < 0) {
            gCharRef->cursor = gCharRef->count - 1;
        }
        Snd_PlaySe(1, 0);
        gCharRef->idle = 0;
    } else if (gPad[0].gameRepeat & PADG_RIGHT) {
        gCharRef->cursor += 4;
        if (gCharRef->cursor > gCharRef->count - 1) {
            gCharRef->cursor = 0;
        }
        Snd_PlaySe(1, 0);
        gCharRef->idle = 0;
    } else if (gPad[0].gamePressed & PADG_CROSS) {
        CharRef_ClipGoto(0, 0, "fl_ok");
        gCharRef->prevState = gCharRef->state;
        gCharRef->state = CHARREF_ST_DETAILS;
        MsgWin_Close();
        IconWin_Close();
        CharRef_ClipGoto(0, 1, "fl_on_start");
        CharRef_ChangeImage();
        Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_details_in", 1);
        gCharRef->idle = 0;
        Snd_PlaySe(1, 1);
        if (Voice_GetStat(0) != MVOICE_IDLE) {
            Voice_StopWithLip();
        }
    } else if (gPad[0].gamePressed & PADG_TRIANGLE) {
        ColorFade_StartOut(0, 0, 0, 0x14);
        gCharRef->state = CHARREF_ST_LEAVE;
        gCharRef->idle = 0;
        Snd_PlaySe(1, 2);
    } else if (Voice_GetStat(0) == MVOICE_IDLE) {
        gCharRef->idle++;
        if (gCharRef->idle > 300) {
            gCharRef->idle = 0;
            while (1) {
                gCharRef->voiceLine = Rand_Range(7) + 2;
                if (gCharRef->voiceLine != gCharRef->lastLine) {
                    gCharRef->lastLine = gCharRef->voiceLine;
                    break;
                }
            }
            Voice_PlayWithSubtitle(gCharRef->subtitles, CHARREF_VOICE_BASE, gCharRef->voiceLine);
        }
    }
}

/* Starts line gCharRef->comment of the current character's comment and shows the pose that goes with it. */
#define CR_SAY_COMMENT() \
    gCharRef->pose = gCharRef->poseTbl[gCharRef->commentBase + gCharRef->comment - 9]; \
    Voice_PlayWithSubtitle(gCharRef->subtitles, CHARREF_VOICE_BASE, \
                           gCharRef->voiceLine + gCharRef->commentBase + gCharRef->comment)

/* State 2, the details menu: up / down the four items, left / right the previous / next character. */
void CharRef_StateDetails(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gameRepeat & PADG_UP) {
        CharRef_ClipGoto(0, 1, "fl_off_start");
        if (--gCharRef->menuCursor < 0) {
            gCharRef->menuCursor = 3;
        }
        CharRef_ClipGoto(0, 1, "fl_on_start");
        Snd_PlaySe(1, 0);
    } else if (gPad[0].gameRepeat & PADG_DOWN) {
        CharRef_ClipGoto(0, 1, "fl_off_start");
        if (++gCharRef->menuCursor >= 4) {
            gCharRef->menuCursor = 0;
        }
        CharRef_ClipGoto(0, 1, "fl_on_start");
        Snd_PlaySe(1, 0);
    } else if (gPad[0].gameRepeat & PADG_LEFT) {
        if (--gCharRef->cursor < 0) {
            gCharRef->cursor = gCharRef->count - 1;
        }
        gCharRef->pageDir = 0;
        Snd_PlaySe(1, 0);
        Flash_GotoLabel(&gCharRef->flash[0], "fl_page_down", 1);
        CharRef_ChangeImage();
    } else if (gPad[0].gameRepeat & PADG_RIGHT) {
        if (++gCharRef->cursor > gCharRef->count - 1) {
            gCharRef->cursor = 0;
        }
        gCharRef->pageDir = 1;
        Snd_PlaySe(1, 0);
        Flash_GotoLabel(&gCharRef->flash[0], "fl_page_up", 1);
        CharRef_ChangeImage();
    } else if (gPad[0].gamePressed & PADG_CROSS) {
        CharRef_ClipGoto(0, 1, "fl_ok");
        if (gCharRef->menuCursor == 0) {
            gCharRef->scroll = 0;
            CharRef_MeasureText();
            gCharRef->state = CHARREF_ST_PROFILE;
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_1_in", 1);
        } else if (gCharRef->menuCursor == 1) {
            Voice_PlayChara(0, gCharRef->entry[gCharRef->cursor].chara, rand() % 2);
            gCharRef->state = CHARREF_ST_VOICE;
            Flash_GotoLabel(&gCharRef->flash[0], "fl_voise_in", 1);
        } else if (gCharRef->menuCursor == 2) {
            gCharRef->voiceLine = 0;
            gCharRef->commentBase = 9;
            gCharRef->commentBase += gCharRef->entry[gCharRef->cursor].commentLine;
            gCharRef->comment = 0;
            gCharRef->state = CHARREF_ST_COMMENT;
            MsgWin_SetSide(1);
            MsgWin_Open();
            CR_SAY_COMMENT();
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chichi_comment_in", 1);
        } else {
            gCharRef->costume = 0;
            gCharRef->menuCursor = 5;
            CharRef_ClipGoto(0, 1, "fl_off_start");
            CharRef_ClipGoto(0, 2, "fl_on_start");
            gCharRef->state = CHARREF_ST_COSTUME;
            Flash_GotoLabel(&gCharRef->flash[0], "fl_model_view_in", 1);
        }
        Snd_PlaySe(1, 1);
    } else if (gPad[0].gamePressed & PADG_TRIANGLE) {
        MsgWin_SetSide(0);
        Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_details_cancel", 1);
        CharRef_ClipGoto(0, 1, "fl_off_start");
        gCharRef->menuCursor = 0;
        MsgWin_Open();
        IconWin_Open();
        gCharRef->state = CHARREF_ST_LIST;
        gCharRef->pose = 0;
        Voice_PlayWithSubtitle(gCharRef->subtitles, CHARREF_VOICE_BASE, 1);
        Snd_PlaySe(1, 2);
        gCharRef->voiceLine = 1;
    }
}

/* State 3, the profile: up / down scroll the text while held, cancel goes back. */
void CharRef_StateProfile(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gameHeld & PADG_UP) {
        if (gCharRef->scroll > 0) {
            gCharRef->scroll -= 2;
        }
    } else if (gPad[0].gameHeld & PADG_DOWN) {
        if (!(gCharRef->textHeight - 0x6E < gCharRef->scroll)) {
            gCharRef->scroll += 2;
        }
    } else if (gPad[0].gamePressed & PADG_TRIANGLE) {
        Flash_GotoLabel(&gCharRef->flash[0], "fl_chara_1_out", 1);
        CharRef_ClipGoto(0, 1, "fl_on_start");
        gCharRef->state = CHARREF_ST_DETAILS;
        Snd_PlaySe(1, 2);
    }
}

/* State 4, the voice sample: confirm plays one of the character's two lines again, cancel goes back. */
void CharRef_StateVoice(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gamePressed & PADG_CROSS) {
        Voice_Stop(0);
        Voice_PlayChara(0, gCharRef->entry[gCharRef->cursor].chara, rand() % 2);
    }
    if (gPad[0].gamePressed & PADG_TRIANGLE) {
        Flash_GotoLabel(&gCharRef->flash[0], "fl_voise_out", 1);
        CharRef_ClipGoto(0, 1, "fl_on_start");
        gCharRef->state = CHARREF_ST_DETAILS;
        Snd_PlaySe(1, 2);
        Voice_Stop(0);
    }
}

/* State 5, the guide's comment: each line follows the last by itself or on confirm; cancel goes back. */
void CharRef_StateComment(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (Voice_GetStat(0) == MVOICE_IDLE) {
        if (gCharRef->comment < gCharRef->entry[gCharRef->cursor].commentNum - 1) {
            gCharRef->comment++;
            CR_SAY_COMMENT();
        } else {
            MsgWin_Close();
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chichi_comment_out", 1);
            CharRef_ClipGoto(0, 1, "fl_on_start");
            gCharRef->prevState = gCharRef->state;
            gCharRef->state = CHARREF_ST_DETAILS;
            Snd_PlaySe(1, 2);
        }
    } else if (gPad[0].gamePressed & PADG_CROSS) {
        if (gCharRef->comment < gCharRef->entry[gCharRef->cursor].commentNum - 1) {
            gCharRef->comment++;
            gCharRef->pose = gCharRef->poseTbl[gCharRef->commentBase + gCharRef->comment - 9];
            Snd_PlaySe(1, 1);
            Voice_PlayWithSubtitle(gCharRef->subtitles, CHARREF_VOICE_BASE,
                                   gCharRef->voiceLine + gCharRef->commentBase + gCharRef->comment);
        } else {
            MsgWin_Close();
            Flash_GotoLabel(&gCharRef->flash[0], "fl_chichi_comment_out", 1);
            CharRef_ClipGoto(0, 1, "fl_on_start");
            gCharRef->prevState = gCharRef->state;
            gCharRef->state = CHARREF_ST_DETAILS;
            Snd_PlaySe(1, 1);
            Voice_StopWithLip();
        }
    } else if (gPad[0].gamePressed & PADG_TRIANGLE) {
        MsgWin_Close();
        Flash_GotoLabel(&gCharRef->flash[0], "fl_chichi_comment_out", 1);
        CharRef_ClipGoto(0, 1, "fl_on_start");
        gCharRef->prevState = gCharRef->state;
        gCharRef->state = CHARREF_ST_DETAILS;
        Voice_StopWithLip();
        Snd_PlaySe(1, 2);
    }
}

/* State 6, the costume choice before the model viewer: up / down, confirm shows the model, cancel goes back. */
void CharRef_StateCostume(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gamePressed & PADG_UP) {
        if (--gCharRef->costume < 0) {
            gCharRef->costume = ChrTbl_WrapCostume(gCharRef->entry[gCharRef->cursor].chara, NULL) - 1;
        }
        Snd_PlaySe(1, 0);
    } else if (gPad[0].gamePressed & PADG_DOWN) {
        if (++gCharRef->costume > ChrTbl_WrapCostume(gCharRef->entry[gCharRef->cursor].chara, NULL) - 1) {
            gCharRef->costume = 0;
        }
        Snd_PlaySe(1, 0);
    } else if (gPad[0].gamePressed & PADG_CROSS) {
        CharRef_ClipGoto(0, 2, "fl_ok");
        gCharRef->state = CHARREF_ST_VIEW_WAIT;
        ChrView_Show(gCharRef->entry[gCharRef->cursor].chara, gCharRef->costume, 0);
        Snd_PlaySe(1, 1);
    } else if (gPad[0].gamePressed & PADG_TRIANGLE) {
        CharRef_ClipGoto(0, 2, "fl_off_start");
        gCharRef->menuCursor = 3;
        Flash_GotoLabel(&gCharRef->flash[0], "fl_model_view_out", 1);
        CharRef_ClipGoto(0, 1, "fl_on_start");
        gCharRef->state = CHARREF_ST_DETAILS;
        Snd_PlaySe(1, 2);
    }
}

/* State 7, the model viewer (CharRef_Run runs ChrView_Update instead of the screen): cancel closes it. */
void CharRef_StateView(void) {
    if (!(gCharRef->flash[0].flags & MFLASH_PAD)) {
        return;
    }
    if (gPad[0].gamePressed & PADG_TRIANGLE) {
        ChrView_Hide();
        CharRef_ClipGoto(0, 2, "fl_on_start");
        gCharRef->state = CHARREF_ST_COSTUME;
        Snd_PlaySe(1, 2);
    }
}

/* State 8: waits until the model is loaded and shown. */
void CharRef_StateViewWait(void) {
    if (gCharRef->flash[0].flags & MFLASH_PAD) {
        if (ChrView_IsVisible()) {
            gCharRef->state = CHARREF_ST_VIEW;
        }
    }
}

/* Sends a plate to a label: kind 0 the list row under the cursor, 1 the details item, 2 the fifth plate. */
void CharRef_ClipGoto(s32 unused, s32 kind, char *label) {
    MFlashRef ref;
    char name[64];
    MFlash *flash = &gCharRef->flash[0];

    switch (kind) {
    case 1:
        sprintf(name, "mc_menu_plate_%d", gCharRef->menuCursor + 1);
        break;
    case 0:
        sprintf(name, "mc_menu_plate2_%d", gCharRef->row + 1);
        break;
    case 2:
        sprintf(name, "mc_menu_plate_%d", 5);
        break;
    }
    Flash_FindLabel(flash, NULL, name, &ref);
    Flash_ClipGotoLabel(flash, &ref, label);
}

/* Lists the unlocked characters in the order of the pack's table. */
void CharRef_BuildList(void) {
    CharRefEntry *prev = NULL;
    s32 i = 0;
    s32 n;
    s32 chara;
    s32 line;
    s32 num;
    s32 page;

    gCharRef->count = 0;
    gCharRef->head = NULL;
    memset(gCharRef->entry, 0, sizeof(gCharRef->entry));
    n = 0;
    for (; i < gCharRef->total; i++) {
        chara = gCharRef->charaTbl[i];
        line = gCharRef->commentTbl[i];
        num = gCharRef->commentNumTbl[i];
        if (chara < 0) {
            continue;
        }
        /* The quotient is never used: only the divide-by-zero check of the division is left in the code, once
           in each arm (dividend and operator are a guess; the divisor is a variable holding 3). */
        if (!(s32)((gSaveData->charaBits[chara >> 6] >> (chara - ((chara >> 6) << 6))) & 1)) {
            s32 perPage = 3;

            page = i / perPage;
            continue;
        }
        {
            s32 perPage = 3;

            page = i / perPage;
        }
        if (gCharRef->head == NULL) {
            gCharRef->head = &gCharRef->entry[n];
        }
        gCharRef->entry[n].prev = prev;
        gCharRef->entry[n].chara = chara;
        gCharRef->entry[n].commentLine = line;
        gCharRef->entry[n].commentNum = num;
        gCharRef->count++;
        if (prev != NULL) {
            prev->next = &gCharRef->entry[n];
        }
        prev = &gCharRef->entry[n];
        n++;
    }
}

/* Measures the current character's profile text for the scroll limit. */
void CharRef_MeasureText(void) {
    CharRefEntry *e = gCharRef->head;
    s32 i;

    for (i = 0; i < gCharRef->cursor; i++) {
        e = e->next;
    }
    gCharRef->textHeight = Font_GetHeight((u16 *)MPACK_AT(gCharRef->text[3], e->chara * 2 + 2)) + 4;
}

/* One step of the large picture's background loader (the same machine as ModeMenu_UpdateImage). */
void CharRef_UpdateImage(void) {
    MTexRes *res;
    CharRefEntry *e;
    s32 i;

    switch (gCharRef->loadState) {
    case CHARREF_LOAD_SHOWN:
        if (gCharRef->flags & CHARREF_IMAGE_CHANGE) {
            gCharRef->loadState = CHARREF_LOAD_RESTART;
        }
        break;
    case CHARREF_LOAD_RESTART:
        if (gCharRef->flags & CHARREF_IMAGE_CHANGE) {
            gCharRef->flags ^= CHARREF_IMAGE_CHANGE;
        }
        gCharRef->loadState = CHARREF_LOAD_REQUEST;
        break;
    case CHARREF_LOAD_REQUEST:
        e = gCharRef->head;
        for (i = 0; i < gCharRef->cursor; i++) {
            e = e->next;
        }
        File_CancelRequests();
        File_Request(e->chara + CHARREF_IMAGE_FILE, gCharRef->imageFile, CHARREF_IMAGE_SIZE);
        gCharRef->loadState = CHARREF_LOAD_READ;
        break;
    case CHARREF_LOAD_READ:
        if (File_UpdateRequests()) {
            gCharRef->loadState = CHARREF_LOAD_UNPACK;
        }
        break;
    case CHARREF_LOAD_UNPACK:
        res = NULL;
        Sprite_Unpack(gCharRef->imageFile, gCharRef->imageRes, NULL);
        res = gCharRef->imageRes;
        Res_RelocateOffsets(&res, res, res);
        gCharRef->tex[2] = MTEX(res, 0);
        gCharRef->flags |= CHARREF_IMAGE_READY;
        gCharRef->loadState = CHARREF_LOAD_SHOWN;
        break;
    case CHARREF_LOAD_ABORT:
        gCharRef->loadState = CHARREF_LOAD_RESTART;
        break;
    }
}

/* The current character changed: hide the picture, or abort a load in progress, and ask for the new one. */
void CharRef_ChangeImage(void) {
    if (gCharRef->flags & CHARREF_IMAGE_READY) {
        gCharRef->flags ^= CHARREF_IMAGE_READY;
    } else {
        gCharRef->loadState = CHARREF_LOAD_ABORT;
    }
    gCharRef->flags |= CHARREF_IMAGE_CHANGE;
}

/* Clip callback: scissor to the list. */
void CharRef_ScissorOn(void) {
    Sprite_SetScissor(0, 0x200, 0x49, 0x135);
}

/* Clip callback: scissor back to the full screen. */
void CharRef_ScissorOff(void) {
    Sprite_SetScissor(0, 0x1FF, 0, 0x1BF);
}

/* Frees the screen. */
void CharRef_Term(void) {
    s32 i;

    ChrView_Term();
    MsgWin_Term();
    IconWin_Term();
    for (i = 0; i < CHARREF_FLASH_NUM; i++) {
        Flash_Destroy(&gCharRef->flash[i]);
    }
    if (gCharRef->imageFile != NULL) {
        Heap_Free(gCharRef->imageFile);
        gCharRef->imageFile = NULL;
    }
    if (gCharRef->imageRes != NULL) {
        Heap_Free(gCharRef->imageRes);
        gCharRef->imageRes = NULL;
    }
    if (gCharRef->res != NULL) {
        Heap_Free(gCharRef->res);
        gCharRef->res = NULL;
    }
    if (gCharRef != NULL) {
        Heap_Free(gCharRef);
        gCharRef = NULL;
    }
}

#ifdef PORT
/* ===================================================================================================================
 * (part 193, TESTING ONLY: BT3_VIEW4=1) Prototype of the online select's "View 2": a viewer of 4 character models in
 * one fixed scene (team A on the left, team B on the right; leader in front, partner further back), the game's 2D
 * windows drawn over it, two of the four dimmed. NO select: it only MEASURES (load time per model, pools, memory,
 * cost per frame, state). With BT3_VIEW4 unset nothing here runs: CharRef_Run is the game's.
 * (part 194, the user's look at it) The camera higher up and looking down at the four (its point kept; BT3_VIEW4_CAMY /
 * BT3_VIEW4_PITCH); the order by who looks ("me"): on MY team MY character in front and my partner behind, even when I
 * am the partner; on the rival team its leader in front and its partner behind; team A always on the left, team B on
 * the right; only MY partner dimmed (the rivals both in colour).
 *
 * Opened as the character reference (progress mode 60; BT3_MENU_MODE=60 starts there): CharRef_Init is the game's (its
 * windows, and ChrView_Init: the battle object / stage / scene modules a model needs, as the model viewer has them),
 * then this loop runs instead of the screen's. The models are loaded with the viewer's own steps (ChrView_StepLoad),
 * one slot of the four at a time: the model file read into a buffer, BtlObj_Create(3), the model's resting animation
 * 7, hidden 3 frames, then shown in place of the slot's old one. Buffers from the port's presentation region
 * (plat_mem.c Port_ViewAlloc, NOT part of the game's state); BT3_VIEW4_HEAP=1 takes them from the game heap instead
 * (to measure how many fit there). Every variable of this viewer is PORT_HOST (presentation, not the game's state);
 * the dimming is applied to the objects' colour of the view only between building the draw list and drawing, and
 * put back right after.
 *
 * Variables (all testing):
 *   BT3_VIEW4_CHARS=a,b,c,d   character ids of slots 0..3 (0 leader A, 1 leader B, 2 partner A, 3 partner B)
 *   BT3_VIEW4_COS=a,b,c,d     costumes (0..3)            BT3_VIEW4_N=n      slots (4; up to 16 for the pool test:
 *                             measured, a 9th model empties the 512 model nodes and crashes in BtlObjMdl_Init)
 *   BT3_VIEW4_ME=q            my slot (0); online: Port_NetMe(). Me in front of my team, my partner behind and the only
 *                             one dimmed; the rival leader in front, the rival partner behind, both in colour
 *   BT3_VIEW4_CAMY=h          the camera's height over the floor (game units; default 20): it goes up vertically,
 *                             its distance along the floor kept (the layout's camDist x cos pitch: 47.9)
 *   BT3_VIEW4_PITCH=deg       how far down it looks (default: aimed at the layout's point, 0 / 10 high / 0: 11.8 deg); another
 *                             value keeps the camera where it is and moves the point along its view
 *   BT3_VIEW4_DIM=0|1|2       none | half (default; BT3_VIEW4_DIMK=percent, 50) | the game's black silhouette
 *   BT3_VIEW4_PANEL=0|1|2     no 2D (default since part 205: a clean screen) | the game's message and icon windows (the
 *                             title "Character Reference" with its book, the cloud corners, the message window) | + the
 *                             screen's movie
 *   BT3_VIEW4_STAGE=0|1       the viewer's backdrop (file 0x197) drawn (default 1)   BT3_VIEW4_WIDE3D=1  the frame as a fight's
 *   BT3_VIEW4_STEPS=n         loader steps per frame (8)  BT3_VIEW4_HIDE=n  frames hidden after creating (3)
 *   BT3_VIEW4_LAYOUT=lx,lz,px,pz,turn,camDist,camY,pitch   (x100; see kV4Layout; camY / pitch = the point looked at
 *                             and the pitch the camera's floor distance comes from)
 *   BT3_VIEW4_TEST=all[,from,to] | burst,frames | cycles,n | pool   scripted measurements; the program then exits
 *   BT3_VIEW4_STATS=n         a stats line every n frames (0 = only the scripted ones)   BT3_VIEW4_TRACE=0  no load lines
 *   BT3_VIEW4_EXIT=0          after a scripted test, back to the main menu instead of exiting
 *   BT3_VIEW4_YAW=deg         MY model turned from the start (what the right stick does; part 201: only mine, drawing only)
 *   BT3_VIEW4_TAUNT=0         (part 201) no taunt on a new model (to measure the load without it; default 1)
 *   BT3_VIEW4_MAP=s           (testing) start on fight stage s (0..34, e.g. 16 Outer Space) instead of the viewer's
 *                             backdrop (file 0x197); part 205: L2 / R2 = the previous / next of the list (0 the viewer's
 *                             backdrop, 1..35 the stages 0..34), SELECT = the list's line on / off (top of the screen,
 *                             the port's notice line). A stage file is read by the port in pieces of 1 MB a frame
 *                             into the port's view region (not the heap, not the game's file queue), then swapped in
 *                             (BtlStage_Term + StgModel_InitStage) in one frame; no other change while one loads
 *   BT3_VIEW4_MAPTEST=n,f     (testing) the list passed n times, a change every f frames (1 = as fast as it loads),
 *                             then the program exits (BT3_VIEW4_EXIT=0: back to the main menu)
 *   BT3_VIEW4_PLACE=d,y,x,z   (testing, part 207) a kV4MapPlace line (down, yaw, dx, dz; x100) tried on every stage
 *                             but the viewer's backdrop, to measure a stage's values; part 207: the L2 / R2 list leaves
 *                             out the stages the Tag Team menu does not offer (4, 27): 34 entries
 * Keys (controller 1 / keyboard): left / right = character of the chosen slot, up / down = choose the slot, L1 / R1 =
 * costume, X = dim mode, square = 2D panel (part 205: hidden at the start), circle = backdrop, right stick = turn MY model
 * (part 201), L2 / R2 = previous / next stage of the list (part 205), SELECT = its line on / off, triangle = leave.
 * (part 201) Every new model (a character change, the four on entering) plays its taunt once (battle motion 0x185 of its
 * first animation file: only that motion, read by the port and decoded into the port's region, V4_LoadTaunt),
 * then its resting animation in a loop again, blended in over 0.2 s.
 * =================================================================================================================== */
#define V4_HOST __attribute__((section(".porthst")))
#define V4_MAX 16
#define V4_CHARAS 161
#define V4_MODEL_SIZE 0xCE000 /* CHRVIEW_MODEL_SIZE: the largest model file is 841,984 bytes */
/* (part 201) the taunt: battle motion 0x185 (action 0x43, btl_act_c.c), entry 0x186 of the character's first battle
   animation file 0x598 + id x 10 (BtlObj_BindTables: anims[i] = entry i + 1), byte-pair packed (Bpe_Decode); decoded
   into a buffer of the fighters' decode size (BOBJ_WORK_LAYER_SIZE) */
#define V4_TAUNT 0x185
/* (part skincel13, the shop's pictures) BT3_VIEW4_MOTION=<battle motion> plays that motion of the first animation file
   instead of the taunt: 384 (0x180) the entrance / intro, 386 (0x182) the win pose; unset: the taunt, as before */
static s32 sV4Motion V4_HOST = V4_TAUNT;
/* (part skincel13) BT3_VIEW4_TESTCOS=<0..3>: the costume BT3_VIEW4_TEST=all shows (default 0, the first) */
static s32 sV4TestCos V4_HOST;
/* the object's animation player (BobjObj.anim): 0xB40 in the console's object, 0xA0 further on in the port's (its
   draw state grew by two views, bobj_a.h); its fields: layer[0].data + 0, .length + 4, .id + 8, .cursor + 0xA,
   manual + 0x130, mode + 0x134, frame + 0x138, prevFrame + 0x13C, step + 0x140 */
#define V4_AP (0xB40 + 0xA0)
#define V4_TAUNT_SIZE 0xC000
extern long Port_GameFileSize(int id);
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes); /* plat_file.c */
extern void *Bpe_Decode(void *src, void *dst, s32 *rawSize);
extern void BtlObjAnim_StartBlend(u8 *obj, f32 seconds);
#define V4_OBJ_POS(o) ((f32 *)((o) + 0x950))
#define V4_OBJ_ROT(o) ((f32 *)((o) + 0x960))
#define V4_OBJ_SCALE(o) (*(f32 *)((o) + 0xA20))
#define V4_OBJ_FLAGS(o) (*(u32 *)((o) + 0xA40))
#define V4_OBJ_COLOR(o) ((f32 *)((o) + 0xA70)) /* state.views[0].color (BtlObjState at 0xA40, views at + 0x10) */

extern int printf(const char *, ...);
extern int Port_ViewEnv(const char *name, int def); /* port/src/plat_mem.c */
extern int Port_ViewEnvList(const char *name, int *out, int max);
extern int Port_ViewEnvTest(int *args, int max);
extern void Port_HeapCheck(const char *where); /* src/sys/heap.c: with BT3_HEAP_CHECK the heap is walked, damage reported */
extern void exit(int);
extern unsigned Port_ViewAlloc(int size); /* port/src/plat_mem.c */
extern int Port_ViewFree(unsigned addr);
extern int Port_ViewStats(unsigned *nowKB, unsigned *highKB);
extern unsigned Port_ViewUs(void);

extern void BtlRes_LoadSingle(s32 fromHeap, void *slot, s32 model);
extern s32 BtlObj_Create(s32 type, void *res, s32 active);
extern u8 *BtlObj_Get(s32 id);
extern s32 BtlObj_Destroy(s32 id);
extern s32 BtlObj_GetCount(void);
extern void BtlObjAnim_PlayModel(u8 *obj, s32 anim, s32 mode);
extern void BtlObj_SetPartVisible(u8 *obj, u32 part, s32 on);
extern void BtlObj_SetColorMode(u8 *obj, s32 bit, s32 on);
extern void BtlObjXf_Update(u8 *obj);
extern s32 BtlObjPoolE0_GetFreeCount(void);
extern s32 BtlObjPool70_GetFreeCount(void);
extern s32 BtlObjPool3_GetFreeCount(void);
extern void BtlObj_UpdateAll(void);
extern void BtlObj_UpdateVisibility(s32 view);
extern void BtlObj_FinishVisibility(s32 split);
extern void BtlStage_Update(void);
extern void BtlScene_Update(void);
extern void BtlScene_Draw(s32 first);
extern void StgAmb_Init(void);
extern void StgAmb_Term(void);
extern void StgFx_DrawPreNoCheck(void);
extern void Gfx_MarkPass(s32 pass);
extern void Gfx_AddDefaultEnv(void);
extern s32 Ot_Draw(void);
extern void StgModel_Cull(void *view);
extern void StgModel_Draw(void *view);
extern void BtlObjDraw_Draw(void);
extern void OrbitCam_Reset(void);
extern void OrbitCam_Update(s32 usePad);
extern void OrbitCam_SetTarget(f32 x, f32 y, f32 z);
extern void OrbitCam_SetAngles(f32 pitch, f32 yaw, f32 roll);
extern void OrbitCam_SetDist(f32 dist);
extern void OrbitCam_SetDistRange(f32 min, f32 max);
extern void OrbitCam_SetPitchLimit(f32 limit);
extern void OrbitCam_SetFloorClamp(s32 clamp);
extern f32 atan2f(f32 y, f32 x);
extern f32 sinf(f32 x);
extern f32 cosf(f32 x);
extern void *ChrView_GetCharaInfo(u32 chara);
extern s32 File_UpdateRequests(void);
extern void *gBtlCamView;
extern s32 *gBtlStage; /* [2]: bit 0 = not ready (the backdrop is neither updated nor drawn) */
extern s32 Heap_GetFreeSize(void);
extern u32 Heap_GetLargestFree(void);
extern void *Heap_GetStart(s32 heap);
extern void *Heap_NextBlock(void *block);

/* a model resource slot record (BtlResSlot: three files + flags + number); only file 0 is used, as in ChrView */
typedef struct V4Res {
    void *buf;
    s32 size;
    s32 id;
    void *orig;
    u32 rest[10];
} V4Res;

typedef struct V4Slot {
    s32 want, wantCos;   /* what this slot should show */
    s32 shown, shownCos; /* what it shows (-1 none) */
    s32 obj;             /* its object, -1 none */
    u32 buf;             /* its model buffer */
    V4Res res;
    s32 failed;          /* the last load could not be made (no memory / no object) */
    u32 taunt;           /* (part 201) its taunt, decoded (port view region), 0 none */
    s32 tauntOn;         /* the taunt is playing: at its end the resting animation again */
    s32 tauntF0;         /* the viewer frame it started */
    s32 tauntAsk;        /* (part menus12) L1 asked it again (played at the viewer's next frame, where its objects exist) */
} V4Slot;

typedef struct V4 {
    s32 n, me, dim, dimk, panel, stage, wide3d, steps, hide, heap, stats, trace;
    s32 taunt;       /* (part 201) the taunt on a new model (BT3_VIEW4_TAUNT=0: not, to measure) */
    s32 camY, pitch; /* (part 194) the camera's height over the floor, its pitch down in degrees (V4_PITCH_AIM: aimed) */
    s32 lay[8];
    f32 yaw; /* the models' turn (right stick) */
    s32 cur; /* the slot the keys change */
    V4Slot slot[V4_MAX];
    /* the loader: one model at a time */
    s32 lq, lst, lcount, lchara, lcos, lobj, lrr, lf0;
    u32 lbuf, lt0, lread, lcreate;
    u32 ltaunt, ltauntUs; /* (part 201) the decoded taunt of the model being loaded, the time to read and decode it */
    s32 lanimBytes, ltauntPacked, ltauntBytes, ltauntTried;
    s32 lnodes, lfaces, lshadows; /* what the new model took of the pools */
    V4Res lres;
    s32 frame, leave;
    /* measurements */
    s32 loads, stale, fails, minE0, min70, min3, maxObj;
    u32 frameLoadUs, maxLoadUs, over16, drawUs, drawMax, drawSum, drawN, frameUs, frameT0;
} V4;

static V4 sV4 V4_HOST;
static s32 sV4Env V4_HOST = -1;
static u32 sV4Rand V4_HOST = 12345;
static s32 sV4Test[4] V4_HOST;
static s32 sV4TestKind V4_HOST = -1; /* 0 all, 1 burst, 2 cycles, 3 pool */
static s32 sV4TestStep V4_HOST, sV4TestWait V4_HOST;
/* (part 264) BT3_VIEW4_SHEET=1 with BT3_VIEW4_TEST=all: one picture of every set of 4 characters, for the accessories
   sheet (each set fully shown and waited BT3_VIEW4_ALLWAIT frames); the renderer takes it (gs_gpu.c gPortShotRequest)
   into BT3_SHOT_DIR. Testing only. */
static s32 sV4Sheet V4_HOST, sV4SheetEnd V4_HOST, sV4SheetShot V4_HOST = -1;
volatile int gPortShotRequest V4_HOST;
/* all: per character, the frames and microseconds of its load */
static s32 sV4AllFrames[V4_CHARAS] V4_HOST, sV4AllBytes[V4_CHARAS] V4_HOST;
static u32 sV4AllUs[V4_CHARAS] V4_HOST, sV4AllRead[V4_CHARAS] V4_HOST, sV4AllCreate[V4_CHARAS] V4_HOST;
static s32 sV4AllDone[V4_CHARAS] V4_HOST;
/* (part 215) 1 while the viewer runs as the online select's View 2 (Port_View4Sel*, at the end of this file), not as the
   prototype's own screen */
static s32 sV4Sel V4_HOST;

/* (part 215) A model's LOOK: what the viewer shows of a character is (character, look), and the loader only ever
   compares and passes these two numbers. Looks 0 .. V4_LOOK_DISC - 1 are the disc's four costumes (the select's
   costumes 1-4: file 0x590 + character x 10 + look). A special skin given out later (online rewards) is a look number
   from V4_LOOK_DISC on: it will be read here (V4_LookFile: the costume it is made from; V4_LookApply: its changes put
   into the model just read, before the object is built from it: SELECT_SCREEN_RECON.md section 4, the same anchor the
   fight's model load will use), the loader and the select unchanged. None exists yet: such a look shows its base
   costume (costume 1) as it is. */
#define V4_LOOK_DISC 8 /* (part 243: 4..7 = the four costumes battle-damaged, files 0x594 + costume; special skins from 8 on) */
extern int Port_ShopViewSkin(int chara, int look, void *model, int size); /* (part G3) port/src/gs/net_shop.c */
static s32 V4_LookFile(s32 chara, s32 look) {
    s32 l = look >= 0 && look < V4_LOOK_DISC ? look : look >= V4_LOOK_DISC ? ((look - V4_LOOK_DISC) & 7) : 0; /* (part G3: a skin's look is
                                                                                                    made from its costume; fixb13: + 4
                                                                                                    its battle-damaged one, net_shop.c) */
    /* (part viewfix) a costume the character does not have is, on the disc, a 64-byte pack without entries (most characters
       have costumes 1-2 only: e.g. Goku (GT), id 7, files 0x590 + 72 / 73 / 76 / 77): a model built from it had no mesh
       (BtlObjMdl_BindFiles read the model's header at 0: 0xC0000005 reading 0x6C). Such a look shows the character's
       first costume (its battle-damaged one for a battle-damaged look), as an unknown look already does. */
    if (l != 0 && l != 4 && Port_GameFileSize(chara * 10 + l + 0x590) < 0x800) {
        l &= 4;
    }
    return chara * 10 + l + 0x590;
}
/* (part G3) A look from V4_LOOK_DISC on is a shop skin the online menu's Customize / item view shows: the port puts its
   checked file (the cosmetics manager's, decrypted in memory) over the costume's model just read, when it is the same
   size (a skin has the shape of its costume's model); otherwise the costume stays as it is. */
static void V4_LookApply(s32 chara, s32 look, u8 *model, s32 size) {
    if (look >= V4_LOOK_DISC) {
        Port_ShopViewSkin(chara, look, model, size);
    }
}

/* (the variables are read by the port: the environment's strings lie above 4 GB, this file's pointers are 4 bytes) */
#define V4_Env(name, def) Port_ViewEnv(name, def)
#define V4_List(name, out, max) Port_ViewEnvList(name, out, max)

s32 Port_View4On(void) {
    if (sV4Env < 0) {
        sV4Env = V4_Env("BT3_VIEW4", 0) != 0;
    }
    return sV4Env;
}

/* default places, x100: leader x, leader z, partner x, partner z, inward turn (degrees), camera distance, camera
   height (the game's y grows downwards), camera pitch (degrees). The camera looks down -z from +z, +x on the left of
   the screen: team A at +x. */
static const s32 kV4Layout[8] = { 1100, 0, 2300, -1300, 1500, 4800, -1000, 300 };

#define V4_PITCH_AIM -1000 /* BT3_VIEW4_PITCH unset: the camera aims at the layout's point */

/* (part 194) Who stands behind, by who looks: on my team (me & 1: 0 A, 1 B) my partner, even when I am the partner
   (slot 2 / 3); on the rival team its partner (slots 2 / 3). The side never changes: A left, B right. */
static s32 V4_IsBack(s32 q) {
    if ((q & 1) == (sV4.me & 1)) {
        return q != sV4.me;
    }
    return (q & 2) != 0;
}

/* (part 194) Only my partner is dimmed (the one behind on my team); me and both rivals in colour. */
static s32 V4_IsDimmed(s32 q) {
    if (sV4.dim == 0 || q >= 4) {
        return 0;
    }
    return q == (sV4.me ^ 2);
}

/* The heap's block layout (address, size, used of every block): equal before and after = the same heap. */
static u32 V4_HeapLayoutHash(s32 *blocks) {
    u32 h = 2166136261u;
    s32 i, n = 0;
    for (i = 0; i < 2; i++) {
        u8 *b;
        for (b = (u8 *)Heap_GetStart(i); b != NULL; b = (u8 *)Heap_NextBlock(b)) {
            u32 w[3];
            s32 k;
            w[0] = (u32)b;
            w[1] = *(u32 *)(b + 0x10);
            w[2] = *(u32 *)(b + 0x04);
            for (k = 0; k < 12; k++) {
                h = (h ^ ((u8 *)w)[k]) * 16777619u;
            }
            n++;
        }
    }
    *blocks = n;
    return h;
}

static void V4_HeapLine(const char *what) {
    s32 blocks;
    u32 h = V4_HeapLayoutHash(&blocks);
    unsigned now, high;
    s32 live = Port_ViewStats(&now, &high);

    Port_HeapCheck("view4");
    printf("bt3: view4: heap %s: free %d largest %u blocks %d layout %08X; port view region %u KB (most %u KB, %d blocks)\n",
           what, (int)Heap_GetFreeSize(), (unsigned)Heap_GetLargestFree(), (int)blocks, (unsigned)h, now, high, (int)live);
}

static u32 V4_AllocBuf(void) {
    u32 a = 0;
    if (!sV4.heap) {
        a = Port_ViewAlloc(V4_MODEL_SIZE);
    }
    return a != 0 ? a : (u32)Heap_Alloc(V4_MODEL_SIZE, 0x40, 0, 2 /* HEAP_ANY */); /* (BT3_VIEW4_HEAP, or no such region) */
}

static void V4_FreeBuf(u32 a) {
    if (a != 0 && !Port_ViewFree(a)) {
        Heap_Free((void *)a);
    }
}

/* (part 208) The viewer's size of each character: one rule instead of "only the giants are made smaller" (part 193:
   x 28 / the character table's camera distance for the 14 with a distance over 40, which left Janemba smaller than
   Broly LSSJ and the large ones bumping into each other). The user: the large ones and the giants "que se vean iguales
   en todo caso, pero ajustado al tamaño que tienen hoy los gigantes", the normal ones unchanged, the Great Apes as they
   were. So: a character whose real height (kV4Height: its model's bounds in its resting pose, unscaled, game units
   x100, measured with BT3_VIEW4_TEST=all BT3_VIEW4_TAUNT=0, printed as "size chara") is over V4_SIZE_COMMON is drawn
   exactly V4_SIZE_COMMON high (scale = V4_SIZE_COMMON / height); the others keep scale 1. Monotone: a taller character is
   never drawn smaller than a shorter one (all over the line tie at the common height). V4_SIZE_COMMON is the height the
   giants had in the viewer (Janemba 20.1, the median of the 5 non-ape giants: 17.7 .. 23.2), so it is also the line
   from which a character counts as large (Raditz 19.9 stays as he was; Super Trunks 20.6 shrinks a little). The Great
   Apes (kV4Apes) keep part 193's x 28 / distance (shown 20.7 .. 23.2 high: a little over the common height). Per
   character exceptions (scale x1000) in kV4ScaleFix, empty. Drawing of the viewer only: the fight never reads it.
   (part 212) The user: "broly está quedando muy pequeño comparado a otros personajes": the common height goes up to a
   middle point, over 20.1 and under Broly LSSJ's own 30.2 (his own size bumps into his partner): V4_SIZE_COMMON is that
   one value. Same rule: a character over it is drawn that high, the others keep scale 1 (so 20.1 .. 25.0 high ones are
   now drawn as they are). A Great Ape is drawn at least the common height (the larger of part 193's x 28 / distance and
   the common rule), so it is never shorter than a large one. Testing: BT3_VIEW4_COMMON=<x100> tries another value. */
#define V4_SIZE_COMMON 2500 /* game units x100 */
static const s16 kV4Height[V4_CHARAS] = {
     1422,  1531,  1712,  1483,  1677,  1667,  1976,  1086,  1268,  1218, /*   0.. */
     1637,  1086,  5053,  1151,  1362,  1404,  1569,  1706,  1472,  1529, /*  10.. */
     1800,  1573,  1695,  1706,  1542,  1239,  1701,  1884,   959,  1638, /*  20.. */
     5159,  1617,  1626,  1698,  1608,  1630,  1643,  1647,  1674,  1532, /*  30.. */
     1551,  1540,  1628,  2058,  1093,  1179,  1051,  1306,  1500,  1488, /*  40.. */
     1316,  1961,  1965,  2025,  1886,  1949,  1519,  1589,  1689,  1760, /*  50.. */
     1336,  2253,  1771,  1168,  1548,  1651,  1091,  1648,  1344,  1530, /*  60.. */
     2544,  1880,  5174,  1787,  4924,  1493,  4842,  1993,  5047,   976, /*  70.. */
     1993,  4994,  1818,  1835,  1956,  1521,  1703,  2177,  2540,  1510, /*  80.. */
     1101,  1224,  2490,  2427,  1540,  1521,  1553,  2456,  1756,  1696, /*  90.. */
     2547,  1430,  1597,  1571,  1762,  1919,  2170,  2195,  2266,   952, /* 100.. */
     1037,  2053,  1958,  2356,  2275,  2228,  2315,  1488,  1057,  2423, /* 110.. */
     6364,  1858,  4994,  2125,  5854,  1860,  1801,  2688,  1802,  2001, /* 120.. */
     2708,  2344,  2346,  3019,  1672,  2592,  2494,  5316,  2252,  5499, /* 130.. */
     1531,  1822,  1970,  5432,  2550,  2066,  2814,  2908,  1693,  1717, /* 140.. */
     1565,  1733,  1237,  4386,  1702,  1905,  1116,  1395,  1756,  1392, /* 150.. */
     1485, /* 160.. */
};
static const s16 kV4Apes[] = { 12, 30, 72, 74, 76, 78, 81, 122, 143 };
static const struct {
    s16 chara, scale; /* scale x1000 */
} kV4ScaleFix[] = {
    { -1, 0 }, /* (none yet: e.g. { 133, 700 } would draw Broly LSSJ at 0.7) */
};

static s32 sV4NoScale V4_HOST; /* (testing, BT3_VIEW4_NOSCALE=1: every model at scale 1, to compare the lighting) */
static s32 sV4Common V4_HOST;  /* the common height in use (x100): V4_SIZE_COMMON, or BT3_VIEW4_COMMON (testing) */
static s32 sV4Drawing V4_HOST;   /* the viewer's BtlObjDraw_Draw is running (Port_ObjLightGain) */
static s32 sV4NoLightFix V4_HOST; /* (testing, BT3_VIEW4_NOLIGHTFIX=1: the light as before part 208, to compare) */

/* (part 208) Called by the model drawing (gfxm_d_c.c) for each lit part: a model of this viewer drawn at scale s != 1
   has its normals s long (they come out of its scaled node matrices) and the game's toon light (light matrix x normal)
   lost its contrast (the giants since part 193 and the large ones with this part looked flat and washed out); its light
   matrix is multiplied by 1 / s so the light is the same as at scale 1. Only while this viewer draws and only for its
   own objects: anything else returns at once. Drawing only (the packet), nothing of the state. */
void Port_ObjLightGain(void *obj, void *lightMtx) {
    f32 *light = (f32 *)lightMtx; /* (a Mtx44: 4 rows of 4) */
    s32 q, i, j;
    f32 sc, g;
    if (!sV4Drawing || sV4NoLightFix || obj == NULL) {
        return;
    }
    for (q = 0; q < sV4.n; q++) {
        if (sV4.slot[q].obj >= 0 && (void *)BtlObj_Get(sV4.slot[q].obj) == obj) {
            break;
        }
    }
    if (q == sV4.n && !(sV4.lst == 3 && (void *)BtlObj_Get(sV4.lobj) == obj)) {
        return;
    }
    sc = V4_OBJ_SCALE((u8 *)obj);
    if (sc <= 0.0f || (sc > 0.999f && sc < 1.001f)) {
        return;
    }
    g = 1.0f / sc;
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            light[i * 4 + j] *= g;
        }
    }
}
static f32 V4_Scale(s32 chara, u8 *info) {
    u32 k;
    f32 common = 1.0f;
    s32 line;
    if (sV4NoScale) {
        return 1.0f;
    }
    for (k = 0; k < sizeof(kV4ScaleFix) / sizeof(kV4ScaleFix[0]); k++) {
        if (kV4ScaleFix[k].chara == chara) {
            return kV4ScaleFix[k].scale / 1000.0f;
        }
    }
    line = sV4Common > 0 ? sV4Common : V4_SIZE_COMMON;
    if (chara >= 0 && chara < V4_CHARAS && kV4Height[chara] > line) {
        common = (f32)line / (f32)kV4Height[chara];
    }
    for (k = 0; k < sizeof(kV4Apes) / sizeof(kV4Apes[0]); k++) {
        if (kV4Apes[k] == chara) {
            f32 dist = info != NULL ? *(f32 *)(info + 0x34) : 0.0f;
            f32 ape = dist > 40.0f ? 28.0f / dist : 1.0f;
            return ape > common ? ape : common;
        }
    }
    return common;
}

/* A slot's place on the floor: in front or behind, team A at +x (the screen's left), B at -x. */
static void V4_PlaceXZ(s32 q, s32 back, f32 *x, f32 *z) {
    *x = (back ? sV4.lay[2] : sV4.lay[0]) / 100.0f;
    *z = (back ? sV4.lay[3] : sV4.lay[1]) / 100.0f;
    if (q & 1) {
        *x = -*x;
    }
}

/* (part 194) The objects stand where they stood in part 193 whoever looks (leaders in front, partners behind: the
   game's state, the same for every "me"); where the order by who looks puts another one in front, the two of my team
   are moved for the drawing only (V4_Present). */
static void V4_Place(s32 q, u8 *obj, s32 chara) {
    f32 *pos = V4_OBJ_POS(obj);
    f32 *rot = V4_OBJ_ROT(obj);
    s32 side = q & 1; /* 0 team A (left), 1 team B (right) */
    s32 back = (q & 2) != 0;
    f32 x, z, turn, scale = 1.0f;
    u8 *info = (u8 *)ChrView_GetCharaInfo(chara);

    if (q < 4) {
        V4_PlaceXZ(q, back, &x, &z);
        x = side ? -x : x; /* (made positive again: the sign is set below with the turn) */
    } else { /* (pool test: more models in rows further back) */
        x = ((q - 4) % 6) * 9.0f - 22.5f;
        z = -28.0f - ((q - 4) / 6) * 10.0f;
        side = 2;
    }
    turn = sV4.lay[4] / 100.0f * 3.14159265f / 180.0f;
    if (side == 1) { /* (this camera has +x on the screen's left: team A at +x, B at -x) */
        x = -x;
    } else if (side == 0) {
        turn = -turn;
    } else {
        turn = 0.0f;
    }
    scale = V4_Scale(chara, info);
    pos[0] = x;
    pos[1] = 0.0f;
    pos[2] = z;
    pos[3] = 1.0f;
    rot[0] = 0.0f;
    rot[1] = turn; /* (part 201: the right stick's turn is drawing only, V4_Present) */
    rot[2] = 0.0f;
    V4_OBJ_SCALE(obj) = scale;
    BtlObjXf_Update(obj);
}

/* (part 205) The stages behind the viewer, a list passed with L2 / R2 (testing, BT3_VIEW4_MAP / BT3_VIEW4_MAPTEST). The
   stage file pointer is BattleRes.stage (gCommonRes + 0x24, stg_d_b.c StgAnimRes). Entry 0 is the viewer's own backdrop
   (file 0x197, the one with its resting circle), 1..35 the fight stages 0..34 (file 0x171 + id; the disc has 35, the
   names below are the game's, gs/namefont.c / a11y_game.c kStageNames; the stages added by mods, id >= 0x24, are left
   out). A new file is read in pieces of V4_MAP_PIECE bytes a frame by the port (Port_GameFileReadAt: not the game's file
   queue, not the heap) into a buffer of the port's view region of the fight's stage buffer size (BTL_STAGE_BUF_SIZE:
   every stage the same size for the region's free lists), then swapped in within one frame: BtlStage_Term, the pointer,
   StgModel_InitStage (BtlStage_Init relocates the file in place: so even the viewer's own backdrop is read again into a
   new buffer when it comes back, never started twice), the ambient light again (StgAmb), the old buffer given back.
   ChrView_Term frees what the pointer points to: the viewer's own heap block is put back before CharRef_Term, the
   region's buffers are given back after it. */
#define V4_MAPS 36
/* (part 207) the measured values (see kV4MapPlace) */
#define V4_CELL_RING_DOWN 1500 /* measured: the ring top 14-15 units above the floor the four stand on */
#define V4_HTC_DOWN 400   /* measured: the plaza 3-4 units above the origin */
#define V4_HTC_DX 0
#define V4_HTC_DZ -20000 /* turned 180 and moved 200 units back: the house (its golden dome) behind the four */
#define V4_MAP_BUF 0x6CB800  /* BTL_STAGE_BUF_SIZE */
#define V4_MAP_PIECE 0x100000
extern long Port_GameFileSize(int id);
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes);
extern void BtlStage_Term(void);
extern void StgModel_InitStage(void);
extern void Port_UiNotice(const char *text); /* gs/ui.cpp: the line at the top of the picture */

static const char *const kV4MapNames[35] = {
    "Wasteland - Noon", "Rocky Area - Noon", "Planet Namek", "Dying Namek", "World Tournament Stage - Noon",
    "Kami's Lookout", "Cell Games Arena - Evening", "Supreme Kai's World", "Hyperbolic Time Chamber",
    "City Ruins - Noon", "Mountain Road - Noon", "Islands", "Kame House", "Planet - Night", "Glacier",
    "Ruined Earth", "Outer Space", "Penguin Village", "Hell", "Desert - Noon", "King's Castle", "Muscle Tower",
    "Mount Paozu", "Wasteland - Evening", "Wasteland - Night", "Rocky Area - Evening", "Rocky Area - Night",
    "World Tournament Stage - Evening", "Cell Game - Noon", "City Ruins - Evening", "City Ruins - Night",
    "Desert - Evening", "Desert - Night", "Mountain Road - Evening", "Planet - Evening",
};

/* (part 205, part 207) How each stage is drawn behind the four, one line per entry of the table (0 the viewer's own
   backdrop, 1..35 the stages 0..34); all 0 = as the stage is. To fix a stage, change its line:
     down  = the stage drawn that much lower (game units x100; for a stage whose floor where the four stand is above
             their feet, e.g. the Cell Games ring),
     yaw   = the stage drawn turned about the vertical through the four's middle (degrees x100),
     dx/dz = then moved along the floor (game units x100; +x = the screen's left, +z = towards the camera, so -dz =
             further back behind the four),
     camY / pitch = added to the camera's height (x100) and pitch (degrees x100) for the four too.
   down / yaw / dx / dz are drawing only: the stage is drawn from a camera moved by the inverse (V4_StageCam: the orbit
   camera's point and turn set for the stage's drawing and put back right after it, before the models are drawn), the
   stage's data and the models are not moved; camY / pitch move the real camera (game state: the same for every "me").
   The stages the Tag Team menu does not offer (port_ttmenu.c gPortTtStageNotOffered: 4, 27) keep a line but are left
   out of the L2 / R2 list. */
typedef struct V4MapPlace {
    s32 down, yaw, dx, dz, camY, pitch;
} V4MapPlace;
static const V4MapPlace kV4MapPlace[V4_MAPS] = {
    /* table entry                     down    yaw     dx     dz  camY pitch */
    /*  0 viewer's backdrop        */ { 0, 0, 0, 0, 0, 0 },
    /*  1 stage  0 Wasteland - Noon  */ { 0, 0, 0, 0, 0, 0 },
    /*  2 stage  1 Rocky Area - Noon */ { 0, 0, 0, 0, 0, 0 },
    /*  3 stage  2 Planet Namek      */ { 0, 0, 0, 0, 0, 0 },
    /*  4 stage  3 Dying Namek       */ { 0, 0, 0, 0, 0, 0 },
    /*  5 stage  4 World Tournament  */ { V4_CELL_RING_DOWN, 0, 0, 0, 0, 0 }, /* (not offered in Tag Team; part 267b, brought by menus12: on its ring) */
    /*  6 stage  5 Kami's Lookout    */ { 0, 0, 0, 0, 0, 0 },
    /*  7 stage  6 Cell Games Arena  */ { V4_CELL_RING_DOWN, 0, 0, 0, 0, 0 }, /* (part 207: the ring at the feet) */
    /*  8 stage  7 Supreme Kai       */ { 0, 0, 0, 0, 0, 0 },
    /*  9 stage  8 Time Chamber      */ { V4_HTC_DOWN, 18000, V4_HTC_DX, V4_HTC_DZ, 0, 0 }, /* (part 207: turned, the house behind) */
    /* 10 stage  9 City Ruins - Noon */ { 0, 0, 0, 0, 0, 0 },
    /* 11 stage 10 Mountain Road     */ { 0, 0, 0, 0, 0, 0 },
    /* 12 stage 11 Islands           */ { 0, 0, 0, 0, 0, 0 },
    /* 13 stage 12 Kame House        */ { 0, 0, 0, 0, 0, 0 },
    /* 14 stage 13 Planet - Night    */ { 0, 0, 0, 0, 0, 0 },
    /* 15 stage 14 Glacier           */ { 0, 0, 0, 0, 0, 0 },
    /* 16 stage 15 Ruined Earth      */ { 0, 0, 0, 0, 0, 0 },
    /* 17 stage 16 Outer Space       */ { 0, 0, 0, 0, 0, 0 },
    /* 18 stage 17 Penguin Village   */ { 0, 0, 0, 0, 0, 0 },
    /* 19 stage 18 Hell              */ { 0, 0, 0, 0, 0, 0 },
    /* 20 stage 19 Desert - Noon     */ { 0, 0, 0, 0, 0, 0 },
    /* 21 stage 20 King's Castle     */ { 0, 0, 0, 0, 0, 0 },
    /* 22 stage 21 Muscle Tower      */ { 0, 0, 0, 0, 0, 0 },
    /* 23 stage 22 Mount Paozu       */ { 0, 0, 0, 0, 0, 0 },
    /* 24 stage 23 Wasteland - Even. */ { 0, 0, 0, 0, 0, 0 },
    /* 25 stage 24 Wasteland - Night */ { 0, 0, 0, 0, 0, 0 },
    /* 26 stage 25 Rocky Area - Even.*/ { 0, 0, 0, 0, 0, 0 },
    /* 27 stage 26 Rocky Area - Night*/ { 0, 0, 0, 0, 0, 0 },
    /* 28 stage 27 World Tourn. Even.*/ { V4_CELL_RING_DOWN, 0, 0, 0, 0, 0 }, /* (not offered in Tag Team; part 267b, brought by menus12: on its ring) */
    /* 29 stage 28 Cell Game - Noon  */ { V4_CELL_RING_DOWN, 0, 0, 0, 0, 0 }, /* (part 207: the ring at the feet) */
    /* 30 stage 29 City Ruins - Even.*/ { 0, 0, 0, 0, 0, 0 },
    /* 31 stage 30 City Ruins - Night*/ { 0, 0, 0, 0, 0, 0 },
    /* 32 stage 31 Desert - Evening  */ { 0, 0, 0, 0, 0, 0 },
    /* 33 stage 32 Desert - Night    */ { 0, 0, 0, 0, 0, 0 },
    /* 34 stage 33 Mountain Rd. Even.*/ { 0, 0, 0, 0, 0, 0 },
    /* 35 stage 34 Planet - Evening  */ { 0, 0, 0, 0, 0, 0 },
};

static s32 sV4MapIdx V4_HOST;          /* the entry shown */
static u32 sV4MapBuf V4_HOST;          /* its region buffer, 0 = the viewer's own heap block */
static u32 sV4MapOrig V4_HOST;         /* the viewer's own block (put back before CharRef_Term) */
static s32 sV4MapOrigSet V4_HOST;
static s32 sV4MapLd V4_HOST = -1;      /* the entry being read, -1 none */
static u32 sV4MapLdBuf V4_HOST, sV4MapLdT0 V4_HOST, sV4MapLdUs V4_HOST;
static s32 sV4MapLdSize V4_HOST, sV4MapLdOff V4_HOST, sV4MapLdF0 V4_HOST;
static s32 sV4MapNote V4_HOST = 1, sV4MapNoteAt V4_HOST, sV4MapShown V4_HOST = -2;
static s32 sV4MapSwaps V4_HOST, sV4MapOver16 V4_HOST, sV4MapFails V4_HOST;
static u32 sV4MapMaxUs V4_HOST, sV4MapSwapMax V4_HOST;
static s32 sV4MapTest[2] V4_HOST; /* BT3_VIEW4_MAPTEST: passes, frames between changes */

static void V4_Camera(void);

static s32 V4_MapFile(s32 idx) {
    return idx == 0 ? 0x197 : 0x171 + idx - 1;
}

static V4MapPlace sV4PlaceTest V4_HOST; /* (testing, BT3_VIEW4_PLACE=down,yaw,dx,dz: the line tried on every stage) */
static s32 sV4PlaceTestOn V4_HOST;

static const V4MapPlace *V4_MapPlace(void) {
    if (sV4PlaceTestOn && sV4MapIdx != 0) {
        return &sV4PlaceTest;
    }
    return &kV4MapPlace[sV4MapIdx >= 0 && sV4MapIdx < V4_MAPS ? sV4MapIdx : 0];
}

/* (part 207) the L2 / R2 list: the table's entries the Tag Team menu offers (port_ttmenu.c) */
extern s32 PortTt_StageOffered(s32 id);
static s32 V4_MapOffered(s32 idx) {
    return idx == 0 || PortTt_StageOffered(idx - 1);
}

static s32 V4_MapStepIdx(s32 idx, s32 dir) {
    s32 k;
    for (k = 0; k < V4_MAPS; k++) {
        idx = (idx + dir + V4_MAPS) % V4_MAPS;
        if (V4_MapOffered(idx)) {
            break;
        }
    }
    return idx;
}

static s32 V4_MapCount(s32 upTo) { /* entries offered in 0..upTo */
    s32 k, n = 0;
    for (k = 0; k <= upTo && k < V4_MAPS; k++) {
        n += V4_MapOffered(k);
    }
    return n;
}

/* Asks for an entry of the list: refused while another is being read (no queue: the keys are simply not taken). */
static void V4_MapRequest(s32 idx) {
    s32 fid = V4_MapFile(idx), size;
    if (sV4MapLd >= 0 || idx == sV4MapIdx) {
        return;
    }
    size = (s32)Port_GameFileSize(fid);
    if (size <= 0 || size > V4_MAP_BUF) {
        printf("bt3: view4: map list %d: file %d has %d bytes: not loaded\n", (int)idx, (int)fid, (int)size);
        sV4MapFails++;
        return;
    }
    sV4MapLdBuf = Port_ViewAlloc(V4_MAP_BUF);
    if (sV4MapLdBuf == 0) {
        printf("bt3: view4: map list %d: no room in the port's view region\n", (int)idx);
        sV4MapFails++;
        return;
    }
    sV4MapLd = idx;
    sV4MapLdSize = size;
    sV4MapLdOff = 0;
    sV4MapLdUs = 0;
    sV4MapLdT0 = Port_ViewUs();
    sV4MapLdF0 = sV4.frame;
}

/* One frame of the stage loader: a piece of the file, or (all read) the swap. */
static void V4_MapStep(void) {
    u32 t0 = Port_ViewUs(), t;
    u32 *res = (u32 *)((u8 *)gCommonRes + 0x24);
    if (sV4MapLd < 0) {
        return;
    }
    if (sV4MapLdOff < sV4MapLdSize) {
        s32 n = sV4MapLdSize - sV4MapLdOff;
        n = n > V4_MAP_PIECE ? V4_MAP_PIECE : n;
        if (Port_GameFileReadAt(V4_MapFile(sV4MapLd), sV4MapLdOff, (void *)(sV4MapLdBuf + sV4MapLdOff), n) != n) {
            printf("bt3: view4: map list %d: read failed at %d\n", (int)sV4MapLd, (int)sV4MapLdOff);
            Port_ViewFree(sV4MapLdBuf);
            sV4MapLd = -1;
            sV4MapFails++;
            return;
        }
        sV4MapLdOff += n;
        t = Port_ViewUs() - t0;
        sV4MapLdUs += t;
    } else {
        BtlStage_Term();
        if (!sV4MapOrigSet) {
            sV4MapOrig = *res;
            sV4MapOrigSet = 1;
        }
        *res = sV4MapLdBuf;
        StgModel_InitStage();
        StgAmb_Term();
        if (sV4.loads > 0 && !sV4Sel) { /* (part 218: in the select no ambient stage sound, see V4_Load) */
            StgAmb_Init(); /* (as when the first model was shown: the stage's ambient light) */
        }
        if (sV4MapBuf != 0) {
            Port_ViewFree(sV4MapBuf);
        }
        sV4MapBuf = sV4MapLdBuf;
        {
            const V4MapPlace *was = V4_MapPlace();
            sV4MapIdx = sV4MapLd;
            if (was->camY != V4_MapPlace()->camY || was->pitch != V4_MapPlace()->pitch) {
                V4_Camera(); /* (only a stage whose line moves the camera) */
            }
        }
        sV4MapLd = -1;
        sV4MapSwaps++;
        t = Port_ViewUs() - t0;
        if (t > sV4MapSwapMax) {
            sV4MapSwapMax = t;
        }
        if (!sV4Sel || sV4.trace)
        printf("bt3: view4: map list %d (file %d, %d bytes): read in %d frames, %u us; swapped in %u us; heap free %d\n",
               (int)sV4MapIdx, (int)V4_MapFile(sV4MapIdx), (int)sV4MapLdSize, (int)(sV4.frame - sV4MapLdF0), sV4MapLdUs, t,
               (int)Heap_GetFreeSize());
    }
    if (t > sV4MapMaxUs) {
        sV4MapMaxUs = t;
    }
    if (t > 16700u) {
        sV4MapOver16++;
    }
}

/* The list's line at the top of the picture (the port's notice line: debugging text, not the game's): shown again
   whenever it changes and every 4 s (the notice fades after 6 s); SELECT hides it. */
static void V4_MapLine(s32 force) {
    char line[160];
    s32 want = sV4MapNote ? sV4MapIdx * 2 + (sV4MapLd >= 0) : -1;
    if (!force && want == sV4MapShown && sV4.frame - sV4MapNoteAt < 240) {
        return;
    }
    sV4MapShown = want;
    sV4MapNoteAt = sV4.frame;
    if (!sV4MapNote) {
        line[0] = 0;
    } else if (sV4MapIdx == 0) {
        sprintf(line, "Map %d/%d: the viewer's backdrop (file 0x197)%s   [L2 / R2]", (int)V4_MapCount(sV4MapIdx),
                (int)V4_MapCount(V4_MAPS - 1),
                sV4MapLd >= 0 ? "   loading..." : "");
    } else {
        sprintf(line, "Map %d/%d: stage %d  %s%s   [L2 / R2]", (int)V4_MapCount(sV4MapIdx), (int)V4_MapCount(V4_MAPS - 1),
                (int)(sV4MapIdx - 1),
                kV4MapNames[sV4MapIdx - 1], sV4MapLd >= 0 ? "   loading..." : "");
    }
    Port_UiNotice(line);
}

/* At the start of the screen: the list on entry 0, or BT3_VIEW4_MAP's stage read at once (before the fade in). */
static void V4_MapBegin(void) {
    s32 id = V4_Env("BT3_VIEW4_MAP", -1);
    sV4MapIdx = 0;
    sV4MapBuf = 0;
    sV4MapOrigSet = 0;
    sV4MapLd = -1;
    sV4MapSwaps = sV4MapOver16 = sV4MapFails = 0;
    sV4MapMaxUs = sV4MapSwapMax = 0;
    sV4MapShown = -2;
    sV4MapTest[0] = sV4MapTest[1] = 0;
    V4_List("BT3_VIEW4_MAPTEST", sV4MapTest, 2);
    {
        s32 v[4];
        v[0] = v[1] = v[2] = v[3] = 0;
        sV4PlaceTestOn = V4_List("BT3_VIEW4_PLACE", v, 4) > 0;
        sV4PlaceTest.down = v[0];
        sV4PlaceTest.yaw = v[1];
        sV4PlaceTest.dx = v[2];
        sV4PlaceTest.dz = v[3];
        sV4PlaceTest.camY = sV4PlaceTest.pitch = 0;
    }
    if (id >= 0 && id < 35) {
        V4_MapRequest(id + 1);
        while (sV4MapLd >= 0) {
            V4_MapStep();
        }
        sV4MapSwaps = 0;
        sV4MapMaxUs = sV4MapSwapMax = 0;
        sV4MapOver16 = 0;
    }
}

/* BT3_VIEW4_MAPTEST: 1 when the screen is to be left */
static s32 V4_MapScript(void) {
    s32 every = sV4MapTest[1] > 0 ? sV4MapTest[1] : 1;
    if (sV4MapTest[0] <= 0) {
        return 0;
    }
    if (sV4MapSwaps >= sV4MapTest[0] * V4_MapCount(V4_MAPS - 1) && sV4MapLd < 0) {
        return 1;
    }
    if (sV4MapLd < 0 && sV4.frame % every == 0) {
        V4_MapRequest(V4_MapStepIdx(sV4MapIdx, 1));
    }
    return 0;
}

static void V4_MapPutBack(void) {
    if (sV4MapOrigSet) {
        *(u32 *)((u8 *)gCommonRes + 0x24) = sV4MapOrig;
    }
    Port_UiNotice("");
}

static void V4_MapFree(void) {
    if (sV4MapLd >= 0) {
        Port_ViewFree(sV4MapLdBuf);
        sV4MapLd = -1;
    }
    if (sV4MapBuf != 0) {
        Port_ViewFree(sV4MapBuf);
        sV4MapBuf = 0;
    }
    sV4MapOrigSet = 0;
}

/* (part 194) Drawing only: the objects whose place by who looks is not their place in the state (on my team when I
   am the partner: me to the front, my leader to the back) are moved along the floor between building the draw list
   and drawing; the exact bytes are kept here and written back right after the drawing (as the dimming's colour), so
   the state is the same for every "me". (part 201) The right stick's turn is drawing only too, and only MY character
   turns: every node's world matrix and its parent's, the object's matrix, inverse and root position multiplied by
   Q = a turn about the vertical through the object's place and the move to its drawn place (V4_TurnMove). */
#define V4_SHIFT_MAX 400
extern void *BtlObj_GetNode(void *obj, s32 node);
static struct {
    f32 *at;
    f32 v[16];
    s32 n;
} sV4Shift[V4_SHIFT_MAX] V4_HOST;
static s32 sV4ShiftN V4_HOST;
static u8 sV4XfSave[4][0xF0] V4_HOST; /* the object transforms (BtlObj + 0x950) changed for the drawing */
static u8 *sV4XfObj[4] V4_HOST;
static s32 sV4XfN V4_HOST;

static s32 V4_Keep(f32 *at, s32 n) {
    s32 k;
    if (sV4ShiftN >= V4_SHIFT_MAX) {
        return 0;
    }
    sV4Shift[sV4ShiftN].at = at;
    sV4Shift[sV4ShiftN].n = n;
    for (k = 0; k < n; k++) {
        sV4Shift[sV4ShiftN].v[k] = at[k];
    }
    sV4ShiftN++;
    return 1;
}

/* m = m x q (row vectors, 4 x 4); rows = 1 for a point (x, y, z, 1) */
static void V4_MulInPlace(f32 *m, const f32 *q, s32 rows) {
    s32 i, j, k;
    for (i = 0; i < rows; i++) {
        f32 r[4];
        for (j = 0; j < 4; j++) {
            f32 a = 0.0f;
            for (k = 0; k < 4; k++) {
                a += m[i * 4 + k] * q[k * 4 + j];
            }
            r[j] = a;
        }
        for (j = 0; j < 4; j++) {
            m[i * 4 + j] = r[j];
        }
    }
}

/* q = T(-from) x Ry(yaw) x T(to), row vectors (p' = p x q): a turn about the vertical through `from`, then moved to `to` */
static void V4_TurnMove(f32 *q, const f32 *from, f32 yaw, const f32 *to) {
    f32 c = cosf(yaw), sn = sinf(yaw);
    s32 k;
    for (k = 0; k < 16; k++) {
        q[k] = 0.0f;
    }
    q[0] = c;
    q[2] = -sn;
    q[5] = 1.0f;
    q[8] = sn;
    q[10] = c;
    q[12] = -(from[0] * c + from[2] * sn) + to[0];
    q[13] = to[1] - from[1];
    q[14] = -(-from[0] * sn + from[2] * c) + to[2];
    q[15] = 1.0f;
}

/* No game function is called here (part 201: BtlObjXf_Update would have left its VU0 scratch registers, which are
   part of the game's state, different for every "me"): plain C on the object's matrices, all written back after. */
static void V4_Present(void) {
    s32 q;
    sV4ShiftN = 0;
    sV4XfN = 0;
    for (q = 0; q < 4 && q < sV4.n; q++) {
        u8 *o, *bone;
        f32 x0, z0, x1, z1, from[3], to[3], qm[16], qi[16], yaw;
        s32 moved, turned;
        if (sV4.slot[q].obj < 0) {
            continue;
        }
        moved = V4_IsBack(q) != ((q & 2) != 0);
        turned = q == sV4.me && sV4.yaw != 0.0f;
        if ((!moved && !turned) || sV4XfN >= 4) {
            continue;
        }
        o = BtlObj_Get(sV4.slot[q].obj);
        V4_PlaceXZ(q, (q & 2) != 0, &x0, &z0);
        V4_PlaceXZ(q, V4_IsBack(q), &x1, &z1);
        yaw = turned ? sV4.yaw : 0.0f;
        from[0] = ((f32 *)(o + 0x9A0))[12]; /* the object's place, as its matrix has it */
        from[1] = ((f32 *)(o + 0x9A0))[13];
        from[2] = ((f32 *)(o + 0x9A0))[14];
        to[0] = from[0] + (x1 - x0);
        to[1] = from[1];
        to[2] = from[2] + (z1 - z0);
        V4_TurnMove(qm, from, yaw, to);
        V4_TurnMove(qi, to, -yaw, from);
        sV4XfObj[sV4XfN] = o;
        memcpy(sV4XfSave[sV4XfN], o + 0x950, 0xF0); /* the transform, written back after the drawing */
        sV4XfN++;
        V4_MulInPlace((f32 *)(o + 0x9A0), qm, 4); /* xf.mtx = mtx x q */
        {   /* xf.inv = q^-1 x inv */
            f32 t[16];
            memcpy(t, qi, sizeof(t));
            V4_MulInPlace(t, (f32 *)(o + 0x9E0), 4);
            memcpy(o + 0x9E0, t, sizeof(t));
        }
        ((f32 *)(o + 0x970))[3] = 1.0f; /* xf.rootPos */
        V4_MulInPlace((f32 *)(o + 0x970), qm, 1);
        for (bone = *(u8 **)(o + 0x44); bone != NULL;) { /* the skeleton records, as BtlObjPose_CalcMatrices walks them */
            u8 *part = (u8 *)BtlObj_GetNode(o, *(u16 *)(bone + 0x0A));
            if (part != NULL) {
                if (V4_Keep((f32 *)(part + 0x10), 16)) { /* mtx */
                    V4_MulInPlace((f32 *)(part + 0x10), qm, 4);
                }
                if (V4_Keep((f32 *)(part + 0x50), 16)) { /* parent */
                    V4_MulInPlace((f32 *)(part + 0x50), qm, 4);
                }
            }
            if (*(u16 *)(bone + 0x06) != 0) {
                break;
            }
            bone += *(s32 *)bone;
        }
    }
}

/* (part skincel13, testing) BT3_VIEW4_FACING=1: while MY slot plays its taunt / battle motion, one line a frame with
   the picture number (gGsFrame, the one in the BT3_SHOT_DIR names) and, for a few skeleton nodes, the direction of each
   of the node's 3 axes on the floor (degrees from +z, the side the camera looks from: atan2(x, z)) and how level it is
   (y of the unit axis x100). Read only, after V4_Present (the turn of BT3_VIEW4_YAW included): nothing is changed.
   Measured: a model facing the camera has its torso's (node 03) z axis at 180; BT3_VIEW4_YAW=Y adds Y.
   BT3_VIEW4_SHOTAT=pct (shop pictures): one picture (gPortShotRequest, into BT3_SHOT_DIR) when MY motion reaches pct %
   of its length; nothing else is written, so the game runs at its normal speed. */
static s32 sV4Facing V4_HOST, sV4ShotAt V4_HOST;
static f32 sV4Orbit V4_HOST; /* (BT3_VIEW4_ORBIT, see V4_Camera) */
static void V4_FacingLog(void) {
    static const u16 kNodes[] = { 0x00, 0x01, 0x02, 0x03, 0x2F, 0x30 };
    extern unsigned gGsFrame;
    V4Slot *s;
    u8 *o;
    s32 i, a;
    if ((!sV4Facing && sV4ShotAt <= 0) || sV4.me < 0 || sV4.me >= sV4.n) {
        return;
    }
    s = &sV4.slot[sV4.me];
    {   /* (measurements) with BT3_VIEW4_SHOTAT, also ONE picture of the empty stage: the first frame the asked stage is
           in (no stage being read) while my motion has not started (the model kept hidden); what changes from it to the motion's picture is the
           character; asked on the 30th such frame (a picture asked in the screen's first frames stops the program), so
           the run needs BT3_VIEW4_HIDE=40 or more (the model kept hidden that long after it is created) */
        static s32 emptyDone V4_HOST, emptyFrames V4_HOST;
        if (sV4ShotAt > 0 && !emptyDone && !s->tauntOn && sV4MapLd < 0 && sV4MapIdx > 0 && ++emptyFrames >= 30) {
            extern volatile int gPortShotRequest;
            gPortShotRequest = 1;
            emptyDone = 1;
            printf("bt3: view4: empty stage picture %u\n", gGsFrame);
        }
    }
    if (s->obj < 0 || !s->tauntOn) {
        return;
    }
    o = BtlObj_Get(s->obj);
    if (sV4ShotAt > 0) { /* BT3_VIEW4_SHOTAT=pct: ONE picture at that point of the motion (no BT3_SHOT needed: no other
                            picture is written, the game runs at its speed); the length = frames / step */
        f32 step = *(f32 *)(o + V4_AP + 0x140);
        s32 len = step > 0.0f ? (s32)(*(f32 *)(o + V4_AP + 0x004) / step) : 0;
        if (len > 0 && sV4.frame - s->tauntF0 == len * sV4ShotAt / 100) {
            extern volatile int gPortShotRequest;
            gPortShotRequest = 1;
            printf("bt3: view4: shot at %d%% of the motion: frame %d of %d (picture %u)\n", (int)sV4ShotAt,
                   (int)(sV4.frame - s->tauntF0), (int)len, gGsFrame);
            {   /* the stage's light (BtlStage_GetLightVecB: what BtlObj_UpdateAll gives the models) and the camera's side
                   (BT3_VIEW4_ORBIT), both as directions on the floor in degrees from +z (atan2(x, z)) */
                extern void BtlStage_GetLightVecB(void *dir);
                f32 l[4] __attribute__((aligned(16)));
                BtlStage_GetLightVecB(l);
                printf("bt3: view4: light dir x1000 %d %d %d: on the floor %d deg; camera side %d deg\n", (int)(l[0] * 1000.0f),
                       (int)(l[1] * 1000.0f), (int)(l[2] * 1000.0f), (int)(atan2f(l[0], l[2]) * 57.29578f),
                       (int)(sV4Orbit * 57.29578f));
            }
        }
    }
    if (!sV4Facing) {
        return;
    }
    printf("bt3: view4: facing pic %u t %d", gGsFrame, (int)(sV4.frame - s->tauntF0));
    for (i = 0; i < (s32)(sizeof(kNodes) / sizeof(kNodes[0])); i++) {
        f32 *m = (f32 *)BtlObj_GetNode(o, kNodes[i]);
        if (m == NULL) {
            continue;
        }
        m += 4; /* part + 0x10: mtx */
        printf(" n%02x p %d %d %d", (int)kNodes[i], (int)(m[12] * 10.0f), (int)(m[13] * 10.0f), (int)(m[14] * 10.0f));
        for (a = 0; a < 3; a++) {
            f32 x = m[a * 4], y = m[a * 4 + 1], z = m[a * 4 + 2], l = sqrtf(x * x + y * y + z * z);
            if (l <= 0.0f) {
                l = 1.0f;
            }
            printf(" a%d %d %d", (int)a, (int)(atan2f(x, z) * 57.29578f), (int)(y / l * 100.0f));
        }
    }
    printf("\n");
}

static void V4_Unshift(void) {
    s32 i, k;
    for (i = sV4ShiftN - 1; i >= 0; i--) {
        for (k = 0; k < sV4Shift[i].n; k++) {
            sV4Shift[i].at[k] = sV4Shift[i].v[k];
        }
    }
    sV4ShiftN = 0;
    for (i = sV4XfN - 1; i >= 0; i--) {
        memcpy(sV4XfObj[i] + 0x950, sV4XfSave[i], 0xF0);
    }
    sV4XfN = 0;
}

/* (part 194) The camera raised: x 0, at the layout's distance along the floor (camDist x cos pitch = 47.9 by default)
   in front (+z), camY over the floor (the game's y grows downwards: y = -camY), looking down by `pitch` degrees, by
   default exactly at the layout's point (0, camY of the layout, 0). The orbit camera's eye = target - dist x (cos p sin
   yaw, -sin p, cos p cos yaw) with yaw pi: a camera above its point has a negative p. */
static f32 sV4CamTY V4_HOST, sV4CamPitch V4_HOST, sV4CamDist V4_HOST;
/* (part skincel13, testing) BT3_VIEW4_ORBIT=deg: the camera orbited about the vertical through the four's middle AND my
   model turned by as much (BT3_VIEW4_YAW + this), so it faces the camera with the same framing while the stage (and its
   light, which stays the stage's) is seen from another side: the shop pictures choose where the light comes from
   (sV4Orbit, declared with sV4Facing). */

/* (part 207) The stage drawn lowered / turned / moved (kV4MapPlace down / yaw / dx / dz) without moving it: for its
   drawing the orbit camera looks from where it would be if the stage stood still and the world moved the other way
   (drawn point = R(yaw) x p + t, so the camera's point and eye are R(-yaw) x (x - t) and its turn yaw less), then the
   real camera is set again (OrbitCam_Update rebuilds the same view from the same values) before the models are drawn.
   1 when a stage camera was set. */
static s32 V4_StageCam(s32 on) {
    const V4MapPlace *pl = V4_MapPlace();
    f32 th, c, sn, vx, vy, vz;
    if (pl->down == 0 && pl->yaw == 0 && pl->dx == 0 && pl->dz == 0) {
        return 0;
    }
    if (on) {
        th = pl->yaw / 100.0f * 3.14159265f / 180.0f;
        c = cosf(th);
        sn = sinf(th);
        vx = 0.0f - pl->dx / 100.0f;
        vy = sV4CamTY - pl->down / 100.0f; /* (lowered = +y: the game's y grows downwards) */
        vz = 0.0f - pl->dz / 100.0f;
        OrbitCam_SetTarget(vx * c - vz * sn, vy, vx * sn + vz * c);
        OrbitCam_SetAngles(sV4CamPitch, 3.14159265f - th + sV4Orbit, 0.0f);
    } else {
        OrbitCam_SetTarget(0.0f, sV4CamTY, 0.0f);
        OrbitCam_SetAngles(sV4CamPitch, 3.14159265f + sV4Orbit, 0.0f);
    }
    OrbitCam_SetDist(sV4CamDist);
    OrbitCam_Update(0);
    return 1;
}

static void V4_Camera(void) {
    f32 p0 = sV4.lay[7] / 100.0f * 3.14159265f / 180.0f;
    f32 floorDist = sV4.lay[5] / 100.0f * cosf(p0);
    f32 eyeY = 0.0f - sV4.camY - V4_MapPlace()->camY / 100.0f; /* (part 205: the stage's line, 0 = as before) */
    f32 tY = sV4.lay[6] / 100.0f;
    f32 down, c;

    if (floorDist < 1.0f) {
        floorDist = 1.0f;
    }
    if (sV4.pitch == V4_PITCH_AIM) {
        down = atan2f(tY - eyeY, floorDist);
    } else {
        down = sV4.pitch * 3.14159265f / 180.0f;
        if (down > 1.4f) {
            down = 1.4f;
        } else if (down < -1.4f) {
            down = -1.4f;
        }
        tY = eyeY + floorDist * sinf(down) / cosf(down); /* the point on its view above / below the layout's point */
    }
    down += V4_MapPlace()->pitch / 100.0f * 3.14159265f / 180.0f; /* (part 205: the stage's line, 0 = as before) */
    c = cosf(down);
    OrbitCam_Reset();
    OrbitCam_SetFloorClamp(0);
    OrbitCam_SetTarget(0.0f, tY, 0.0f);
    OrbitCam_SetAngles(-down, 3.14159265f + sV4Orbit, 0.0f);
    OrbitCam_SetPitchLimit(1.5f);
    OrbitCam_SetDistRange(1.0f, 1000.0f);
    OrbitCam_SetDist(floorDist / c);
    sV4CamTY = tY; /* (part 207: kept for the stage's camera, V4_StageCam) */
    sV4CamPitch = -down;
    sV4CamDist = floorDist / c;
    if (sV4Sel && !sV4.trace) {
        return; /* (part 215: the select's View 2 says it with BT3_TRACE_SELV2 only) */
    }
    printf("bt3: view4: camera height %d, along the floor x10 %d, looking down x10 %d degrees at a point of height x10 %d; "
           "me %d\n", (int)sV4.camY, (int)(floorDist * 10.0f), (int)(down * 1800.0f / 3.14159265f), (int)(-tY * 10.0f),
           (int)sV4.me);
}

/* (part 201) The taunt of a character, without reading its whole animation file (1 MB: +2-3 ms a model, measured) nor
   the game's file queue: two words of the file's offset table (entries 0x186 / 0x187), then only the packed motion,
   read by the port straight from the file into a buffer of the port; decoded into a buffer of the port's region
   (V4_TAUNT_SIZE). None when the character has no such file or entry, or the motion is larger than the buffer. */
static u8 sV4Pack[V4_TAUNT_SIZE] V4_HOST;

static void V4_LoadTaunt(s32 chara) {
    s32 id = chara * 10 + 0x598;
    u32 off[2], t0 = Port_ViewUs();
    s32 packed, raw;

    sV4.ltaunt = 0;
    sV4.ltauntPacked = sV4.ltauntBytes = 0;
    if (!sV4.taunt) {
        sV4.ltauntUs = 0;
        return;
    }
    sV4.lanimBytes = (s32)Port_GameFileSize(id);
    if (sV4.lanimBytes <= 0 ||
        Port_GameFileReadAt(id, (sV4Motion + 1) * 4, off, 8) != 8 || off[1] == off[0]) {
        sV4.ltauntUs = Port_ViewUs() - t0;
        return;
    }
    packed = (s32)(off[1] - (off[0] >> 2 << 2));
    sV4.ltauntPacked = packed;
    if (packed <= 8 || packed > V4_TAUNT_SIZE || Port_GameFileReadAt(id, off[0] >> 2 << 2, sV4Pack, packed) != packed) {
        sV4.ltauntUs = Port_ViewUs() - t0;
        return;
    }
    raw = *(s32 *)sV4Pack;
    if (raw > 0 && raw <= V4_TAUNT_SIZE && *(s32 *)(sV4Pack + 4) <= packed - 8) {
        sV4.ltaunt = Port_ViewAlloc(V4_TAUNT_SIZE);
        if (sV4.ltaunt != 0) {
            Bpe_Decode(sV4Pack, (void *)sV4.ltaunt, &raw);
            sV4.ltauntBytes = raw;
        }
    } else {
        sV4.ltauntBytes = -raw; /* (larger than the buffer: no taunt, reported) */
    }
    sV4.ltauntUs = Port_ViewUs() - t0;
    if (sV4Sel) { /* (part menus12: L1's taunt in the online menu; a character without one is told) */
        printf("bt3: view4: the taunt of character %d: %d packed, %d bytes%c", (int)chara, (int)packed, (int)sV4.ltauntBytes, 10);
    }
}

/* (part 201) Starts a decoded motion on the object's layer 0 once, as BtlObjAnim_PlayModel does for the model's own. */
static void V4_PlayTaunt(u8 *o, u32 data) {
    *(u32 *)(o + V4_AP + 0x000) = data;                  /* anim.layer[0].data */
    *(f32 *)(o + V4_AP + 0x004) = (f32)((u16 *)data)[1]; /* .length = data->length */
    *(u16 *)(o + V4_AP + 0x008) = (u16)sV4Motion;         /* .id */
    memset(o + V4_AP + 0x00A, 0, 0x98 - 0x0A);           /* .cursor[] */
    *(u32 *)(o + V4_AP + 0x134) = 1;                     /* anim.mode = BOBJ_PLAY_ONCE */
    *(f32 *)(o + V4_AP + 0x138) = 0.0f;                  /* anim.frame */
    *(f32 *)(o + V4_AP + 0x13C) = 0.0f;                  /* anim.prevFrame */
    /* (anim.step stays the viewer's: 1 a blank = a fight's speed, 2 a fight frame of 2 blanks) */
}

/* One frame of the loader: up to `steps` steps (choosing, reading, creating); the hidden frames count once a frame. */
static void V4_Load(void) {
    s32 step;
    u32 t0 = Port_ViewUs(), t;

    for (step = 0; step < sV4.steps; step++) {
        V4Slot *s;
        if (sV4.lst == 0) { /* the next slot that shows something else than it should, round robin */
            s32 k;
            sV4.lq = -1;
            for (k = 0; k < sV4.n; k++) {
                s32 q = (sV4.lrr + k) % sV4.n;
                s = &sV4.slot[q];
                if (s->want >= 0 && !s->failed && (s->want != s->shown || s->wantCos != s->shownCos)) {
                    sV4.lq = q;
                    sV4.lrr = q + 1;
                    break;
                }
            }
            if (sV4.lq < 0) {
                break;
            }
            sV4.lst = 1;
        }
        s = &sV4.slot[sV4.lq];
        if (sV4.lst == 1) {
            sV4.lchara = s->want;
            sV4.lcos = s->wantCos;
            sV4.lf0 = sV4.frame;
            sV4.lt0 = Port_ViewUs();
            sV4.lread = sV4.lcreate = 0;
            sV4.ltaunt = sV4.ltauntUs = 0; /* (part 201) the taunt: read in the first hidden frame */
            sV4.ltauntTried = 0;
            sV4.lanimBytes = sV4.ltauntPacked = sV4.ltauntBytes = 0;
            sV4.lbuf = V4_AllocBuf();
            if (sV4.lbuf == 0) {
                printf("bt3: view4: slot %d: no memory for a model buffer (chara %d)\n", (int)sV4.lq, (int)sV4.lchara);
                s->failed = 1;
                sV4.fails++;
                sV4.lst = 0;
                continue;
            }
            memset(&sV4.lres, 0, sizeof(sV4.lres));
            sV4.lres.buf = (void *)sV4.lbuf;
            sV4.lres.id = -1;
            t = Port_ViewUs();
            if (sV4Sel) {
                /* (part 215) in the select the model is read by the port straight into its buffer (as the taunt and the
                   stages are), not through the game's file queue: the queue, its request history and the select's own
                   loads in it are the game's state, the same on the 4 copies whatever each one shows */
                s32 fid = V4_LookFile(sV4.lchara, sV4.lcos);
                s32 size = (s32)Port_GameFileSize(fid);
                if (size <= 0 || size > V4_MODEL_SIZE || Port_GameFileReadAt(fid, 0, (void *)sV4.lbuf, size) != size) {
                    printf("bt3: view4: slot %d: model file %d (chara %d look %d) not read (%d bytes)\n", (int)sV4.lq,
                           (int)fid, (int)sV4.lchara, (int)sV4.lcos, (int)size);
                    V4_FreeBuf(sV4.lbuf);
                    s->failed = 1;
                    sV4.fails++;
                    sV4.lst = 0;
                    continue;
                }
                memset((u8 *)sV4.lbuf + size, 0, ((size + 0x7FF) & ~0x7FF) - size); /* (the file's last sector, as read) */
                V4_LookApply(sV4.lchara, sV4.lcos, (u8 *)sV4.lbuf, size);
                sV4.lres.size = size;
                sV4.lres.id = fid;
            } else {
                BtlRes_LoadSingle(0, &sV4.lres, V4_LookFile(sV4.lchara, sV4.lcos));
            }
            sV4.lread += Port_ViewUs() - t;
            sV4.lst = 2;
            continue;
        }
        if (sV4.lst == 2) {
            s32 ready;
            t = Port_ViewUs();
            ready = sV4Sel ? 1 : File_UpdateRequests();
            sV4.lread += Port_ViewUs() - t;
            if (ready == 0) {
                continue;
            }
            if (s->want != sV4.lchara || s->wantCos != sV4.lcos) { /* changed meanwhile: thrown away, the new one next */
                V4_FreeBuf(sV4.lbuf);
                sV4.stale++;
                sV4.lst = 0;
                continue;
            }
            t = Port_ViewUs();
            sV4.lnodes = BtlObjPoolE0_GetFreeCount();
            sV4.lfaces = BtlObjPool70_GetFreeCount();
            sV4.lshadows = BtlObjPool3_GetFreeCount();
            sV4.lobj = BtlObj_Create(3, &sV4.lres, 1);
            if (sV4.lobj < 0) {
                printf("bt3: view4: slot %d: no object left (chara %d; %d objects in use)\n", (int)sV4.lq, (int)sV4.lchara,
                       (int)BtlObj_GetCount());
                V4_FreeBuf(sV4.lbuf);
                s->failed = 1;
                sV4.fails++;
                sV4.lst = 0;
                continue;
            }
            {
                u8 *o = BtlObj_Get(sV4.lobj);
                BtlObjAnim_PlayModel(o, 7, 2);
                V4_OBJ_FLAGS(o) &= ~0x02000000;
                BtlObj_SetPartVisible(o, 0, 0);
                V4_Place(sV4.lq, o, sV4.lchara);
            }
            sV4.lcreate = Port_ViewUs() - t;
            sV4.lnodes -= BtlObjPoolE0_GetFreeCount();
            sV4.lfaces -= BtlObjPool70_GetFreeCount();
            sV4.lshadows -= BtlObjPool3_GetFreeCount();
            sV4.lcount = 0;
            sV4.lst = 3;
        }
        break; /* the hidden frames start with the next frame */
    }
    if (sV4.lst == 3 && sV4.lf0 != sV4.frame && !sV4.ltauntTried) {
        /* (part 201) the new model's taunt, in the first of its hidden frames: not in the frame (and the time) of the
           model's own read and creation */
        V4_LoadTaunt(sV4.lchara);
        sV4.ltauntTried = 1;
    }
    if (sV4.lst == 3 && sV4.lf0 != sV4.frame && sV4.lcount++ >= sV4.hide - 1) {
        V4Slot *s = &sV4.slot[sV4.lq];
        u8 *o = BtlObj_Get(sV4.lobj);
        s32 c = sV4.lchara;
        BtlObj_SetPartVisible(o, 0, 1);
        if (s->obj >= 0) {
            BtlObj_Destroy(s->obj);
            V4_FreeBuf(s->buf);
        }
        V4_FreeBuf(s->taunt);
        s->taunt = sV4.ltaunt;
        sV4.ltaunt = 0;
        s->tauntOn = 0;
        if (s->taunt != 0) { /* (part 201) the new character's taunt, once; then its resting animation again */
            V4_PlayTaunt(o, s->taunt);
            s->tauntOn = 1;
            s->tauntF0 = sV4.frame;
        }
        if (sV4.loads == 0 && !sV4Sel) {
            /* (as ChrView does once a model is shown. part 215: it is the stage's ambient SOUND (StgAmb_Start: a loop on
               the second music player, MapBgm), not a light: not started in the select, whose music plays on) */
            StgAmb_Init();
        }
        s->obj = sV4.lobj;
        s->buf = sV4.lbuf;
        s->res = sV4.lres;
        s->shown = c;
        s->shownCos = sV4.lcos;
        sV4.loads++;
        if (sV4TestKind == 0 && c >= 0 && c < V4_CHARAS) {
            sV4AllFrames[c] = sV4.frame - sV4.lf0;
            sV4AllUs[c] = sV4.lread + sV4.lcreate;
            sV4AllRead[c] = sV4.lread;
            sV4AllCreate[c] = sV4.lcreate;
            sV4AllBytes[c] = sV4.lres.size;
            sV4AllDone[c] = 1;
        }
        if (sV4.trace) {
            printf("bt3: view4: load slot %d chara %d cos %d file %d bytes %d: shown after %d frames, read %u us, create %u us; "
                   "took nodes %d faces %d shadows %d; objs %d, free nodes %d faces %d shadows %d; table distance x100 %d; object %d at %08X; "
                   "animation file %d bytes, taunt %d packed / %d bytes (%d frames), read and decoded in %u us\n",
                   (int)sV4.lq, (int)c, (int)sV4.lcos,
                   (int)(c * 10 + sV4.lcos + 0x590), (int)sV4.lres.size, (int)(sV4.frame - sV4.lf0), sV4.lread, sV4.lcreate,
                   (int)sV4.lnodes, (int)sV4.lfaces, (int)sV4.lshadows,
                   (int)BtlObj_GetCount(), (int)BtlObjPoolE0_GetFreeCount(), (int)BtlObjPool70_GetFreeCount(),
                   (int)BtlObjPool3_GetFreeCount(), (int)(*(f32 *)((u8 *)ChrView_GetCharaInfo(c) + 0x34) * 100.0f),
                   (int)sV4.lobj, (unsigned)(u32)o, (int)sV4.lanimBytes, (int)sV4.ltauntPacked,
                   (int)sV4.ltauntBytes, s->taunt != 0 ? (int)((u16 *)s->taunt)[1] : 0, sV4.ltauntUs);
        }
        sV4.lst = 0;
    }
    sV4.frameLoadUs = Port_ViewUs() - t0;
}

#define V4_STATE_SIZE 0x198 /* the object's draw state (BtlObjState at + 0xA40, with the port's 4 views) */
extern void BtlObj_UpdateView(void *obj);
static u8 sV4Black[V4_STATE_SIZE] V4_HOST;
static u8 *sV4BlackObj V4_HOST;

/* The 3D scene: the viewer's frame (ChrView_Update) with a fixed camera, the slots' objects and the dimming. */
/* (part 244) Where each slot's player name goes in View 2: at the feet of the model as it is drawn (V4_Present's
   places), in page units (512 x 448), worked out while the scene is drawn from the view's own matrix (world2screen:
   GS screen coordinates, the page's middle at 2048): read only, nothing of the game's written. The select's 2D
   (menu_e_b.c TeamSel_PortNamesV2) draws the names there right after. Host state, not the game's.
   (Feet, not the head: measured, the head's top from the model's bounds came out 20 % too high in the fighting stance,
   and at head height the Select Color panels and the roster cover the partners' names; under the feet nothing of the
   2D is.) */
static f32 sV4NameAt[4][3] V4_HOST; /* x, y of the feet, 1 = known this frame */
static s32 sV4NameTrace V4_HOST = -1, sV4NameSaid[4] V4_HOST;
static void V4_NameAnchors(void) {
    extern char *getenv(const char *);
    const f32 *m = (const f32 *)((u8 *)gBtlCamView + 0x140); /* View.world2screen, rows: the translation in row 3 */
    s32 q;
    if (sV4NameTrace < 0) {
        sV4NameTrace = getenv("BT3_TRACE_SELNAMES") != NULL;
    }
    for (q = 0; q < 4; q++) {
        u8 *o;
        const f32 *xf, *box;
        f32 p[3], X, Y, W;
        sV4NameAt[q][2] = 0.0f;
        if (q >= sV4.n || sV4.slot[q].obj < 0) {
            continue;
        }
        o = BtlObj_Get(sV4.slot[q].obj);
        xf = (const f32 *)(o + 0x9A0);         /* the object's matrix (moved by V4_Present for this drawing) */
        box = (const f32 *)(o + 0xA40 + 0x154); /* its bounds: min x y z, max x y z (the size trace's) */
        p[0] = xf[12];
        p[1] = xf[13];
        p[2] = xf[14];
        X = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
        Y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
        W = p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15];
        if (W <= 0.0001f) {
            continue;
        }
        sV4NameAt[q][0] = X / W - 1792.0f;
        sV4NameAt[q][1] = Y / W - 1824.0f;
        sV4NameAt[q][2] = 1.0f;
        if (sV4NameTrace && sV4NameSaid[q] != sV4.slot[q].shown + 1) {
            sV4NameSaid[q] = sV4.slot[q].shown + 1;
            printf("bt3: selnames: View 2 slot %d chara %d: feet %.2f %.2f %.2f (bounds y %.2f..%.2f, scale %.3f), on the page %.1f %.1f%c",
                   (int)q, (int)sV4.slot[q].shown, p[0], p[1], p[2], box[1], box[4], V4_OBJ_SCALE(o), sV4NameAt[q][0], sV4NameAt[q][1], 10);
        }
    }
}

/* (part 244) 1 and the place of slot q's feet in View 2's last drawing (page units); 0 when not known. */
s32 Port_View4NameAt(s32 q, f32 *x, f32 *y) {
    if (q < 0 || q >= 4 || sV4NameAt[q][2] == 0.0f) {
        return 0;
    }
    *x = sV4NameAt[q][0];
    *y = sV4NameAt[q][1];
    return 1;
}

static void V4_Draw3D(void) {
    f32 saved[V4_MAX][4];
    s32 q, k, stageCam;
    u32 t0 = Port_ViewUs();

    OrbitCam_Update(0);
    if (sV4.stage) {
        gBtlStage[2] &= ~1;
    } else {
        gBtlStage[2] |= 1;
    }
    for (q = 0; q < sV4.n; q++) { /* places before the poses are computed */
        V4Slot *s = &sV4.slot[q];
        if (s->obj >= 0) {
            u8 *o = BtlObj_Get(s->obj);
            V4_Place(q, o, s->shown);
            if (s->tauntAsk) { /* (part menus12) L1's taunt: from its first frame, cutting one that plays */
                s->tauntAsk = 0;
                if (s->taunt != 0) {
                    V4_PlayTaunt(o, s->taunt);
                    s->tauntOn = 1;
                    s->tauntF0 = sV4.frame;
                }
            }
            if (s->tauntOn && *(u32 *)(o + V4_AP + 0x134) == 0) { /* (part 201) the taunt is over (BOBJ_PLAY_NONE): resting again */
                if (sV4.trace) {
                    printf("bt3: view4: slot %d chara %d: taunt over after %d frames (length %d, step x100 %d)\n",
                           (int)q, (int)s->shown, (int)(sV4.frame - s->tauntF0), (int)*(f32 *)(o + V4_AP + 0x004),
                           (int)(*(f32 *)(o + V4_AP + 0x140) * 100.0f));
                }
                BtlObjAnim_StartBlend(o, 0.2f);
                BtlObjAnim_PlayModel(o, 7, 2);
                s->tauntOn = 0;
            }
            {   /* (part 201b) the blend into the resting animation runs out: only the fighters' code lowers anim.blend
                   (BtlAnim_Advance and its kin, btl_char_status_anim.c), nothing does it for the viewer's objects, so
                   it stayed at 1 and BtlObjAnim_SamplePose kept showing the taunt's last pose (the stored "from"
                   pose) while the resting animation ran underneath: the model stood still. Lowered here by its
                   step, as BtlAnim_Advance does, once a frame before the pose is sampled. */
                f32 *blend = (f32 *)(o + V4_AP + 0x144);
                if (*blend > 0.0f) {
                    *blend -= *(f32 *)(o + V4_AP + 0x148); /* anim.blendStep */
                    if (*blend < 0.0f) {
                        *blend = 0.0f;
                    }
                }
            }
        }
    }
    if (sV4.lst == 3) {
        V4_Place(sV4.lq, BtlObj_Get(sV4.lobj), sV4.lchara);
    }
    BtlObj_UpdateAll();
    BtlObj_UpdateVisibility(0);
    BtlObj_FinishVisibility(0);
    for (q = 0; q < sV4.n; q++) { /* half brightness: the view's light colour, for this drawing only */
        if (sV4.slot[q].obj >= 0 && sV4.dim == 2 && V4_IsDimmed(q)) {
            /* (part 194) the game's black silhouette, for this drawing only: the object's whole draw state kept
               (the game's "off" is not the exact undo of its "on": part 193 put it before the update, and the
               state of the frame then differed from the other modes'), the colour mode set and the view's record
               rebuilt with it, all written back after the drawing */
            u8 *o = BtlObj_Get(sV4.slot[q].obj);
            memcpy(sV4Black, o + 0xA40, V4_STATE_SIZE);
            sV4BlackObj = o;
            BtlObj_SetColorMode(o, 3, 1);
            BtlObj_UpdateView(o);
        }
        if (sV4.slot[q].obj >= 0 && sV4.dim == 1 && V4_IsDimmed(q)) {
            f32 *c = V4_OBJ_COLOR(BtlObj_Get(sV4.slot[q].obj));
            for (k = 0; k < 4; k++) {
                saved[q][k] = c[k];
            }
            for (k = 0; k < 3; k++) {
                c[k] = c[k] * sV4.dimk / 100.0f;
            }
        }
    }
    BtlStage_Update();
    BtlScene_Update();
    Gfx_MarkPass(1);
    stageCam = V4_StageCam(1); /* (part 207: the stage's own line, drawing only) */
    if (sV4.stage) {
        StgModel_Cull(gBtlCamView);
        StgModel_Draw(gBtlCamView);
    }
    Gfx_MarkPass(3);
    StgFx_DrawPreNoCheck();
    if (stageCam) {
        V4_StageCam(0);
    }
    Gfx_MarkPass(2);
    V4_Present();
    V4_FacingLog(); /* (part skincel13, testing: BT3_VIEW4_FACING) */
    V4_NameAnchors(); /* (part 244) */
    sV4Drawing = 1; /* (part 208: Port_ObjLightGain) */
    BtlObjDraw_Draw();
    sV4Drawing = 0;
    V4_Unshift();
    Gfx_MarkPass(0);
    Gfx_MarkPass(4);
    Gfx_AddDefaultEnv();
    BtlScene_Draw(1);
    Ot_Draw();
    Gfx_MarkPass(0);
    for (q = 0; q < sV4.n; q++) { /* put back what only the drawing was to see */
        if (sV4.slot[q].obj >= 0 && V4_IsDimmed(q)) {
            if (sV4.dim == 1) {
                f32 *c = V4_OBJ_COLOR(BtlObj_Get(sV4.slot[q].obj));
                for (k = 0; k < 4; k++) {
                    c[k] = saved[q][k];
                }
            }
        }
    }
    if (sV4BlackObj != NULL) {
        memcpy(sV4BlackObj + 0xA40, sV4Black, V4_STATE_SIZE);
        sV4BlackObj = NULL;
    }
    sV4.drawUs = Port_ViewUs() - t0;
}

static void V4_Stats(const char *what) {
    printf("bt3: view4: stats %s: frame %d, loads %d, thrown %d, failed %d, objs %d (most %d), free: nodes %d (least %d) "
           "faces %d (least %d) shadows %d (least %d); loader most %u us in a frame, frames over 16.7 ms %u; 3D frame avg %u us "
           "most %u us; whole frame avg %u us\n",
           what, (int)sV4.frame, (int)sV4.loads, (int)sV4.stale, (int)sV4.fails, (int)BtlObj_GetCount(), (int)sV4.maxObj,
           (int)BtlObjPoolE0_GetFreeCount(), (int)sV4.minE0, (int)BtlObjPool70_GetFreeCount(), (int)sV4.min70,
           (int)BtlObjPool3_GetFreeCount(), (int)sV4.min3, sV4.maxLoadUs, sV4.over16,
           sV4.drawN ? sV4.drawSum / sV4.drawN : 0, sV4.drawMax, sV4.drawN ? sV4.frameUs / sV4.drawN : 0);
    {   /* (part 201) the slots' animations: id, frame / length, mode, step */
        s32 q;
        for (q = 0; q < 4 && q < sV4.n; q++) {
            if (sV4.slot[q].obj >= 0) {
                u8 *o = BtlObj_Get(sV4.slot[q].obj);
                printf("bt3: view4: anim slot %d: id %d frame x100 %d of %d, mode %d, step x100 %d, taunt %d, manual %d, blend x100 %d\n", (int)q,
                       (int)*(u16 *)(o + V4_AP + 0x008), (int)(*(f32 *)(o + V4_AP + 0x138) * 100.0f), (int)*(f32 *)(o + V4_AP + 0x004),
                       (int)*(u32 *)(o + V4_AP + 0x134), (int)(*(f32 *)(o + V4_AP + 0x140) * 100.0f), (int)sV4.slot[q].tauntOn, (int)*(s32 *)(o + V4_AP + 0x130),
                       (int)(*(f32 *)(o + V4_AP + 0x144) * 100.0f));
            }
        }
    }
    V4_HeapLine(what);
}

static s32 V4_AllShown(void) {
    s32 q;
    for (q = 0; q < sV4.n; q++) {
        V4Slot *s = &sV4.slot[q];
        if (s->want >= 0 && !s->failed && (s->want != s->shown || s->wantCos != s->shownCos)) {
            return 0;
        }
    }
    return sV4.lst == 0;
}

static s32 V4_Rand(s32 n) {
    sV4Rand = sV4Rand * 1103515245u + 12345u;
    return (s32)((sV4Rand >> 16) % (u32)n);
}

/* (part 208, testing) The size of a slot's model: its bounds (BtlObjState.box, + 0x154 of the draw state in the port's
   object: the console's + 0xB4 moved by its 2 more views), unscaled by the model's viewer scale, in game units x100:
   height (y), width (x) and depth (z). Printed by BT3_VIEW4_TEST=all for each character once shown (BT3_VIEW4_ALLWAIT
   frames, 2; BT3_VIEW4_TAUNT=0 to measure the resting pose). */
static s32 sV4AllWait V4_HOST = 2;
static void V4_SizeLine(s32 q) {
    u8 *o;
    f32 *box, sc;
    if (q < 0 || q >= sV4.n || sV4.slot[q].obj < 0) {
        return;
    }
    o = BtlObj_Get(sV4.slot[q].obj);
    box = (f32 *)(o + 0xA40 + 0x154);
    sc = V4_OBJ_SCALE(o);
    if (sc <= 0.0f) {
        sc = 1.0f;
    }
    printf("bt3: view4: size chara %d: height x100 %d width x100 %d depth x100 %d (viewer scale x1000 %d, table distance x100 %d)\n",
           (int)sV4.slot[q].shown, (int)((box[4] - box[1]) / sc * 100.0f), (int)((box[3] - box[0]) / sc * 100.0f),
           (int)((box[5] - box[2]) / sc * 100.0f), (int)(sc * 1000.0f),
           (int)(*(f32 *)((u8 *)ChrView_GetCharaInfo(sV4.slot[q].shown) + 0x34) * 100.0f));
}

/* Scripted measurements (BT3_VIEW4_TEST): returns 1 when the screen is to be left. */
static s32 V4_Script(void) {
    s32 q;
    if (sV4TestKind == 0) { /* all: each character once, in turn on the 4 slots, each waited for */
        if (sV4Sheet && sV4SheetEnd > 0) { /* the last picture is being taken: leave a few frames later */
            return --sV4SheetEnd == 0;
        }
        if (V4_AllShown() && sV4TestWait++ >= sV4AllWait) {
            sV4TestWait = 0;
            if (sV4Sheet && sV4SheetShot != sV4TestStep && sV4TestStep > sV4Test[1] &&
                ((sV4TestStep - sV4Test[1]) % 4 == 0 || sV4TestStep > sV4Test[2])) {
                sV4SheetShot = sV4TestStep; /* the picture now, the next character only 8 frames later (the renderer lags) */
                sV4TestWait = sV4AllWait - 8;
                gPortShotRequest = 1;
                printf("bt3: view4: sheet picture: characters %d %d %d %d\n", (int)sV4.slot[0].shown, (int)sV4.slot[1].shown,
                       (int)sV4.slot[2].shown, (int)sV4.slot[3].shown);
                if (sV4TestStep > sV4Test[2]) {
                    sV4SheetEnd = 20;
                }
                return 0;
            }
            if (sV4TestStep > sV4Test[2]) {
                for (q = 0; q < 4; q++) {
                    V4_SizeLine(q);
                }
                return 1;
            }
            V4_SizeLine(sV4TestStep % 4);
            sV4.slot[sV4TestStep % 4].want = sV4TestStep;
            sV4.slot[sV4TestStep % 4].wantCos = sV4TestCos; /* (part skincel13: BT3_VIEW4_TESTCOS, default 0) */
            sV4TestStep++;
        }
    } else if (sV4TestKind == 1) { /* burst: the 4 "cursors" move all the time for n frames, then everything shown */
        static const s32 kEvery[4] = { 7, 11, 13, 17 };
        if (sV4.frame < sV4Test[1]) {
            for (q = 0; q < 4 && q < sV4.n; q++) {
                if (sV4.frame % kEvery[q] == 0) {
                    sV4.slot[q].want = V4_Rand(V4_CHARAS);
                    sV4.slot[q].wantCos = V4_Rand(4) == 0 ? 1 : 0;
                }
            }
        } else if (V4_AllShown() && sV4TestWait++ >= 10) {
            return 1;
        }
    } else if (sV4TestKind >= 2) { /* cycles / pool: everything shown, 10 frames, then the screen is left */
        if (V4_AllShown() && sV4TestWait++ >= 10) {
            sV4TestWait = 0;
            return 1;
        }
    }
    return 0;
}

static void V4_Keys(void) {
    Pad *p = &gPad[0];
    V4Slot *s = &sV4.slot[sV4.cur];
    f32 x = p->gameRight[0];

    if (x > 0.15f || x < -0.15f) {
        sV4.yaw += x * 0.06f;
        if (sV4.yaw > 3.14159265f) {
            sV4.yaw -= 6.2831853f;
        } else if (sV4.yaw < -3.14159265f) {
            sV4.yaw += 6.2831853f;
        }
    }
    if (p->gameRepeat & PADG_RIGHT) {
        s->want = (s->want + 1) % V4_CHARAS;
        s->failed = 0;
    } else if (p->gameRepeat & PADG_LEFT) {
        s->want = (s->want + V4_CHARAS - 1) % V4_CHARAS;
        s->failed = 0;
    } else if (p->gamePressed & PADG_DOWN) {
        sV4.cur = (sV4.cur + 1) % sV4.n;
        printf("bt3: view4: keys change slot %d\n", (int)sV4.cur);
    } else if (p->gamePressed & PADG_UP) {
        sV4.cur = (sV4.cur + sV4.n - 1) % sV4.n;
        printf("bt3: view4: keys change slot %d\n", (int)sV4.cur);
    } else if (p->gamePressed & PADG_R1) {
        s->wantCos = (s->wantCos + 1) % 4;
        s->failed = 0;
    } else if (p->gamePressed & PADG_L1) {
        s->wantCos = (s->wantCos + 3) % 4;
        s->failed = 0;
    } else if (p->gamePressed & PADG_CROSS) {
        sV4.dim = (sV4.dim + 1) % 3;
        printf("bt3: view4: dim mode %d\n", (int)sV4.dim);
    } else if (p->gamePressed & PADG_SQUARE) {
        sV4.panel = (sV4.panel + 1) % 3;
        printf("bt3: view4: 2D panel %d\n", (int)sV4.panel);
    } else if (p->gamePressed & PADG_CIRCLE) {
        sV4.stage = !sV4.stage;
        printf("bt3: view4: backdrop %d\n", (int)sV4.stage);
    } else if (p->gamePressed & PADG_R2) {
        V4_MapRequest(V4_MapStepIdx(sV4MapIdx, 1));
    } else if (p->gamePressed & PADG_L2) {
        V4_MapRequest(V4_MapStepIdx(sV4MapIdx, -1));
    } else if (p->gamePressed & PADG_SELECT) {
        sV4MapNote = !sV4MapNote;
        sV4MapNoteAt = -9999;
    } else if (p->gamePressed & PADG_TRIANGLE) {
        sV4.leave = 1;
    }
}

static void V4_Begin(s32 cycle) {
    s32 chars[V4_MAX], cos[V4_MAX], nc, ncos, q;
    static const s32 kDefault[4] = { 0, 77, 42, 133 };

    sV4.n = V4_Env("BT3_VIEW4_N", 4);
    sV4.n = sV4.n < 1 ? 1 : sV4.n > V4_MAX ? V4_MAX : sV4.n;
    sV4.me = V4_Env("BT3_VIEW4_ME", 0) & 3;
    sV4.camY = V4_Env("BT3_VIEW4_CAMY", 20);
    sV4.taunt = V4_Env("BT3_VIEW4_TAUNT", 1);
    sV4Motion = V4_Env("BT3_VIEW4_MOTION", V4_TAUNT);
    sV4Facing = V4_Env("BT3_VIEW4_FACING", 0);
    sV4ShotAt = V4_Env("BT3_VIEW4_SHOTAT", 0);
    sV4TestCos = V4_Env("BT3_VIEW4_TESTCOS", 0) & 3;
    sV4AllWait = V4_Env("BT3_VIEW4_ALLWAIT", 2);
    sV4Sheet = V4_Env("BT3_VIEW4_SHEET", 0);
    sV4SheetEnd = 0;
    sV4SheetShot = -1;
    sV4NoScale = V4_Env("BT3_VIEW4_NOSCALE", 0);
    sV4Common = V4_Env("BT3_VIEW4_COMMON", V4_SIZE_COMMON);
    sV4Common = sV4Common < 100 ? V4_SIZE_COMMON : sV4Common;
    sV4NoLightFix = V4_Env("BT3_VIEW4_NOLIGHTFIX", 0);
    sV4.pitch = V4_Env("BT3_VIEW4_PITCH", V4_PITCH_AIM);
    sV4.dim = V4_Env("BT3_VIEW4_DIM", 1);
    sV4.dimk = V4_Env("BT3_VIEW4_DIMK", 50);
    sV4.panel = V4_Env("BT3_VIEW4_PANEL", 0); /* (part 205: "dejémoslo limpio por ahora") */
    sV4.stage = V4_Env("BT3_VIEW4_STAGE", 1);
    sV4.wide3d = V4_Env("BT3_VIEW4_WIDE3D", 0);
    sV4.steps = V4_Env("BT3_VIEW4_STEPS", 8);
    sV4.hide = V4_Env("BT3_VIEW4_HIDE", 3);
    sV4.heap = V4_Env("BT3_VIEW4_HEAP", 0);
    sV4.stats = V4_Env("BT3_VIEW4_STATS", 0);
    sV4.trace = V4_Env("BT3_VIEW4_TRACE", 1);
    for (q = 0; q < 8; q++) {
        sV4.lay[q] = kV4Layout[q];
    }
    V4_List("BT3_VIEW4_LAYOUT", sV4.lay, 8);
    nc = V4_List("BT3_VIEW4_CHARS", chars, V4_MAX);
    ncos = V4_List("BT3_VIEW4_COS", cos, V4_MAX);
    for (q = 0; q < V4_MAX; q++) {
        V4Slot *s = &sV4.slot[q];
        memset(s, 0, sizeof(*s));
        s->want = q >= sV4.n ? -1 : q < nc ? chars[q] : q < 4 ? kDefault[q] : (q * 37) % V4_CHARAS;
        if (s->want >= 0 && sV4TestKind == 2) { /* cycles: other characters every time */
            s->want = (s->want + cycle * 7) % V4_CHARAS;
        }
        if (s->want >= V4_CHARAS) {
            s->want = 0;
        }
        s->wantCos = q < ncos ? cos[q] & 3 : 0;
        s->shown = s->shownCos = -1;
        s->obj = -1;
    }
    if (sV4TestKind == 0) {
        for (q = 0; q < V4_MAX; q++) {
            sV4.slot[q].want = -1;
        }
        sV4TestStep = sV4Test[1];
    }
    sV4.lst = 0;
    sV4.lrr = 0;
    sV4Orbit = V4_Env("BT3_VIEW4_ORBIT", 0) * 3.14159265f / 180.0f;
    sV4.yaw = (V4_Env("BT3_VIEW4_YAW", 0) + V4_Env("BT3_VIEW4_ORBIT", 0)) * 3.14159265f / 180.0f; /* (testing: the turn the right stick gives, in degrees) */
    sV4.cur = 0;
    sV4.frame = 0;
    sV4.leave = 0;
    sV4.loads = sV4.stale = sV4.fails = 0;
    sV4.minE0 = sV4.min70 = sV4.min3 = 9999;
    sV4.maxObj = 0;
    sV4.drawSum = sV4.drawN = sV4.drawMax = sV4.frameUs = 0;
    sV4.maxLoadUs = sV4.over16 = 0;
    sV4.frameT0 = 0;
    sV4TestWait = 0;
    V4_Camera();
}

/* Everything the viewer made, given back (the objects and their buffers; a load in progress included). */
static void V4_End(void) {
    s32 q;
    if (sV4.lst == 2) {
        while (!sV4Sel && File_UpdateRequests() == 0) { /* (the read finishes: its buffer is then given back; part 215: the
                                                           select's reads are the port's, already done) */
        }
        V4_FreeBuf(sV4.lbuf);
    } else if (sV4.lst == 3) {
        BtlObj_Destroy(sV4.lobj);
        V4_FreeBuf(sV4.lbuf);
        V4_FreeBuf(sV4.ltaunt);
        sV4.ltaunt = 0;
    }
    sV4.lst = 0;
    for (q = 0; q < V4_MAX; q++) {
        V4Slot *s = &sV4.slot[q];
        if (s->obj >= 0) {
            BtlObj_Destroy(s->obj);
            V4_FreeBuf(s->buf);
            s->obj = -1;
        }
        V4_FreeBuf(s->taunt);
        s->taunt = 0;
        s->tauntOn = 0;
    }
    StgAmb_Term();
}

static s32 V4_CmpU32(u32 *a, s32 n, s32 k) { /* the k-th smallest of a[0..n-1] (n small: a selection) */
    u32 tmp[V4_CHARAS];
    s32 i, j;
    for (i = 0; i < n; i++) {
        tmp[i] = a[i];
    }
    for (i = 0; i <= k; i++) {
        for (j = i + 1; j < n; j++) {
            if (tmp[j] < tmp[i]) {
                u32 t = tmp[i];
                tmp[i] = tmp[j];
                tmp[j] = t;
            }
        }
    }
    return (s32)tmp[k];
}

static void V4_AllSummary(void) {
    u32 us[V4_CHARAS], fr[V4_CHARAS], rd[V4_CHARAS], cr[V4_CHARAS];
    s32 c, n = 0, over = 0, maxc = -1;
    for (c = 0; c < V4_CHARAS; c++) {
        if (sV4AllDone[c]) {
            us[n] = sV4AllUs[c];
            fr[n] = (u32)sV4AllFrames[c];
            rd[n] = sV4AllRead[c];
            cr[n] = sV4AllCreate[c];
            if (sV4AllUs[c] > 200000u) {
                over++;
            }
            if (maxc < 0 || sV4AllUs[c] > sV4AllUs[maxc]) {
                maxc = c;
            }
            n++;
        }
    }
    if (n == 0) {
        return;
    }
    printf("bt3: view4: all: %d characters; load (read + create) median %d us, max %d us (chara %d, %d bytes); read median %d "
           "max %d; create median %d max %d; frames until shown median %d max %d; over 200 ms: %d\n",
           (int)n, V4_CmpU32(us, n, n / 2), V4_CmpU32(us, n, n - 1), (int)maxc, (int)sV4AllBytes[maxc], V4_CmpU32(rd, n, n / 2),
           V4_CmpU32(rd, n, n - 1), V4_CmpU32(cr, n, n / 2), V4_CmpU32(cr, n, n - 1), V4_CmpU32(fr, n, n / 2),
           V4_CmpU32(fr, n, n - 1), (int)over);
}

/* The screen: CharRef_Init (the game's: windows, and the model viewer's modules), this loop, CharRef_Term. With
   BT3_VIEW4_TEST=cycles,n it is entered and left n times. */
s32 Port_View4Run(s32 section) {
    s32 cycles = 1, cycle, args[3], k;

    args[0] = args[1] = args[2] = -1;
    sV4TestKind = Port_ViewEnvTest(args, 3);
    if (sV4TestKind >= 0) {
        sV4Test[1] = sV4TestKind == 0 ? 0 : sV4TestKind == 1 ? 2700 : 1;
        sV4Test[2] = V4_CHARAS - 1;
        for (k = 0; k < 2; k++) {
            if (args[k] >= 0) {
                sV4Test[k + 1] = args[k];
            }
        }
        if (sV4TestKind == 2) {
            cycles = sV4Test[1] > 0 ? sV4Test[1] : 1;
        }
    }
    V4_HeapLine("before the screen");
    for (cycle = 0; cycle < cycles; cycle++) {
        CharRef_Init(section);
        if (cycle == 0) {
            s32 with, without;
            V4_HeapLine("screen open (CharRef + model viewer modules), no model");
            /* what the model viewer's modules alone take (ChrView_Init: its 2 model buffers, the battle object work,
               the backdrop file, the scene...): measured by ending and starting them again */
            with = Heap_GetFreeSize();
            ChrView_Term();
            without = Heap_GetFreeSize();
            ChrView_Init();
            printf("bt3: view4: heap: the model viewer's modules (ChrView_Init) take %d bytes (%d of them its 2 unused model "
                   "buffers); free again %d\n", (int)(without - with), (int)(2 * V4_MODEL_SIZE), (int)Heap_GetFreeSize());
        }
        V4_Begin(cycle);
        V4_MapBegin();
        ColorFade_StartIn(0, 0, 0, 0x14);
        while (1) {
            u32 t0 = Port_ViewUs();
            Gfx_BeginFrame();
            Pad_Update();
            Snd_Update();
            ColorFade_Update();
            Port_MenuScene3D(sV4.wide3d);
            V4_Keys();
            if (sV4TestKind >= 0 && V4_Script()) {
                sV4.leave = 1;
            }
            if (V4_MapScript()) {
                sV4.leave = 1;
            }
            V4_MapStep();
            V4_MapLine(0);
            V4_Load();
            V4_Draw3D();
            if (sV4.panel >= 1) { /* the game's own 2D over the 3D: its message and icon windows (and its movie) */
                Port_MenuPage(17);
                if (sV4.panel >= 2) {
                    Flash_Advance(&gCharRef->flash[0]);
                    Flash_Draw(&gCharRef->flash[0]);
                }
                IconWin_Draw();
                MsgWin_Draw(0, 0, 0);
                Port_MenuPage(0);
            }
            ColorFade_Draw();
            File_Stub264D90();
            Gfx_EndFrame(1);
            Dma_Flush();
            /* measurements */
            if (sV4.frameLoadUs > sV4.maxLoadUs) {
                sV4.maxLoadUs = sV4.frameLoadUs;
            }
            if (sV4.frameLoadUs > 16700u) {
                sV4.over16++;
            }
            sV4.drawSum += sV4.drawUs;
            sV4.drawN++;
            if (sV4.drawUs > sV4.drawMax) {
                sV4.drawMax = sV4.drawUs;
            }
            sV4.frameUs += Port_ViewUs() - t0;
            if (BtlObj_GetCount() > sV4.maxObj) {
                sV4.maxObj = BtlObj_GetCount();
            }
            if (BtlObjPoolE0_GetFreeCount() < sV4.minE0) {
                sV4.minE0 = BtlObjPoolE0_GetFreeCount();
            }
            if (BtlObjPool70_GetFreeCount() < sV4.min70) {
                sV4.min70 = BtlObjPool70_GetFreeCount();
            }
            if (BtlObjPool3_GetFreeCount() < sV4.min3) {
                sV4.min3 = BtlObjPool3_GetFreeCount();
            }
            sV4.frame++;
            if (sV4.stats > 0 && sV4.frame % sV4.stats == 0) {
                V4_Stats("periodic");
                sV4.drawSum = sV4.drawN = sV4.drawMax = sV4.frameUs = 0;
            }
            if (sV4.leave) {
                break;
            }
        }
        if (sV4MapTest[0] > 0 || sV4MapSwaps > 0) {
            printf("bt3: view4: map list: %d swaps, %d failed; the stage loader's most in a frame %u us (swap most %u us), "
                   "frames over 16.7 ms %d\n", (int)sV4MapSwaps, (int)sV4MapFails, sV4MapMaxUs, sV4MapSwapMax, (int)sV4MapOver16);
        }
        if (sV4TestKind != 2 || cycle == 0 || cycle == cycles - 1) {
            V4_Stats(sV4TestKind == 2 ? (cycle == 0 ? "cycle 1, all shown" : "last cycle, all shown") : "end, all shown");
        }
        V4_End();
        Port_MenuScene3D(0);
        Dma_ResetBuffers();
        V4_MapPutBack();
        CharRef_Term();
        V4_MapFree();
        if (sV4TestKind == 2) {
            char what[48];
            sprintf(what, "after leaving %d", (int)(cycle + 1));
            if (cycle < 3 || cycle == cycles - 1 || (cycle + 1) % 25 == 0) {
                V4_HeapLine(what);
            }
        } else {
            V4_HeapLine("after leaving the screen");
        }
    }
    if (sV4TestKind == 0) {
        V4_AllSummary();
    }
    if (sV4TestKind >= 0 || sV4MapTest[0] > 0) {
        printf("bt3: view4: test done\n");
        if (V4_Env("BT3_VIEW4_EXIT", 1)) { /* (0: back to the main menu instead, as the triangle does) */
            exit(0);
        }
    }
    return 0;
}

/* ===================================================================================================================
 * (part 215) THE ONLINE SELECT'S VIEW 2: this viewer, as approved in the prototype above (the camera, the order by who
 * looks, my model turned with the right stick, the taunt on loading then the resting animation, the common size, the
 * light, the viewer's own backdrop 0x197 = the table's entry 0, a clean screen), run inside the team select
 * (src/menu/menu_e_b.c, TeamSel_PortV2*: who asks for which model, when, and SELECT). Everything it needs and makes is
 * kept OUT of the game's memory, so the 4 copies of a session keep the same game state whichever view each one shows:
 *   - the battle object / stage / scene modules (what ChrView_Init sets up for Character Reference: the object work,
 *     the orbit camera, the stage's effects, the ordering table, the scene) are started and ended here with every game
 *     heap request sent to the port's view region (src/sys/heap.c gPortHeapToView; Heap_Free gives such a block back to
 *     the region): the game heap is never touched;
 *   - the backdrop file, the models and the taunts are read by the port (Port_GameFileReadAt) into that region: neither
 *     the game's file queue nor its jobs are used (ChrView_Init's job, blocking load, file cancel, ADX stop and screen
 *     fade are left out: they would stop the select's loads, its music or its fade);
 *   - the stage's ambient sound is not started (StgAmb_Init, see V4_Load);
 *   - what is written into the game's own variables (the common resource's stage pointer, the battle work's pause bit,
 *     the modules' pointers) is put back as it was when View 2 ends; the modules' other variables are those a fight's
 *     set-up starts again (measured: SELECT_SCREEN_RECON.md "Parte 215").
 * Port_View4SelBegin / End: start / end it (between two frames); Port_View4SelWant: what quadrant q (0 leader A, 1 leader
 * B, 2 partner A, 3 partner B) should show: a character and a look (V4_LookFile); Port_View4SelFrame: the frame's loader
 * step and my model's turn; Port_View4SelDraw: the 3D scene (first thing of the select's frame, before its 2D).
 * =================================================================================================================== */
extern s32 gPortHeapToView; /* src/sys/heap.c */
extern u8 *Port_V4BattleWork(void) __asm__("Battle_GetWork");
extern void BtlObj_Init(s32 prealloc);
extern void BtlObj_Term(void);
extern void BtlObj_SetUnk44FC4(f32 value);
extern void OrbitCam_Init(void);
extern void OrbitCam_Term(void);
extern void StgFx_Init(void);
extern void StgFx_Term(void);
extern void Ot_Init(void);
extern void Ot_Term(void);
extern void BtlScene_Init(s32 layerMask);
extern void BtlScene_Term(void);
extern int gPortMenuMode;          /* port/src/headless.c */
extern int Port_IsWide(void);      /* port/src/plat_stub.c */
extern int Port_Menus43(void);
/* (the modules' pointers, by their symbols: their own types are in the battle headers, not included here) */
extern void *sV4gObjWork __asm__("gBtlObjWork");
extern void *sV4gOt __asm__("gOt");
extern void *sV4gScene __asm__("gBtlScene");
extern void *sV4gStgFx __asm__("gStgFx");
extern void *sV4gOrbitCam __asm__("gOrbitCam");

static u32 sV4SelStage V4_HOST;    /* the backdrop file in the region */
static u32 sV4SelResWas V4_HOST;   /* the common resource's stage pointer before */
static u64 sV4SelPauseWas V4_HOST; /* the battle work's pause bit before */
static void *sV4SelWas[6] V4_HOST; /* the modules' pointers before */
static s32 sV4SelStretch V4_HOST;  /* (testing, BT3_SEL_V2_STRETCH=1: the 3D drawn as the prototype draws it in widescreen) */

/* (part viewfix) THE LIGHT'S TEXTURE FILE IS VIEW 2'S OWN COPY. BtlObj_Init's BtlObjLight_Init takes the light's texture
   file inside common file 2 (gCommonRes->data[0], in the GAME'S HEAP) and relocates it IN PLACE (Res_RelocateOffsets
   writes its entry pointer, header + 0x10, and each entry's pixel / CLUT pointers): bytes of the game's state that a boot
   which has had no fight yet holds unrelocated (the entry pointer 0). A rollback to a blank saved before View 2 started
   (the session of 4 copies with rollback: a late input right after the select opens or after a SELECT to View 2) put
   those bytes back, View 2 (its light block in the port's view region) still pointed at the file, and its next drawing
   read the entry table at 0: 0xC0000005 reading 0 in TexFile_UploadOne <- BtlObjDraw_Draw (BtlObjLight_FindRes0) <-
   Port_View4SelDraw (the user, 2026-11-27, 4 players over the internet: "justo antes de entrar al selector" and "al querer
   cambiar la vista"). Now the bytes the relocation would write are kept before BtlObj_Init, the relocated header and
   entries are copied to this host buffer (the light block points there; the pixels and CLUTs it points at are the file's
   own, never written), and the game's heap gets its bytes back: View 2 leaves nothing of the light in the game's state,
   as a copy showing View 1. A file larger than the buffer keeps the old way (a line says so). */
#define V4_LIGHT_ENTS 16
static u8 sV4SelLight[0x20 + V4_LIGHT_ENTS * 0x40] V4_HOST __attribute__((aligned(16)));
static u8 sV4SelLightWas[0x20 + V4_LIGHT_ENTS * 0x40] V4_HOST __attribute__((aligned(16)));
static u32 sV4SelLightAt V4_HOST, sV4SelLightEnt V4_HOST, sV4SelLightN V4_HOST;
extern u8 *Port_V4Light(void) __asm__("BtlObjLight_Get");

/* Before BtlObj_Init: the light file's header and entries as the game's heap holds them. */
static void V4_LightKeep(void) {
    u32 d0 = gCommonRes != NULL ? *(u32 *)((u8 *)gCommonRes + 4) : 0, lf, n;

    sV4SelLightAt = 0;
    if (d0 == 0) {
        return;
    }
    lf = d0 + ((((u32 *)d0)[1] >> 2) << 2); /* (as BtlObjLight_Init) */
    n = ((u32 *)lf)[0];
    if (n == 0 || n > V4_LIGHT_ENTS) {
        printf("bt3: selv2: the light's texture file has %u textures (room for %d): relocated in the game's heap as before%c",
               (unsigned)n, V4_LIGHT_ENTS, 10);
        return;
    }
    sV4SelLightAt = lf;
    sV4SelLightEnt = lf + ((u32 *)lf)[1] * 4;
    sV4SelLightN = n;
    memcpy(sV4SelLightWas, (void *)lf, 0x14);
    memcpy(sV4SelLightWas + 0x20, (void *)sV4SelLightEnt, n * 0x40);
}

/* After BtlObj_Init: the relocated file to View 2's copy, the light block pointed there, the game's bytes back. */
static void V4_LightOwn(void) {
    u8 *light = Port_V4Light();

    if (sV4SelLightAt == 0 || *(u32 *)(light + 0x30) != sV4SelLightAt) {
        return;
    }
    memcpy(sV4SelLight, (void *)sV4SelLightAt, 0x14);
    memcpy(sV4SelLight + 0x20, (void *)sV4SelLightEnt, sV4SelLightN * 0x40);
    *(u32 *)(sV4SelLight + 0x10) = (u32)(sV4SelLight + 0x20);
    *(u32 *)(light + 0x30) = (u32)sV4SelLight;
    memcpy((void *)sV4SelLightEnt, sV4SelLightWas + 0x20, sV4SelLightN * 0x40);
    memcpy((void *)sV4SelLightAt, sV4SelLightWas, 0x14);
}

/* (part viewfix, defence) The light's file can be drawn from: its entry table is there. Otherwise the 3D of that frame is
   not drawn (the 2D is), with one line, instead of the crash. */
static s32 V4_LightOk(void) {
    static s32 said V4_HOST;
    u32 lf = sV4gObjWork != NULL ? *(u32 *)(Port_V4Light() + 0x30) : 0;

    if (lf != 0 && ((u32 *)lf)[4] != 0) {
        return 1;
    }
    if (!said) {
        said = 1;
        printf("bt3: selv2: the light's texture file is not there (%08x): the models are not drawn this frame%c", (unsigned)lf, 10);
    }
    return 0;
}

/* 1 = started. `me` = this copy's slot (my model in front of my team, turned by my right stick; my partner dimmed). */
static s32 V4_SelBegin(s32 me, s32 trace) {
    u32 *res = (u32 *)((u8 *)gCommonRes + 0x24);
    s32 size = (s32)Port_GameFileSize(0x197), q;
    u64 *flags = (u64 *)(Port_V4BattleWork() + 0x19F0);

    if (sV4Sel) {
        return 1;
    }
    sV4SelStage = size > 0 ? Port_ViewAlloc((size + 0x7FF) & ~0x7FF) : 0;
    if (sV4SelStage == 0 || Port_GameFileReadAt(0x197, 0, (void *)sV4SelStage, size) != size) {
        printf("bt3: selv2: the viewer's backdrop (file 0x197, %d bytes) could not be read into the port's view region: View 2 "
               "not shown\n", (int)size);
        if (sV4SelStage != 0) {
            Port_ViewFree(sV4SelStage);
        }
        sV4SelStage = 0;
        return 0;
    }
    memset((u8 *)sV4SelStage + size, 0, ((size + 0x7FF) & ~0x7FF) - size);
    if (trace) {
        V4_HeapLine("select View 2 starting");
    }
    sV4SelResWas = *res;
    sV4SelPauseWas = *flags & 0x100;
    sV4SelWas[0] = sV4gObjWork;
    sV4SelWas[1] = sV4gOt;
    sV4SelWas[2] = sV4gScene;
    sV4SelWas[3] = sV4gStgFx;
    sV4SelWas[4] = sV4gOrbitCam;
    sV4SelWas[5] = (void *)gBtlStage;
    *flags &= ~(u64)0x100; /* (as ChrView_Init) */
    gPortHeapToView = 1;
    V4_LightKeep(); /* (part viewfix) */
    BtlObj_Init(0);
    V4_LightOwn();
    BtlObj_SetUnk44FC4(1.0f);
    OrbitCam_Init();
    *res = sV4SelStage;
    StgModel_InitStage();
    StgAmb_Term(); /* (as ChrView_Init: no ambient handler of an earlier stage) */
    StgFx_Init();
    Ot_Init();
    BtlScene_Init(8);
    gPortHeapToView = 0;

    sV4Sel = 1;
    memset(&sV4, 0, sizeof(sV4));
    sV4.n = 4;
    sV4.me = me & 3;
    sV4.camY = 20;
    sV4.taunt = 1;
    sV4.pitch = V4_PITCH_AIM;
    sV4.dim = 1;
    sV4.dimk = 50;
    sV4.stage = 1;
    sV4.steps = 8;
    sV4.hide = 3;
    sV4.trace = trace >= 2;
    for (q = 0; q < 8; q++) {
        sV4.lay[q] = kV4Layout[q];
    }
    for (q = 0; q < V4_MAX; q++) {
        sV4.slot[q].want = -1;
        sV4.slot[q].shown = sV4.slot[q].shownCos = -1;
        sV4.slot[q].obj = -1;
    }
    sV4.minE0 = sV4.min70 = sV4.min3 = 9999;
    sV4Common = V4_SIZE_COMMON;
    sV4NoScale = 0;
    sV4NoLightFix = 0;
    sV4TestKind = -1;
    sV4MapIdx = 0; /* (the table's entry 0: the viewer's own backdrop, as the prototype starts) */
    sV4MapBuf = 0; /* (part 218: the stage list of the prototype, as Port_View4SelMap uses it; no notice line) */
    sV4MapOrigSet = 0;
    sV4MapLd = -1;
    sV4MapNote = 0;
    sV4MapSwaps = sV4MapOver16 = sV4MapFails = 0;
    sV4MapMaxUs = sV4MapSwapMax = 0;
    sV4MapTest[0] = sV4MapTest[1] = 0;
    sV4PlaceTestOn = 0;
    sV4SelStretch = V4_Env("BT3_SEL_V2_STRETCH", 0);
    V4_Camera();
    if (trace) {
        V4_HeapLine("select View 2 started (no model yet)");
    }
    return 1;
}

/* Everything back: the objects, the buffers, the modules, the backdrop; the game's variables as they were. */
static void V4_SelEnd(s32 trace) {
    u32 *res = (u32 *)((u8 *)gCommonRes + 0x24);
    u64 *flags = (u64 *)(Port_V4BattleWork() + 0x19F0);

    if (!sV4Sel) {
        return;
    }
    if (trace) {
        V4_Stats("select View 2 ending");
    }
    V4_End();
    BtlObj_Term();
    OrbitCam_Term();
    StgFx_Term();
    BtlStage_Term();
    if (sV4MapOrigSet) {
        /* (part 285) a fight stage of the map select is swapped in: the viewer's own backdrop back for the scene's end.
           BtlScene_Term resets every task first, and the stage's tasks made at the start from the backdrop (the scroll
           sheet, eft_b.c EftStageScroll_Reset) read their data again from the stage file in place: from a fight stage
           that has no such data (measured: Desert - Night, 32) that was garbage, and the program crashed in
           Res_RelocateOffsets when View 2 ended (the select's end, on to the fight; since part 218). As the prototype
           does before its end (V4_MapPutBack). */
        *res = sV4MapOrig;
    }
    BtlScene_Term();
    Ot_Term();
    *res = sV4SelResWas;
    *flags = (*flags & ~(u64)0x100) | sV4SelPauseWas;
    sV4gObjWork = sV4SelWas[0];
    sV4gOt = sV4SelWas[1];
    sV4gScene = sV4SelWas[2];
    sV4gStgFx = sV4SelWas[3];
    sV4gOrbitCam = sV4SelWas[4];
    gBtlStage = (s32 *)sV4SelWas[5];
    V4_MapFree(); /* (part 218: a stage of the map select, and one being read) */
    Port_ViewFree(sV4SelStage);
    sV4SelStage = 0;
    sV4Sel = 0;
    if (trace) {
        V4_HeapLine("select View 2 ended");
    }
}

/* Quadrant q should show `chara` (0..160) in `look`; another character or look than it shows is loaded (the old one
   stays on screen until the new one is ready). */
void Port_View4SelWant(s32 q, s32 chara, s32 look) {
    V4Slot *s;
    if (!sV4Sel || q < 0 || q >= 4 || chara < 0 || chara >= V4_CHARAS) {
        return;
    }
    s = &sV4.slot[q];
    if (s->want != chara || s->wantCos != look) {
        s->want = chara;
        s->wantCos = look;
        s->failed = 0;
    }
}

/* (part 218) The stage behind the four: `stage` = a fight stage id of the disc (0..34), anything else the viewer's own
   backdrop (the prototype's list entry 0). Read by the port in pieces of 1 MB a frame into the view region, then swapped
   in (V4_MapStep, the prototype's L2 / R2 loader, with its per-stage place table kV4MapPlace); while one is read the
   old one stays, and the newest wish is taken once that read is over. */
void Port_View4SelMap(s32 stage) {
    s32 idx = stage >= 0 && stage < 35 ? stage + 1 : 0;
    if (!sV4Sel || idx == sV4MapIdx || sV4MapLd >= 0) {
        return;
    }
    V4_MapRequest(idx);
}

/* The frame's loader step; `turn` = my right stick's x (-1..1): my model turns (drawing only, as the prototype). */
static void V4_SelFrame(f32 turn) {
    if (!sV4Sel) {
        return;
    }
    if (turn > 0.15f || turn < -0.15f) {
        sV4.yaw += turn * 0.06f;
        if (sV4.yaw > 3.14159265f) {
            sV4.yaw -= 6.2831853f;
        } else if (sV4.yaw < -3.14159265f) {
            sV4.yaw += 6.2831853f;
        }
    }
    gPortHeapToView = 1; /* (nothing of the loader asks the heap: measured; should anything, it goes to the region) */
    V4_Load();
    V4_MapStep(); /* (part 218: the map select's stage, a piece a frame, then swapped in) */
    gPortHeapToView = 0;
    sV4.frame++; /* (the hidden frames count by it: here, so a frame whose scene is not drawn still counts) */
    if (sV4.frameLoadUs > sV4.maxLoadUs) {
        sV4.maxLoadUs = sV4.frameLoadUs;
    }
    if (sV4.frameLoadUs > 16700u) {
        sV4.over16++;
    }
}

/* The 3D scene. In a widescreen picture the menus' pages are stretched to its width and the game projects 3D for 4:3
   there (Port_WideFactor is 1 in the menus): the prototype's models came out a third too wide. Here the projection is
   the fight's (the picture's real shape) while the scene is built and drawn: gPortMenuMode is 0 for these calls only
   (the renderer reads it when it draws, after the frame: the select's 2D is unchanged). "Menus in 4:3" (black at the
   sides): the page keeps its shape, so the 4:3 projection stays. */
static void V4_SelDraw(void) {
    s32 was = gPortMenuMode;
    if (!sV4Sel || !V4_LightOk()) {
        return;
    }
    if (!sV4SelStretch && Port_IsWide() && !Port_Menus43()) {
        gPortMenuMode = 0;
    }
    gPortHeapToView = 1;
    V4_Draw3D();
    gPortHeapToView = 0;
    gPortMenuMode = was;
    sV4.drawSum += sV4.drawUs;
    sV4.drawN++;
    if (sV4.drawUs > sV4.drawMax) {
        sV4.drawMax = sV4.drawUs;
    }
}

/* The C library generator (port/src/plat_sys.c rand(): gPortRandNext, the game's state): the models draw from it (the
   eyes' blink and look, bobj_a.c), so a copy showing View 2 drew more numbers than one showing View 1 and the fight
   after the select went another way (measured: the fight's own values differed from its first blank). View 2 runs with
   a generator of its own, swapped in around every one of its calls and out again: the game's is never moved. */
extern unsigned long long gPortRandNext;
static unsigned long long sV4SelRand V4_HOST = 0x2150215ull;
#define V4_RAND_IN()                                                                                                    \
    unsigned long long gameRand = gPortRandNext;                                                                        \
    gPortRandNext = sV4SelRand
#define V4_RAND_OUT()                                                                                                   \
    sV4SelRand = gPortRandNext;                                                                                         \
    gPortRandNext = gameRand

/* (part 231) The game's variables that View 2 writes are View 2's OWN, kept by the port and put in only during its calls
   (port/src/gs/state.c Port_GameOwn*: the battle modules' pointers gOrbitCam, gBtlStage, gBtlObjWork, gOt, gBtlScene,
   gStgFx and every other variable their set-up, the loads and the stage swaps write, found by comparing; plus the one
   word of the game's heap it writes, the common resource's stage pointer). Before, they stayed in the game's variables
   from View 2's start to its end: in the 4-copy session with rollback (part 225) a rollback put back a blank saved before
   View 2 started (or before a stage swap of the map select), the module pointers went back to NULL / to a stage freed
   since, View 2's own memory (PORT_HOST) did not go back, and the next drawing crashed (the user, 2026-11-24: "toqué
   select 2 veces y se crasheó" = OrbitCam_Update with gOrbitCam NULL; "cuando quise cambiar de fila en el selector de
   mapa" = BtlStage_GetLightVecB with gBtlStage NULL). Now between View 2's calls the game's variables hold the game's
   own values only, whatever a rollback puts back. Learning (comparing every byte) on the set-up, the frame's step, the
   end and (part 233) the drawing too, except the display list's cursor (gDmaCur: the rest of the frame's list follows
   View 2's); what the list sends by reference from View 2's variables is read as View 2 left it (gs/state.c
   Port_GameOwnRef). (Part 231 only swapped around the drawing: a re-run blank's drawing then left other values than the
   real run's, measured: 377 of 8528 blanks of a rollback test ended with another state hash.) Order: the
   game's values are kept before the generator is swapped in, and put back after it is swapped out. */
extern void Port_GameOwnReset(void);
extern void Port_GameOwnIn(s32 learn);
extern void Port_GameOwnOut(s32 learn, const char *what);
static u32 sV4GResMine V4_HOST;
static s32 sV4GResOwn V4_HOST;
static u32 sV4GResGame V4_HOST;

extern s32 gPortInView2; /* (part fixa13) src/sys/heap.c: the game heap is not View 2's (said when touched) */
static void V4_GameIn(s32 learn) {
    gPortInView2++;
    Port_GameOwnIn(learn);
    if (gCommonRes != NULL) {
        u32 *res = (u32 *)((u8 *)gCommonRes + 0x24);
        sV4GResGame = *res;
        if (sV4GResOwn) {
            *res = sV4GResMine;
        }
    }
}

static void V4_GameOut(s32 learn, const char *what) {
    if (gCommonRes != NULL) {
        u32 *res = (u32 *)((u8 *)gCommonRes + 0x24);
        if (sV4GResOwn || *res != sV4GResGame) {
            sV4GResMine = *res;
            sV4GResOwn = 1;
            *res = sV4GResGame;
        }
    }
    Port_GameOwnOut(learn, what);
    gPortInView2--;
}

static void V4_GameForget(void) {
    Port_GameOwnReset();
    sV4GResOwn = 0;
}

/* (part fix11) A VIEWER LEFT UP BY A SESSION THAT ENDED INSIDE THE SELECT. The online menu's session of 4 ends from wherever
   the game is (gs/net.c mesh_menu_end: the select's 45 s clock ran out, the meeting point closed the room, a copy gone...)
   and the game's state goes back to the menu's (gs/state.c Port_SessionReturn): the select that had View 2 up (its
   TeamSel_PortV2End never ran) is gone, but View 2's own memory (sV4Sel, its region, its own values of the game's
   variables) is the port's and stayed. The next Begin (the online menu's model on its return, or the next session's
   select) found sV4Sel up and returned at once without setting anything up, so the game's own gOrbitCam (NULL in the
   menu) was drawn with: 0xC0000005 writing 0 in OrbitCam_Reset <- V4_Camera <- Port_View4SelMenuLook <- Om_ViewStart (the
   owner, 2026-11-28, Quick Match local, the select's time run out: "quiso volver al menu online y se cerró"). Now that
   viewer is ended first, as its select would have ended it, with its own values (the game's variables are put back after,
   as after every call of View 2): nothing of the game's state changes. */
void Port_View4SelEnd(s32 trace);
static void V4_LeftOver(s32 trace) {
    if (!sV4Sel) {
        return;
    }
    printf("bt3: selv2: a viewer was still up (its select ended with the session): ended first%c", 10);
    Port_View4SelEnd(trace);
}

extern void Port_View2Say(const char *what, s32 heapFree, u32 heapLargest); /* (part fixa13) port/src/plat_mem.c */
s32 Port_View4SelBegin(s32 me, s32 trace) {
    s32 r;
    extern void Port_GameOwnDump(void); /* (part 233, testing: BT3_TRACE_V2BEGIN) */
    Port_View2Say(sV4Sel ? "a viewer starts (one still up)" : "a viewer starts", Heap_GetFreeSize(), Heap_GetLargestFree());
    V4_LeftOver(trace); /* (part fix11) */
    Port_GameOwnDump();
    V4_GameForget(); /* (nothing of an earlier View 2) */
    V4_GameIn(1);
    {
        V4_RAND_IN();
        r = V4_SelBegin(me, trace);
        V4_RAND_OUT();
    }
    V4_GameOut(1, "start");
    if (!r) {
        V4_GameForget();
    }
    return r;
}

void Port_View4SelEnd(s32 trace) {
    V4_GameIn(1);
    {
        V4_RAND_IN();
        V4_SelEnd(trace);
        V4_RAND_OUT();
    }
    V4_GameOut(1, "end");
    V4_GameForget(); /* (View 2 is over: the game's values are in, its own are dropped) */
    Port_View2Say("a viewer ended", Heap_GetFreeSize(), Heap_GetLargestFree());
}

void Port_View4SelFrame(f32 turn) {
    V4_GameIn(1);
    {
        V4_RAND_IN();
        V4_SelFrame(turn);
        V4_RAND_OUT();
    }
    V4_GameOut(1, "frame");
}

/* (part 233) What the drawing leaves in the game's state besides its list: the vector unit's registers (VU0, game
   state: the models' matrices go through it) and the other generators (VU0's R, the twister). Since part 233 View 2 is
   drawn in a blank run again too, with its own state of that moment (its models a frame further on than in the blank's
   real run): measured with BT3_SYNCTEST, the run again ended with other VU0 registers (gRefVu0 + 0xD0, 0x328, 0x43C, ...)
   than the real run. They are the game's as they were before the drawing again afterwards, as the fight's drawing does
   for its generators online (battle.c Battle_PortDrawRng). */
extern u8 sV4gRefVu0[0x12B8] __asm__("gRefVu0");
extern u32 gPortVu0R;
extern u32 gRandState[624];
extern s32 gRandIndex;
extern u32 gPortMtDraws;
static u8 sV4SelVu0[0x12B8] V4_HOST;
static u32 sV4SelMt[624] V4_HOST;
static u32 sV4SelVu0R V4_HOST, sV4SelMtDraws V4_HOST;
static s32 sV4SelMtIdx V4_HOST;
extern void Port_ScratchKeep(int restore); /* gs/state.c */
extern void Port_GameOwnSkip(const void *p, unsigned long long n); /* gs/state.c (part 233) */
extern u32 *sV4gDmaCur __asm__("gDmaCur");

void Port_View4SelDraw(void) {
    memcpy(sV4SelVu0, sV4gRefVu0, sizeof(sV4SelVu0)); /* (part 233: the game's, before anything of View 2 is put in) */
    sV4SelVu0R = gPortVu0R;
    memcpy(sV4SelMt, gRandState, sizeof(sV4SelMt));
    sV4SelMtIdx = gRandIndex;
    sV4SelMtDraws = gPortMtDraws;
    Port_ScratchKeep(0); /* (part 233: and the scratchpad, game state too) */
    Port_GameOwnSkip(&sV4gDmaCur, sizeof(sV4gDmaCur)); /* (part 233: the list cursor moves on for the rest of the frame) */
    V4_GameIn(1); /* (part 233: the drawing learns too: what it leaves in the game's variables is View 2's, its list reads it, gs_core.c) */
    if (sV4.frame == 60) {
        extern void Port_GameOwnDump(void); /* (part 233, testing: BT3_TRACE_V2BEGIN, the variables as its drawing sees them) */
        Port_GameOwnDump();
    }
    {
        V4_RAND_IN();
        V4_SelDraw();
        V4_RAND_OUT();
    }
    V4_GameOut(1, "draw");
    memcpy(sV4gRefVu0, sV4SelVu0, sizeof(sV4SelVu0)); /* (part 233, see above) */
    gPortVu0R = sV4SelVu0R;
    memcpy(gRandState, sV4SelMt, sizeof(sV4SelMt));
    gRandIndex = sV4SelMtIdx;
    gPortMtDraws = sV4SelMtDraws;
    Port_ScratchKeep(1);
    {   /* (part 233) the list now refers to View 2's own variables (the stage's tint / fog tables are sent by reference):
           the renderer takes them as View 2 left them when the list is handed over (gs/state.c Port_GameOwnRef) */
        extern void Port_GameOwnLend(int on);
        Port_GameOwnLend(1);
    }
}

/* (testing) What quadrant q shows: its character (-1 none) and look; the loads so far. */
/* (part G3) the BtlObj id of quadrant q's model (-1 none): the online menu's accessories are drawn on it */
/* (part menus12, the owner: L1 in the online menu = the model's taunt; "se debe poder cortar la animación en medio con el
   L1 y spamearla") Place q plays its character's taunt again from its first frame (cutting one that is playing); at its
   end the resting animation, as after a new model's. 1 = played (0: no model there yet, or the character has no taunt). */
s32 Port_View4SelTaunt(s32 q) {
    V4Slot *s;
    if (!sV4Sel || q < 0 || q >= 4) {
        return 0;
    }
    s = &sV4.slot[q];
    if (s->obj < 0 || s->taunt == 0) {
        return 0;
    }
    s->tauntAsk = 1; /* (the viewer's objects exist only inside its frame: played there, Port_View4SelFrame) */
    return 1;
}

s32 Port_View4SelObjId(s32 q) {
    return sV4Sel && q >= 0 && q < 4 ? sV4.slot[q].obj : -1;
}

s32 Port_View4SelShown(s32 q, s32 *look, s32 *loads) {
    if (look != NULL) {
        *look = sV4Sel && q >= 0 && q < 4 ? sV4.slot[q].shownCos : -1;
    }
    if (loads != NULL) {
        *loads = sV4.loads;
    }
    return sV4Sel && q >= 0 && q < 4 ? sV4.slot[q].shown : -1;
}

/* (part R2) View 2's viewer as the online menu's model (src/menu/online_menu.c; the approved mock's Port_P257ViewSet +
   Port_P257ViewExtra of parts 257 / 259, without the mock's test skin): `stage` 1 = the viewer's own 3D backdrop drawn
   (or the stage of Port_View4SelMap), 0 = none; the leader's place (lx, lz), its inward turn, the camera's distance and
   the height of the point it looks at (x100, as kV4Layout), the camera's height over the floor (units; View 2: 20); no
   dimming; `common` = the size every large / giant model is brought down to (x100; 0 = View 2's V4_SIZE_COMMON). Drawing
   only. Between two frames, after Port_View4SelBegin. */
void Port_View4SelMenuLook(s32 stage, s32 lx, s32 lz, s32 turn, s32 dist, s32 camy, s32 eye, s32 common) {
    if (!sV4Sel) {
        return;
    }
    V4_GameIn(1);
    {
        V4_RAND_IN();
        sV4.stage = stage;
        sV4.camY = eye;
        sV4.dim = 0;
        sV4.lay[0] = lx;
        sV4.lay[1] = lz;
        sV4.lay[4] = turn;
        sV4.lay[5] = dist;
        sV4.lay[6] = camy;
        sV4Common = common > 0 ? common : V4_SIZE_COMMON;
        V4_Camera();
        V4_RAND_OUT();
    }
    V4_GameOut(1, "menu");
}

/* (part R6b) The online menu's group partner (quadrant 3, behind my model): his place on the floor (x100, as kV4Layout's
   partner x / z; the approved mock's Port_P257ViewExtra, part 259). Drawing only. After Port_View4SelBegin. */
void Port_View4SelMenuMate(s32 px, s32 pz) {
    if (!sV4Sel) {
        return;
    }
    sV4.lay[2] = px;
    sV4.lay[3] = pz;
}
#endif

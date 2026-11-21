#include "common.h"
#include "battle/battle.h"
#include "battle/btl_demo_cam.h"
#include "sys/heap.h"

/* Scripted (demo) camera, 0x23D1E8-0x23E040. See battle/btl_demo_cam.h. */

extern void *memset(void *dst, s32 c, u32 n);

extern void Vec4_Set(Vec4 *dst, f32 x, f32 y, f32 z, f32 w);
extern void Vec4_Copy(Vec4 *dst, Vec4 *src);
extern void Vec4_SetZeroW1(Vec4 *dst);                /* dst = 0 */
extern void Mtx_StoreIdentity(Mtx44 *dst);
extern void Mtx_Mul(Mtx44 *a, Mtx44 *b, Mtx44 *dst); /* matrix product */
extern void Mtx_Copy(Mtx44 *dst, Mtx44 *src);       /* copy */
extern void Mtx_InverseRT(Mtx44 *dst, Mtx44 *src);       /* inverse of a rotation + translation matrix */
extern void Mtx_RotateZ(Mtx44 *dst, Mtx44 *src, f32 angle); /* rotate about Z */
extern void Mtx_RotateX(Mtx44 *dst, Mtx44 *src, f32 angle); /* rotate about X */
extern void Mtx_RotateY(Mtx44 *dst, Mtx44 *src, f32 angle); /* rotate about Y */
extern void Vu0View_LoadMtx(Mtx44 *m);

extern void *BtlObj_Get(s32 id);
extern void *BtlCharApi_GetPlayer(void *arg);
extern s32 BtlCharApi_HasMemberUnk70(void *arg);
extern void BtlCharApi_GetCamUnk460(void *arg, Vec4 *out);
extern s32 BtlStage_IsReady(void);
extern DemoCamAnim *BtlStage_GetFileMember(s32 idx);          /* the stage's camera animation idx (0..2) */
extern u8 *BtlObj_GetNode(void *obj, s32 arg);

/* Turns the file offsets of a camera animation into pointers (once). */
void DemoCam_FixupAnim(DemoCamAnim *anim) {
    s32 i;
    DemoCamChannel *ch;

    if (anim->needsFixup != 0) {
        anim->channels = (DemoCamChannel *)((u8 *)anim->channels + (s32)anim);
        anim->defaults = (DemoCamPose *)((u8 *)anim->defaults + (s32)anim);
        if (anim->unk1C != NULL) {
            anim->unk1C = anim->unk1C + (s32)anim;
        }
        if (anim->version < 2) {
            anim->unk1C = NULL;
        }
        ch = anim->channels;
        for (i = 0; i < anim->channelCount; i++) {
            ch->keys = (DemoCamKey *)((u8 *)ch->keys + (s32)anim);
            ch++;
        }
        anim->needsFixup = 0;
    }
}

/* Evaluates the current animation at `time`: defaults, then each channel's keys (linear or step). */
void DemoCam_EvalAnim(DemoCamPose *out, f32 time) {
    DemoCamAnim *anim = gDemoCam->anim;
    DemoCamChannel *ch = anim->channels;
    s32 i;

    *out = *anim->defaults;
    for (i = 0; i < anim->channelCount; i++) {
        DemoCamKey *key = ch->keys;
        DemoCamKey *prev = NULL;
        DemoCamKey *next = NULL;
        s32 j;

        for (j = 0; j < ch->keyCount; j++) {
            if (key->time == time) {
                out->f.frame = (s32)key->time;
                prev = key;
                break;
            }
            if (key->time < time) {
                prev = key;
            }
            if (time < key->time) {
                next = key;
                break;
            }
            key++;
        }
        if (next != NULL && prev != NULL) {
            if (prev->flags & 0x10) {
                out->v[ch->index] = prev->value;
            } else {
                out->v[ch->index] =
                    (next->value - prev->value) * ((time - prev->time) / (next->time - prev->time)) + prev->value;
            }
        } else if (prev != NULL) {
            out->v[ch->index] = prev->value;
        } else if (next != NULL) {
            out->v[ch->index] = next->value;
        }
        ch++;
    }
}

/* Returns the demo camera block. */
DemoCam *DemoCam_Get(void) {
    return gDemoCam;
}

/* Forgets the animation and state (everything after the view), back to a full-screen idle camera. */
void DemoCam_Reset(void) {
    memset(&gDemoCam->base, 0, 0xE0);
    View_InitLayout(&gDemoCam->view, VIEW_LAYOUT_FULL);
    Mtx_StoreIdentity(&gDemoCam->base);
    Vec4_SetZeroW1(&gDemoCam->fixedPos);
    Vec4_SetZeroW1(&gDemoCam->fixedRot);
}

#ifdef PORT
/* Tag Team, decision N3 (b), 2026-11-09: a second demo camera, for a second connected sequence's cinematic that
   starts while another sequence's cinematic plays: each pair's cinematic plays on its own camera, in its own
   quadrants. The game's code works on gDemoCam; while a fighter of the second cinematic's pair starts or stops its
   cinematic (ChrCam_UpdateDemo) and while that camera is stepped and shown (BtlCam_UpdateOverride), gDemoCam points
   at this one (DemoCam_PortEnter / DemoCam_PortLeave). With one cinematic at a time it is never used: the game's
   own camera, as before. (Game state: a static of this file, rewound with the rest.) */
static DemoCam sPortDemoCam2 __attribute__((aligned(32)));
static DemoCam *sPortDemoCam1; /* the game's own (the heap's) */
static s32 sPortLentBy = -1;  /* (part 168, DemoCam_PortLend) the fighter camera 1 is lent to, or -1 */
static s32 sPortLentFor = -1; /* the fighter whose cinematic it was playing */
#endif

/* Allocates the demo camera. */
void DemoCam_Init(void) {
    gDemoCam = Heap_Alloc(sizeof(DemoCam), 0x20, 0, HEAP_ANY);
    memset(gDemoCam, 0, sizeof(DemoCam));
    View_InitLayout(&gDemoCam->view, VIEW_LAYOUT_FULL);
    DemoCam_Reset();
#ifdef PORT
    sPortDemoCam1 = gDemoCam;
    sPortLentBy = -1; /* (part 168) */
    sPortLentFor = -1;
    memset(&sPortDemoCam2, 0, sizeof(DemoCam));
    gDemoCam = &sPortDemoCam2;
    View_InitLayout(&gDemoCam->view, VIEW_LAYOUT_FULL);
    DemoCam_Reset();
    gDemoCam = sPortDemoCam1;
#endif
}

/* Frees the demo camera. */
void DemoCam_Term(void) {
    Heap_Free(gDemoCam);
    gDemoCam = NULL;
}

/* Selects the animation to play (fixing up its pointers) and detaches the camera from any object. */
void DemoCam_SetAnim(DemoCamAnim *anim) {
    gDemoCam->anim = anim;
    DemoCam_FixupAnim(gDemoCam->anim);
    gDemoCam->unk2F8 = 0;
    gDemoCam->unk2FC = 0;
    gDemoCam->obj = NULL;
    gDemoCam->chr = NULL;
    Mtx_StoreIdentity(&gDemoCam->base);
}

/* Per frame: advances and evaluates the animation (or the fixed pose), adds shake, builds and applies the view. */
#if 0
/* 11 of 384 instructions differ, all in the fixed-pose branch: the registers holding &pos and &rot are swapped
 * ($s0 / $s1). The animation branch, the frame layout and every call match. (Routing the tail through a shared
 * `Vec4 *eye` fixes that swap but swaps the registers of from/to/hit in the collision part instead.) */
/* Second cleanup pass (allocator dump): both addresses live in one basic block and tie exactly in the local
 * allocator's priority (&pos 5 references over 120 instructions, &rot 4 over 96: 2 * 5 / 120 = 2 * 4 / 96); the
 * original has &pos first, so one instruction more or less at that stage decides it. Tried without effect: the
 * offset additions of rot in front of those of pos (29 differences), `rot.w` / `pos.w` set behind the next
 * call (15, 16). */
s32 DemoCam_Update(void) {
    if (gDemoCam->fixed != 0) {
        Vec4 posOfs;
        Vec4 rotOfs;
        Vec4 pos;
        Vec4 rot;

        memset(&posOfs, 0, sizeof(Vec4));
        posOfs.w = 1.0f;
        memset(&rotOfs, 0, sizeof(Vec4));
        rotOfs.w = 1.0f;
        memset(&pos, 0, sizeof(Vec4));
        pos.w = 1.0f;
        memset(&rot, 0, sizeof(Vec4));
        rot.w = 1.0f;
        Vec4_Copy(&pos, &gDemoCam->fixedPos);
        Vec4_Copy(&rot, &gDemoCam->fixedRot);
        CamShake_Calc(&gDemoCam->shake, &posOfs, &rotOfs);
        pos.x += posOfs.x;
        pos.y += posOfs.y;
        pos.z += posOfs.z;
        rot.x += rotOfs.x;
        rot.y += rotOfs.y;
        rot.z += rotOfs.z;
        CamShake_Tick(&gDemoCam->shake);
        View_SetTransform(&gDemoCam->view.world2view, &gDemoCam->view.world2view2, &pos, &rot);
        View_UpdateMatrices(&gDemoCam->view, &pos);
        View_Apply(&gDemoCam->view, 1);
        return 0;
    } else {
        Mtx44 inv;
        Mtx44 m;
        Vec4 rot;
        Vec4 shakePos;
        Vec4 shakeRot;
        Vec4 from;
        Vec4 to;
        Vec4 hit;
        f32 frac;
        DemoCamPose *pose;
        void *owner;
        f32 t;
        s32 i;

        if (gDemoCam->anim == NULL) {
            return 1;
        }
        if (gDemoCam->flags & DEMO_CAM_AUTO) {
            if (!(Battle_GetWork()->flags & BATTLE_FLAG_PAUSE)) {
                t = DemoCam_GetTime() + 2.0f;
                if (DemoCam_GetLength() < t) {
                    if (gDemoCam->flags & DEMO_CAM_STOP_AT_END) {
                        DemoCam_Stop();
                    }
                    DemoCam_SetTime(DemoCam_GetLength());
                } else {
                    DemoCam_SetTime(t);
                }
            }
        }
        if (gDemoCam->obj != NULL) {
            DemoCam_SetBase((Mtx44 *)(BtlObj_GetNode(gDemoCam->obj, 0) + 0x10));
        } else if (gDemoCam->chr != NULL) {
            DemoCam_SetBase((Mtx44 *)((u8 *)gDemoCam->chr + 0x9A0));
        }
        pose = &gDemoCam->pose;
        DemoCam_EvalAnim(pose, gDemoCam->time);
        memset(&shakePos, 0, sizeof(Vec4));
        shakePos.w = 1.0f;
        Vec4_Set(&rot, pose->f.rot[0], pose->f.rot[1], pose->f.rot[2], 0.0f);
        CamShake_Calc(&gDemoCam->shake, &shakePos, &shakeRot);
        rot.x += shakeRot.x;
        rot.y += shakeRot.y;
        rot.z += shakeRot.z;
        CamShake_Tick(&gDemoCam->shake);
        for (i = 0; i < 3; i++) {
            f32 *a = &((f32 *)&rot)[i];

            if (*a > 3.14159265f) {
                *a -= 6.2831853f;
            }
            if (*a < -3.14159265f) {
                *a += 6.2831853f;
            }
            if (*a > 3.14159265f) {
                *a -= 6.2831853f;
            }
            if (*a < -3.14159265f) {
                *a += 6.2831853f;
            }
        }
        Mtx_StoreIdentity(&gDemoCam->view.world2view2);
        Mtx_StoreIdentity(&m);
        Mtx_RotateX(&m, &m, rot.x);
        Mtx_Mul(&gDemoCam->view.world2view2, &m, &gDemoCam->view.world2view2);
        Mtx_StoreIdentity(&m);
        Mtx_RotateY(&m, &m, rot.y);
        Mtx_Mul(&gDemoCam->view.world2view2, &m, &gDemoCam->view.world2view2);
        Mtx_StoreIdentity(&m);
        Mtx_RotateZ(&m, &m, rot.z);
        Mtx_Mul(&gDemoCam->view.world2view2, &m, &gDemoCam->view.world2view2);
        if (gDemoCam->obj != NULL) {
            owner = gDemoCam->obj;
        } else {
            owner = gDemoCam->chr;
        }
        if (owner != NULL && BtlCharApi_HasMemberUnk70(BtlCharApi_GetPlayer(*(void **)((u8 *)owner + 0x10))) != 0 &&
            gDemoCam->scaleHeight != 0) {
            f32 scale = (*(f32 **)((u8 *)owner + 0x91C))[1] / 1.1f;

            gDemoCam->view.world2view2.m[3][0] = pose->f.pos[0] + shakePos.x;
            gDemoCam->view.world2view2.m[3][1] = pose->f.pos[1] * scale + shakePos.y;
            gDemoCam->view.world2view2.m[3][2] = pose->f.pos[2] + shakePos.z;
        } else {
            gDemoCam->view.world2view2.m[3][0] = pose->f.pos[0] + shakePos.x;
            gDemoCam->view.world2view2.m[3][1] = pose->f.pos[1] + shakePos.y;
            gDemoCam->view.world2view2.m[3][2] = pose->f.pos[2] + shakePos.z;
        }
        Mtx_Mul(&gDemoCam->view.world2view2, &gDemoCam->base, &gDemoCam->view.world2view2);
        Mtx_InverseRT(&gDemoCam->view.world2view2, &gDemoCam->view.world2view2);
        Vu0View_LoadMtx(&gDemoCam->view.world2view2);
        Mtx_InverseRT(&inv, &gDemoCam->view.world2view2);
        if (gDemoCam->obj != NULL || gDemoCam->chr != NULL) {
            if (BtlStage_IsReady() != 0) {
                Vec4_Copy(&from, (Vec4 *)inv.m[3]);
                if (gDemoCam->obj != NULL) {
                    BtlCharApi_GetCamUnk460(*(void **)((u8 *)gDemoCam->obj + 0x10), &to);
                } else {
                    BtlCharApi_GetCamUnk460(*(void **)((u8 *)gDemoCam->chr + 0x10), &to);
                }
                if (BtlCam_TraceStage(&hit, &from, &to, &frac, NULL) != 0) {
                    Vec4_Copy((Vec4 *)inv.m[3], &hit);
                    Mtx_InverseRT(&gDemoCam->view.world2view2, &inv);
                    Vu0View_LoadMtx(&gDemoCam->view.world2view2);
                }
            }
        }
        View_UpdateMatrices(&gDemoCam->view, (Vec4 *)inv.m[3]);
        View_Apply(&gDemoCam->view, 1);
        return 0;
    }
}
#else
INCLUDE_ASM("asm/nonmatchings/battle/btl_demo_cam", DemoCam_Update);
#endif

/* Sets the matrix the animation is relative to (ignored while no animation is selected). */
void DemoCam_SetBase(Mtx44 *base) {
    if (gDemoCam->anim != NULL) {
        Mtx_Copy(&gDemoCam->base, base);
    }
}

/* Length of the selected animation (0 without one). */
f32 DemoCam_GetLength(void) {
    DemoCamAnim *anim = gDemoCam->anim;
    f32 ret = 0.0f;

    if (anim != NULL) {
        ret = anim->length;
    }
    return ret;
}

/* Current animation time (0 without an animation). */
f32 DemoCam_GetTime(void) {
    f32 ret = 0.0f;

    if (gDemoCam->anim != NULL) {
        ret = gDemoCam->time;
    }
    return ret;
}

/* Sets the animation time, remembering the smaller of the old and new one. */
void DemoCam_SetTime(f32 time) {
    if (gDemoCam->anim != NULL) {
        if (!(gDemoCam->time <= time)) {
            gDemoCam->prevTime = time;
        } else {
            gDemoCam->prevTime = gDemoCam->time;
        }
        gDemoCam->time = time;
    }
}

/* 1 while the demo camera owns the screen; a pending stop request resets it and gives 0. */
s32 DemoCam_IsActive(void) {
    s32 playing;
    s32 flags;

    if (gDemoCam->fixed != 0) {
        return 1;
    }
    if (gDemoCam->anim != NULL) {
        flags = gDemoCam->flags;
        playing = flags & DEMO_CAM_PLAYING;
        flags &= DEMO_CAM_STOP;
        if (flags) {
            DemoCam_Reset();
        } else if (playing) {
            return 1;
        }
    }
    return 0;
}

#ifdef PORT
static s32 DemoCam_PortCamPlaysFor(DemoCam *cam, void *obj) {
    void *owner = cam->obj != NULL ? cam->obj : cam->chr;
    return obj != NULL && owner == obj && cam->anim != NULL && (cam->flags & DEMO_CAM_PLAYING) && !(cam->flags & DEMO_CAM_STOP);
}

/* 1 while a demo camera (either of the two) plays attached to this object (a fighter's object), without
   DemoCam_IsActive's side effect. */
s32 DemoCam_PortPlaysFor(void *obj) {
    return DemoCam_PortCamPlaysFor(sPortDemoCam1 != NULL ? sPortDemoCam1 : gDemoCam, obj) ||
           (sPortDemoCam1 != NULL && DemoCam_PortCamPlaysFor(&sPortDemoCam2, obj));
}

/* (part 140, D1) the fighters the two demo cameras' bookkeeping knows: 4, or all six of a 3 vs 3. Before, fighters 4 / 5
   were not seen: a connected sequence of 4 / 5 started on the game's camera even while it played the cinematic of
   another pair (e.g. the human fighter 0's own grab), which then lost its camera. Every fight of 4 or fewer fighters: 4,
   as before. */
static s32 DemoCam_PortFighters(void) {
    extern s32 BtlChar_GetCount(void);
    s32 n = BtlChar_GetCount();
    return n > 4 && n <= 6 ? n : 4;
}

/* The fighter (0..3; part 140: 0..5 in a 3 vs 3) a demo camera plays for, or -1. */
static s32 DemoCam_PortOwner(DemoCam *cam) {
    extern int Bt3TagTeam_GetRealObjId(int fighterIndex);
    s32 f;
    for (f = 0; f < DemoCam_PortFighters(); f++) {
        if (DemoCam_PortCamPlaysFor(cam, BtlObj_Get(Bt3TagTeam_GetRealObjId(f)))) {
            return f;
        }
    }
    return -1;
}

/* Before fighter `objId` starts (start = 1) or stops (start = 0) a demo camera, or before the second camera is
   stepped (objId = -1): returns the camera to give back to DemoCam_PortLeave, NULL when nothing changes. The second
   camera is taken when the fighter is in a connected sequence and the game's camera plays for a fighter of ANOTHER
   connected sequence; it stays with that pair (its stop goes to it). */
DemoCam *DemoCam_PortEnter(s32 objId, s32 start) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterCount(void), Bt3TagTeam_FighterOfObj(int objId), Bt3TagTeam_SeqPartner(int i);
    extern int Bt3TagTeam_SeqMask(int i), Bt3TagTeam_InSeqWith(int a, int b);
    DemoCam *saved = gDemoCam;
    s32 f, p, g;

    if (sPortDemoCam1 == NULL || gDemoCam != sPortDemoCam1 || !Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4) {
        return NULL;
    }
    if (objId < 0) {
        gDemoCam = &sPortDemoCam2;
        return saved;
    }
    f = Bt3TagTeam_FighterOfObj(objId);
    if (f < 0 || f >= DemoCam_PortFighters()) { /* (part 140: 4 / 5 too) */
        return NULL;
    }
    p = Bt3TagTeam_SeqPartner(f);
    g = DemoCam_PortOwner(&sPortDemoCam2);
    /* (part 79, P1: "f's sequence" is its member set -- the pair plus assistants; the pair alone: f and p as before) */
    if (g >= 0 && (g == f || Bt3TagTeam_InSeqWith(f, g))) {
        gDemoCam = &sPortDemoCam2;
        return saved;
    }
    if (start && Bt3TagTeam_SeqMask(f) != 0) {
        g = DemoCam_PortOwner(sPortDemoCam1);
        if (g >= 0 && g != f && !Bt3TagTeam_InSeqWith(f, g) && Bt3TagTeam_SeqMask(g) != 0) {
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            if (getenv("BT3_TRACE_SEQ") != NULL) { /* (testing) */
                printf("bt3: demo camera 2 for fighter %d (pair %d-%d) while camera 1 plays for fighter %d%c", (int)f, (int)f, (int)p, (int)g, 10);
            }
            gDemoCam = &sPortDemoCam2;
            return saved;
        }
    }
    return NULL;
}

/* 1 when the demo camera now selected (after DemoCam_PortEnter) plays a connected sequence's cinematic of a pair that
   fighter objId is not in: a stop request of that fighter (flag 0xDA) must not end it (part 49 pattern: one pair's
   action reaching another pair's camera). */
s32 DemoCam_PortForeignCut(s32 objId) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterCount(void), Bt3TagTeam_FighterOfObj(int objId), Bt3TagTeam_SeqPartner(int i);
    extern int Bt3TagTeam_SeqMask(int i), Bt3TagTeam_InSeqWith(int a, int b);
    s32 f, p, g;

    if (sPortDemoCam1 == NULL || !Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4) {
        return 0;
    }
    f = Bt3TagTeam_FighterOfObj(objId);
    if (f < 0 || f >= DemoCam_PortFighters()) { /* (part 140: 4 / 5 too) */
        return 0;
    }
    (void)p;
    g = DemoCam_PortOwner(gDemoCam);
    return g >= 0 && g != f && !Bt3TagTeam_InSeqWith(f, g) && Bt3TagTeam_SeqMask(g) != 0; /* (part 79: the member set) */
}

void DemoCam_PortLeave(DemoCam *saved) {
    if (saved != NULL) {
        gDemoCam = saved;
    }
}

/* Part 168 (the user's Tag Team replay 1, fight clock 176: Ultimate Gohan = fighter 0 in a connection cinematic, team B's
   Bardock = fighter 5 transforms): a fighter OUTSIDE any connected sequence (a transformation) plays its own camera
   animation (flags 0xD7..0xD9, ChrCam_UpdateDemo) on the game's demo camera, which was playing another pair's connection
   cinematic. The second camera is only for a second connected sequence (DemoCam_PortEnter), so the transformation took
   camera 1 over: (1) the connection cinematic's cut (EftCam_Update) went on setting camera 1's time to the frozen
   technique time of its fighter every frame, so the transformation's animation stood still at that time (the "strange
   camera"); (2) the transformation's stop (flag 0xDA) then stopped camera 1, and the connection cinematic went on with
   no demo camera: its views showed the normal follow camera. Now camera 1 is LENT: its whole state is kept here when
   the transformation takes it, the cinematic's cut does not step it meanwhile (everyone but the transforming fighter is
   stopped by a transformation, part 60, so the cinematic's time does not move), and when the transformation's camera
   stops (or ends by itself) camera 1 gets the kept state back: the cinematic goes on with its own camera from where it
   was. Only with Tag Team and a camera 1 playing a connected sequence's cinematic of another fighter; everything else
   as before. BT3_NO_LENDFIX=1 (testing) = old. (Game state: statics of this file, rewound with the rest.) */
static DemoCam sPortLentSave __attribute__((aligned(32)));

static s32 DemoCam_PortLendOld(void) {
    extern char *getenv(const char *);
    static s32 old = -1;
    if (old < 0) {
        old = getenv("BT3_NO_LENDFIX") != NULL;
    }
    return old;
}

static void DemoCam_PortLendTrace(const char *what, s32 by, s32 owner) { /* (testing) */
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    extern s32 BtlChar_GetFrame(void);
    if (getenv("BT3_TRACE_SEQ") != NULL) {
        printf("bt3: demo camera 1 %s (fighter %d, fighter %d's cinematic) at fight frame %d, t %d%c", what, (int)by, (int)owner,
               (int)BtlChar_GetFrame(), (int)(sPortDemoCam1->time * 1000.0f), 10);
    }
}

/* Before fighter objId plays a camera animation of its own on the selected demo camera (ChrCam_UpdateDemo). */
void DemoCam_PortLend(s32 objId) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterCount(void), Bt3TagTeam_FighterOfObj(int objId);
    extern int Bt3TagTeam_SeqMask(int i), Bt3TagTeam_InSeqWith(int a, int b);
    s32 f, g;

    if (sPortLentBy >= 0 || sPortDemoCam1 == NULL || gDemoCam != sPortDemoCam1 || !Bt3TagTeam_Enabled() ||
        Bt3TagTeam_FighterCount() != 4 || DemoCam_PortLendOld()) {
        return;
    }
    f = Bt3TagTeam_FighterOfObj(objId);
    if (f < 0 || f >= DemoCam_PortFighters()) {
        return;
    }
    g = DemoCam_PortOwner(sPortDemoCam1);
    if (g < 0 || g == f || Bt3TagTeam_InSeqWith(f, g) || Bt3TagTeam_SeqMask(g) == 0) {
        return;
    }
    memcpy(&sPortLentSave, sPortDemoCam1, sizeof(DemoCam));
    sPortLentBy = f;
    sPortLentFor = g;
    DemoCam_PortLendTrace("lent", f, g);
}

/* Camera 1 back to the kept cinematic. why 0: the borrower's stop request (flag 0xDA of fighter objId; returns 1 when it
   was handled here: no DemoCam_Stop then); why 1: the per-frame check (EftCam_Update), which gives it back once the
   borrower's animation no longer plays. The kept state is put back only while its fighter is still in a connected
   sequence and its camera would still be driven (an animation of its own, or that fighter's running cut). */
s32 DemoCam_PortLendEnd(s32 why, s32 objId) {
    extern int Bt3TagTeam_FighterOfObj(int objId), Bt3TagTeam_SeqMask(int i), Bt3TagTeam_GetRealObjId(int f);
    extern s32 EftCam_PortDrives(s32 fighter);
    s32 g;

    if (sPortLentBy < 0 || sPortDemoCam1 == NULL) {
        return 0;
    }
    if (why == 0 && (gDemoCam != sPortDemoCam1 || Bt3TagTeam_FighterOfObj(objId) != sPortLentBy)) {
        return 0;
    }
    if (why == 1 && DemoCam_PortCamPlaysFor(sPortDemoCam1, BtlObj_Get(Bt3TagTeam_GetRealObjId(sPortLentBy)))) {
        return 0;
    }
    g = sPortLentFor;
    if (Bt3TagTeam_SeqMask(g) == 0 || !((sPortLentSave.flags & DEMO_CAM_AUTO) || EftCam_PortDrives(g))) {
        DemoCam_PortLendTrace("not given back (its cinematic is over)", sPortLentBy, g);
        sPortLentBy = -1;
        sPortLentFor = -1;
        return 0;
    }
    memcpy(sPortDemoCam1, &sPortLentSave, sizeof(DemoCam));
    DemoCam_PortLendTrace(why == 0 ? "given back (the borrower's stop)" : "given back (the borrower's camera ended)", sPortLentBy, g);
    sPortLentBy = -1;
    sPortLentFor = -1;
    return 1;
}

/* 1 when the selected camera is camera 1 lent to a fighter other than `objId`'s: a cut of objId must not step it. */
s32 DemoCam_PortLentSkip(s32 objId) {
    extern int Bt3TagTeam_FighterOfObj(int objId);
    return sPortLentBy >= 0 && gDemoCam == sPortDemoCam1 && (objId < 0 || Bt3TagTeam_FighterOfObj(objId) != sPortLentBy);
}

/* The fighter whose cinematic camera 1 keeps while lent, or -1. */
s32 DemoCam_PortLentFor(void) {
    return sPortLentBy >= 0 ? sPortLentFor : -1;
}

/* BT3_TEST_DEMO2 (testing N3, bt3_tagteam.c): the game's camera's animation, from its start, on the second camera for
   fighter object objId (whose pair must be in a connected sequence): a second cinematic at once. 1 if started. */
s32 DemoCam_PortTestSecond(s32 objId) {
    DemoCam *saved;
    DemoCamAnim *anim = sPortDemoCam1 != NULL ? sPortDemoCam1->anim : NULL;

    if (anim == NULL || !(sPortDemoCam1->flags & DEMO_CAM_PLAYING)) {
        return 0;
    }
    saved = DemoCam_PortEnter(objId, 1);
    if (saved == NULL) {
        return 0;
    }
    DemoCam_SetAnim(anim);
    DemoCam_SetChr(BtlObj_Get(objId));
    DemoCam_SetTime(0.0f);
    DemoCam_StartAuto();
    DemoCam_PortLeave(saved);
    return 1;
}

/* DemoCam_IsActive without its side effect (a pending stop request is not carried out here). */
s32 DemoCam_PortIsPlaying(void) {
    if (gDemoCam->fixed != 0) {
        return 1;
    }
    return gDemoCam->anim != NULL && (gDemoCam->flags & DEMO_CAM_PLAYING) && !(gDemoCam->flags & DEMO_CAM_STOP);
}
#endif

/* 1 when an animation is selected, else whether the fixed pose is on. */
s32 DemoCam_IsInUse(void) {
    if (gDemoCam->anim != NULL) {
        return 1;
    }
    return gDemoCam->fixed != 0;
}

/* Starts the selected animation; the caller steps the time. */
void DemoCam_Start(void) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->fixed = 0;
        gDemoCam->flags = DEMO_CAM_PLAYING;
    }
}

/* Starts the selected animation, advancing by itself and holding its last frame. */
void DemoCam_StartAuto(void) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->fixed = 0;
        gDemoCam->flags = DEMO_CAM_PLAYING | DEMO_CAM_AUTO;
    }
}

/* Starts the selected animation, advancing by itself and ending the demo camera at its end. */
void DemoCam_StartAutoOnce(void) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->fixed = 0;
        gDemoCam->flags = DEMO_CAM_PLAYING | DEMO_CAM_AUTO | DEMO_CAM_STOP_AT_END;
    }
}

/* Asks for the animation to end at the next DemoCam_IsActive(). */
void DemoCam_Stop(void) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->flags |= DEMO_CAM_STOP;
    }
}

/* Attaches the animation to an object. */
void DemoCam_SetObj(void *obj) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->obj = obj;
        gDemoCam->chr = NULL;
    }
}

/* Attaches the animation to a fighter. */
void DemoCam_SetChr(void *chr) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->chr = chr;
        gDemoCam->obj = NULL;
    }
}

/* Adds a shake of strength 1 lasting `time` seconds. */
void DemoCam_AddShake(f32 time) {
    CamShake_Add(&gDemoCam->shake, 1.0f, time);
}

/* Time left of the demo camera's shake. */
f32 DemoCam_GetShakeTime(void) {
    return CamShake_GetTime(&gDemoCam->shake);
}

/* Switches to a fixed pose (ending any animation). */
void DemoCam_SetFixedPose(Vec4 *pos, Vec4 *rot) {
    if (gDemoCam->anim != NULL) {
        gDemoCam->flags |= DEMO_CAM_STOP;
    }
    gDemoCam->fixed = 1;
    Vec4_Copy(&gDemoCam->fixedPos, pos);
    Vec4_Copy(&gDemoCam->fixedRot, rot);
    gDemoCam->fixedPos.w = 1.0f;
    gDemoCam->fixedRot.w = 1.0f;
}

/* Copies the fixed pose out. */
void DemoCam_GetFixedPose(Vec4 *pos, Vec4 *rot) {
    Vec4_Copy(pos, &gDemoCam->fixedPos);
    Vec4_Copy(rot, &gDemoCam->fixedRot);
}

/* Enables scaling the animated camera height by the attached fighter's size. */
void DemoCam_SetScaleHeight(s32 on) {
    gDemoCam->scaleHeight = on;
}

/* Leaves the fixed pose. */
void DemoCam_ClearFixed(void) {
    gDemoCam->fixed = 0;
}

/* Whether the fixed pose is on. */
s32 DemoCam_IsFixed(void) {
    return gDemoCam->fixed;
}

/* Plays camera animation `idx` of a battle object (pointer table at obj + 0xB0), attached to it. */
void DemoCam_PlayObjAnim(s32 objId, s32 idx) {
    u8 *obj = BtlObj_Get(objId);
    DemoCamAnim *anim = ((DemoCamAnim **)(obj + 0xB0))[idx];

    if (anim != NULL) {
        DemoCam_SetAnim(anim);
        DemoCam_SetObj(obj);
        DemoCam_SetTime(0.0f);
        DemoCam_StartAuto();
    }
}

/* Plays the fighter's camera animation at obj + 0x908, attached to the fighter. */
void DemoCam_PlayCharAnim0(s32 objId) {
    u8 *obj = BtlObj_Get(objId);
    DemoCamAnim *anim = *(DemoCamAnim **)(obj + 0x908);

    if (anim != NULL) {
        DemoCam_SetAnim(anim);
        DemoCam_SetChr(obj);
        DemoCam_SetTime(0.0f);
        DemoCam_StartAuto();
    }
}

/* Plays the fighter's camera animation at obj + 0x90C, attached to the fighter. */
void DemoCam_PlayCharAnim1(s32 objId) {
    u8 *obj = BtlObj_Get(objId);
    DemoCamAnim *anim = *(DemoCamAnim **)(obj + 0x90C);

    if (anim != NULL) {
        DemoCam_SetAnim(anim);
        DemoCam_SetChr(obj);
        DemoCam_SetTime(0.0f);
        DemoCam_StartAuto();
    }
}

/* Plays the fighter's camera animation at obj + 0x910, attached as an object. */
void DemoCam_PlayCharAnim2(s32 objId) {
    u8 *obj = BtlObj_Get(objId);
    DemoCamAnim *anim = *(DemoCamAnim **)(obj + 0x910);

    if (anim != NULL) {
        DemoCam_SetAnim(anim);
        DemoCam_SetObj(obj);
        DemoCam_SetTime(0.0f);
        DemoCam_StartAuto();
    }
}

/* Plays the stage's camera animation idx (the intro cuts) in world space; 0 if the stage has none. */
s32 DemoCam_PlayStageAnim(s32 idx) {
    DemoCamAnim *anim = BtlStage_GetFileMember(idx);

    if (anim != NULL) {
        DemoCam_SetAnim(anim);
        DemoCam_SetTime(0.0f);
        DemoCam_StartAutoOnce();
        return 1;
    }
    return 0;
}

#include "common.h"
#include "main.h"
#include "battle/battle.h"
#include "battle/btl_cam.h"
#ifdef PORT
#include "battle/stg_a.h" /* (script mods' camera: the stage) */
#include "bt3_tagteam.h"
extern int Bt3TagTeam_ViewFighter(int view); /* bt3_tagteam.c: the fighter a view shows */
extern int Bt3TagTeam_SeqCamera(int i);         /* bt3_tagteam.c: its camera belongs to a connected sequence */
#endif
#include "battle/btl_demo_cam.h"
#include "sys/heap.h"
#include "sys/pad.h"

/* Battle camera, 0x23E040-0x23F620. See battle/btl_cam.h for the structures and the per-frame flow. */

extern void *memset(void *dst, s32 c, u32 n);
extern s32 rand(void);

/* Vector / matrix maths (VU0 macro-mode routines at 0x120098..0x1222xx). */
extern void Vec4_Set(Vec4 *dst, f32 x, f32 y, f32 z, f32 w);
extern void Vec4_Copy(Vec4 *dst, Vec4 *src);
extern void Vec4_Add(Vec4 *dst, Vec4 *a, Vec4 *b);
extern void Vec4_Scale(Vec4 *dst, Vec4 *src, f32 scale);
extern void Vec4_SetZeroW1(Vec4 *dst);               /* dst = 0 */
extern void Vec4_SetZero(Vec4 *dst);               /* dst = 0 */
extern f32 Vec3_DistSq(Vec4 *a, Vec4 *b);         /* distance */
extern void Mtx_StoreIdentity(Mtx44 *dst);
extern void Mtx_Mul(Mtx44 *a, Mtx44 *b, Mtx44 *dst); /* matrix product */
extern void Mtx_Copy(Mtx44 *dst, Mtx44 *src);      /* copy */
extern void Mtx_InverseRT(Mtx44 *dst, Mtx44 *src);      /* gives the camera axes as rows 0..2 */
extern void Vu0Screen_SetMulMtx(Mtx44 *a, Mtx44 *b);          /* product into VU0 registers ... */
extern void Vu0Screen_StoreMtx(Mtx44 *dst);                /* ... stored here */
extern void Vu0Clip_SetMulMtx(Mtx44 *a, Mtx44 *b);
extern void Vu0Clip_StoreMtx(Mtx44 *dst);
extern void Vu0Screen_LoadMtx(Mtx44 *src);                /* loads the world-to-screen matrix into VU0 registers */
extern void Vu0Clip_LoadMtx(Mtx44 *src);                /* loads the world-to-clip matrix into VU0 registers */
extern void Vu0View_SetRotTrans(Vec4 *rot, Vec4 *trans);  /* rotation + translation matrix into VU0 registers ... */
extern void Vu0View_StoreMtx(Mtx44 *dst);                /* ... stored here */

/* Battle side. */
extern s32 BattleSide_GetObjId(s32 side);                 /* id of the side's fighter object */
extern s32 BattleReplay_IsActive(void);
extern s32 BattleSide_GetControl(s32 side);
extern void BtlCharApi_GetCamPose(s32 objId, Vec4 *pos, Vec4 *rot); /* the fighter camera's pose */
extern s32 BtlCharApi_HasCamPriority(s32 objId);                /* the fighter camera's priority */
extern s32 BtlCharApi_GetMgrUnk134(void);
extern s32 StgCol_TraceSphere(s32 obj, void *seg, Vec4 *hitPos, f32 *frac, void *unk);
extern s32 BtlStage_FindZoneNear(s32 arg0, Vec4 *pos);
extern s32 D_002FF280[2];

extern View gDbgCamView;
extern s32 gDbgCamLocked;

/* Rebuilds the projection matrices of a view from its parameters. */
void View_BuildProjection(View *view) {
    Mtx44 tmp;
    f32 zScale;
    f32 zOfs;
    f32 hw;
    f32 hh;
    f32 ox;
    f32 oy;
    f32 l;
    f32 r;
    f32 t;
    f32 b;
    f32 s;

    zOfs = (-view->zMax * view->nearZ + view->zMin * view->farZ) / (view->farZ - view->nearZ);
    hw = view->nearZ * view->screenSize.x / view->screenDist;
    hh = view->nearZ * view->screenSize.y / view->screenDist;
    zScale = view->farZ * view->nearZ * (view->zMax - view->zMin) / (view->farZ - view->nearZ);
    ox = (view->centerX - 2048.0f) / (view->screenSize.x * view->aspectX);
    oy = (view->centerY - 2048.0f) / (view->screenSize.y * view->aspectY);

    Mtx_StoreIdentity(&view->view2screen);
    view->view2screen.m[0][0] = view->screenDist * view->unk258;
    view->view2screen.m[1][1] = view->screenDist * view->unk258;
    view->view2screen.m[2][2] = 0.0f;
    view->view2screen.m[3][2] = 1.0f;
    view->view2screen.m[2][3] = 1.0f;
    view->view2screen.m[3][3] = 0.0f;
    Mtx_StoreIdentity(&tmp);
    tmp.m[0][0] = view->aspectX;
    tmp.m[1][1] = view->aspectY;
    tmp.m[2][2] = zScale;
    tmp.m[3][0] = view->centerX;
    tmp.m[3][1] = view->centerY;
    tmp.m[3][2] = zOfs;
    Mtx_Mul(&view->view2screen, &tmp, &view->view2screen);

    s = view->nearZ / view->screenDist;
    l = (-256.0f - (view->centerX - 2048.0f)) / view->aspectX * s;
    r = (256.0f - (view->centerX - 2048.0f)) / view->aspectX * s;
    b = (-224.0f - (view->centerY - 2048.0f)) / view->aspectY * -s;
    t = (224.0f - (view->centerY - 2048.0f)) / view->aspectY * -s;
    s = 1.0f / (r - l);
    view->unk1C0.m[0][0] = 2.0f * view->nearZ * s;
    view->unk1C0.m[0][1] = 0.0f;
    view->unk1C0.m[0][2] = (r + l) * s;
    view->unk1C0.m[0][3] = 0.0f;
    s = 1.0f / (b - t);
    view->unk1C0.m[1][0] = 0.0f;
    view->unk1C0.m[1][1] = 2.0f * view->nearZ * s;
    view->unk1C0.m[1][2] = (b + t) * s;
    view->unk1C0.m[1][3] = 0.0f;
    s = 1.0f / (view->farZ - view->nearZ);
    view->unk1C0.m[2][0] = 0.0f;
    view->unk1C0.m[2][1] = 0.0f;
    view->unk1C0.m[2][2] = -view->nearZ * s;
    view->unk1C0.m[2][3] = -(view->farZ * view->nearZ) * s;
    view->unk1C0.m[3][0] = 0.0f;
    view->unk1C0.m[3][1] = 0.0f;
    view->unk1C0.m[3][2] = -1.0f;
    view->unk1C0.m[3][3] = 0.0f;

    Mtx_StoreIdentity(&view->view2clip);
    view->view2clip.m[0][0] = 2.0f * view->nearZ / (2.0f * hw) * view->unk258;
    view->view2clip.m[1][1] = 2.0f * view->nearZ / (2.0f * hh) * view->unk258;
    view->view2clip.m[2][2] = (view->farZ + view->nearZ) / (view->farZ - view->nearZ);
    view->view2clip.m[2][3] = 1.0f;
    view->view2clip.m[3][2] = view->farZ * view->nearZ * -2.0f / (view->farZ - view->nearZ);
    view->view2clip.m[3][3] = 0.0f;
    Mtx_StoreIdentity(&tmp);
    tmp.m[3][0] = ox;
    tmp.m[3][1] = oy;
    Mtx_Mul(&view->view2clip, &tmp, &view->view2clip);

    Mtx_StoreIdentity(&view->unk100);
    view->unk100.m[0][0] = view->screenDist * view->aspectX * hw / view->nearZ;
    view->unk100.m[1][1] = view->screenDist * view->aspectY * hh / view->nearZ;
    view->unk100.m[2][2] = (view->zMin - view->zMax) * 0.5f;
    view->unk100.m[3][0] = 2048.0f;
    view->unk100.m[3][1] = 2048.0f;
    view->unk100.m[3][2] = (view->zMax + view->zMin) * 0.5f;
    view->unk100.m[3][3] = 1.0f;
}

#ifdef PORT
extern f32 Port_WideFactor(void); /* widescreen on PC (port/src/plat_stub.c) */
#endif

/* Stores the projection parameters (the larger aspect factor becomes 1) and rebuilds the projection. */
void View_SetProjection(View *view, Vec4 *screenSize, f32 screenDist, f32 aspectX, f32 aspectY, f32 centerX,
                        f32 centerY, f32 zMin, f32 zMax, f32 nearZ, f32 farZ, f32 unk258) {
#ifdef PORT
    aspectY *= Port_WideFactor(); /* 1, or 4/3 for a 16:9 picture: the same height of view, more to the sides */
#endif
    Vec4_Copy(&view->screenSize, screenSize);
    view->screenDist = screenDist;
    view->centerX = centerX;
    view->centerY = centerY;
    view->zMin = zMin;
    view->zMax = zMax;
    view->nearZ = nearZ;
    view->farZ = farZ;
    view->unk258 = unk258;
    view->aspectX = aspectX;
    view->aspectY = aspectY;
    if (aspectX > 1.0f) {
        view->aspectX = 1.0f;
        view->aspectY = aspectY / aspectX;
    }
    if (view->aspectY > 1.0f) {
        f32 y = view->aspectY;
        f32 x = view->aspectX;
        view->aspectY = 1.0f;
        view->aspectX = x / y;
    }
    View_BuildProjection(view);
}

/* Combines the projections with the view matrix, records the camera position and makes the view current. */
void View_UpdateMatrices(View *view, Vec4 *pos) {
#ifdef PORT
    {
        /* PC build: the picture's shape can be changed while the game runs (the settings window), and a view's
           projection is only worked out when the view is set up, at the start of a fight or of a scene: changed in
           a fight, the picture was shown at the new shape with the old projection, stretched, until the next
           fight. The view is held to the shape of now: its two factors as View_SetProjection makes them of
           `aspect` (the larger becomes 1), and the projection again when they are not those. With the shape
           unchanged the factors are the same numbers and nothing is done. */
        f32 y = view->aspect * Port_WideFactor();
        f32 x = 1.0f;
        f32 dx, dy;
        if (view->aspect > 0.0f) {
            if (y > 1.0f) {
                x = 1.0f / y;
                y = 1.0f;
            }
            dx = view->aspectX - x;
            dy = view->aspectY - y;
            if (dx > 0.0005f || dx < -0.0005f || dy > 0.0005f || dy < -0.0005f) {
                view->aspectX = x;
                view->aspectY = y;
                View_BuildProjection(view);
            }
        }
    }
#endif
    Vu0Screen_SetMulMtx(&view->view2screen, &view->world2view2);
    Vu0Screen_StoreMtx(&view->world2screen);
    Vu0Clip_SetMulMtx(&view->view2clip, &view->world2view2);
    Vu0Clip_StoreMtx(&view->world2clip);
    Vec4_Copy(&view->pos, pos);
    gBtlCamView = view;
}

/* Builds the world-to-view matrix of a camera at pos with rotation rot into both destinations. */
void View_SetTransform(Mtx44 *dst0, Mtx44 *dst1, Vec4 *pos, Vec4 *rot) {
    Vec4 trans;
    Mtx44 m;

    trans.x = -pos->x;
    trans.y = -pos->y;
    trans.z = -pos->z;
    trans.w = 1.0f;
    rot->w = 1.0f;
    Vu0View_SetRotTrans(rot, &trans);
    Vu0View_StoreMtx(&m);
    Mtx_Copy(dst0, &m);
    Mtx_Copy(dst1, &m);
}

/* Loads the view's combined matrices for drawing, optionally sets its scissor, and makes it current. */
void View_Apply(View *view, s32 scissor) {
    Vu0Screen_LoadMtx(&view->world2screen);
    Vu0Clip_LoadMtx(&view->world2clip);
    if (scissor != 0) {
        View_ApplyScissor((ViewScissor *)view);
    }
    gBtlCamView = view;
}

/* Horizontal (XZ) distance from pos to the current view's camera. */
f32 View_GetDistXZ(Vec4 *pos) {
    Vec4 a;
    Vec4 b;

    Vec4_Set(&a, pos->x, 0.0f, pos->z, 1.0f);
    Vec4_Set(&b, gBtlCamView->pos.x, 0.0f, gBtlCamView->pos.z, 1.0f);
    return Vec3_DistSq(&a, &b);
}

/* Gives a view the projection and scissor of a screen layout (full, left half, right half). */
void View_InitLayout(View *view, s32 layout) {
    Vec4 size;
    s32 split;
    s32 left;
#ifdef PORT
    s32 quad = 0;
    s32 top = 0;
#endif

    view->aspect = 1.1666667f;
    switch (layout) {
        case VIEW_LAYOUT_FULL:
            split = 0;
            left = 0;
            break;
        case VIEW_LAYOUT_LEFT:
            split = 1;
            left = 1;
            break;
        case VIEW_LAYOUT_RIGHT:
            split = 1;
            left = 0;
            break;
#ifdef PORT
        /* Quadrants: halve on Y the same way LEFT/RIGHT already halve on X (a 2-pixel gap at the
           centre, mirroring the existing 254/257 X gap), and halve X the same as LEFT/RIGHT. */
        case VIEW_LAYOUT_TOP_LEFT:
            split = 1;
            left = 1;
            quad = 1;
            top = 1;
            break;
        case VIEW_LAYOUT_TOP_RIGHT:
            split = 1;
            left = 0;
            quad = 1;
            top = 1;
            break;
        case VIEW_LAYOUT_BOTTOM_LEFT:
            split = 1;
            left = 1;
            quad = 1;
            top = 0;
            break;
        case VIEW_LAYOUT_BOTTOM_RIGHT:
            split = 1;
            left = 0;
            quad = 1;
            top = 0;
            break;
#endif
        default:
            return;
    }
    if (split == 0) {
        Vec4_Set(&size, 2047.0f, 2047.0f, 0.1f, 16777215.0f);
        View_SetProjection(view, &size, 433.0f, 1.0f, view->aspect, 2048.0f, 2048.0f, 1.0f, 10877000.0f, 0.3f,
                           65536.0f, 1.0f);
        view->scissorX0 = 0;
        view->scissorX1 = 511;
        view->scissorY0 = 0;
        view->scissorY1 = 447;
#ifdef PORT
    } else if (quad) {
        /* Found live during the first playtest (PHASE1_PLAN.md): size.y was ALSO narrowed here,
           compounding with size.x's narrowing to double the effective zoom-in (too close). LEFT/
           RIGHT never narrow size.y despite scissoring Y too little to matter there, but the real
           lesson from them is that scissor cropping and FOV narrowing are independent -- the
           scissor rect alone decides what part of the screen is kept, size.x/size.y decide the
           FOV. size.y is kept at the same value as the unsplit case for exactly that reason. */
        /* Centres: the quadrant's own centre pixel in GS units, the same way LEFT/RIGHT centre a half (centerX
           1920/2176 = column 128/384 of 0..254/257..511; centerY 1936/2160 = row 112/336 of 0..222/225..447 -- the Y
           shift is 112, not 128, as l/r/t/b below use +-224 for Y against +-256 for X). With the 256-px panel width
           of the proven half layouts, ChrCam_CalcLockOn's width-256 framing gives the full single view's
           composition (checked on the owner's screenshots: own fighter ~66% / opponent ~31% of the width in both).
           On top of that, a nudge in GS pixels subtracted from each centre, the same for all four quadrants, set
           by the owner by eye in a live-tuning session against the full single view: X 0, Y -15 (the picture 15
           px lower). Earlier rounds of this sub-step tried X 60 and Y 140 by feedback alone: Y 140 put the optical
           axis above the panel's top edge (only floor visible, head cut off) and X 60 shifted every fighter ~24%
           of the panel to the left (PHASE1_SUBSTEP6_CAMERA_HANDOFF.md). */
#define QUAD_CENTER_NUDGE_X 0.0f
#define QUAD_CENTER_NUDGE_Y -15.0f
        size.x = 1919.0f;
        size.y = 2047.0f;
        size.z = 0.1f;
        size.w = 16777215.0f;
        View_SetProjection(view, &size, 433.0f, 1.0f, view->aspect, (left ? 1920.0f : 2176.0f) - QUAD_CENTER_NUDGE_X,
                           (top ? 1936.0f : 2160.0f) - QUAD_CENTER_NUDGE_Y, 1.0f, 10877000.0f, 0.3f, 65536.0f, 1.0f);
        view->scissorX0 = left ? 0 : 257;
        view->scissorX1 = left ? 254 : 511;
        view->scissorY0 = top ? 0 : 225;
        view->scissorY1 = top ? 222 : 447;
#endif
    } else {
        size.x = 1919.0f;
        size.y = 2047.0f;
        size.z = 0.1f;
        size.w = 16777215.0f;
        if (left == 1) {
            View_SetProjection(view, &size, 433.0f, 1.0f, view->aspect, 1920.0f, 2048.0f, 1.0f, 10877000.0f, 0.3f,
                               65536.0f, 1.0f);
            view->scissorX0 = 0;
            view->scissorX1 = 254;
            view->scissorY0 = 0;
            view->scissorY1 = 447;
        } else {
            View_SetProjection(view, &size, 433.0f, 1.0f, view->aspect, 2176.0f, 2048.0f, 1.0f, 10877000.0f, 0.3f,
                               65536.0f, 1.0f);
            view->scissorX0 = 257;
            view->scissorX1 = 511;
            view->scissorY0 = 0;
            view->scissorY1 = 447;
        }
    }
}

#ifdef PORT
/* Phase 1 sub-step 6 (PHASE1_PLAN.md): the 4 quadrant templates, built once on first use. Kept here
   rather than in BtlCam.layouts[] -- see the note at VIEW_LAYOUT_TOP_LEFT in btl_cam.h. */
static View sPortQuadLayouts[4];
static s32 sPortQuadReady;
#endif

/* Copies a layout template over a battle view and records whether it is a half-screen one. */
void BtlCam_SetViewLayout(BtlCamView *view, s32 layout) {
    if (layout != 0) {
        if (layout < 0) {
            return;
        }
#ifdef PORT
        if (layout >= VIEW_LAYOUT_TOP_LEFT && layout <= VIEW_LAYOUT_BOTTOM_RIGHT) {
            if (!sPortQuadReady) {
                View_InitLayout(&sPortQuadLayouts[0], VIEW_LAYOUT_TOP_LEFT);
                View_InitLayout(&sPortQuadLayouts[1], VIEW_LAYOUT_TOP_RIGHT);
                View_InitLayout(&sPortQuadLayouts[2], VIEW_LAYOUT_BOTTOM_LEFT);
                View_InitLayout(&sPortQuadLayouts[3], VIEW_LAYOUT_BOTTOM_RIGHT);
                sPortQuadReady = 1;
            }
            view->split = 1;
            view->view = sPortQuadLayouts[layout - VIEW_LAYOUT_TOP_LEFT];
            return;
        }
#endif
        if (layout >= 3) {
            return;
        }
        view->split = 1;
    } else {
        view->split = 0;
    }
    view->view = *(layout + gBtlCam->layouts);
}

/* Builds the three layout templates and gives the battle views their layout for the screen mode. */
void BtlCam_InitViews(void) {
    s32 i;
#ifdef PORT
    s32 viewCount = Battle_IsSplitScreen() ? Bt3TagTeam_FighterCount() : 1;
#endif

    View_InitLayout(&gBtlCam->layouts[0], VIEW_LAYOUT_FULL);
    View_InitLayout(&gBtlCam->layouts[1], VIEW_LAYOUT_LEFT);
    View_InitLayout(&gBtlCam->layouts[2], VIEW_LAYOUT_RIGHT);
    if (Battle_IsSplitScreen()) {
#ifdef PORT
        if (viewCount == 4) {
            static const s32 kQuad[4] = {VIEW_LAYOUT_TOP_LEFT, VIEW_LAYOUT_TOP_RIGHT, VIEW_LAYOUT_BOTTOM_LEFT,
                                          VIEW_LAYOUT_BOTTOM_RIGHT};
            for (i = 0; i < 4; i++) {
                /* (match setup, 2 vs 1 / 1 vs 2: a side of one fills its half; an absent fighter's view keeps a quadrant's
                   projection but is never shown: bt3_tagteam.c Bt3TagTeam_ViewLayout) */
                s32 layout = Bt3TagTeam_ViewLayout(i);
                gBtlCam->views[i].index = i;
                BtlCam_SetViewLayout(&gBtlCam->views[i], layout >= 0 ? layout : kQuad[i]);
            }
            return;
        }
#endif
        for (i = 0; i < 2; i++) {
            gBtlCam->views[i].index = i;
            BtlCam_SetViewLayout(&gBtlCam->views[i], i == 0 ? VIEW_LAYOUT_LEFT : VIEW_LAYOUT_RIGHT);
        }
    } else {
        for (i = 0; i < 2; i++) {
            gBtlCam->views[i].index = i;
            BtlCam_SetViewLayout(&gBtlCam->views[i], VIEW_LAYOUT_FULL);
        }
    }
}

#ifdef PORT
/* A camera mod's zoom, kept in the view's own projection (view2screen, view2clip): the passes that build their
   transform from the view's parts (the ground shadows, Vu1Pkt_LoadProg6: view2screen * world2view2) then agree with
   the picture; zoomed only for the moment of View_UpdateMatrices, the shadows were drawn with the game's projection
   and a moved camera, in the wrong place. The projection without the zoom is kept here, per view, and the zoom put
   on it again each frame (never on itself). A projection the game made anew (a new picture shape, a split-screen
   layout copied over the view) is recognised by not being the zoomed one, and becomes the base. Returns 1 when
   the view's projection was replaced since the last call (the caller zooms and builds again). */
/* Phase 1 sub-step 6 (PHASE1_PLAN.md): grown from 2 to 4 for up to 4 independent local views; the
   `& 1` mask every reader used (below and in Port_CamCull / BtlCam_PortCollide) is dropped since it
   was a no-op for index 0/1 anyway and would have aliased views 2/3 onto 0/1's zoom state. */
static Mtx44 sPortBase[4][2], sPortZoomed[4][2];
static s32 sPortZoomOn[4];

static s32 Mtx_PortSame(Mtx44 *a, Mtx44 *b) {
    s32 i;
    for (i = 0; i < 16; i++) {
        if (((f32 *)a)[i] != ((f32 *)b)[i]) {
            return 0;
        }
    }
    return 1;
}

static s32 BtlCam_PortZoom(BtlCamView *view, s32 zoom) {
    s32 k = view->index;
    s32 replaced = 0;
    f32 z;
    if (sPortZoomOn[k]) {
        if (Mtx_PortSame(&view->view.view2screen, &sPortZoomed[k][0]) && Mtx_PortSame(&view->view.view2clip, &sPortZoomed[k][1])) {
            view->view.view2screen = sPortBase[k][0]; /* (back to the game's, to zoom it afresh) */
            view->view.view2clip = sPortBase[k][1];
        } else {
            replaced = 1; /* (made anew by the game: that is the base now) */
        }
    }
    sPortZoomOn[k] = 0;
    if (zoom == 1000 || zoom <= 0) {
        return replaced;
    }
    z = (f32)zoom / 1000.0f;
    sPortBase[k][0] = view->view.view2screen;
    sPortBase[k][1] = view->view.view2clip;
    view->view.view2screen.m[0][0] *= z;
    view->view.view2screen.m[1][1] *= z;
    view->view.view2clip.m[0][0] *= z;
    view->view.view2clip.m[1][1] *= z;
    sPortZoomed[k][0] = view->view.view2screen;
    sPortZoomed[k][1] = view->view.view2clip;
    sPortZoomOn[k] = 1;
    return replaced;
}
#endif

#ifdef PORT
/* The zoom the script mods asked for each view (thousandths, 1000 the game's: port/src/mods_game.c), set by
   BtlCam_UpdateView. How much wider than the game's the selected view is drawn: the culling of what is drawn (the
   stage's frustum, src/battle/stg_a.c; the effects' clip planes, eft_a.c) widens by as much, or what the wider view
   shows at its edges is left out. 1 without (never narrower than the game's). */
static s32 sPortZoomView[4] = {1000, 1000, 1000, 1000};
f32 Port_CamCull(void) {
    s32 zoom;
    if (gBtlCam == NULL || gBtlCam->cur == NULL) {
        return 1.0f;
    }
    zoom = sPortZoomView[gBtlCam->cur->index];
    return zoom > 0 && zoom < 1000 ? 1000.0f / (f32)zoom : 1.0f;
}

/* A pose the script mods gave (view->pos) kept out of the stage: traced from what the fighter's camera looks at
   (the fighter) to it, as the game traces its own camera (btl_char_cam_modes.c), and a hit stops it a clearance
   (4: a fifth of a fighter) before the stage: on the surface its face filled the picture. Held (hysteresis): a
   nearer limit is taken at once (eased), a farther one only after the way has been clear for 15 frames, then eased
   out; the game's camera sways, and a limit that came and went with it made the view wobble. The trace only reads
   the stage; the collision's query mode it sets (which the game's effect queries also use) is put back. */
static void BtlCam_PortCollide(BtlCamView *view, s32 objId) {
    extern void *BtlChar_FindByObjId(s32 objId);
    extern s32 gStgColMode;
    static f32 sHeld[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    static s32 sClear[4];
    u8 *chr = BtlChar_FindByObjId(objId);
    s32 v = view->index, mode, hit, i;
    Vec4 target, at;
    f32 f = 1.0f, len = 0.0f, got = 0.0f;

    if (chr == NULL) {
        return;
    }
    target = *(Vec4 *)(chr + 0x450); /* (ChrCam.target, include/battle/btl_char_cam.h) */
    mode = gStgColMode;
    gStgColMode = 0;
    hit = BtlCam_TraceStage(&at, &view->pos, &target, NULL, NULL);
    gStgColMode = mode;
    if (hit) {
        for (i = 0; i < 3; i++) {
            f32 a = ((f32 *)&view->pos)[i] - ((f32 *)&target)[i], b = ((f32 *)&at)[i] - ((f32 *)&target)[i];
            len += a * a;
            got += b * b;
        }
        f = len > 0.0001f ? (__builtin_sqrtf(got) - 4.0f) / __builtin_sqrtf(len) : 0.0f;
        f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    }
    if (f < sHeld[v]) {
        sHeld[v] += (f - sHeld[v]) * 0.5f;
        sClear[v] = 0;
    } else if (++sClear[v] >= 15) {
        sHeld[v] += (f - sHeld[v]) * 0.1f;
    }
    f = sHeld[v];
    for (i = 0; i < 3; i++) {
        ((f32 *)&view->pos)[i] = ((f32 *)&target)[i] + f * (((f32 *)&view->pos)[i] - ((f32 *)&target)[i]);
    }
}
#endif

/* Turns a battle view's pose into its matrices and optionally loads them for drawing. */
void BtlCam_BuildView(BtlCamView *view, s32 apply) {
    View_SetTransform(&view->view.world2view, &view->view.world2view2, &view->pos, &view->rot);
#ifdef PORT
    {
        s32 zoom = sPortZoomView[view->index];
        BtlCam_PortZoom(view, zoom); /* (the zoom kept in the view: every pass that builds from its parts agrees) */
        View_UpdateMatrices(&view->view, &view->pos);
        if (BtlCam_PortZoom(view, zoom)) { /* (the projection was built again inside: zoomed again) */
            View_UpdateMatrices(&view->view, &view->pos);
        }
    }
#else
    View_UpdateMatrices(&view->view, &view->pos);
#endif
    if (apply != 0) {
        View_Apply(&view->view, 1);
    }
}

/* Clears the camera block, rebuilds the views, selects view 0 and resets the demo camera. */
void BtlCam_Reset(void) {
    memset(gBtlCam, 0, sizeof(BtlCam));
    BtlCam_InitViews();
    gBtlCam->cur = &gBtlCam->views[0];
    DemoCam_Reset();
}

/* Allocates the camera block and the demo camera, and initialises the battle views. */
void BtlCam_Init(void) {
    gBtlCam = Heap_Alloc(sizeof(BtlCam), 0x20, 0, HEAP_ANY);
    DemoCam_Init();
    BtlCam_Reset();
}

/* Frees the camera block and the demo camera. */
void BtlCam_Term(void) {
    Heap_Free(gBtlCam);
    gBtlCam = NULL;
    DemoCam_Term();
}

/* Per frame: copies one side's fighter camera pose and priority into the selected view and builds it.
   Phase 1 sub-step 6 (PHASE1_PLAN.md): with Tag Team on, `side` is really a view/fighter index 0..3 --
   BattleSide_GetObjId(side) only ever knew sides 0/1's own (bench-swap-aware) active member, which
   stops meaning "this view's fighter" once a side has 2 *simultaneous* members (sub-step 2). Resolved
   the same way every other sub-step resolves "which of the 4 fighters": Bt3TagTeam_GetRealObjId. Flag
   off is untouched -- that function's own fallback for the disabled case is `return fighterIndex`,
   NOT bench-aware, so the old BattleSide_GetObjId(side) call has to stay for that case. */
#ifdef PORT
/* (part 128, the user: COM VS COM spectator, single view) bit v: view v -- lent to another fighter (the spectator's view 0 follows
   someone else, a knocked-out fighter's view watches a teammate) -- shows its OWN fighter's camera this frame because that
   fighter is in a pre-cinematic (the cut of a power / rush / chaser / ultimate as its input is taken). Before, no view
   computed that fighter's camera: its priority reached nobody, the fight froze and the screen kept the followed fighter's
   camera, the cinematic seen from outside (fighter 0's, while the spectator watched 1, 2 or 3). A connected sequence's and
   the counter Z war's cuts (part 126c) stay in their own views as before. Drawing / camera choice only. */
static s32 sPortCamOwn;
static s32 BtlCam_PortOwnPrecine(s32 v) {
    extern int Bt3TagTeam_ViewFighter(int view), Bt3TagTeam_Absent(int f), Bt3TagTeam_SeqCamera(int i), Bt3TagTeam_WarCamera(int i);
    extern s32 BtlChar_GetCount(void);
    extern s32 BtlChange_PortWaitsBehind(s32 who);
    extern int Bt3TagTeam_ViewOwner(int v);
    s32 o; /* (part 145: the view's owner fighter -- the view owner table, bt3_tagteam.c; o = v without it) */
    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4 || v < 0 || v >= 4) {
        return 0;
    }
    o = Bt3TagTeam_ViewOwner(v);
    return o >= 0 && o < BtlChar_GetCount() &&
           Bt3TagTeam_ViewFighter(v) != o && !Bt3TagTeam_Absent(o) && BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(o)) &&
           !Bt3TagTeam_SeqCamera(o) && !Bt3TagTeam_WarCamera(o) && !BtlChange_PortWaitsBehind(o);
}
/* (part 133, the 3 vs 3 watched) fighters 4 / 5 have no view: nobody computed their camera unless the COM spectator followed
   them, so their pre-cinematic froze the fight seen from outside (the p128 case again). The spectator's view 0 takes the
   camera of such a fighter -- the first one in fighter order that the freeze lets move -- while its own fighter 0 is in
   none, and competes for the full screen with it. -1: none (always in a fight of 4 or fewer fighters). Drawing only. */
/* (part 140, D1: 1P VS COM 3 vs 3, one human with two CPU allies against three CPU) the same for a fight with a human:
   view 0 is fighter 0's (the human leader's, full screen; or a half when a friend joined) and is lent the same way,
   whatever the layout -- fighters 4 / 5 never have a view of their own. Part 133 asked the COM spectator only. And a
   waiting (frozen) fighter 4 / 5 no longer takes view 0 from its own fighter's moving pre-cinematic: the frozen one is
   lent only while view 0's fighter has no camera priority of its own (before, the spectator following fighter 0 lost
   0's pre-cinematic to a queued 4 / 5). Every fight of 4 or fewer fighters: -1, as before. */
static s32 sPortCamOther = -1;
extern int Bt3TagTeam_ViewOwner(int v), Bt3TagTeam_ViewRemap(void), Bt3TagTeam_FighterView(int f); /* (part 145) */
s32 BtlCam_PortCamOther(void) {
    return sPortCamOther;
}
static s32 BtlCam_PortFindOther(void) {
    extern int Bt3TagTeam_ViewShown(int v), Bt3TagTeam_ViewFighter(int view);
    extern int Bt3TagTeam_Absent(int f), Bt3TagTeam_SeqCamera(int i), Bt3TagTeam_WarCamera(int i);
    extern s32 BtlChar_GetCount(void);
    extern s32 BtlChange_PortWaitsBehind(s32 who);
    extern void *BtlChar_Get(s32 i);
    extern s32 BtlChar_IsFrozen(void *chr);
    s32 g, first = -1, own;
    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4 || !Bt3TagTeam_ViewShown(0) || BtlChar_GetCount() <= 4) {
        return -1;
    }
    for (g = Bt3TagTeam_ViewRemap() ? 0 : 4; g < BtlChar_GetCount() && g < 6; g++) {
        /* (part 145: with the view owner table the fighters that own no view -- 3 and 5 -- are lent view 0; fighter 4
           owns view 3 and competes with its own camera) */
        if (Bt3TagTeam_ViewRemap() && Bt3TagTeam_FighterView(g) >= 0) {
            continue;
        }
        if (!Bt3TagTeam_Absent(g) && BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(g)) && !Bt3TagTeam_SeqCamera(g) &&
            !Bt3TagTeam_WarCamera(g) && !BtlChange_PortWaitsBehind(g)) {
            if (!BtlChar_IsFrozen(BtlChar_Get(g))) {
                return g;
            }
            if (first < 0) {
                first = g;
            }
        }
    }
    own = Bt3TagTeam_ViewFighter(0);
    if (first >= 0 && own >= 0 && own < BtlChar_GetCount() && BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(own))) {
        return -1; /* (view 0's own fighter's camera has the cut: a frozen 4 / 5 waits its turn) */
    }
    return first;
}
/* The fighter whose camera view v shows for the full-screen choice: its own during such a pre-cinematic, else its view's. */
static s32 BtlCam_PortCamFighter(s32 v) {
    extern int Bt3TagTeam_ViewFighter(int view);
    if (v == 0 && sPortCamOther >= 0) {
        return sPortCamOther;
    }
    return (sPortCamOwn >> v) & 1 ? Bt3TagTeam_ViewOwner(v) : Bt3TagTeam_ViewFighter(v); /* (part 145: the owner) */
}
/* (part 146, the user: CPU powers' pre-cinematics sometimes not seen; a full-screen connection cinematic looked stuck) The
   fighter whose camera view v shows for the demo camera's "views of the pair" test. A view lent this frame to another
   fighter's pre-cinematic (view 0 for the fighters without a view: 4 / 5 in a 3 vs 3, 3 / 5 with the view owner table) or
   showing its own fighter's pre-cinematic keeps that camera: before, the test asked the view's fighter (ViewFighter), so
   with that fighter in the connected pair the pair's demo pose was written over the pre-cinematic's camera, and the full
   screen showed the pair's cinematic, frozen by the pre-cinematic. BT3_NO_DEMOLENTFIX=1 (testing) = the old test. */
static s32 BtlCam_PortDemoViewFighter(s32 v) {
    extern int Bt3TagTeam_ViewFighter(int view);
    static s32 old = -1;
    if (old < 0) {
        extern char *getenv(const char *);
        old = getenv("BT3_NO_DEMOLENTFIX") != NULL;
    }
    return old ? Bt3TagTeam_ViewFighter(v) : BtlCam_PortCamFighter(v);
}
/* 1 when view v competes for the full screen as the camera of a fighter of its own (not a lent view's other fighter). */
static s32 BtlCam_PortCamOwnView(s32 v) {
    return BtlCam_PortCamFighter(v) == Bt3TagTeam_ViewOwner(v) || (v == 0 && sPortCamOther >= 0);
}
/* (part 147, the user: in the 3-human layout the right quadrants' spectator, watching Goku in the left half, was far too
   close) A fighter's camera is framed for ITS own view (btl_char_cam.c ChrCam_GetOffset and btl_char_cam_cut.c: 1.85 x
   farther in a quadrant, the console's distance in a half or the whole screen: Bt3TagTeam_ObjInQuadrant). A knocked-out
   fighter's view that watches another fighter showed that camera as it is: a quadrant watching a half-framed camera was
   1.85 x too close, a half watching a quadrant-framed one 1.85 x too far. The watching view's copy of the pose is moved
   along its own direction so it is framed for the watching view (its distance to the watched camera's subject, here the
   object the pose belongs to, times 1.85 or 1 / 1.85). Only a spectating view in split screen (not a lent view, not a
   view showing its own fighter's pre-cinematic); drawing only. BT3_NO_SPECFRAME=1 (testing) = as before. */
static void BtlCam_PortSpectatorFraming(s32 v, s32 objId, Vec4 *pos, Vec4 *rot) {
    extern int Bt3TagTeam_ViewOwner(int v), Bt3TagTeam_ViewFighterOwn(int view), Bt3TagTeam_ViewLayout(int v);
    extern int Bt3TagTeam_ViewShown(int v), Bt3TagTeam_ObjInQuadrant(int objId);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern f32 sinf(f32 x), cosf(f32 x);
    static s32 off = -1;
    s32 o, w, viewQuad, camQuad;
    f32 k, d;
    Vec4 base, rel;
    extern f32 Vec3_Length(Vec4 *v);
    if (off < 0) {
        extern char *getenv(const char *);
        off = getenv("BT3_NO_SPECFRAME") != NULL;
    }
    if (off || !Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4 || !Battle_IsSplitScreen() || v < 0 || v >= 4 ||
        !Bt3TagTeam_ViewShown(v) || ((sPortCamOwn >> v) & 1) || (v == 0 && sPortCamOther >= 0)) {
        return;
    }
    o = Bt3TagTeam_ViewOwner(v);
    w = Bt3TagTeam_ViewFighterOwn(v);
    if (w < 0 || w == o) {
        return; /* (not a spectator: its own fighter's camera, framed for it) */
    }
    viewQuad = Bt3TagTeam_ViewLayout(v) >= 3; /* (TT_LAYOUT_QUAD0: a quadrant; else a half or the whole screen) */
    {   /* (part 221: in a session of 4 copies a view is only ever seen on the whole screen, bt3_tagteam.c ObjInQuadrant) */
        extern int Port_NetOwnFighter(void);
        if (Port_NetOwnFighter() >= 0) {
            viewQuad = 0;
        }
    }
    camQuad = Bt3TagTeam_ObjInQuadrant(objId) != 0;
    if (viewQuad == camQuad) {
        return;
    }
    k = viewQuad ? 1.85f : 1.0f / 1.85f;
    BtlCharApi_GetBasePos(objId, &base);
    rel.x = pos->x - base.x;
    rel.y = pos->y - base.y;
    rel.z = pos->z - base.z;
    rel.w = 0.0f;
    d = Vec3_Length(&rel); /* (not __builtin_sqrtf: it gives 0 in the game-facing pipeline) */
    /* (the view direction from the pose's angles, as btl_char_cam_cut.c builds them: x = asin(-dir.y), y = atan2(dir.x, dir.z)) */
    pos->x -= sinf(rot->y) * cosf(rot->x) * d * (k - 1.0f);
    pos->y -= -sinf(rot->x) * d * (k - 1.0f);
    pos->z -= cosf(rot->y) * cosf(rot->x) * d * (k - 1.0f);
    {   /* (BT3_TRACE_SPECFRAME, testing) once per change of view / watched object / factor */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        static s32 last[4] = {-1, -1, -1, -1};
        s32 key = objId * 2 + viewQuad;
        if (getenv("BT3_TRACE_SPECFRAME") != NULL && (last[v] != key || BtlChar_GetFrame() % 120 == 0)) {
            Vec4 n2;
            n2.x = pos->x - base.x;
            n2.y = pos->y - base.y;
            n2.z = pos->z - base.z;
            n2.w = 0.0f;
            last[v] = key;
            printf("bt3: specframe: view %d (%s) watches object %d framed for a %s: eye %d %d %d subject %d %d %d distance %d -> %d, fight frame %d%c", (int)v,
                   viewQuad ? "quadrant" : "half / full", (int)objId, camQuad ? "quadrant" : "half / full", (int)pos->x, (int)pos->y, (int)pos->z,
                   (int)base.x, (int)base.y, (int)base.z, (int)d,
                   (int)Vec3_Length(&n2), (int)BtlChar_GetFrame(), 10);
        }
    }
}
#endif
void BtlCam_UpdateView(s32 side) {
    BtlCamView *view = gBtlCam->cur;
#ifdef PORT
    extern int Bt3TagTeam_ViewFighter(int view); /* (a knocked-out fighter's view: the fighter it watches) */
    s32 objId = Bt3TagTeam_Enabled() ? Bt3TagTeam_GetRealObjId(Bt3TagTeam_ViewFighter(side)) : BattleSide_GetObjId(side);
    if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
        /* Tag Team (playtest 2026-11-09b, B): in a connected sequence (a throw, a rush, a clash) the cinematic's camera
           is a cut on ONE of the two fighters' cameras; the other's quadrant kept its follow camera. A view whose
           fighter is in a sequence and has no camera cut of its own shows its partner's while the partner has one. */
        s32 f = Bt3TagTeam_ViewFighter(side);
        s32 p = f >= 0 ? Bt3TagTeam_SeqPartner(f) : -1;
        /* (part 79, P1: any member of the sequence -- the partner first, then an assistant -- whose camera has the cut;
           with the pair alone this is the partner as before) */
        s32 mask = f >= 0 ? Bt3TagTeam_SeqMask(f) : 0, g;
        if (f >= 0 && Bt3TagTeam_AssistActive(f) && Bt3TagTeam_AssistFrame(f) <= 8) {
            /* (part 81, as the ISO's patch 170: while the assistant vanishes its quadrant stays on its OWN camera -- it
               sees itself disappear --, and cuts to the clash when it reappears beside its teammate) */
            mask = 0;
            p = -1;
        }
        if (p < 0 && mask != 0) {
            p = Bt3TagTeam_AssistOf(f); /* (an assistant: the fighter it assists) */
            /* (part 80, the supervisor's rule: an assistant's view shows another ASSISTANT's cut first -- the leading
               side's assistant's close-up of the struggle -- then the fighters' of the clash) */
            for (g = 0; g < 6 && !BtlCharApi_HasCamPriority(objId); g++) { /* (part 133: mask bits 4 / 5 in a 3 vs 3) */
                if (g != f && ((mask >> g) & 1) && Bt3TagTeam_AssistOf(g) >= 0 &&
                    BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(g))) {
                    p = g;
                    break;
                }
            }
        }
        if (p >= 0 && !BtlCharApi_HasCamPriority(objId) && !BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(p))) {
            for (g = 0; g < 6; g++) {
                if (g != f && g != p && ((mask >> g) & 1) && BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(g))) {
                    p = g;
                    break;
                }
            }
        }
        if (p >= 0 && !BtlCharApi_HasCamPriority(objId) && BtlCharApi_HasCamPriority(Bt3TagTeam_GetRealObjId(p))) {
            objId = Bt3TagTeam_GetRealObjId(p);
        }
    }
    if (side >= 0 && side < 4) { /* (part 128: a lent view's own fighter in a pre-cinematic: its camera, above) */
        sPortCamOwn &= ~(1 << side);
        if (BtlCam_PortOwnPrecine(side)) {
            sPortCamOwn |= 1 << side;
            objId = Bt3TagTeam_GetRealObjId(Bt3TagTeam_ViewOwner(side)); /* (part 145: its owner; side without the table) */
        }
    }
    if (side == 0) { /* (part 133: fighter 4 / 5's pre-cinematic on the spectator's view 0, above) */
        sPortCamOther = (sPortCamOwn & 1) ? -1 : BtlCam_PortFindOther();
        if (sPortCamOther >= 0) {
            objId = Bt3TagTeam_GetRealObjId(sPortCamOther);
        }
    }
#else
    s32 objId = BattleSide_GetObjId(side);
#endif

    if (Battle_IsSplitScreen()) {
        BtlCam_SetLayout(1, 0);
    }
    BtlCharApi_GetCamPose(objId, &view->pos, &view->rot);
#ifdef PORT
    BtlCam_PortSpectatorFraming(side, objId, &view->pos, &view->rot);
#endif
#ifdef PORT
    {   /* PC only: the script mods' on_camera (port/src/mods_game.c, docs/port/mods.md) may change this view's copy of
           the pose, which is only drawn: nothing of the fight reads it back. Mods are a 2-player-only feature
           (Port_ModsCamera/Zoom/Collide already no-op for side >= 2), so views 2/3 simply get no mod hook. */
        extern void Port_ModsCamera(s32 side, s32 objId, s32 pos, s32 rot); /* (addresses in game memory) */
        extern s32 Port_ModsCamZoom(s32 side);
        extern s32 Port_ModsCamCollide(s32 side);
        Port_ModsCamera(side, objId, (s32)(u32)&view->pos, (s32)(u32)&view->rot);
        sPortZoomView[view->index] = Port_ModsCamZoom(side); /* (the zoom, the stage: what they also asked) */
        if (Port_ModsCamCollide(side)) {
            BtlCam_PortCollide(view, objId);
        }
    }
#endif
    view->priority = BtlCharApi_HasCamPriority(objId);
    BtlCam_BuildView(view, 1);
}

/* Segment test from `to` towards `from` against the stage collision: where a camera may stand. */
s32 BtlCam_TraceStage(Vec4 *out, Vec4 *from, Vec4 *to, f32 *frac, s32 *hitObj) {
    Vec4 a;
    Vec4 b;
    struct {
        Vec4 a;
        Vec4 b;
        f32 radius;
    } seg;
    Vec4 hitPos;
    u8 unk[0x40];
    f32 t;
    s32 objA;
    s32 objB;
    s32 obj;
    s32 ret;
    f32 f;

    Vec4_Copy(out, from);
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        if (frac != NULL) {
            *frac = 1.0f;
        }
        return 0;
    }
    Vec4_Copy(&a, to);
    Vec4_Copy(&b, from);
    objA = BtlStage_FindZoneNear(-1, &a);
    objB = BtlStage_FindZoneNear(-1, &b);
    Vec4_Copy(&seg.a, &a);
    Vec4_Copy(&seg.b, &b);
    seg.radius = 2.0f;
    /* The three outcomes are written out separately; a shared `hit:` label allocates registers differently. */
    if (objA != objB) {
        obj = objA;
        if (StgCol_TraceSphere(obj, &seg, &hitPos, &t, unk) != 0) {
            Vec4_Copy(out, &hitPos);
            ret = 1;
            f = t;
        } else {
            obj = objB;
            if (StgCol_TraceSphere(obj, &seg, &hitPos, &t, unk) != 0) {
                Vec4_Copy(out, &hitPos);
                ret = 1;
                f = t;
            } else {
                ret = 0;
                f = 1.0f;
            }
        }
    } else {
        obj = objA;
        if (StgCol_TraceSphere(obj, &seg, &hitPos, &t, unk) != 0) {
            Vec4_Copy(out, &hitPos);
            ret = 1;
            f = t;
        } else {
            f = 1.0f;
            ret = 0;
        }
    }
    if (frac != NULL) {
        *frac = f;
    }
    if (hitObj != NULL) {
        *hitObj = obj;
    }
    return ret;
}

/* Which view to show full screen when neither camera asks for it. */
s32 BtlCam_GetDefaultView(void) {
    if (Battle_GetMode() == 8) {
        if (BattleSide_GetControl(0) != 0) {
            return BattleSide_GetControl(1) == 0 ? 1 : D_002FF280[0];
        }
        return 0;
    }
    if (BattleReplay_IsActive() != 0) {
        return BtlCharApi_GetMgrUnk134();
    }
    return 0;
}

/* Split-screen only: switches the selected view between its half/quadrant (1) and the full screen (0),
   rebuilding it. */
void BtlCam_SetLayout(s32 split, s32 apply) {
    if (Battle_IsSplitScreen()) {
        BtlCamView *view = gBtlCam->cur;

#ifdef PORT
        /* (match setup: a view that is the only one shown has the whole screen as its own layout) */
        if (split == 1 && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Bt3TagTeam_ViewIsFull(view->index & 3)) {
            split = 0;
        }
#endif
        if (split != view->split) {
            if (split == 1) {
#ifdef PORT
                /* Phase 1 sub-step 6: with Tag Team on, up to 4 views share the screen in quadrants
                   instead of halves -- same index order as BtlCam_InitViews' kQuad. */
                if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
                    static const s32 kQuad[4] = {VIEW_LAYOUT_TOP_LEFT, VIEW_LAYOUT_TOP_RIGHT, VIEW_LAYOUT_BOTTOM_LEFT,
                                                  VIEW_LAYOUT_BOTTOM_RIGHT};
                    s32 layout = Bt3TagTeam_ViewLayout(view->index & 3); /* (a side of one: its half) */
                    BtlCam_SetViewLayout(view, layout >= 0 ? layout : kQuad[view->index & 3]);
                } else
#endif
                BtlCam_SetViewLayout(view, view->index == 0 ? VIEW_LAYOUT_LEFT : VIEW_LAYOUT_RIGHT);
            } else {
                BtlCam_SetViewLayout(view, VIEW_LAYOUT_FULL);
            }
            BtlCam_BuildView(gBtlCam->cur, apply);
        }
    }
}

/* The view whose camera has the higher priority; on a tie the default view if the priority is > 0, else -1. */
s32 BtlCam_GetPriorityView(void) {
    s32 best = -1;
    s32 bestPri = -9999;
    s32 count = 0;
    s32 i;
#ifdef PORT
    s32 viewCount = Bt3TagTeam_Enabled() ? Bt3TagTeam_FighterCount() : 2;
#else
    s32 viewCount = 2;
#endif

    for (i = 0; i < viewCount; i++) {
        s32 pri = gBtlCam->views[i].priority;
#ifdef PORT
        /* (Tag Team in quadrants, playtest 2026-11-09b, A: a view whose fighter is in a connected sequence shows its
           cinematic in its own quadrant, BtlCam_UpdateView; it does not compete for the full screen. Two such views
           with a cut each used to tie, and a tie gave the full screen to the default view.) */
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen() &&
            Bt3TagTeam_SeqCamera(BtlCam_PortCamFighter(i))) {
            pri = 0;
        }
        /* (part 126c: the counter Z / vanish war's cut -- one frame of priority at its vanishing attack -- stays in its
           fighter's own view too; in a single view it flashed the extras' war over the player's screen) */
        {
            extern int Bt3TagTeam_WarCamera(int i);
            if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen() &&
                Bt3TagTeam_WarCamera(BtlCam_PortCamFighter(i))) {
                pri = 0;
            }
        }
        /* (playtest 2026-11-09c: a knocked-out fighter's view shows another fighter's camera, with that camera's
           priority: a pre-cinematic of the watched fighter then had two views with priority, a tie, and the full
           screen went to the default view 0 instead of the cinematic. A spectating view never competes.) */
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && !BtlCam_PortCamOwnView(i)) { /* (part 133: or fighter 4 / 5's pre-cinematic) */
            pri = 0;
        }
        /* (match setup: an absent fighter's view shares its leader's camera, priority included; it never competes. A
           hidden CPU's view still does: its pre-cinematic takes the whole screen as anyone's) */
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_Absent(Bt3TagTeam_ViewOwner(i))) { /* (part 145: the view's owner) */
            pri = 0;
        }
        /* (part 60: a transformation waiting in the change queue behind another fighter's change (part 59) does not take
           the full screen yet: its pre-cinematic shows, and stops everyone, when its turn comes. Before, its wind-up took
           the screen while the connected pair's cinematic went on unseen behind it.) */
        {
            extern s32 BtlChange_PortWaitsBehind(s32 who);
            if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && BtlChange_PortWaitsBehind(BtlCam_PortCamFighter(i))) {
                pri = 0;
            }
        }
#endif

        if (bestPri < pri) {
            bestPri = pri;
            best = i;
            count = 1;
        } else if (pri == bestPri) {
            count++;
        }
    }
    if (count >= 2) {
#ifdef PORT
        if (bestPri > 0 && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
            /* (playtest 2026-11-09h #5, a queue of pre-cinematics: two fighters' whole-screen cameras at once tied and the
               screen fell to the default view. The game's freeze already lets only one of them move (the first in
               fighter order, BtlChars_UpdateFreeze): the screen is that one's; the others wait frozen and get it in turn) */
            extern void *BtlChar_Get(s32 i);
            extern s32 BtlChar_IsFrozen(void *chr);
            s32 v;
            for (v = 0; v < viewCount; v++) {
                s32 f = BtlCam_PortCamFighter(v);
                if (gBtlCam->views[v].priority == bestPri && BtlCam_PortCamOwnView(v) && !BtlChar_IsFrozen(BtlChar_Get(f)) &&
                    !Bt3TagTeam_SeqCamera(f)) {
                    return v;
                }
            }
        }
#endif
        if (bestPri > 0) {
            return BtlCam_GetDefaultView();
        }
        return -1;
    }
    return best;
}

/* Makes one of the two battle views the selected and current one. */
void BtlCam_SelectView(s32 idx) {
    gBtlCam->cur = &gBtlCam->views[idx];
    gBtlCamView = &gBtlCam->cur->view;
}

#ifdef PORT
/* The index of the view BtlCam_SelectView chose last (the view being drawn): 0..3. (Drawing code only.) */
s32 BtlCam_PortCurView(void) {
    s32 v;

    if (gBtlCam == NULL || gBtlCam->cur == NULL) {
        return 0;
    }
    v = (s32)(gBtlCam->cur - gBtlCam->views);
    return v >= 0 && v < 4 ? v : 0;
}
#endif

/* Loads the selected view's matrices (and scissor) for drawing. */
void BtlCam_ApplyView(s32 scissor) {
    View_Apply(&gBtlCam->cur->view, scissor);
}

#ifdef PORT
/* (part 151, the Tag Team replay viewer: port/src/bt3_ttrec.c) Draws the frame as ONE full-screen view of fighter f, in place
   of the fight's split screen, as presentation only. The fight keeps its own views: they were all computed by this frame's
   update as in the recorded fight (the views, their layout, the full-screen arbitration that the AI reads: part 150 found
   that changing those changes the fight). Here, only for the drawing: view 0 is lent the picture of f -- f's own shown view
   as it is (its cinematic camera included), or else f's fighter camera --, laid out on the whole screen, the layout answers
   "view 0 alone, full" (bt3_tagteam.c Bt3TagTeam_PortViewerSet) while the frame is drawn, then view 0 is put back as it was
   and the view the split screen's drawing would have left selected is selected again. What the drawing draws from the
   generators is undone by the playback at the next tick's top (bt3_ttrec.c: rand / VU0 R set, the twister rebuilt). */
extern s32 Battle_DrawSplit(void);
s32 BtlCam_PortViewShowsDemo(s32 v);
static BtlCamView sPortViewerSaved;
void BtlCam_PortViewerDraw(s32 f) {
    extern int Bt3TagTeam_FighterView(int f), Bt3TagTeam_ViewShown(int v);
    extern void Bt3TagTeam_PortViewerSet(int f);
    BtlCamView *v0 = &gBtlCam->views[0];
    s32 last = 0, v, i, demo = 0;
    Mtx44 w2v, w2v2;
    Vec4 dpos;

    for (i = 0; i < 4; i++) {
        if (Bt3TagTeam_ViewShown(i)) {
            last = i;
        }
    }
    v = Bt3TagTeam_FighterView(f);
    if (v >= 0 && !Bt3TagTeam_ViewShown(v)) {
        v = -1;
    }
    sPortViewerSaved = *v0;
    if (v > 0) {
        *v0 = gBtlCam->views[v];
        v0->index = sPortViewerSaved.index;
    }
    if (v >= 0 && BtlCam_PortViewShowsDemo(v)) { /* (a cinematic's camera: its matrices, not the fighter's pose) */
        demo = 1;
        Mtx_Copy(&w2v, &v0->view.world2view);
        Mtx_Copy(&w2v2, &v0->view.world2view2);
        Vec4_Copy(&dpos, &v0->view.pos);
    }
    if (v < 0) {
        BtlCharApi_GetCamPose(Bt3TagTeam_GetRealObjId(f), &v0->pos, &v0->rot);
    }
    BtlCam_SetViewLayout(v0, VIEW_LAYOUT_FULL);
    BtlCam_BuildView(v0, 0);
    if (demo) {
        Mtx_Copy(&v0->view.world2view, &w2v);
        Mtx_Copy(&v0->view.world2view2, &w2v2);
        View_UpdateMatrices(&v0->view, &dpos);
    }
    Bt3TagTeam_PortViewerSet(f);
    {   /* (part 152) the objects seen from the lent camera: view 0's object list built again for it, put back after */
        extern void BtlObj_PortViewerVis(s32 begin);
        BtlCam_SelectView(0);
        BtlCam_ApplyView(0);
        BtlObj_PortViewerVis(1);
        Battle_DrawSplit();
        BtlObj_PortViewerVis(0);
    }
    Bt3TagTeam_PortViewerSet(-1);
    *v0 = sPortViewerSaved;
    BtlCam_SelectView(last);
}

/* (part 219, the training menu's part B0, TRAINING_DEMO_BOX_RECON.md section 5: a scenario in WATCH drawn small in a box,
   port/src/bt3_trainer.c Bt3Trainer_Box) Draws the frame into the box x, y, w, h of the 512 x 448 picture, as presentation
   only, the way the replay viewer lends view 0 above: the view the frame is drawn with (view 0 for a split-screen frame,
   the current view of a one-view frame: a pre-cinematic's, a demo camera's) gets, for the drawing only, its picture
   scaled down about the screen's centre and moved to the box's centre (its view-to-screen matrix times a 2D scale +
   move, so a camera mod's zoom in it stays), its screen distance scaled the same (the effects size their sprites by
   it) and the box as its scissor; the HUD is left out (hud_0.c BtlGame_Draw); then the view is put back exactly as it
   was and the rest of the picture is covered by 4 black rectangles (the provisional page). The scale fills the box:
   the larger of w / 512 and h / 448 (a box of another shape than the picture's cuts the picture's edges). The fight
   reads none of it: the view is the same before and after, nothing here is game state. */
#include "sys/dma.h"
extern s32 Battle_Draw(void);
extern void Gfx_AddDefaultEnv(void);
extern void Bt3Trainer_BoxSetDrawing(int on);
void BtlCam_PortBoxFill(s32 x0, s32 y0, s32 x1, s32 y1) { /* (x1 / y1 not included; one sprite, opaque black) */
    u64 *p;

    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    p = Dma_BeginDirect();
    p[0] = GIF_TAG(7, 1, 1);
    p[1] = GIF_REG_AD;
    p += 2;
    p[0] = 0x44;
    p[1] = GS_ALPHA_1;
    p += 2;
    p[0] = 0x30000; /* (depth test always passes, as Dma_AddFillRect) */
    p[1] = GS_TEST_1;
    p += 2;
    p[0] = 0;
    p[1] = GS_FBA_1;
    p += 2;
    p[0] = 0x46;
    p[1] = GS_PRIM;
    p += 2;
    p[0] = 0x80000000ULL | (0x3F800000ULL << 32);
    p[1] = GS_RGBAQ;
    p += 2;
    p[0] = GS_SET_XYZ((1792 + x0) << 4, (1824 + y0) << 4, 0);
    p[1] = GS_REG_XYZ2;
    p += 2;
    p[0] = GS_SET_XYZ((1792 + x1) << 4, (1824 + y1) << 4, 0);
    p[1] = GS_REG_XYZ2;
    p += 2;
    Dma_EndDirect(p);
}

void BtlCam_PortBoxDraw(s32 split, s32 bx, s32 by, s32 bw, s32 bh) {
    View *vw = split ? &gBtlCam->views[0].view : gBtlCamView;
    View saved;
    f32 s = (f32)bw / 512.0f > (f32)bh / 448.0f ? (f32)bw / 512.0f : (f32)bh / 448.0f;
    f32 tx = 2048.0f * (1.0f - s) + ((f32)bx + (f32)bw * 0.5f - 256.0f);
    f32 ty = 2048.0f * (1.0f - s) + ((f32)by + (f32)bh * 0.5f - 224.0f);
    s32 i;

    if (vw == NULL) {
        if (split) {
            Battle_DrawSplit();
        } else {
            Battle_Draw();
        }
        return;
    }
    saved = *vw;
    for (i = 0; i < 4; i++) { /* (rows: x' = s x + tx w, y' = s y + ty w; the matrices are row-vector ones, w in column 3) */
        Mtx44 *m = &vw->view2screen;
        m->m[i][0] = m->m[i][0] * s + m->m[i][3] * tx;
        m->m[i][1] = m->m[i][1] * s + m->m[i][3] * ty;
    }
    vw->screenDist *= s;
    vw->centerX = vw->centerX * s + tx; /* (a centred view: 1792 + the box's centre column) */
    vw->centerY = vw->centerY * s + ty; /* (1824 + its centre row) */
    vw->scissorX0 = bx;
    vw->scissorX1 = bx + bw - 1;
    vw->scissorY0 = by;
    vw->scissorY1 = by + bh - 1;
    Vu0Screen_SetMulMtx(&vw->view2screen, &vw->world2view2);
    Vu0Screen_StoreMtx(&vw->world2screen);
    View_Apply(vw, 1);
    Bt3Trainer_BoxSetDrawing(1);
    if (split) {
        Battle_DrawSplit();
    } else {
        Battle_Draw();
    }
    Bt3Trainer_BoxSetDrawing(0);
    *vw = saved;
    Gfx_AddDefaultEnv();
    /* (part 220: the rest of the picture is the technique's page, src/battle/port_trainpage.c PortTrainPage_Frame;
       BtlCam_PortBoxFill is what part 219 covered it with, black, and what the page falls back to) */
}
#endif

#ifdef PORT
extern int Port_NetView(void); /* port/src/gs/net.c: the local player's view (0 or 1), or -1 */
#endif
#ifdef PORT
/* Tag Team (playtest 2026-11-09): a sequence's cinematic in a quadrant came out zoomed in. The demo camera's pose is
   made for the full screen; a quadrant is half the screen's width and height with the same screen distance (433), so
   it showed the middle quarter of the full-screen picture. While a quadrant shows a cinematic its screen distance is
   halved: the full screen's field of view, the same framing as the cinematic full screen. Bit v of sPortDemoWide:
   quadrant view v has it (game state: the view's projection is). */
static s32 sPortDemoWide;
/* (part 67: bit v: view v shows a cinematic's camera this frame, BtlScene_IsCharInView; presentation) */
static s32 sPortDemoShown;
s32 BtlCam_PortViewShowsDemo(s32 v) {
    return v >= 0 && v < 4 && (sPortDemoShown & (1 << v)) != 0;
}
/* (part 87) 1 when fighter w is the second victim (the losing side's clash assistant, bt3_tagteam.c) of the connection
   cinematic of pair a / b: its quadrant shows the cinematic as the victim's does. */
static s32 BtlCam_PortSecondVictim(s32 w, s32 a, s32 b) {
    extern int Bt3TagTeam_AssistCine(int f), Bt3TagTeam_AssistOf(int f);
    return w >= 0 && w < 6 && Bt3TagTeam_AssistCine(w) == 2 && (Bt3TagTeam_AssistOf(w) == a || Bt3TagTeam_AssistOf(w) == b); /* (part 135: 4 / 5 too) */
}
#define BTLCAM_QUAD_SCREEN_DIST 433.0f
static void BtlCam_PortDemoFov(View *view, s32 v, s32 on) {
    f32 want;

    if (on) {
        sPortDemoShown |= 1 << v;
    }
    /* (match setup: a full-screen view shows the cinematic as the full screen does. Part 67 D: a full-height half too:
       widened, the cinematic's screen-space filters, made for the full screen's field of view, covered only the middle
       of the half's height; at the console's own distance they cover the half, the picture its middle width, as the
       console's split screen) */
    if (on && (Bt3TagTeam_ViewIsFull(v) || Bt3TagTeam_ViewIsHalf(v))) {
        on = 0;
    }
    want = on ? BTLCAM_QUAD_SCREEN_DIST * 0.5f : BTLCAM_QUAD_SCREEN_DIST;

    if (view->screenDist != want) {
        view->screenDist = want;
        View_BuildProjection(view);
    }
    if (on) {
        sPortDemoWide |= 1 << v;
    } else {
        sPortDemoWide &= ~(1 << v);
    }
}
#endif
/* Decides whether one full-screen view replaces the per-player views this frame; returns 1 if so. */
s32 BtlCam_UpdateOverride(void) {
    s32 ret = 0;
    s32 idx;
#ifdef PORT
    s32 portPrio = -1; /* (the full-screen view chosen below, if any) */
#endif

    if (!Battle_IsSplitScreen() || BattleReplay_IsActive() != 0) {
        idx = BtlCam_GetPriorityView();
        if (idx < 0) {
            idx = BtlCam_GetDefaultView();
        }
        BtlCam_SelectView(idx);
        ret = 1;
        BtlCam_ApplyView(1);
        BtlCam_SetLayout(0, 1);
    } else {
        idx = BtlCam_GetPriorityView();
#ifdef PORT
        /* Online play: both machines run the two-player game with its two cameras, and each shows only its own
           player's view, full screen. That is this function's own case of "one view has priority", with the
           local player's view taking the place when the game itself gives none priority. */
        if (idx < 0) {
            idx = Port_NetView();
        }
#endif
#ifdef PORT
        /* Phase 1, sub-step 6b (owner's rule): a connected sequence's cinematic (a rush or throw that connected) is
           shown only in its two fighters' quadrants: each view already follows its own fighter's camera, so the
           quadrants stay; a pre-cinematic (no connection yet) takes the full screen, as the original. */
        /* (part 140: view 0 lent to fighter 4 / 5's pre-cinematic is that fighter's camera: ITS sequence counts, not view 0's
           fighter's -- a pre-cinematic of 4 while the human fighter 0 was being grabbed stayed out of the screen) */
        if (idx >= 0 && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 &&
            Bt3TagTeam_SeqPartner(idx == 0 && sPortCamOther >= 0 ? sPortCamOther : Bt3TagTeam_ViewOwner(idx)) >= 0) { /* (part 145) */
            idx = -1;
        }
#endif
        if (idx >= 0) {
            BtlCam_SelectView(idx);
            ret = 1;
            BtlCam_SetLayout(0, 1);
#ifdef PORT
            portPrio = idx;
            /* (part 67 A: SetLayout applies the view only when its layout changes. A view that already has the whole
               screen (match setup: the only view shown, 1h / com) was not applied again: the scissor and matrices of the
               last view updated (view 3, the bottom-right quadrant) were left in place, and the pre-cinematic's picture
               was drawn into that quadrant only, over its dark backdrop. The chosen view is applied always.) */
            if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
                BtlCam_ApplyView(1);
            }
#endif
        }
    }
#ifdef PORT
    sPortDemoShown = 0;
    if (sPortDemoWide != 0) { /* (back to the quadrant's own field of view; a cinematic still on sets it again below) */
        for (idx = 0; idx < 4; idx++) {
            if (sPortDemoWide & (1 << idx)) {
                BtlCam_PortDemoFov(&gBtlCam->views[idx].view, idx, 0);
            }
        }
    }
    /* Tag Team, N3 (b): the second demo camera (a second connected sequence's cinematic, btl_demo_cam.c) is stepped
       here and shown in its own pair's quadrants, the same way as the game's camera below; it ends when its fighter
       is no longer in a sequence (no quadrant would show it). Without a second cinematic nothing is done. */
    if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen()) {
        extern void *DemoCam_PortEnter(s32 objId, s32 start);
        extern void DemoCam_PortLeave(void *saved);
        void *saved = DemoCam_PortEnter(-1, 0);
        if (saved != NULL) {
            if (DemoCam_IsActive() != 0 && !gDemoCam->fixed) {
                extern void *BtlObj_Get(s32 id);
                extern int Bt3TagTeam_ViewFighter(int view);
                void *owner = gDemoCam->obj != NULL ? gDemoCam->obj : gDemoCam->chr;
                s32 f, a = -1, v;
                extern s32 BtlChar_GetCount(void);

                for (f = 0; f < BtlChar_GetCount() && f < 6 && owner != NULL; f++) { /* (part 133: fighters 4 / 5's sequences too) */
                    if (BtlObj_Get(Bt3TagTeam_GetRealObjId(f)) == owner && Bt3TagTeam_SeqPartner(f) >= 0) {
                        a = f;
                        break;
                    }
                }
                if (a >= 0) {
                    s32 b2 = Bt3TagTeam_SeqPartner(a);
                    DemoCam_Update();
                    for (v = 0; v < 4; v++) {
                        s32 w = BtlCam_PortDemoViewFighter(v); /* (part 146: the camera the view shows this frame) */
                        if (w == a || w == b2 || BtlCam_PortSecondVictim(w, a, b2)) { /* (part 87) */
                            View *dst = &gBtlCam->views[v].view;
                            BtlCam_PortDemoFov(dst, v, 1);
                            Mtx_Copy(&dst->world2view, &gDemoCam->view.world2view2);
                            Mtx_Copy(&dst->world2view2, &gDemoCam->view.world2view2);
                            View_UpdateMatrices(dst, &gDemoCam->view.pos);
                        }
                    }
                    if (ret) { /* (the full-screen view chosen above is the one drawn: loaded again) */
                        BtlCam_ApplyView(1);
                    }
                } else {
                    DemoCam_Stop();
                    DemoCam_IsActive(); /* (carries the stop out) */
                }
            }
            DemoCam_PortLeave(saved);
        }
    }
#endif
    if (DemoCam_IsActive() != 0) {
#ifdef PORT
        /* Phase 1, sub-step 6b (owner's rule): a demo camera that belongs to a fighter in a connected sequence (the
           cinematic of a rush or throw that connected) is shown only in the quadrants of the sequence's two
           fighters (their views, or a knocked-out fighter's view watching one of them): those views take its pose,
           with their own quadrant projection, and the other quadrants stay live. A demo camera of no sequence (a
           pre-cinematic) keeps the full screen, as the original. */
        /* (playtest 2026-11-09 after part 41, N1: with a connected sequence's demo camera playing and ANOTHER fighter's
           pre-cinematic taking the full screen, the sequence's camera was applied to the full screen (pointing at the
           sky): the pre-cinematic's view keeps it, the sequence's camera still steps for its quadrants) */
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen() && (ret == 0 || portPrio >= 0)) {
            extern void *BtlObj_Get(s32 id);
            extern int Bt3TagTeam_ViewFighter(int view);
            void *owner = gDemoCam->obj != NULL ? gDemoCam->obj : gDemoCam->chr;
            s32 f, a = -1, v;
            extern s32 BtlChar_GetCount(void);

            for (f = 0; f < BtlChar_GetCount() && f < 6 && owner != NULL; f++) { /* (part 133: fighters 4 / 5's sequences too) */
                if (BtlObj_Get(Bt3TagTeam_GetRealObjId(f)) == owner && Bt3TagTeam_SeqPartner(f) >= 0) {
                    a = f;
                    break;
                }
            }
            if (a >= 0) {
                s32 b2 = Bt3TagTeam_SeqPartner(a);
                DemoCam_Update(); /* (the pose of this frame, in gDemoCam->view) */
                for (v = 0; v < 4; v++) {
                    s32 w = BtlCam_PortDemoViewFighter(v); /* (part 146: see BtlCam_PortDemoViewFighter) */
                    if (w == a || w == b2 || BtlCam_PortSecondVictim(w, a, b2)) { /* (part 87) */
                        View *dst = &gBtlCam->views[v].view;
                        BtlCam_PortDemoFov(dst, v, 1);
                        Mtx_Copy(&dst->world2view, &gDemoCam->view.world2view2);
                        Mtx_Copy(&dst->world2view2, &gDemoCam->view.world2view2);
                        View_UpdateMatrices(dst, &gDemoCam->view.pos);
                    }
                }
                {   /* (part 146, BT3_TRACE_DEMO, testing) the game's demo camera shown in its pair's views: each frame */
                    extern char *getenv(const char *);
                    extern int printf(const char *, ...);
                    extern s32 BtlChar_GetFrame(void);
                    extern f32 DemoCam_GetTime(void);
                    static s32 on = -1;
                    if (on < 0) {
                        on = getenv("BT3_TRACE_DEMO") != NULL;
                    }
                    if (on) {
                        printf("bt3: demo: fight frame %d pair %d / %d t %d shown %d full %d%c", (int)BtlChar_GetFrame(),
                               (int)a, (int)b2, (int)(DemoCam_GetTime() * 1000.0f), (int)sPortDemoShown, (int)portPrio, 10);
                    }
                }
                if (portPrio >= 0) {
                    BtlCam_SelectView(portPrio);
                    BtlCam_ApplyView(1);
                    return 1;
                }
                return 0;
            }
        }
#endif
        DemoCam_Update();
        ret = 1;
#ifdef PORT
        {   /* (part 146, BT3_TRACE_DEMO, testing) the demo camera of no sequence: the whole screen */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern s32 BtlChar_GetFrame(void);
            extern f32 DemoCam_GetTime(void);
            if (getenv("BT3_TRACE_DEMO") != NULL && Bt3TagTeam_Enabled()) {
                printf("bt3: demo: fight frame %d full screen t %d%c", (int)BtlChar_GetFrame(), (int)(DemoCam_GetTime() * 1000.0f), 10);
            }
        }
#endif
    }
#ifdef PORT
    {   /* BT3_TRACE_V0 (testing, part 126b): one line when view 0's eye jumps more than 300 units in a frame, or when the
           view drawn full screen is not view 0: what a single-view player sees changing. Reading only. */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        static s32 on = -1;
        static f32 lx, ly, lz;
        if (on < 0) {
            on = getenv("BT3_TRACE_V0") != NULL;
        }
        if (on && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
            View *v0 = &gBtlCam->views[0].view;
            f32 dx = v0->pos.x - lx, dy = v0->pos.y - ly, dz = v0->pos.z - lz;
            if (dx * dx + dy * dy + dz * dz > 300.0f * 300.0f || (ret && BtlCam_PortCurView() != 0)) {
                printf("bt3: v0: fight frame %d eye %.0f %.0f %.0f (moved %.0f) full %d drawn %d demo %d prio %d%c", (int)BtlChar_GetFrame(),
                       v0->pos.x, v0->pos.y, v0->pos.z, __builtin_sqrtf(dx * dx + dy * dy + dz * dz), (int)ret,
                       (int)BtlCam_PortCurView(), (int)DemoCam_IsActive(), (int)portPrio, 10);
            }
            lx = v0->pos.x;
            ly = v0->pos.y;
            lz = v0->pos.z;
        }
    }
    if (ret && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen()) {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern void *BtlObj_Get(s32 id);
        static s32 said;
        if (getenv("BT3_TRACE_CAM") != NULL) { /* (testing: why the full screen) */
            void *owner = DemoCam_IsActive() ? (gDemoCam->obj != NULL ? gDemoCam->obj : gDemoCam->chr) : NULL;
            s32 f, of = -1;
            for (f = 0; f < 4; f++) {
                if (owner != NULL && BtlObj_Get(Bt3TagTeam_GetRealObjId(f)) == owner) {
                    of = f;
                }
            }
            extern s32 BtlChar_GetFrame(void);
            printf("bt3: cam: f%d full screen (demo %d owner fighter %d, priority view %d; seq %d %d %d %d, prio %d %d %d %d)%c",
                   (int)BtlChar_GetFrame(), (int)DemoCam_IsActive(), (int)of, (int)BtlCam_GetPriorityView(), Bt3TagTeam_SeqPartner(0),
                   Bt3TagTeam_SeqPartner(1), Bt3TagTeam_SeqPartner(2), Bt3TagTeam_SeqPartner(3),
                   (int)gBtlCam->views[0].priority, (int)gBtlCam->views[1].priority, (int)gBtlCam->views[2].priority,
                   (int)gBtlCam->views[3].priority, 10);
        }
        (void)said;
    }
    {   /* (part modos14, BT3_TRACE_CAM1V1, testing) a fight without Tag Team: one line when the camera choice changes -- the
           two views' priorities, the priority view, the view drawn, one view on the screen, the demo camera. Reading only. */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        static s32 on = -1, last = -1;
        s32 key;
        if (on < 0) {
            on = getenv("BT3_TRACE_CAM1V1") != NULL;
        }
        if (on && !Bt3TagTeam_Enabled() && gBtlCam != NULL) {
            key = (gBtlCam->views[0].priority & 0xFF) | (gBtlCam->views[1].priority & 0xFF) << 8 | (BtlCam_PortCurView() & 7) << 16 |
                  (ret & 1) << 19 | (DemoCam_IsActive() != 0) << 20 | (Battle_IsSplitScreen() & 1) << 21;
            if (key != last) {
                last = key;
                printf("bt3: cam1v1: fight frame %d prio %d %d priority view %d drawn %d full %d demo %d split %d%c", (int)BtlChar_GetFrame(),
                       (int)gBtlCam->views[0].priority, (int)gBtlCam->views[1].priority, (int)BtlCam_GetPriorityView(),
                       (int)BtlCam_PortCurView(), (int)ret, (int)(DemoCam_IsActive() != 0), (int)Battle_IsSplitScreen(), 10);
            }
        }
    }
#endif
    return ret;
}

#ifdef PORT
/* BT3_TRACE_PRECINE (testing, part 72): after the camera choice of a frame (Battle_Update), one line whenever what decides
   the full screen changes: per fighter its camera priority, whether it is frozen, its sequence partner and whether its
   change waits behind another; per view its priority; the priority view, the view drawn, whether one view has the
   screen, the demo camera and its owner. Reading only. */
/* BT3_TRACE_OWNCAM=<n> (testing, part 221): every n fight frames, the camera of this player's own view: the view (the
   own fighter's in a session of 4 copies, else view 0), its eye and angles, the fighter it shows, the eye's distance to
   that fighter's base and height above it (hundredths), its screen distance and split flag, whether one view has the
   screen and whether the view shows a cinematic's camera. Reading only. */
static void BtlCam_PortTraceOwnCam(s32 singleView) {
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    extern int fflush(void *f);
    extern s32 BtlChar_GetFrame(void);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern f32 Vec3_Length(Vec4 *v);
    extern int Port_NetOwnFighter(void), Bt3TagTeam_FighterView(int f), Bt3TagTeam_ViewFighter(int view);
    extern int atoi(const char *s);
    static s32 every = -1, fight = -1;
    s32 v, w;
    BtlCamView *cv;
    Vec4 base, rel;

    if (every < 0) {
        every = getenv("BT3_TRACE_OWNCAM") != NULL ? atoi(getenv("BT3_TRACE_OWNCAM")) : 0;
        fight = getenv("BT3_TRACE_FIGHT4") != NULL;
    }
    if (fight && gBtlCam != NULL && Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
        /* (BT3_TRACE_FIGHT4=1, testing: each fight frame the four fighters' health, position bits and action, the
           values that must be the same on every copy of a session whatever each copy draws) */
        extern s32 BtlCharApi_GetHp(s32 objId);
        extern void BtlCharApi_GetPos(s32 objId, Vec4 *out);
        extern void *BtlChar_Get(s32 i);
        extern s32 BtlAct_GetCurrent(void *chr);
        extern u32 gPortMtDraws; /* (sys/rand.c: the twister's draws) */
        extern unsigned long long gPortRandNext; /* (port/src/plat_sys.c: the C library's generator) */
        extern u32 gPortVu0R; /* (VU0 R) */
        static s32 lastFrame = -1;
        s32 f;
        if (BtlChar_GetFrame() != lastFrame) {
            lastFrame = BtlChar_GetFrame();
            printf("bt3: fight4: frame %d mt %u rand %08x vu0 %08x", (int)lastFrame, (unsigned)gPortMtDraws, (unsigned)gPortRandNext, (unsigned)gPortVu0R);
            for (f = 0; f < 4; f++) {
                s32 o = Bt3TagTeam_GetRealObjId(f);
                Vec4 q;
                u32 b[3];
                BtlCharApi_GetPos(o, &q);
                memcpy(b, &q, 12);
                printf(" | %d %08x %08x %08x %x", (int)BtlCharApi_GetHp(o), b[0], b[1], b[2], (int)BtlAct_GetCurrent(BtlChar_Get(f)));
            }
            printf("%c", 10);
        }
    }
    if (every <= 0 || gBtlCam == NULL || BtlChar_GetFrame() % every != 0) {
        return;
    }
    v = Port_NetOwnFighter() >= 0 ? Bt3TagTeam_FighterView(Port_NetOwnFighter()) : 0;
    if (v < 0 || v > 3) {
        v = 0;
    }
    cv = &gBtlCam->views[v];
    w = Bt3TagTeam_Enabled() ? Bt3TagTeam_ViewFighter(v) : v;
    BtlCharApi_GetBasePos(Bt3TagTeam_Enabled() ? Bt3TagTeam_GetRealObjId(w) : w, &base);
    rel.x = cv->pos.x - base.x;
    rel.y = cv->pos.y - base.y;
    rel.z = cv->pos.z - base.z;
    rel.w = 0.0f;
    printf("bt3: owncam: fight frame %d view %d fighter %d single %d demo %d eye %d %d %d rot %d %d subject %d %d %d dist %d dy %d screen %d split %d%c",
           (int)BtlChar_GetFrame(), (int)v, (int)w, (int)singleView, (int)BtlCam_PortViewShowsDemo(v), (int)(cv->pos.x * 100.0f),
           (int)(cv->pos.y * 100.0f), (int)(cv->pos.z * 100.0f), (int)(cv->rot.x * 1000.0f), (int)(cv->rot.y * 1000.0f),
           (int)(base.x * 100.0f), (int)(base.y * 100.0f), (int)(base.z * 100.0f), (int)(Vec3_Length(&rel) * 100.0f),
           (int)(rel.y * 100.0f), (int)(cv->view.screenDist * 100.0f), (int)cv->split, 10);
    fflush((void *)0);
}
void BtlCam_PortTracePrecine(s32 singleView) {
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    extern int fflush(void *f);
    extern s32 BtlChar_GetFrame(void);
    extern void *BtlObj_Get(s32 id);
    extern s32 BtlCharApi_IsFrozen(s32 objId);
    extern s32 BtlCharApi_IsInRushSequence(s32 objId);
    extern s32 BtlChange_PortWaitsBehind(s32 who);
    extern int Bt3TagTeam_ViewShown(int v);
    extern unsigned gGsFrame;
    extern int sprintf(char *s, const char *fmt, ...);
    extern int strcmp(const char *a, const char *b);
    extern char *strcpy(char *d, const char *s);
    static s32 on = -1, said;
    static char last[768];
    char cur[768]; /* (a line is about 330 characters; part 140: about 480 with six fighters) */
    s32 f, n = 0, of = -1;
    void *owner;

    BtlCam_PortTraceOwnCam(singleView); /* (part 221, BT3_TRACE_OWNCAM) */
    if (on < 0) {
        on = getenv("BT3_TRACE_PRECINE") != NULL;
    }
    if (!on || said > 20000 || gBtlCam == NULL || !Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4) {
        return;
    }
    owner = DemoCam_IsActive() ? (gDemoCam->obj != NULL ? gDemoCam->obj : gDemoCam->chr) : NULL;
    {
        extern s32 BtlChar_GetCount(void);
        s32 nf = BtlChar_GetCount() > 4 && BtlChar_GetCount() <= 6 ? BtlChar_GetCount() : 4; /* (part 140: 4 / 5 too) */
    for (f = 0; f < nf; f++) {
        if (owner != NULL && BtlObj_Get(Bt3TagTeam_GetRealObjId(f)) == owner) {
            of = f;
        }
    }
    if (nf > 4) {
        n += sprintf(cur + n, "lent %d ", (int)sPortCamOther);
    }
    for (f = 0; f < nf; f++) {
        s32 o = Bt3TagTeam_GetRealObjId(f);
        n += sprintf(cur + n, "f%d[pri %d frz %d rush %d seq %d seqcam %d wait %d] ", (int)f, (int)BtlCharApi_HasCamPriority(o),
                     (int)BtlCharApi_IsFrozen(o), (int)BtlCharApi_IsInRushSequence(o), Bt3TagTeam_SeqPartner(f),
                     Bt3TagTeam_SeqCamera(f), (int)BtlChange_PortWaitsBehind(f));
    }
    }
    n += sprintf(cur + n, "views pri %d %d %d %d shown %d%d%d%d | prioView %d drawn %d single %d demo %d owner %d",
                 (int)gBtlCam->views[0].priority, (int)gBtlCam->views[1].priority, (int)gBtlCam->views[2].priority,
                 (int)gBtlCam->views[3].priority, Bt3TagTeam_ViewShown(0), Bt3TagTeam_ViewShown(1), Bt3TagTeam_ViewShown(2),
                 Bt3TagTeam_ViewShown(3), (int)BtlCam_GetPriorityView(), (int)BtlCam_PortCurView(), (int)singleView,
                 (int)DemoCam_IsActive(), (int)of);
    if (strcmp(cur, last) != 0) {
        strcpy(last, cur);
        said++;
        printf("bt3: precine: frame %d picture %u %s%c", (int)BtlChar_GetFrame(), gGsFrame, cur, 10);
        fflush((void *)0);
    }
}
#endif

/* Clears the debug camera's own view and gives it the full-screen layout. */
void DbgCam_Init(void) {
    memset(&gDbgCamView, 0, sizeof(View));
    View_InitLayout(&gDbgCamView, VIEW_LAYOUT_FULL);
}

/* Free-fly camera: the pad's sticks pan (L1 held) or turn and dolly the pose, then the view is built and applied. */
void DbgCam_Update(View *view, Vec4 *pos, Vec4 *rot, s32 pad, f32 speed) {
    Mtx44 axes;
    Vec4 move;
    Vec4 tmp;
    Pad *p = &gPad[pad];
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    s32 pan;

    if (view == NULL) {
        view = &gDbgCamView;
    }
    pan = 0;
    if (p->gameHeld & PADG_L1) {
        pan = 1;
    }
    if (p->gameLeft[0] > 0.1f || p->gameLeft[0] < -0.1f) {
        x = p->gameLeft[0] * 0.5f + x;
    }
    if (p->gameLeft[1] > 0.1f || p->gameLeft[1] < -0.1f) {
        y += p->gameLeft[1] * 0.5f;
    }
    if (p->gameRight[1] > 0.1f || p->gameRight[1] < -0.1f) {
        z += p->gameRight[1] * 0.5f;
    }
    if (gDbgCamLocked != 0) {
        x = 0.0f;
        pan = 0;
        y = 0.0f;
        z = 0.0f;
    }
    memset(&move, 0, sizeof(Vec4));
    memset(&tmp, 0, sizeof(Vec4));
    Mtx_InverseRT(&axes, &view->world2view2);
    if (pan) {
        Vec4_Scale(&tmp, (Vec4 *)axes.m[0], x * speed);
        Vec4_Add(&move, &move, &tmp);
        Vec4_Scale(&tmp, (Vec4 *)axes.m[1], y * speed);
        Vec4_Add(&move, &move, &tmp);
    }
    Vec4_Scale(&tmp, (Vec4 *)axes.m[2], -z * speed);
    Vec4_Add(&move, &move, &tmp);
    Vec4_Add(pos, pos, &move);
    if (!pan) {
        rot->x -= y * 0.04f;
        rot->y += x * 0.04f;
        if (rot->x < -1.57f) {
            rot->x = -1.57f;
        }
        if (rot->x > 1.57f) {
            rot->x = 1.57f;
        }
        if (rot->y < -3.14159265f) {
            rot->y += 6.2831853f;
        }
        if (rot->y > 3.14159265f) {
            rot->y -= 6.2831853f;
        }
    }
    View_SetTransform(&view->world2view, &view->world2view2, pos, rot);
    View_UpdateMatrices(view, pos);
    View_Apply(view, 1);
}

/* Non-zero makes DbgCam_Update ignore the pad. */
void DbgCam_SetLocked(s32 locked) {
    gDbgCamLocked = locked;
}

/* Registers a shake request in the first slot it dominates, unless a slot already dominates it. */
void CamShake_Add(CamShake *shake, f32 strength, f32 time) {
    s32 i;

    for (i = 0; i < 4; i++) {
        if (shake->time[i] <= time && shake->strength[i] <= strength) {
            shake->time[i] = time;
            shake->strength[i] = strength;
            return;
        }
        if (time <= shake->time[i] && strength <= shake->strength[i]) {
            break;
        }
    }
}

/* Counts every shake slot down by one frame (1/30 s) and clears the expired ones. */
void CamShake_Tick(CamShake *shake) {
    s32 i;

    for (i = 0; i < 4; i++) {
        shake->time[i] -= 0.033333333f;
        if (shake->time[i] < 0.0f) {
            shake->time[i] = 0.0f;
            shake->strength[i] = 0.0f;
        }
    }
}

/* Produces this frame's random position and rotation offsets from the strongest shake slot. */
void CamShake_Calc(CamShake *shake, Vec4 *posOfs, Vec4 *rotOfs) {
    f32 strength = 0.0f;
    f32 time = 0.0f;
    f32 amp;
    s32 i;

    for (i = 0; i < 4; i++) {
        if (strength < shake->strength[i]) {
            time = shake->time[i];
            strength = shake->strength[i];
        }
    }
    Vec4_SetZeroW1(posOfs);
    Vec4_SetZero(rotOfs);
    if (strength > 0.0f) {
        amp = time * 0.05f * strength;
        if (amp > 0.1f) {
            amp = 0.1f;
        }
        rotOfs->x = ((rand() & 0xFF) - 0x7F) * 0.0078125f * amp;
        rotOfs->y = ((rand() & 0xFF) - 0x7F) * 0.0078125f * amp;
        posOfs->x = ((rand() & 0xFF) - 0x7F) * 0.5f * amp;
        posOfs->y = ((rand() & 0xFF) - 0x7F) * 0.5f * amp;
        posOfs->z = ((rand() & 0xFF) - 0x7F) * 0.5f * amp;
    }
}

/* Time left of the strongest shake slot (0 when none is active). */
f32 CamShake_GetTime(CamShake *shake) {
    f32 time = 0.0f;
    f32 strength = 0.0f;
    s32 i;

    for (i = 0; i < 4; i++) {
        if (strength < shake->strength[i]) {
            time = shake->time[i];
            strength = shake->strength[i];
        }
    }
    return time;
}

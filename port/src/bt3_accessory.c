/*
 * Cosmetic accessories, part F1 (part 229): the minimal prototype of ACCESSORIES_BONES_RECON.md section 7.
 *
 * TESTING ONLY, behind BT3_TEST_ACC (unset or 0: this file does nothing at all and the game runs byte for byte as
 * before). With BT3_TEST_ACC=1 every character model drawn by BtlObjDraw_DrawModel (src/sys/gfxm_d_c.c: the fight,
 * its cinematics and split views, Character Reference, the View 2 viewer) gets one rigid "piece" above its head: the
 * mesh of its OWN right hand (node 0x15; its textures and shading ramp were just uploaded by the owner: no new
 * texture, no file read), drawn at the head node 0x2F's world matrix x scale 0.6, moved up 4.09 units in the head's
 * own axes (Goku's row of the appendix A: hair top -19.34 - head joint -16.25 = 3.09, + 1). One fixed position and size
 * for everybody (the user's rule: fixed for all; no per-character table yet, that is part F3).
 * BT3_TEST_ACC=2: the same, plus a log line each time an object starts / stops getting the piece or changes character
 * (what the hook sees at a transformation, a fusion, a companion object), and every 1800 blanks the measured cost.
 *
 * Draw only. The packet is queued by Port_AccQueuePiece (gfxm_d_c.c) into the frame's DMA list like the owner's own
 * parts; this file only reads (object type / character, the fighters' fusion flag) and keeps its own variables out of
 * the game's state (PORT_HOST; pc_bt3_accessory is not in make_state.py's PORT_STATE). No random number is drawn, no
 * VU0 register is written, nothing the fight or the online digest reads changes.
 *
 * The fused fighter (the result of a fusion: the user's rule "no accessory while fused, back after") is skipped, see
 * acc_fused. The fusion dance's companion (the teammate's model as an extra object, type 2) is drawn with its piece.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* src/sys/gfxm_d_c.c (part 229) */
extern int Port_AccQueuePiece(void GAME_PTR obj, void GAME_PTR view, int anchorNode, int meshNode, int dyMilli, int scaleMilli);

/* the fighters (src/battle/btl_char_mgr.c / btl_char_get.c / btl_char_member.c); gBtlChars is NULL outside a battle */
extern void GAME_PTR gBtlChars;
extern int BtlChar_GetCount(void);
extern void GAME_PTR BtlChar_Get(int i);
extern void GAME_PTR BtlChar_GetObj(void GAME_PTR chr);
extern void GAME_PTR BtlMember_GetActiveGauge(void GAME_PTR chr);

#define ACC_NODE_HEAD 0x2F
#define ACC_NODE_HAND_R 0x15
#define ACC_DY_MILLI (-4090)  /* up = -y in the head's own axes */
#define ACC_SCALE_MILLI 600
#define ACC_CHARA_MAX 161     /* character model files: 0x590 + 10 x 0..160 */
#define ACC_OBJ_MAX 32        /* object ids followed by the log (the game has 12 + the port's extras) */
#define GAUGE_FUSED 0x34      /* BtlMgrGauge.unk34 / BtlMemberGauge.fused */

PORT_HOST static int sMode = -1;                 /* BT3_TEST_ACC: 0 off, 1 on, 2 on + log */
PORT_HOST static int sLastChara[ACC_OBJ_MAX];    /* log: last character seen per object id (+1; 0 = none yet) */
PORT_HOST static int sLastState[ACC_OBJ_MAX];    /* log: 1 drawn, 2 skipped as fused, 3 no node / not shown */
PORT_HOST static unsigned sCostUs, sCostCalls, sCostPieces, sCostFrom;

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
    if (sMode < 0) {
        const char *e = getenv("BT3_TEST_ACC");
        sMode = e != NULL ? atoi(e) : 0;
        sCostFrom = gPortVBlanks;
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
    f = acc_fighter_of(obj);
    if (acc_fused(f, chara)) {
        st = 2;
    } else {
        st = Port_AccQueuePiece(obj, view, ACC_NODE_HEAD, ACC_NODE_HAND_R, ACC_DY_MILLI, ACC_SCALE_MILLI) ? 1 : 3;
    }
    if (sMode >= 2) {
        sCostUs += (unsigned)((int)Port_ViewUs() - t0);
        sCostCalls++;
        sCostPieces += st == 1;
        if (!gPortResim && id >= 0 && id < ACC_OBJ_MAX && (sLastChara[id] != chara + 1 || sLastState[id] != st)) {
            static const char *const kSt[4] = {"", "piece drawn", "skipped: fused fighter", "no head node shown / no hand part"};
            printf("bt3: acc: blank %u object %d (type %d) character %d fighter %d: %s\n", gPortVBlanks, id, type, chara, f,
                   kSt[st]);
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

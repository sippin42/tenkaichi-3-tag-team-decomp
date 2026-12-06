#include "common.h"
#include "battle/btl_input.h"
#include "battle/btl_char_ctl.h"
#include "battle/battle.h"
#include "sys/pad.h"
#include "sys/save.h"

/*
 * Per-fighter battle input: 0x1D3B40..0x1D60A0.
 *
 * Once per unpaused frame, for every fighter whose chr+0x1320 is not positive (BtlChars_SampleInput -> BtlChar_SampleInput):
 *   BtlInput_Sample      copies gPad[chr->pad] (raw button word, left stick as two bytes, pad status) into
 *                        chr->input and calls
 *   BtlInput_BuildRecord which builds the frame's BtlInputRecord (chr->input.rec):
 *       - chr->injectOn == 0: RemapButtons (key config) -> MergeStick -> AddDoubleTaps -> BuildCommands;
 *       - chr->injectOn != 0 (CPU side): the buttons and stick the AI wrote -> MergeStick -> BuildCommands;
 *       - the fighter takes no input (flag 2 or 3 clear, flag 0x136 set, or BtlChars_IsTimeStopped() != 0): all neutral;
 *       - otherwise the replay hook: when a replay is playing, buttons and stick are REPLACED by the recorded
 *         frame and the commands rebuilt; when not, {buttons, stick} are appended to the replay buffer.
 * Later in the same frame, in the fighter update (BtlChars_UpdateInput -> BtlChar_BeginFrame):
 *   BtlInput_Update      BtlInput_Fetch pushes the record into the 8-entry ring and pops the oldest entry (the
 *                        ring is empty before the push, so this is the same frame: no delay), blanks or filters
 *                        it according to battle flags, then held / prev / pressed / released, the smoothed
 *                        stick and the per-bit frame counters are derived. The readers at the end of the file
 *                        are what the fighter logic uses.
 * Two sets of counters exist: recCount / recCmdCount follow the record (ticked in BuildRecord, used by the
 * double-tap and command logic), count / cmdCount follow the fetched input (ticked in Update, used by the readers).
 */

extern void *memset(void *dst, s32 c, u32 n);
extern f32 sqrtf(f32 x);
extern f32 atan2f(f32 y, f32 x);
extern f32 fabsf(f32 x);

/* Declared here and not taken from other modules' headers. */
extern s32 BtlChar_TestFlag(BtlInputChr *chr, s32 bit);
extern void BtlChar_ClearFlag(BtlInputChr *chr, s32 bit);
extern f32 BtlAct_GetFacingRelCam(BtlInputChr *chr); /* wrap(pose heading - fighter camera yaw) */
extern s32 BattleReplay_IsActive(void); /* 0x12A9E8: a replay is being played back */
extern BtlInputSwitchEntry *BtlSuper_GetPromptRow(BtlInputChr *chr, s32 arg);
extern s32 BtlChars_IsTimeStopped(void);          /* gBtlChars->unk274 */
#ifdef PORT
extern s32 BtlChars_PortTimeStopFor(void *chr); /* (part 55: a connected sequence's change stops only its pair) */
#define BTL_TIMESTOP_FOR(chr) BtlChars_PortTimeStopFor(chr)
#else
#define BTL_TIMESTOP_FOR(chr) BtlChars_IsTimeStopped()
#endif
extern void BtlReplay_Play(BtlInputChr *chr, u32 *buttons, u8 *stick);              /* replay: read this frame */
extern void BtlReplay_Record(BtlInputChr *chr, u32 buttons, u32 commands, u8 *stick); /* replay: record this frame */
extern s32 BtlChar_IsStage4Or27(void);          /* Battle_GetStage() is 4 or 27 */
extern Pad *BtlChar_GetPad(BtlInputChr *chr); /* &gPad[chr->pad] */
extern f32 BtlUtil_WrapAngle(f32 angle);     /* wraps an angle into -pi..pi */

/* Turns a stick value (-1..1) into a byte (0..0xFE, 0x7F = centre). */
u8 BtlInput_StickToByte(f32 v) {
    s32 n = (v * 0.5f + 0.5f) * 254.0f;

    if (n < 0) {
        n = 0;
    }
    if (n > 254) {
        n = 254;
    }
    return n;
}

/* Turns a stick byte back into -1..1. */
f32 BtlInput_ByteToStick(u8 b) {
    return b * (1.0f / 254.0f) * 2.0f - 1.0f;
}

/* Returns the fighter's input block. */
BtlCharInput *BtlInput_Get(BtlInputChr *chr) {
    return &chr->input;
}

/* Builds the battle button word from the raw pad word: bit i is set when any bit of mask[i] is down (all of them for bit 15). */
u32 BtlInput_RemapButtons(u32 rawHeld, u32 *mask) {
    u32 out = 0;
    s32 i;

    for (i = 0; i < BTL_BUTTON_BITS; i++) {
        u32 bit = 1 << i;

        if (bit & BTLB_L3R3) {
            if ((rawHeld & *mask) == *mask) {
                out |= bit;
            }
        } else {
            if (rawHeld & *mask) {
                out |= bit;
            }
        }
        mask++;
    }
    return out;
}

/* Resets a frame counter when cond is 0, otherwise counts it up to BTL_COUNT_MAX. */
void BtlInput_TickCounter(s32 cond, s8 *count) {
    if (cond) {
        if (*count < BTL_COUNT_MAX) {
            (*count)++;
        }
    } else {
        *count = 0;
    }
}

/* Advances the five counter rows of a 32-bit word by one frame. */
void BtlInput_TickCounters(BtlInputCounters *c, u32 held, u32 pressed, u32 released) {
    s32 i;

    c->prevSincePress = c->sincePress;
    for (i = 0; i < 32; i++) {
        u32 bit = 1 << i;

        BtlInput_TickCounter(held & bit, &c->held.n[i]);
        BtlInput_TickCounter((held & bit) == 0, &c->notHeld.n[i]);
        BtlInput_TickCounter((pressed & bit) == 0, &c->sincePress.n[i]);
        BtlInput_TickCounter((released & bit) == 0, &c->sinceRelease.n[i]);
    }
}

/* Appends one frame of input to the ring; dropped when the ring is full. */
void BtlInput_RingPush(BtlInputChr *chr, u32 buttons, u32 commands, u8 *stick) {
    BtlCharInput *in = &chr->input;

    if ((in->ringWrite + 1) % BTL_INPUT_RING != in->ringRead) {
        in->ringButtons[in->ringWrite] = buttons;
        in->ringCommands[in->ringWrite] = commands;
        in->ringStick[in->ringWrite][0] = stick[0];
        in->ringStick[in->ringWrite][1] = stick[1];
        in->ringWrite = (in->ringWrite + 1) % BTL_INPUT_RING;
    }
}

/* Takes the oldest frame of input out of the ring; neutral input when it is empty. */
void BtlInput_RingPop(BtlInputChr *chr, u32 *buttons, u32 *commands, u8 *stick) {
    BtlCharInput *in = &chr->input;
    u32 b;
    u32 c;

    if (in->ringWrite == in->ringRead) {
        if (buttons != NULL) {
            *buttons = 0;
        }
        if (commands != NULL) {
            *commands = 0;
        }
        stick[1] = stick[0] = BTL_STICK_CENTER;
        return;
    }
    b = in->ringButtons[in->ringRead];
    c = in->ringCommands[in->ringRead];
    stick[0] = in->ringStick[in->ringRead][0];
    stick[1] = in->ringStick[in->ringRead][1];
    if (buttons != NULL) {
        *buttons = b;
    }
    if (commands != NULL) {
        *commands = c;
    }
    in->ringRead = (in->ringRead + 1) % BTL_INPUT_RING;
}

/* Adds the double-tap bits of ASCEND and DESCEND (second press within BTL_TAP_FRAMES of the first). */
u32 BtlInput_AddDoubleTaps(BtlInputChr *chr, u32 buttons, u32 prev, s32 padStatus) {
    BtlCharInput *in = &chr->input;
    u32 pressed = buttons & ~prev;

    switch (padStatus) {
        case 0:
        case 1:
            if ((pressed & BTLB_ASCEND) && in->recCount.prevSincePress.n[11] < BTL_TAP_FRAMES) {
                buttons |= BTLB_ASCEND_TAP2;
            }
            if ((pressed & BTLB_DESCEND) && in->recCount.prevSincePress.n[12] < BTL_TAP_FRAMES) {
                buttons |= BTLB_DESCEND_TAP2;
            }
            break;
    }
    return buttons;
}

/* Tells whether the buttons ask for BTLC_SWITCH: RUSH pressed while holding the direction of the entry BtlSuper_GetPromptRow returns. */
s32 BtlInput_TestSwitch(BtlInputChr *chr, s32 arg, u32 held, u32 pressed) {
    if (BtlChar_TestFlag(chr, 0xA2)) {
        if (!(held & BTLB_BLAST)) {
            return 1;
        }
    } else if (BtlChar_TestFlag(chr, 0xA3)) {
        if (pressed & BTLB_BLAST) {
            return 1;
        }
    } else {
        switch (BtlSuper_GetPromptRow(chr, arg)->dir) {
            case 1:
                if ((held & BTLB_DOWN) && (pressed & BTLB_RUSH)) {
                    return 1;
                }
                break;
            case 0:
                if ((held & BTLB_UP) && (pressed & BTLB_RUSH)) {
                    return 1;
                }
                break;
            case 2:
                if ((held & BTLB_LEFT) && (pressed & BTLB_RUSH)) {
                    return 1;
                }
                break;
            case 3:
                if ((held & BTLB_RIGHT) && (pressed & BTLB_RUSH)) {
                    return 1;
                }
                break;
        }
    }
    return 0;
}

/* Makes d-pad and stick agree: a d-pad bit forces the stick byte to its end, otherwise the stick's dominant axis sets a direction bit. */
u32 BtlInput_MergeStick(BtlInputChr *chr, u32 buttons, u8 *stick) {
    if (buttons & BTLB_DIR_MASK) {
        if (buttons & BTLB_LEFT) {
            stick[0] = 0;
        }
        if (buttons & BTLB_RIGHT) {
            stick[0] = 0xFF;
        }
        if (buttons & BTLB_UP) {
            stick[1] = 0;
        }
        if (buttons & BTLB_DOWN) {
            stick[1] = 0xFF;
        }
    } else {
        u8 x = stick[0];
        u8 y = stick[1];
        s32 dx = __builtin_abs(x - BTL_STICK_CENTER);
        s32 dy = __builtin_abs(y - BTL_STICK_CENTER);

        if (dx >= 2 || dy >= 2) {
            if (dy < dx) {
                buttons = x > BTL_STICK_CENTER ? buttons | BTLB_RIGHT : buttons | BTLB_LEFT;
            } else {
                buttons = y > BTL_STICK_CENTER ? buttons | BTLB_DOWN : buttons | BTLB_UP;
            }
        }
    }
    return buttons;
}

/* Builds the command word from this frame's and the previous frame's button words. */
u32 BtlInput_BuildCommands(BtlInputChr *chr, u32 held, u32 prev) {
    BtlCharInput *in = &chr->input;
    u32 cmd = 0;
    u32 released = ~held & prev;
    u32 pressed = held & ~prev;

    if (held & BTLB_DASH) {
        u32 charge = held & BTLB_CHARGE;

        cmd = BTLC_DASH_CHARGE_H;
        if (!charge) {
            cmd = BTLC_DASH_HELD;
        }
    }
    if (pressed & BTLB_DASH) {
        cmd |= BTLC_DASH_P3 | BTLC_DASH_P;
        cmd |= BTLC_DASH_P4;
        if (held & BTLB_CHARGE) {
            cmd |= BTLC_DASH_CHARGE_P;
        }
        if (held & BTLB_LEFT) {
            cmd |= BTLC_DIR_LEFT | BTLC_DASH_P2;
        }
        if (held & BTLB_RIGHT) {
            cmd |= BTLC_DIR_RIGHT | BTLC_DASH_P2;
        }
        if (held & BTLB_DOWN) {
            cmd |= BTLC_DIR_DOWN | BTLC_DASH_P2;
        }
        if (held & BTLB_UP) {
            cmd |= BTLC_DIR_UP | BTLC_DASH_P2;
        }
        if (!(held & BTLB_DIR_MASK)) {
            cmd |= BTLC_DIR_UP | BTLC_DASH_P2;
            if (in->recCount.prevSincePress.n[1] < BTL_TAP_FRAMES) {
                cmd |= BTLC_DASH_TAP2;
            }
        }
    }
    if (held & BTLB_GUARD) {
        cmd |= BTLC_GUARD_H2 | BTLC_GUARD_H;
        if (pressed & BTLB_LEFT) {
            cmd |= BTLC_GUARD_SIDE;
        }
        if (pressed & BTLB_RIGHT) {
            cmd |= BTLC_GUARD_SIDE;
        }
    }
    if (held & BTLB_CHARGE) {
        if (pressed & BTLB_BLAST) {
            if (held & BTLB_DOWN) {
                cmd |= BTLC_CHARGE_BLAST_D;
            } else if (held & BTLB_UP) {
                cmd |= BTLC_CHARGE_BLAST_U;
            } else {
                cmd |= BTLC_CHARGE_BLAST;
            }
        }
        if (pressed & BTLB_GUARD) {
            if (held & BTLB_UP) {
                cmd |= BTLC_CHARGE_GUARD_U;
            } else {
                cmd |= BTLC_CHARGE_GUARD;
            }
        }
    }
    if (released & BTLB_RUSH) {
        if (in->recCount.sincePress.n[3] < BTL_TAP_FRAMES) {
            cmd |= BTLC_RUSH_TAP;
        }
    }
    if (held & BTLB_RUSH) {
        if (pressed & BTLB_RUSH) {
            cmd |= BTLC_RUSH_P;
        }
        if (in->recCount.sincePress.n[3] == 6) {
            cmd |= BTLC_RUSH_HOLD6;
        }
        cmd |= BTLC_RUSH_H;
        if (held & BTLB_UP) {
            cmd |= BTLC_DIR_UP;
        } else if (held & BTLB_DOWN) {
            cmd |= BTLC_DIR_DOWN;
        } else if (held & BTLB_LEFT) {
            cmd |= BTLC_DIR_LEFT;
        } else if (held & BTLB_RIGHT) {
            cmd |= BTLC_DIR_RIGHT;
        }
    } else {
        cmd |= BTLC_RUSH_NOT_H;
    }
    if ((pressed & BTLB_BLAST) && !(held & BTLB_CHARGE)) {
        if (held & BTLB_UP) {
            cmd |= BTLC_DIR_UP | BTLC_BLAST_P;
        } else if (held & BTLB_LEFT) {
            cmd |= BTLC_DIR_LEFT | BTLC_BLAST_P;
        } else if (held & BTLB_RIGHT) {
            cmd |= BTLC_DIR_RIGHT | BTLC_BLAST_P;
        } else {
            cmd |= BTLC_DIR_DOWN | BTLC_BLAST_P;
        }
    }
    if (pressed & BTLB_LOCKON) {
        cmd |= BTLC_LOCKON_P;
    }
    if (pressed & BTLB_DIR_MASK) {
        cmd |= BTLC_DIR_P;
    }
    if (chr->unk1594 >= 2) {
        if (BtlInput_TestSwitch(chr, chr->unk1594, held, pressed)) {
            cmd |= BTLC_SWITCH;
        }
    }
    return cmd;
}

#ifdef PORT
#include "bt3_tagteam.h"
#include <stdlib.h>
static s32 sPortL3Held[TT_FIGHTER_MAX], sPortL3Spoiled[TT_FIGHTER_MAX]; /* (target cycling: L3 held / R3 seen during the hold) */
#endif

#ifdef PORT
/* BT3_TEST_BTN=<fighter> with BT3_TEST_BTN_MASK=<buttons, decimal> and BT3_TEST_BTN_EVERY=<frames> (testing, not for
   play): that fighter's buttons (CPU or not) get the mask for 20 frames every n frames of the fight (BTLB_*: 516 =
   0x204 = L2 + Triangle, a super) */
static u32 BtlInput_PortTestBtn2(BtlInputChr *chr);
static u32 BtlInput_PortTestBtn(BtlInputChr *chr) {
    extern s32 BtlChar_GetFrame(void);
    static s32 who = -2, every, also;
    static u32 extra;
    u32 second = BtlInput_PortTestBtn2(chr);
    if (second != 0) {
        return second;
    }
    {   /* BT3_TEST_MASH=<fighter> (testing, part 79): while that fighter is in a beam struggle (actions 0x130..0x132) it
           taps Up every 4 frames, the struggle's mash (input 51) */
        extern s32 BtlAct_GetCurrent(void *chr);
        static s32 masher = -2, masher2, masher3;
        s32 act, me = *(s32 *)((u8 *)chr + 8);
        if (masher == -2) {
            masher = getenv("BT3_TEST_MASH") != NULL ? atoi(getenv("BT3_TEST_MASH")) : -1;
            masher2 = getenv("BT3_TEST_MASH2") != NULL ? atoi(getenv("BT3_TEST_MASH2")) : -1; /* (part 80: a second one) */
            masher3 = getenv("BT3_TEST_MASH3") != NULL ? atoi(getenv("BT3_TEST_MASH3")) : -1; /* (part 84: a third one) */
        }
        act = BtlAct_GetCurrent(chr);
        /* (part 80: also while it assists a struggle) */
        if (me >= 0 && (me == masher || me == masher2 || me == masher3) &&
            ((act >= 0x130 && act <= 0x132) || Bt3TagTeam_AssistOf(me) >= 0)) {
            static s32 period = -1; /* (part 113: BT3_TEST_MASH_EVERY=<frames> the tap period, default 4; held half of it) */
            if (period < 0) {
                period = getenv("BT3_TEST_MASH_EVERY") != NULL ? atoi(getenv("BT3_TEST_MASH_EVERY")) : 4;
                if (period < 2) {
                    period = 2;
                }
            }
            return BtlChar_GetFrame() % period < period / 2 ? BTLB_UP : 0;
        }
    }
    if (who == -2) {
        who = getenv("BT3_TEST_BTN") != NULL ? atoi(getenv("BT3_TEST_BTN")) : -1;
        also = getenv("BT3_TEST_BTN_ALSO") != NULL ? atoi(getenv("BT3_TEST_BTN_ALSO")) : -1; /* (a 2nd fighter, the same) */
        extra = getenv("BT3_TEST_BTN_MASK") != NULL ? (u32)atoi(getenv("BT3_TEST_BTN_MASK")) : 0;
        every = getenv("BT3_TEST_BTN_EVERY") != NULL ? atoi(getenv("BT3_TEST_BTN_EVERY")) : 0;
    }
    if (who >= 0 && every > 0 && (*(s32 *)((u8 *)chr + 8) == who || *(s32 *)((u8 *)chr + 8) == also ||
                                  getenv("BT3_TEST_BTN_ALL") != NULL)) { /* (_ALL: every fighter) */
        static s32 at = -2; /* (part 85: BT3_TEST_BTN_AT=<phase>, the press starts that many frames into the period) */
        s32 phase;
        if (at == -2) {
            at = getenv("BT3_TEST_BTN_AT") != NULL ? atoi(getenv("BT3_TEST_BTN_AT")) : 0;
        }
        phase = (BtlChar_GetFrame() - at + every * 1000) % every;
        if (getenv("BT3_TEST_BTN_HOLD") != NULL && BtlChar_GetFrame() >= every) { /* (_HOLD: held from frame `every` on) */
            return extra;
        }
        if (getenv("BT3_TEST_BTN_DOUBLE") != NULL) { /* (two short presses: a double tap, e.g. the throw) */
            if (phase < 3 || (phase >= 6 && phase < 9)) {
                return extra;
            }
        } else if (phase < 20) {
            return extra;
        }
        if (getenv("BT3_TEST_BTN_CHARGE") != NULL && phase > 40 && phase < every - 20) {
            return 0x200; /* (L2 held: ki charges for the next try) */
        }
    }
    return 0;
}

/* BT3_TEST_BTN2=<fighter> BT3_TEST_BTN2_MASK=<buttons> BT3_TEST_BTN2_EVERY=<frames> BT3_TEST_BTN2_AT=<phase> (testing, part
   72): a second, independent press: that fighter gets the mask for 20 frames from phase AT of every n frames (e.g. a power
   some frames after BT3_TEST_BTN's grab, by the grabber or by another fighter). Takes the place of the first hook's
   buttons while it presses. */
static u32 BtlInput_PortTestAfterHit(BtlInputChr *chr);
static u32 BtlInput_PortTestBtn2(BtlInputChr *chr) {
    extern s32 BtlChar_GetFrame(void);
    static s32 who = -2, every, at, len = 20, also = -1;
    static u32 mask;
    s32 phase;
    u32 after = BtlInput_PortTestAfterHit(chr);
    if (after != 0) {
        return after;
    }
    if (who == -2) {
        len = getenv("BT3_TEST_BTN2_LEN") != NULL ? atoi(getenv("BT3_TEST_BTN2_LEN")) : 20; /* (part 77: frames held) */
        who = getenv("BT3_TEST_BTN2") != NULL ? atoi(getenv("BT3_TEST_BTN2")) : -1;
        mask = getenv("BT3_TEST_BTN2_MASK") != NULL ? (u32)atoi(getenv("BT3_TEST_BTN2_MASK")) : 0;
        every = getenv("BT3_TEST_BTN2_EVERY") != NULL ? atoi(getenv("BT3_TEST_BTN2_EVERY")) : 0;
        at = getenv("BT3_TEST_BTN2_AT") != NULL ? atoi(getenv("BT3_TEST_BTN2_AT")) : 0;
        /* (part 88, _ALSO=<fighter>: a second fighter gets the same presses, as two players sharing one controller) */
        also = getenv("BT3_TEST_BTN2_ALSO") != NULL ? atoi(getenv("BT3_TEST_BTN2_ALSO")) : -1;
    }
    if (who < 0 || every <= 0 || (*(s32 *)((u8 *)chr + 8) != who && *(s32 *)((u8 *)chr + 8) != also)) {
        return 0;
    }
    phase = BtlChar_GetFrame() % every;
    return phase >= at && phase < at + len ? mask : 0;
}

/* BT3_TEST_AFTERHIT=<fighter> BT3_TEST_AFTERHIT_MASK=<buttons> BT3_TEST_AFTERHIT_DELAY=<frames> BT3_TEST_AFTERHIT_LEN=<frames>
   (testing, part 78): that fighter gets the mask for LEN frames (default 15) starting DELAY frames (default 0) after it
   leaves a hit reaction (actions 0xBD, 0xC0..0xCC), e.g. R1 / R2 right after being hit. */
static u32 BtlInput_PortTestAfterHit(BtlInputChr *chr) {
    extern s32 BtlAct_GetCurrent(void *chr);
    static s32 who = -2, delay, len, last = -1, since = 100000;
    static u32 mask;
    s32 a, stagger;
    if (who == -2) {
        who = getenv("BT3_TEST_AFTERHIT") != NULL ? atoi(getenv("BT3_TEST_AFTERHIT")) : -1;
        mask = getenv("BT3_TEST_AFTERHIT_MASK") != NULL ? (u32)atoi(getenv("BT3_TEST_AFTERHIT_MASK")) : 0;
        delay = getenv("BT3_TEST_AFTERHIT_DELAY") != NULL ? atoi(getenv("BT3_TEST_AFTERHIT_DELAY")) : 0;
        len = getenv("BT3_TEST_AFTERHIT_LEN") != NULL ? atoi(getenv("BT3_TEST_AFTERHIT_LEN")) : 15;
    }
    if (who < 0 || *(s32 *)((u8 *)chr + 8) != who) {
        return 0;
    }
    a = BtlAct_GetCurrent(chr);
    stagger = a == 0xBD || (a >= 0xC0 && a <= 0xCC);
    if (stagger) {
        since = -1;
    } else if (last == 1) {
        since = 0;
    } else if (since < 100000) {
        since++;
    }
    last = stagger;
    return since >= delay && since < delay + len ? mask : 0;
}
#endif

/* Builds this frame's input record from the injected input or the pad sample, then lets the replay code overwrite or record it. */
void BtlInput_BuildRecord(BtlInputChr *chr) {
    u8 stick[2];
    f32 fstick[2];
    u32 buttons;
    BtlCharInput *in = &chr->input;
    u32 commands;
    u32 prevButtons;
    u32 prevCommands;
    s32 active;

    buttons = 0;
    prevButtons = chr->input.rec.buttons;
    prevCommands = chr->input.rec.commands;
    stick[1] = stick[0] = BTL_STICK_CENTER;
#ifdef PORT
    if (chr->injectOn && ({ extern int Bt3Trainer_PadFor(int f); Bt3Trainer_PadFor(*(s32 *)((u8 *)chr + 8)) < 0; })) {
        /* (part trainer15: a training clip's recording with two controllers: the opponent's CPU fighter takes the pad's
           path below, its sample from controller 2, BtlInput_Sample) */
#else
    if (chr->injectOn) {
#endif
        f32 x = chr->injectStickX;
        f32 y = chr->injectStickY;

        buttons = chr->injectButtons;
#ifdef PORT
        buttons |= BtlInput_PortTestBtn(chr);
#endif
        fstick[0] = x;
        fstick[1] = y;
        if (buttons & BTLB_GUARD) {
            buttons |= BTLB_ANY_FACE;
        }
        if (buttons & BTLB_BLAST) {
            buttons |= BTLB_BLAST2;
        }
        if (buttons & BTLB_RS_UP) {
            buttons |= BTLB_RS_UP2;
        }
        if (buttons & BTLB_RS_DOWN) {
            buttons |= BTLB_RS_DOWN2;
        }
        stick[0] = BtlInput_StickToByte(x);
        stick[1] = BtlInput_StickToByte(y);
        buttons = BtlInput_MergeStick(chr, buttons, stick);
        commands = BtlInput_BuildCommands(chr, buttons, prevButtons);
    } else {
        BtlCharInput *raw = BtlInput_Get(chr);

        if (raw != NULL) {
            buttons = BtlInput_RemapButtons(raw->rawHeld, raw->mask);
#ifdef PORT
            buttons |= BtlInput_PortTestBtn(chr);
#endif
            stick[0] = raw->rawStickX;
            stick[1] = raw->rawStickY;
#ifdef PORT
            if (Bt3TagTeam_Enabled()) {
                /* Phase 1, sub-step 6b: a player cycles their target with L3 alone (the PS2 Tag Team mod's control).
                   On L3's release, unless R3 was down at any time while it was held (L3 + R3 is a game command):
                   the next living enemy becomes this fighter's target (bt3_tagteam.c). Only from the pad state the
                   game reads, and kept in the game's own variables: the same on every copy of a match, and rewound
                   with it. */
                s32 f = *(s32 *)((u8 *)chr + 8); /* (the fighter's own index, +8) */
                /* (part 146, the user: player 3 = fighter 4 could not change target with L3: `& 3` made fighter 4 cycle
                   fighter 0's target and fighter 5 fighter 1's. The arrays are TT_FIGHTER_MAX wide: the index as is.) */
                {
                    static s32 old = -1; /* (BT3_NO_L3FIX=1, testing: the old `& 3`, to compare / replay p145 recordings) */
                    if (old < 0) {
                        old = getenv("BT3_NO_L3FIX") != NULL;
                    }
                    if (old || f < 0 || f >= TT_FIGHTER_MAX) {
                        f &= 3;
                    }
                }
                {   /* (part 150) a Tag Team recording played back (BT3_TTREC_PLAY, port/src/bt3_ttrec.c): the recording's L3
                       cycles, at the same point, never the live pad's */
                    extern s32 Bt3TtRec_Playing(void), Bt3TtRec_PlayL3(s32 f);
                    extern void Bt3TtRec_L3(s32 f);
                    if (Bt3TtRec_Playing()) {
                        if (Bt3TtRec_PlayL3(f)) {
                            Bt3TagTeam_CycleTarget(f);
                            Bt3TtRec_L3(f);
                        }
                        goto portL3Done;
                    }
                }
                u32 held = raw->rawHeld;
                {   /* BT3_TEST_L3=<n> (testing, headless): L3 held for 2 frames every n frames of the fight */
                    extern s32 BtlChar_GetFrame(void);
                    static s32 every = -1;
                    if (every < 0) {
                        every = getenv("BT3_TEST_L3") != NULL ? atoi(getenv("BT3_TEST_L3")) : 0;
                    }
                    static s32 only = -2; /* BT3_TEST_L3_ONLY=<f> (testing, part 61): only fighter f gets it */
                    static s32 noReplay = -1; /* (part 149, BT3_TEST_L3_NOREPLAY=1, testing: not while a replay plays, as a
                                                 player's real L3 is not there in a replay: the replay recon R0) */
                    if (only == -2) {
                        only = getenv("BT3_TEST_L3_ONLY") != NULL ? atoi(getenv("BT3_TEST_L3_ONLY")) : -1;
                    }
                    if (noReplay < 0) {
                        noReplay = getenv("BT3_TEST_L3_NOREPLAY") != NULL;
                    }
                    if (every > 0 && BtlChar_GetFrame() % every < 2 && (only < 0 || only == f) &&
                        !(noReplay && BattleReplay_IsActive())) {
                        held |= PAD_L3;
                    }
                }
                if (held & PAD_L3) {
                    sPortL3Held[f] = 1;
                    if (held & PAD_R3) {
                        sPortL3Spoiled[f] = 1;
                    }
                } else {
                    if (sPortL3Held[f] && !sPortL3Spoiled[f]) {
                        Bt3TagTeam_CycleTarget(f);
                        {   /* (part 149) the replay recorder notes the cycle: L3 alone is not in the input record */
                            extern void Bt3TtRec_L3(s32 f);
                            Bt3TtRec_L3(f);
                        }
                        if (getenv("BT3_TRACE_L3") != NULL) { /* (part 146, testing) whose target L3 changed */
                            extern int Bt3TagTeam_GetOpponent(int fighterIndex);
                            extern s32 BtlChar_GetFrame(void);
                            extern int printf(const char *, ...);
                            printf("bt3: l3: fighter %d (own index %d) cycles: fighter %d's target now %d, fight frame %d%c", (int)f,
                                   (int)*(s32 *)((u8 *)chr + 8), (int)f, Bt3TagTeam_GetOpponent(f), (int)BtlChar_GetFrame(), 10);
                        }
                    }
                    sPortL3Held[f] = sPortL3Spoiled[f] = 0;
                }
            portL3Done:;
            }
#endif
        }
        buttons = BtlInput_MergeStick(chr, buttons, stick);
        buttons = BtlInput_AddDoubleTaps(chr, buttons, prevButtons, in->padStatus);
        commands = BtlInput_BuildCommands(chr, buttons, prevButtons);
    }
    active = 0;
    if (BtlChar_TestFlag(chr, 2) || BtlChar_TestFlag(chr, 3)) {
        if (!BtlChar_TestFlag(chr, 0x136)) {
            active = BTL_TIMESTOP_FOR(chr) == 0;
        }
    }
    if (active) {
#ifdef PORT
        {   /* (part 213) a training scenario (port/src/bt3_trainer.c, BT3_TRAINER_SCENARIO): this fighter's record from
               the scenario's clip (WATCH: every fighter; TRY: all but the trainee); nothing without a scenario */
            extern s32 Bt3Trainer_Input(s32 f, u32 *buttons, u8 *stick);
            if (Bt3Trainer_Input(*(s32 *)((u8 *)chr + 8), &buttons, stick)) {
                commands = BtlInput_BuildCommands(chr, buttons, prevButtons);
            }
        }
        {   /* (part 150) a Tag Team recording played back (BT3_TTREC_PLAY): this fighter's own recorded record (the first
               sample of the tick, or the fresh one after a freeze), whatever the pad or the AI gave */
            extern s32 Bt3TtRec_PlayInput(s32 f, u32 *buttons, u8 *stick);
            if (Bt3TtRec_PlayInput(*(s32 *)((u8 *)chr + 8), &buttons, stick)) {
                commands = BtlInput_BuildCommands(chr, buttons, prevButtons);
            }
        }
#endif
        if (BattleReplay_IsActive()) {
            BtlReplay_Play(chr, &buttons, stick);
            commands = BtlInput_BuildCommands(chr, buttons, prevButtons);
        } else {
            BtlReplay_Record(chr, buttons, commands, stick);
        }
#ifdef PORT
        {   /* (part 149) the Tag Team replay recorder (port/src/bt3_ttrec.c, BT3_TTREC): this fighter's record as the fight
               uses it, for every fighter (players on any pad, the CPUs' AI output). Reads only. */
            extern void Bt3TtRec_Input(s32 f, u32 buttons, u8 *stick, s32 cpu);
            Bt3TtRec_Input(*(s32 *)((u8 *)chr + 8), buttons, stick, chr->injectOn);
        }
        {   /* (part 213) the training scenario runner's clip recording (BT3_TRAINER_MODE=rec / BT3_TRAINER_DEV=1); reads only */
            extern void Bt3Trainer_RecInput(s32 f, u32 buttons, u8 *stick);
            Bt3Trainer_RecInput(*(s32 *)((u8 *)chr + 8), buttons, stick);
        }
#endif
    } else {
        buttons = 0;
        stick[1] = stick[0] = BTL_STICK_CENTER;
        commands = 0;
    }
    chr->input.rec.tag[0] = 'O';
    chr->input.rec.tag[1] = 'P';
    chr->input.rec.tag[2] = 'R';
    chr->input.rec.tag[3] = 'T';
    chr->input.rec.player = chr->player;
    chr->input.rec.buttons = buttons;
    chr->input.rec.stickX = stick[0];
    chr->input.rec.stickY = stick[1];
    chr->input.rec.commands = commands;
    chr->input.rec.unk5 = 0;
    if (!BTL_TIMESTOP_FOR(chr)) {
        BtlInput_TickCounters(&chr->input.recCount, buttons, buttons & ~prevButtons, prevButtons & ~buttons);
        BtlInput_TickCounters(&chr->input.recCmdCount, commands, commands & ~prevCommands, prevCommands & ~commands);
    }
}

/* Queues this frame's record, takes the oldest queued frame and blanks or filters it according to the battle state. */
void BtlInput_Fetch(BtlInputChr *chr, u32 *outButtons, u32 *outCommands, u8 *stick) {
    u32 buttons;
    u32 commands;
    s32 block = 0;
    s32 filter = 0;

    stick[1] = stick[0] = BTL_STICK_CENTER;
    buttons = 0;
    commands = 0;
    BtlInput_RingPush(chr, chr->input.rec.buttons, chr->input.rec.commands, &chr->input.rec.stickX);
    BtlInput_RingPop(chr, &buttons, &commands, stick);
    if (Battle_GetWork()->flags & BTL_INPUT_FLAG_FILTER) {
        if (BtlChar_IsStage4Or27()) {
            block = 1;
        } else {
            filter = 1;
        }
    }
    if ((Battle_GetWork()->flags & BTL_INPUT_FLAG_BLOCK) || BtlChar_TestFlag(chr, 0x11E) || BtlChar_TestFlag(chr, 0x11F) ||
        BtlChar_TestFlag(chr, 0xB1)) {
        block = 1;
    }
#ifdef PORT
    {   /* BT3_TRACE_INPUT=<n> (testing): every n fight frames, each fighter's record, why it is blocked or filtered */
        extern s32 BtlChar_GetFrame(void);
        extern int printf(const char *, ...);
        static s32 every = -2;
        if (every == -2) {
            every = getenv("BT3_TRACE_INPUT") != NULL ? atoi(getenv("BT3_TRACE_INPUT")) : 0;
        }
        if (every > 0 && BtlChar_GetFrame() % every == 0) {
            printf("input f%d: fighter %d rec %x/%x got %x blk %d flt %d bflags %x f2 %d f3 %d f136 %d f11E %d f11F %d fB1 %d%c",
                   (int)BtlChar_GetFrame(), (int)(*(s32 *)((u8 *)chr + 8)), (unsigned)chr->input.rec.buttons,
                   (unsigned)chr->input.rec.commands, (unsigned)buttons, (int)block, (int)filter,
                   (unsigned)(Battle_GetWork()->flags & (BTL_INPUT_FLAG_FILTER | BTL_INPUT_FLAG_BLOCK)),
                   (int)BtlChar_TestFlag(chr, 2), (int)BtlChar_TestFlag(chr, 3), (int)BtlChar_TestFlag(chr, 0x136),
                   (int)BtlChar_TestFlag(chr, 0x11E), (int)BtlChar_TestFlag(chr, 0x11F), (int)BtlChar_TestFlag(chr, 0xB1), 10);
        }
    }
#endif
    if (filter) {
        buttons &= BTLB_FILTER_MASK;
        commands &= BTLC_FILTER_MASK;
    }
    if (block) {
        buttons = 0;
        commands = 0;
        stick[1] = stick[0] = BTL_STICK_CENTER;
    }
    if (outButtons != NULL) {
        *outButtons = buttons;
    }
    if (outCommands != NULL) {
        *outCommands = commands;
    }
}

/* Returns the raw pad bit of the physical button the player's key config assigns to an action (0 when none). */
u32 BtlInput_GetKeyMask(BtlInputChr *chr, s32 action) {
    s32 padBit[SAVE_KEY_COUNT] = { PAD_CIRCLE, PAD_CROSS, PAD_SQUARE, PAD_TRIANGLE, PAD_L1, PAD_L2, PAD_R1, PAD_R2 };
    s32 i;

    for (i = 0; i < SAVE_KEY_COUNT; i++) {
        if (gSaveData->key[chr->player][i] == action) {
            return padBit[i];
        }
    }
    return 0;
}

/* Fills the fighter's table of raw pad masks, one per battle button bit, from the key config. */
void BtlInput_BuildMaskTable(BtlInputChr *chr) {
    BtlCharInput *in = &chr->input;

    in->mask[3] = BtlInput_GetKeyMask(chr, 0);
    in->mask[2] = BtlInput_GetKeyMask(chr, 3);
    in->mask[0] = BtlInput_GetKeyMask(chr, 2);
    in->mask[1] = BtlInput_GetKeyMask(chr, 1);
    in->mask[11] = BtlInput_GetKeyMask(chr, 6);
    in->mask[12] = BtlInput_GetKeyMask(chr, 7);
    in->mask[9] = BtlInput_GetKeyMask(chr, 5);
    in->mask[14] = BtlInput_GetKeyMask(chr, 4);
    in->mask[13] = PAD_R3;
    in->mask[15] = PAD_L3 | PAD_R3;
    in->mask[4] = PAD_UP;
    in->mask[5] = PAD_DOWN;
    in->mask[6] = PAD_LEFT;
    in->mask[7] = PAD_RIGHT;
    in->mask[20] = in->mask[3] | in->mask[2] | in->mask[0] | in->mask[1];
    in->mask[23] = PAD_SELECT;
    in->mask[16] = PAD_RSTICK_UP;
    in->mask[17] = PAD_RSTICK_DOWN;
    in->mask[18] = PAD_RSTICK_LEFT;
    in->mask[19] = PAD_RSTICK_RIGHT;
    in->mask[25] = PAD_RSTICK_UP;
    in->mask[26] = PAD_RSTICK_DOWN;
    in->mask[8] = PAD_RSTICK_LEFT;
    in->mask[21] = 0;
    in->mask[22] = 0;
    in->mask[24] = in->mask[2];
    in->mask[10] = PAD_RSTICK_RIGHT;
    in->mask[27] = PAD_CIRCLE;
    in->mask[28] = PAD_CROSS;
    in->mask[29] = PAD_TRIANGLE;
    in->mask[30] = PAD_SQUARE;
}

/* Sets up the fighter's input: builds the mask table. */
void BtlInput_Init(BtlInputChr *chr) {
    BtlInput_BuildMaskTable(chr);
}

/* Samples the fighter's controller and builds this frame's input record. */
#ifdef PORT
/* (part 107) 1 when fighter chr holds now a button its last record did not (btl_char_mgr.c, the first tick after a
   freeze): the buttons BtlInput_BuildRecord would take now -- a CPU's injected ones or the pad's, remapped, plus the test
   hooks' -- against the record's. Reads only. */
s32 BtlInput_PortNewlyHeld(BtlInputChr *chr) {
    u32 now;
    extern int Bt3Trainer_PadFor(int f); /* (part trainer15) a training clip's recording with two controllers */
    s32 tpad = Bt3Trainer_PadFor(*(s32 *)((u8 *)chr + 8));
    if (chr->injectOn && tpad < 0) {
        now = chr->injectButtons;
    } else {
        BtlCharInput *raw = BtlInput_Get(chr);
        if (raw == NULL) {
            return 0;
        }
        now = BtlInput_RemapButtons((tpad >= 0 ? PAD_AT(tpad) : BtlChar_GetPad(chr))->held, raw->mask);
        {   /* (part 187) the replay viewer: no local pad (BtlInput_Sample) */
            extern int Bt3TtRec_ViewerOn(void);
            if (Bt3TtRec_ViewerOn()) {
                now = 0;
            }
        }
    }
    now |= BtlInput_PortTestBtn(chr);
    return (now & ~chr->input.rec.buttons) != 0;
}

/* (part 126b, hud_a.c: the partner mini HUD's button, the user's choice) 1 when L1 + Up has just become held on the pad of
   a player's fighter that has a teammate (Bt3TagTeam_HasTeammate): L1 held and Up (the d-pad's, or the left stick's) held,
   not both held the previous time this was asked -- one toggle per press of the pair, none while it stays held, none for L1
   or Up alone. Online only this player's own pad (each player shows / hides it for themselves). The game keeps both
   buttons: L1's only battle input is its double tap (action input 46) and Up moves, as ever. Reads the pads only; the
   caller asks once per fight frame (hud_a.c). (part 144) Returns a mask: bit f = fighter f's pad pressed the pair now
   (per-view toggle in split screen). */
s32 BtlInput_PortPhudCombo(void) {
    extern void *BtlChar_Get(s32 i);
    extern s32 BtlChar_GetCount(void);
    extern int Port_NetActive(void), Port_NetMe(void);
    static u8 sWas[PORT_PAD_COUNT];
    u8 now[PORT_PAD_COUNT] = {0};
    s32 padOf[4] = {-1, -1, -1, -1}; /* (part 144: the result is a mask of the fighters whose pad pressed the pair) */
    s32 f, k, hit = 0;

    {   /* (part 187) the Tag Team replay viewer: the players' pads are not read (BtlInput_Sample); only the viewer's own
           buttons are (bt3_ttrec.c). This toggle's drawing uses the generators, which a playback no longer forces once its
           recording ended: a press here changed the rest of a cut replay (window test, part 187). */
        extern int Bt3TtRec_ViewerOn(void);
        if (Bt3TtRec_ViewerOn()) {
            for (k = 0; k < PORT_PAD_COUNT; k++) {
                sWas[k] = 0;
            }
            return 0;
        }
    }
    for (f = 0; f < BtlChar_GetCount() && f < 4; f++) {
        BtlInputChr *c = (BtlInputChr *)BtlChar_Get(f);
        u32 held;
        if (c == NULL || c->injectOn || !Bt3TagTeam_HasTeammate(f) || c->pad < 0 || c->pad >= PORT_PAD_COUNT) {
            continue;
        }
        padOf[f] = c->pad;
        if (Port_NetActive() && c->pad != Port_NetMe()) {
            continue;
        }
        held = PAD_AT(c->pad)->held;
        now[c->pad] = (held & PAD_L1) && (held & (PAD_UP | PAD_LSTICK_UP));
        {   /* BT3_TRACE_PHUD: a player's L1 / Up changing (the first 20), with what else its pad holds */
            extern int printf(const char *, ...);
            static s32 said, on = -1;
            static u32 last[PORT_PAD_COUNT];
            if (on < 0) {
                on = getenv("BT3_TRACE_PHUD") != NULL;
            }
            if (on && said < 20 && ((held ^ last[c->pad]) & (PAD_L1 | PAD_UP | PAD_LSTICK_UP))) {
                said++;
                printf("bt3: partner hud: controller %d (fighter %d) pad bits %08X%c", (int)c->pad + 1, (int)f, (unsigned)held, 10);
            }
            last[c->pad] = held;
        }
    }
    for (f = 0; f < 4; f++) {
        if (padOf[f] >= 0 && now[padOf[f]] && !sWas[padOf[f]]) {
            hit |= 1 << f;
        }
    }
    for (k = 0; k < PORT_PAD_COUNT; k++) {
        sWas[k] = now[k];
    }
    return hit;
}
#endif
void BtlInput_Sample(BtlInputChr *chr) {
    Pad *pad = BtlChar_GetPad(chr);
    BtlCharInput *in = &chr->input;
#ifdef PORT
    {   /* (part trainer15) a training clip's recording with two controllers (port/src/bt3_trainer.c Bt3Trainer_PadFor):
           the opponent's fighter reads controller 2; nothing otherwise */
        extern int Bt3Trainer_PadFor(int f);
        s32 k = Bt3Trainer_PadFor(*(s32 *)((u8 *)chr + 8));
        if (k >= 0) {
            pad = PAD_AT(k);
        }
    }
#endif

    in->padStatus = pad->status;
    in->padLastStatus = pad->lastStatus;
    in->rawHeld = pad->held;
    in->rawStickX = BtlInput_StickToByte(pad->left[0]);
    in->rawStickY = BtlInput_StickToByte(pad->left[1]);
#ifdef PORT
    {
        /* Online the fight goes on under the pause menu (btl_seq.c BtlSeqFight_Update): the buttons of the player
           whose menu it is go to the menu and not to the fighter, who stands as with a pad left alone. */
        extern int Port_NetActive(void);
        extern s32 BtlPause_GetMenuPad(void);
        if (Port_NetActive() && (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE_MENU) && pad == &gPad[BtlPause_GetMenuPad()]) {
            in->rawHeld = 0;
            in->rawStickX = 0x7F;
            in->rawStickY = 0x7F;
        }
    }
    {
        /* (part 187, the user: "estoy pudiendo controlar a los personajes dentro de la replay") In the Tag Team replay
           viewer (port/src/bt3_ttrec.c: a "View Replay Data", a Data Center replay, an "Open movie") no fighter takes a
           local pad: while a recorded tick is played each fighter's record is the recording's anyway, but from the
           recording's end on (a cut Lab movie, the 480 s cap), or once a playback stopped at a difference or was
           refused, the fighters went back to their live input -- the players' slots to the local controllers / keyboard.
           Their pads stand as left alone now (the CPUs' AI goes on as before). The viewer's own buttons (L1 / R1, R2,
           SELECT, START) are read from the pads directly, not from here. */
        extern int Bt3TtRec_ViewerOn(void);
        if (Bt3TtRec_ViewerOn()) {
            in->rawHeld = 0;
            in->rawStickX = BTL_STICK_CENTER;
            in->rawStickY = BTL_STICK_CENTER;
        }
    }
#endif
    BtlInput_BuildRecord(chr);
}

/* Per-frame update: fetches the input and derives pressed/released words, the smoothed stick and the frame counters. */
/* FAKE MATCH: the empty `__asm__("" : "=r"(pressed) : "0"(pressed));` behind the computation of `pressed`. It
 * emits no instruction; it is one more register copy tied to `pressed` (two more references), and stands for
 * whatever gave the original's `pressed` six references instead of four: no natural source form was found.
 * Without it the code is the same with `sw v0` (the `pressed` store) in front of the three float stores instead of
 * behind them, or, with the store written where it is here, with v0 / v1 / a0 / a1 permuted among the four
 * results. Behaviour is identical either way (differential test of the original bytes against this C:
 * build/scratch_cleanup3_S/t_input.py, all branches).
 * What decides the first block (checked against the -dS / -dR / -dl dumps and gcc's local-alloc.c):
 * - first scheduling pass: one memory instruction and one other per cycle; the load of `held` goes first (the
 *   two stack loads wait one cycle behind the call), so its `nor` is the third instruction whatever the source
 *   order; float loads, `and`s and stores come out in source order;
 * - local register allocation: a `nor` temporary and its `and` result are one quantity (4 references); priority
 *   is floor_log2(refs) * refs / (position of the store - position of the `nor`), ties to the one born first;
 *   the four results overlap, so they take v0, v1, a0, a1 in priority order. The original's order is pressed,
 *   cmdPressed, released, cmdReleased;
 * - second scheduling pass: stores with equal dependents keep the order of the first pass; a store whose source
 *   register is set again before the next call (a0: the next argument, f0: the call's result) goes last.
 * So the `pressed` store stands behind the float stores in the source, which gives `pressed` 8 / 17 against
 * cmdPressed's 8 / 13; with four references no statement order can make it win (the `nor` is pinned at the
 * third instruction and the store cannot come earlier), with six it is 12 / 18. The float values and the four
 * results go through locals because the loads and the stores are in different orders. */
void BtlInput_Update(BtlInputChr *chr) {
    u8 stick[2];
    u32 buttons;
    u32 commands;
    BtlCharInput *in = &chr->input;
    f32 len;
    f32 rawX;
    f32 rawY;
    f32 stickX;
    f32 stickY;
    u32 pressed;
    u32 released;
    u32 cmdPressed;
    u32 cmdReleased;

    BtlChar_GetPad(chr);
    BtlInput_Fetch(chr, &buttons, &commands, stick);
    released = in->held & ~buttons;
    rawX = in->stickRaw[0];
    rawY = in->stickRaw[1];
    stickX = in->stick[0];
    stickY = in->stick[1];
    cmdReleased = in->cmdHeld & ~commands;
    pressed = buttons & ~in->held;
    __asm__("" : "=r"(pressed) : "0"(pressed));
    cmdPressed = commands & ~in->cmdHeld;
    in->stickPrev[0] = stickX;
    in->stickPrev[1] = stickY;
    in->stickRawPrev[0] = rawX;
    in->stickRawPrev[1] = rawY;
    in->pressed = pressed;
    in->released = released;
    in->cmdPressed = cmdPressed;
    in->cmdReleased = cmdReleased;
    in->prev = in->held;
    in->cmdPrev = in->cmdHeld;
    in->held = buttons;
    in->cmdHeld = commands;
    in->stickRaw[0] = BtlInput_ByteToStick(stick[0]);
    in->stickRaw[1] = BtlInput_ByteToStick(stick[1]);
    if (BTL_TIMESTOP_FOR(chr)) {
        in->stick[0] = in->stickRaw[0];
        in->stick[1] = in->stickRaw[1];
    } else {
        in->stick[0] += (in->stickRaw[0] - in->stick[0]) * 0.5f;
        in->stick[1] += (in->stickRaw[1] - in->stick[1]) * 0.5f;
    }
    len = sqrtf(in->stick[0] * in->stick[0] + in->stick[1] * in->stick[1]);
    if (len > 1.0f) {
        f32 inv = 1.0f / len;

        in->stick[0] *= inv;
        in->stick[1] *= inv;
    }
    if ((__builtin_fabsf(in->stickRaw[0]) > 0.01f || __builtin_fabsf(in->stickRaw[1]) > 0.01f) &&
        (__builtin_fabsf(in->stickRawPrev[0]) > 0.01f || __builtin_fabsf(in->stickRawPrev[1]) > 0.01f)) {
        in->stickTurn = BtlUtil_WrapAngle(atan2f(in->stickRaw[0], in->stickRaw[1]) - atan2f(in->stickRawPrev[0], in->stickRawPrev[1]));
    } else {
        in->stickTurn = 0.0f;
    }
    if (!BTL_TIMESTOP_FOR(chr)) {
        BtlInput_TickCounters(&in->count, in->held, in->pressed, in->released);
        BtlInput_TickCounters(&in->cmdCount, in->cmdHeld, in->cmdPressed, in->cmdReleased);
    }
    BtlInput_ClearFrameBits(chr);
}

/* Does nothing. */
void BtlInput_Stub(void) {
}

/* Queues a frame of input for the fighter (public form of BtlInput_RingPush). */
void BtlInput_Push(BtlInputChr *chr, u32 buttons, u32 commands, u8 *stick) {
    BtlInput_RingPush(chr, buttons, commands, stick);
}

/* Takes the oldest queued frame of input; every output pointer may be NULL. */
void BtlInput_Pop(BtlInputChr *chr, u32 *buttons, u32 *commands, u8 *stick) {
    u8 s[2];
    u32 b;
    u32 c;

    BtlInput_RingPop(chr, &b, &c, s);
    if (buttons != NULL) {
        *buttons = b;
    }
    if (commands != NULL) {
        *commands = c;
    }
    if (stick != NULL) {
        stick[0] = s[0];
        stick[1] = s[1];
    }
}

/* Returns the number of frames waiting in the ring. */
s32 BtlInput_GetQueued(BtlInputChr *chr) {
    BtlCharInput *in = &chr->input;

    return (in->ringWrite - in->ringRead + BTL_INPUT_RING) % BTL_INPUT_RING;
}

/* True when any button of mask went down this frame. */
s32 BtlInput_IsPressed(BtlInputChr *chr, u32 mask) {
    return (chr->input.pressed & mask) != 0;
}

/* True when a button of mask is down and none of mask was down last frame. */
s32 BtlInput_IsHeldNotPrev(BtlInputChr *chr, u32 mask) {
    if (chr->input.prev & mask) {
        return 0;
    }
    return (chr->input.held & mask) != 0;
}

/* True when any button of mask is down. */
s32 BtlInput_IsHeld(BtlInputChr *chr, u32 mask) {
    return (chr->input.held & mask) != 0;
}

/* True when any button of mask went up this frame. */
s32 BtlInput_IsReleased(BtlInputChr *chr, u32 mask) {
    return (chr->input.released & mask) != 0;
}

/* Frames button bit `bit` has been down. */
s32 BtlInput_GetHeldFrames(BtlInputChr *chr, s32 bit) {
    return chr->input.count.held.n[bit];
}

/* Frames button bit `bit` has been up. */
s32 BtlInput_GetNotHeldFrames(BtlInputChr *chr, s32 bit) {
    return chr->input.count.notHeld.n[bit];
}

/* Frames since button bit `bit` was last pressed. */
s32 BtlInput_GetFramesSincePress(BtlInputChr *chr, s32 bit) {
    return chr->input.count.sincePress.n[bit];
}

/* Frames since button bit `bit` was last released. */
s32 BtlInput_GetFramesSinceRelease(BtlInputChr *chr, s32 bit) {
    return chr->input.count.sinceRelease.n[bit];
}

/* Last frame's "frames since press" of button bit `bit` (on a press frame: the gap to the previous press). */
s32 BtlInput_GetPrevFramesSincePress(BtlInputChr *chr, s32 bit) {
    return chr->input.count.prevSincePress.n[bit];
}

/* True when any command of mask became set this frame. */
s32 BtlInput_IsCmdPressed(BtlInputChr *chr, u32 mask) {
    return (chr->input.cmdPressed & mask) != 0;
}

/* True when any command of mask is set. */
s32 BtlInput_IsCmdHeld(BtlInputChr *chr, u32 mask) {
    return (chr->input.cmdHeld & mask) != 0;
}

/* True when any command of mask became clear this frame. */
s32 BtlInput_IsCmdReleased(BtlInputChr *chr, u32 mask) {
    return (chr->input.cmdReleased & mask) != 0;
}

/* Frames command bit `bit` has been set. */
s32 BtlInput_GetCmdHeldFrames(BtlInputChr *chr, s32 bit) {
    return chr->input.cmdCount.held.n[bit];
}

/* Frames command bit `bit` has been clear. */
s32 BtlInput_GetCmdNotHeldFrames(BtlInputChr *chr, s32 bit) {
    return chr->input.cmdCount.notHeld.n[bit];
}

/* Last frame's "frames since set" of command bit `bit`. */
s32 BtlInput_GetCmdPrevFramesSincePress(BtlInputChr *chr, s32 bit) {
    return chr->input.cmdCount.prevSincePress.n[bit];
}

/* Sets a bit in one of the fighter's two per-frame bit sets. */
void BtlInput_SetFrameBit(BtlInputChr *chr, s32 bit, s32 set) {
    s32 byte = bit >> 3;
    s32 n = bit & 7;

    set = set != 0;
    chr->input.frameBits[set + byte * 2] |= 1 << n;
}

/* Tests a bit in one of the fighter's two per-frame bit sets. */
s32 BtlInput_TestFrameBit(BtlInputChr *chr, s32 bit, s32 set) {
    s32 byte = bit >> 3;
    s32 n = bit & 7;
    u8 mask;

    set = set != 0;
    mask = 1 << n;
    return (chr->input.frameBits[set + byte * 2] & mask) != 0;
}

/* Clears both per-frame bit sets. */
void BtlInput_ClearFrameBits(BtlInputChr *chr) {
    memset(chr->input.frameBits, 0, sizeof(chr->input.frameBits));
}

/*
 * Action input queries and stick readers: 0x1D4F30..0x1D60A0. Part of this translation unit in the original:
 * BtlInput_TestAction only compiles to the original bytes with BtlInput_IsHeld, BtlInput_IsReleased and
 * BtlInput_GetNotHeldFrames defined above it (8 branches are plain `bnez` instead of `bnezl`).
 *
 * BtlInput_TestAction(chr, id, want) is what the fighter state machine calls (166 direct call sites) to ask
 * "is action input `id` happening this frame". It first records the query in the per-frame bit sets
 * (BtlInput_SetFrameBit(chr, id, want): set 1 when want != 0, set 0 otherwise), then evaluates the condition and
 * returns it when want != 0 and its negation when want == 0. Ids outside 1..114 evaluate to false. The table
 * of ids is in include/battle/btl_char_ctl.h.
 * Side effects: ids 108..110, 113 and 114 consume a "forced command" fighter flag (0x122, 0x123, 0x124, 0x120,
 * 0x121): when the flag is set it is cleared together with flag 0x11E and the query is true whatever the pad says.
 * Ids 111 and 112 are true while flag 0x11F is set (not cleared here).
 */

/* Marks action input `id` as queried this frame, then tests it; returns the test when want != 0, its negation otherwise. */
s32 BtlInput_TestAction(BtlInputChr *chr, s32 id, s32 want) {
    s32 invert = want == 0;
    s32 result;

    BtlInput_SetFrameBit(chr, id, want);
    result = 0;
    switch (id) {
    case 1:
        if (!BtlInput_IsHeld(chr, BTLB_R3)) {
            result = BtlInput_IsHeld(chr, BTLB_DIR_MASK);
        }
        break;
    case 2:
        if (BtlInput_GetNotHeldFrames(chr, 4) < 3) {
            break;
        }
        if (BtlInput_GetNotHeldFrames(chr, 5) < 3) {
            break;
        }
        if (BtlInput_GetNotHeldFrames(chr, 6) >= 3 && BtlInput_GetNotHeldFrames(chr, 7) >= 3) {
            result = 1;
        }
        break;
    case 3:
        if (!BtlInput_IsHeld(chr, BTLB_R3)) {
            result = BtlInput_IsCmdHeld(chr, BTLC_DASH_HELD);
        }
        break;
    case 4:
        if (BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            if (fabsf(BtlInput_GetStickTurnFromFacing(chr)) > 0.78539816f) {
                result = BtlInput_IsHeldNotPrev(chr, BTLB_DIR_MASK);
            }
            if (fabsf(chr->input.stickTurn) > 1.4707963f) {
                result = 1;
            }
        }
        break;
    case 5:
        if (BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            if (fabsf(BtlInput_GetStickTurnFromFacing(chr)) > 0.78539816f) {
                result = BtlInput_IsCmdHeld(chr, BTLC_DASH_HELD);
            }
        }
        break;
    case 6:
        if (BtlInput_GetCmdNotHeldFrames(chr, 0) >= 6) {
            result = !BtlInput_IsHeld(chr, BTLB_DIR_MASK);
        }
        if (BtlInput_IsHeld(chr, BTLB_R3)) {
            result = 1;
        }
        break;
    case 7:
        if (!BtlInput_IsHeld(chr, BTLB_CHARGE)) {
            result = BtlInput_IsPressed(chr, BTLB_DASH);
        }
        break;
    case 8:
        result = BtlInput_IsPressed(chr, BTLB_ASCEND);
        break;
    case 9:
        result = BtlInput_IsPressed(chr, BTLB_ASCEND);
        break;
    case 10:
        if (!BtlInput_IsHeld(chr, BTLB_DESCEND)) {
            result = BtlInput_IsHeld(chr, BTLB_ASCEND);
        }
        break;
    case 12:
        if (!BtlInput_IsHeld(chr, BTLB_ASCEND)) {
            result = BtlInput_IsHeld(chr, BTLB_DESCEND);
        }
        break;
    case 14:
        if (!BtlInput_IsHeld(chr, BTLB_ASCEND)) {
            result = BtlInput_IsPressed(chr, BTLB_DESCEND);
        }
        break;
    case 11:
        result = !BtlInput_IsHeld(chr, BTLB_ASCEND) || BtlInput_IsHeld(chr, BTLB_DESCEND);
        break;
    case 13:
        result = !BtlInput_IsHeld(chr, BTLB_DESCEND) || BtlInput_IsHeld(chr, BTLB_ASCEND);
        break;
    case 15:
        result = BtlInput_IsPressed(chr, BTLB_ASCEND_TAP2);
        break;
    case 16:
        result = !BtlInput_IsHeld(chr, BTLB_ASCEND);
        break;
    case 17:
        result = BtlInput_IsPressed(chr, BTLB_DESCEND_TAP2);
        break;
    case 18:
        result = !BtlInput_IsHeld(chr, BTLB_DESCEND);
        break;
    case 20:
        if (!BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            result = BtlInput_IsCmdPressed(chr, BTLC_DASH_CHARGE_P);
        }
        break;
    case 21:
        if (BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            result = BtlInput_IsCmdPressed(chr, BTLC_DASH_CHARGE_P);
        }
        break;
    case 22:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P);
        break;
    case 23:
        if (!BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            result = BtlInput_IsCmdHeld(chr, BTLC_DASH_CHARGE_H);
        }
        break;
    case 24:
        if (BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            result = BtlInput_IsCmdHeld(chr, BTLC_DASH_CHARGE_H);
        }
        break;
    case 25:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P2) && BtlInput_IsCmdPressed(chr, BTLC_DIR_DOWN);
        break;
    case 26:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P2) && BtlInput_IsCmdPressed(chr, BTLC_DIR_LEFT);
        break;
    case 27:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P2) && BtlInput_IsCmdPressed(chr, BTLC_DIR_RIGHT);
        break;
    case 28:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P2) && BtlInput_IsCmdPressed(chr, BTLC_DIR_UP);
        break;
    case 30:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_LEFT);
        break;
    case 31:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_RIGHT);
        break;
    case 32:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_UP);
        break;
    case 29:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_DOWN);
        break;
    case 49:
        if (BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            if (!BtlInput_IsHeld(chr, BTLB_CHARGE)) {
                result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H);
            }
        }
        break;
    case 50:
        result = !BtlInput_IsCmdHeld(chr, BTLC_GUARD_H);
        break;
    case 51:
        result = BtlInput_IsCmdHeld(chr, BTLC_DIR_P);
        break;
    case 97:
        result = BtlInput_IsHeld(chr, BTLB_RS_LEFT);
        break;
    case 98:
        result = BtlInput_IsHeld(chr, BTLB_RS_RIGHT);
        break;
    case 19:
        result = BtlInput_IsHeld(chr, BTLB_CHARGE);
        break;
    case 34:
        result = BtlInput_IsCmdHeld(chr, BTLC_GUARD_H);
        break;
    case 35:
        result = BtlInput_IsCmdHeld(chr, BTLC_GUARD_H) && !BtlInput_IsHeld(chr, BTLB_UP) && !BtlInput_IsHeld(chr, BTLB_DOWN);
        break;
    case 36:
        result = BtlInput_IsCmdHeld(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_UP);
        break;
    case 37:
        result = BtlInput_IsCmdHeld(chr, BTLC_GUARD_H) && BtlInput_IsHeld(chr, BTLB_DOWN);
        break;
    case 38:
        result = BtlInput_IsPressed(chr, BTLB_UP) && BtlInput_IsPressed(chr, BTLB_RUSH);
        break;
    case 40:
        result = BtlInput_IsHeld(chr, BTLB_DOWN);
        break;
    case 41:
        result = BtlInput_IsHeld(chr, BTLB_UP);
        break;
    case 42:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P3);
        break;
    case 43:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_SIDE);
        break;
    case 44:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H2);
        break;
    case 45:
        if (BtlInput_IsHeld(chr, BTLB_DOWN)) {
            if (BtlInput_GetHeldFrames(chr, 11) >= 6 && BtlInput_GetHeldFrames(chr, 12) >= 6) {
                result = 1;
            }
        }
        break;
    case 46:
        if (BtlInput_IsCmdPressed(chr, BTLC_LOCKON_P)) {
            if (BtlInput_GetCmdPrevFramesSincePress(chr, 22) < BTL_TAP_FRAMES) {
                result = 1;
            }
        }
        break;
    case 47:
        if (BtlInput_IsHeld(chr, BTLB_DOWN)) {
            result = BtlInput_IsPressed(chr, BTLB_ANY_FACE);
        }
        break;
    case 48:
        if (BtlInput_IsHeld(chr, BTLB_UP)) {
            result = BtlInput_IsPressed(chr, BTLB_ANY_FACE);
        }
        break;
    case 52:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_TAP);
        break;
    case 53:
        result = BtlInput_IsCmdPressed(chr, BTLC_RUSH_HOLD6) && BtlInput_IsCmdHeld(chr, BTLC_DIR_UP);
        break;
    case 54:
        result = BtlInput_IsCmdPressed(chr, BTLC_RUSH_HOLD6) && BtlInput_IsCmdHeld(chr, BTLC_DIR_DOWN);
        break;
    case 55:
        result = BtlInput_IsCmdPressed(chr, BTLC_RUSH_HOLD6) && BtlInput_IsCmdHeld(chr, BTLC_DIR_LEFT);
        break;
    case 56:
        result = BtlInput_IsCmdPressed(chr, BTLC_RUSH_HOLD6) && BtlInput_IsCmdHeld(chr, BTLC_DIR_RIGHT);
        break;
    case 57:
        result = BtlInput_IsCmdPressed(chr, BTLC_RUSH_HOLD6) && !BtlInput_IsCmdHeld(chr, BTLC_DIR_ANY);
        break;
    case 58:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_H) && BtlInput_IsCmdHeld(chr, BTLC_DIR_UP);
        break;
    case 59:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_H) && BtlInput_IsCmdHeld(chr, BTLC_DIR_DOWN);
        break;
    case 60:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_H) && BtlInput_IsCmdHeld(chr, BTLC_DIR_LEFT);
        break;
    case 61:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_H) && BtlInput_IsCmdHeld(chr, BTLC_DIR_RIGHT);
        break;
    case 62:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_H) && !BtlInput_IsCmdHeld(chr, BTLC_DIR_ANY);
        break;
    case 63:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_NOT_H);
        break;
    case 64:
        if (!BtlInput_IsHeld(chr, BTLB_BLAST)) {
            result = BtlInput_IsPressed(chr, BTLB_RUSH);
        }
        break;
    case 65:
        result = !BtlInput_IsHeld(chr, BTLB_RUSH);
        break;
    case 66:
        if (!BtlInput_IsHeld(chr, BTLB_DIR_MASK | BTLB_RUSH)) {
            result = BtlInput_IsPressed(chr, BTLB_BLAST);
        }
        break;
    case 77:
        if (BtlInput_IsHeld(chr, BTLB_RUSH)) {
            break;
        }
        result = BtlInput_IsHeld(chr, BTLB_UP) && BtlInput_IsPressed(chr, BTLB_BLAST);
        break;
    case 78:
        if (BtlInput_IsHeld(chr, BTLB_RUSH)) {
            break;
        }
        result = BtlInput_IsHeld(chr, BTLB_DOWN) && BtlInput_IsPressed(chr, BTLB_BLAST);
        break;
    case 79:
        result = BtlInput_IsPressed(chr, BTLB_RUSH);
        break;
    case 80:
        result = BtlInput_IsPressed(chr, BTLB_BLAST);
        break;
    case 82:
        result = BtlInput_IsHeld(chr, BTLB_UP) && BtlInput_IsPressed(chr, BTLB_RUSH);
        break;
    case 83:
        result = BtlInput_IsHeld(chr, BTLB_UP) && BtlInput_IsPressed(chr, BTLB_BLAST);
        break;
    case 84:
        result = BtlInput_IsHeld(chr, BTLB_UP) && BtlInput_IsCmdPressed(chr, BTLC_GUARD_H);
        break;
    case 85:
        result = BtlInput_IsHeld(chr, BTLB_DOWN) && BtlInput_IsPressed(chr, BTLB_RUSH);
        break;
    case 86:
        result = BtlInput_IsHeld(chr, BTLB_DOWN) && BtlInput_IsPressed(chr, BTLB_BLAST);
        break;
    case 87:
        result = BtlInput_IsHeld(chr, BTLB_DOWN) && BtlInput_IsCmdPressed(chr, BTLC_GUARD_H);
        break;
    case 68:
        result = BtlInput_IsCmdHeld(chr, BTLC_BLAST_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_UP);
        break;
    case 69:
        result = BtlInput_IsCmdHeld(chr, BTLC_BLAST_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_DOWN);
        break;
    case 70:
        result = BtlInput_IsCmdHeld(chr, BTLC_BLAST_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_LEFT);
        break;
    case 71:
        result = BtlInput_IsCmdHeld(chr, BTLC_BLAST_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_RIGHT);
        break;
    case 74:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_UP);
        break;
    case 75:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_DOWN);
        break;
    case 72:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_LEFT);
        break;
    case 73:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_P) && BtlInput_IsCmdHeld(chr, BTLC_DIR_RIGHT);
        break;
    case 76:
        result = BtlInput_IsCmdHeld(chr, BTLC_RUSH_P) && !BtlInput_IsCmdHeld(chr, BTLC_DIR_ANY);
        break;
    case 92:
        if (!BtlInput_IsHeld(chr, BTLB_CHARGE)) {
            result = BtlInput_IsCmdPressed(chr, BTLC_DASH_TAP2);
        }
        break;
    case 93:
        result = BtlInput_IsCmdPressed(chr, BTLC_DASH_P4);
        break;
    case 94:
        if (BtlInput_IsHeld(chr, BTLB_CHARGE)) {
            break;
        }
        if (BtlInput_IsHeld(chr, BTLB_UP)) {
            result = BtlInput_IsPressed(chr, BTLB_BLAST);
        }
        break;
    case 95:
        if (BtlInput_IsCmdHeld(chr, BTLC_GUARD_H)) {
            result = BtlInput_IsPressed(chr, BTLB_BLAST2);
        }
        break;
    case 96:
        if (!BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H);
        }
        break;
    case 33:
    case 39:
    case 81:
        result = BtlInput_IsCmdPressed(chr, BTLC_GUARD_H);
        break;
    case 88:
        if (BtlInput_IsHeld(chr, BTLB_CHARGE | BTLB_RUSH)) {
            break;
        }
        if (BtlInput_IsReleased(chr, BTLB_BLAST)) {
            result = BtlInput_GetFramesSincePress(chr, 2) < 7;
        }
        if (BtlInput_IsHeld(chr, BTLB_BLAST)) {
            result = BtlInput_GetFramesSincePress(chr, 2) == 6;
        }
        break;
    case 89:
        if (BtlInput_IsHeld(chr, BTLB_CHARGE | BTLB_RUSH)) {
            break;
        }
        if (BtlInput_IsReleased(chr, BTLB_BLAST)) {
            result = BtlInput_GetFramesSincePress(chr, 2) < 7;
        }
        break;
    case 90:
        if (!BtlInput_IsHeld(chr, BTLB_CHARGE | BTLB_RUSH)) {
            if (BtlInput_IsHeld(chr, BTLB_BLAST)) {
                result = BtlInput_GetFramesSincePress(chr, 2) == 6;
            }
        }
        break;
    case 67:
    case 91:
        result = !BtlInput_IsHeld(chr, BTLB_BLAST);
        break;
    case 99:
        if (BtlInput_GetNotHeldFrames(chr, 15) < 30) {
            break;
        }
        if (!BtlInput_IsHeld(chr, BTLB_DIR_MASK)) {
            if (BtlInput_IsReleased(chr, BTLB_R3)) {
                result = BtlInput_GetFramesSincePress(chr, 13) < 13;
            }
        }
        break;
    case 100:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_LEFT)) {
                if (BtlInput_IsReleased(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) < 13;
                }
            }
        }
        break;
    case 101:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_UP)) {
                if (BtlInput_IsReleased(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) < 13;
                }
            }
        }
        break;
    case 102:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_RIGHT)) {
                if (BtlInput_IsReleased(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) < 13;
                }
            }
        }
        break;
    case 103:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_DOWN)) {
                if (BtlInput_IsReleased(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) < 13;
                }
            }
        }
        break;
    case 104:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_LEFT)) {
                if (BtlInput_IsHeld(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) == 12;
                }
            }
        }
        break;
    case 105:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_UP)) {
                if (BtlInput_IsHeld(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) == 12;
                }
            }
        }
        break;
    case 106:
        if (BtlInput_GetNotHeldFrames(chr, 15) >= 30) {
            if (BtlInput_IsHeld(chr, BTLB_RIGHT)) {
                if (BtlInput_IsHeld(chr, BTLB_R3)) {
                    result = BtlInput_GetFramesSincePress(chr, 13) == 12;
                }
            }
        }
        break;
    case 107:
        result = BtlInput_IsPressed(chr, BTLB_L3R3);
        break;
    case 108:
        result = BtlInput_IsCmdHeld(chr, BTLC_CHARGE_BLAST);
        if (BtlChar_TestFlag(chr, 0x122)) {
            BtlChar_ClearFlag(chr, 0x122);
            BtlChar_ClearFlag(chr, 0x11E);
            result = 1;
        }
        break;
    case 109:
        result = BtlInput_IsCmdHeld(chr, BTLC_CHARGE_BLAST_U);
        if (BtlChar_TestFlag(chr, 0x123)) {
            BtlChar_ClearFlag(chr, 0x123);
            BtlChar_ClearFlag(chr, 0x11E);
            result = 1;
        }
        break;
    case 110:
        result = BtlInput_IsCmdHeld(chr, BTLC_CHARGE_BLAST_D);
        if (BtlChar_TestFlag(chr, 0x124)) {
            BtlChar_ClearFlag(chr, 0x124);
            BtlChar_ClearFlag(chr, 0x11E);
            result = 1;
        }
        break;
    case 111:
        result = BtlInput_IsCmdHeld(chr, BTLC_SWITCH);
        if (BtlChar_TestFlag(chr, 0x11F)) {
            result = 1;
        }
        break;
    case 112:
        result = BtlInput_IsCmdHeld(chr, BTLC_UNUSED2000);
        if (BtlChar_TestFlag(chr, 0x11F)) {
            result = 1;
        }
        break;
    case 113:
        result = BtlInput_IsCmdHeld(chr, BTLC_CHARGE_GUARD);
        if (BtlChar_TestFlag(chr, 0x120)) {
            BtlChar_ClearFlag(chr, 0x120);
            BtlChar_ClearFlag(chr, 0x11E);
            result = 1;
        }
        break;
    case 114:
        result = BtlInput_IsCmdHeld(chr, BTLC_CHARGE_GUARD_U);
        if (BtlChar_TestFlag(chr, 0x121)) {
            BtlChar_ClearFlag(chr, 0x121);
            BtlChar_ClearFlag(chr, 0x11E);
            result = 1;
        }
        break;
    }
    return result ^ invert;
}

/* Returns the smoothed stick x. */
f32 BtlInput_GetStickX(BtlInputChr *chr) {
    return chr->input.stick[0];
}

/* Returns the smoothed stick y. */
f32 BtlInput_GetStickY(BtlInputChr *chr) {
    return chr->input.stick[1];
}

/* Returns the length of the smoothed stick vector. */
f32 BtlInput_GetStickLength(BtlInputChr *chr) {
    return sqrtf(chr->input.stick[0] * chr->input.stick[0] + chr->input.stick[1] * chr->input.stick[1]);
}

/* Returns the direction of the raw stick as an angle, atan2(x, -y): 0 = up, positive = right; 0 when both axes are under 0.01. */
f32 BtlInput_GetStickAngle(BtlInputChr *chr) {
    f32 x = chr->input.stickRaw[0];
    f32 y = chr->input.stickRaw[1];

    if (fabsf(x) < 0.01f && fabsf(y) < 0.01f) {
        return 0.0f;
    }
    return atan2f(x, -y);
}

/* Returns how far the stick direction is from the fighter's facing: stick angle - (heading - camera yaw), wrapped. */
f32 BtlInput_GetStickTurnFromFacing(BtlInputChr *chr) {
    return BtlUtil_WrapAngle(BtlInput_GetStickAngle(chr) - BtlAct_GetFacingRelCam(chr));
}

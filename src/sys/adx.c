#include "common.h"
#include "sys/adx.h"

/* CRI ADX */
extern void ADXM_ExecMain(void);
extern void ADXT_Stop(ADXT_HN adxt);
extern s32 ADXT_GetStat(ADXT_HN adxt);
extern void ADXT_Pause(ADXT_HN adxt, s32 sw);
extern void ADXT_SetOutVol(ADXT_HN adxt, s32 vol);
extern s32 ADXT_GetOutVol(ADXT_HN adxt);
extern void ADXT_SetOutPan(ADXT_HN adxt, s32 chan, s32 pan);
extern void ADXT_StartFname(ADXT_HN adxt, char *fname);
extern void ADXT_SetOutputMono(s32 flag);

/* game */
extern f32 Mathf_Sin(f32 angle);          /* sinf of the angle wrapped to [-pi, pi] */
extern s32 BtlScript_IsSlotBusy(s32 voice, s32 kind); /* D_00334788[voice][kind] != 0: the voice channel is reserved */

#define ADX_CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))

extern AdxPlayer gAdxPlayerTbl[];
extern s32 gAdxChannelGainTbl[];
extern AdxSaveView *gSaveData;

#ifdef PORT
/* Tag Team (owner's decision R5): fighters 2 / 3 get voice players of their own, channels 6 / 7 after the game's six
   (gAdxPlayerTbl is the game's data table, 6 entries; these two live here). Created by File_InitAdx only with Tag Team
   on (their work areas outside the game heap); adxt NULL otherwise, and their voices then go to their team's player
   as before (ADX_VOICE_CH). Their gain is the voice players' (0x46). */
/* (part 130, the 3 vs 3) four of them: channels 6..9 for fighters 2..5; 8 / 9 made only for a 3 vs 3 (file.c). */
AdxPlayer gPortAdxVoice23[4];
#define ADX_P(ch) (*((ch) >= ADX_PLAYER_COUNT ? &gPortAdxVoice23[(ch) - ADX_PLAYER_COUNT] : &gAdxPlayerTbl[ch]))
#define ADX_GAIN(ch) gAdxChannelGainTbl[(ch) >= ADX_PLAYER_COUNT ? ADX_CH_VOICE0 + ((ch) & 1) : (ch)] /* (6 / 8 -> 4, 7 / 9 -> 5) */
static s32 ADX_VOICE_CH(s32 voice) {
    if (voice >= 2 && (voice > 5 || gPortAdxVoice23[voice - 2].adxt == NULL)) {
        voice &= 1;
    }
    return voice + ADX_CH_VOICE0;
}
#else
#define ADX_P(ch) gAdxPlayerTbl[ch]
#define ADX_GAIN(ch) gAdxChannelGainTbl[ch]
#define ADX_VOICE_CH(voice) ((voice) + ADX_CH_VOICE0)
#endif

/* Converts a 0..0x80 volume to the ADXT output level (0.1 dB units, 0 = full, -960 = mute), applying the channel gain and the volume option. */
s32 Adx_CalcOutVol(s32 ch, s32 vol) {
    s32 kind;
    s32 v;

    switch (ch) {
    case ADX_CH_BGM:
    case ADX_CH_MAP:
        kind = ADX_OPT_VOL_MUSIC;
        break;
    default:
        kind = ADX_OPT_VOL_VOICE;
        break;
    }
    vol = vol * ADX_GAIN(ch) * gSaveData->volume[kind];
    vol = vol / ADX_VOL_DIVISOR;
    v = ADX_CLAMP(vol, 0, ADX_VOL_MAX);
    vol = v;
    if (vol == 0) {
        vol = ADX_OUTVOL_MUTE;
    } else {
        f32 s = Mathf_Sin((ADX_VOL_MAX - vol) * 0.0078125f);

        vol = s * s * 0.28f * -960.0f;
    }
    return vol;
}

/* Converts a -0x40..0x40 pan to the ADXT range: (pan - 1) / 4, i.e. -16..15 with 0 at the centre. */
s32 Adx_ConvPan(s32 pan) {
    s32 p = ADX_CLAMP(pan, -ADX_PAN_MAX, ADX_PAN_MAX);

    pan = p;
    return (pan - 1) / 4;
}

/* Linear 0..0x80 volume after the channel gain and the volume option (unused). */
s32 Adx_CalcVolume(s32 ch, s32 vol) {
    s32 kind;
    s32 v;

    switch (ch) {
    case ADX_CH_BGM:
    case ADX_CH_MAP:
        kind = ADX_OPT_VOL_MUSIC;
        break;
    default:
        kind = ADX_OPT_VOL_VOICE;
        break;
    }
    vol = vol * ADX_GAIN(ch) * gSaveData->volume[kind];
    vol = vol / ADX_VOL_DIVISOR;
    v = ADX_CLAMP(vol, 0, ADX_VOL_MAX);
    vol = v;
    return vol;
}

/* Unused stub that returns 0. */
s32 Adx_Stub265720(void) {
    return 0;
}

/* Stops all six players and blocks until every one reports ADXT_STAT_STOP. */
void Adx_StopAll(void) {
    s32 i;
    s32 done;

    Adx_ResumeSeVoice();
    for (i = 0; i < ADX_PLAYER_COUNT; i++) {
        Adx_Stop(i);
    }
#ifdef PORT
    for (i = 0; i < 4; i++) { /* (part 130: 4 / 5's too) */
        if (gPortAdxVoice23[i].adxt != NULL) {
            ADXT_Stop(gPortAdxVoice23[i].adxt);
        }
    }
#endif
    while (1) {
        done = 1;
        for (i = 0; i < ADX_PLAYER_COUNT; i++) {
            if (Adx_GetStat(i) != ADXT_STAT_STOP) {
                done = 0;
                break;
            }
        }
        if (done) {
            break;
        }
        ADXM_ExecMain();
    }
}

/* Pauses the two SE and the two voice players (music keeps playing). */
void Adx_PauseSeVoice(void) {
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_SE0].adxt, 1);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_SE1].adxt, 1);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_VOICE0].adxt, 1);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_VOICE1].adxt, 1);
#ifdef PORT
    if (gPortAdxVoice23[0].adxt != NULL) {
        ADXT_Pause(gPortAdxVoice23[0].adxt, 1);
        ADXT_Pause(gPortAdxVoice23[1].adxt, 1);
    }
    if (gPortAdxVoice23[2].adxt != NULL) { /* (part 130) */
        ADXT_Pause(gPortAdxVoice23[2].adxt, 1);
        ADXT_Pause(gPortAdxVoice23[3].adxt, 1);
    }
#endif
}

/* Resumes the two SE and the two voice players. */
void Adx_ResumeSeVoice(void) {
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_SE0].adxt, 0);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_SE1].adxt, 0);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_VOICE0].adxt, 0);
    ADXT_Pause(gAdxPlayerTbl[ADX_CH_VOICE1].adxt, 0);
#ifdef PORT
    if (gPortAdxVoice23[0].adxt != NULL) {
        ADXT_Pause(gPortAdxVoice23[0].adxt, 0);
        ADXT_Pause(gPortAdxVoice23[1].adxt, 0);
    }
    if (gPortAdxVoice23[2].adxt != NULL) { /* (part 130) */
        ADXT_Pause(gPortAdxVoice23[2].adxt, 0);
        ADXT_Pause(gPortAdxVoice23[3].adxt, 0);
    }
#endif
}

/* Starts file `id` on a player with the given volume and pan; a voice channel that is reserved is left alone. */
void Adx_Play(s32 ch, s32 id, s32 vol, s32 pan) {
#ifdef PORT
    {   /* BT3_TRACE_VOICE (testing): a voice stream asked for, and the script reservations that can drop it */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (ch >= ADX_CH_VOICE0 && getenv("BT3_TRACE_VOICE") != NULL) {
            printf("bt3: voice: adx channel %d file %#x vol %d, script slots %d %d %d %d%c", (int)ch, (unsigned)id, (int)vol,
                   (int)BtlScript_IsSlotBusy(0, 0), (int)BtlScript_IsSlotBusy(0, 1), (int)BtlScript_IsSlotBusy(1, 0),
                   (int)BtlScript_IsSlotBusy(1, 1), 10);
        }
    }
#endif
    switch (ch) {
    case ADX_CH_VOICE0:
        if (BtlScript_IsSlotBusy(0, 0)) {
            return;
        }
        if (BtlScript_IsSlotBusy(0, 1)) {
            return;
        }
        break;
    case ADX_CH_VOICE1:
        if (BtlScript_IsSlotBusy(1, 0)) {
            return;
        }
        if (BtlScript_IsSlotBusy(1, 1)) {
            return;
        }
        break;
#ifdef PORT
    case ADX_PLAYER_COUNT:     /* (fighter 2's player: its team's script reservations) */
    case ADX_PLAYER_COUNT + 1: /* (fighter 3's) */
    case ADX_PLAYER_COUNT + 2: /* (part 130: fighter 4's) */
    case ADX_PLAYER_COUNT + 3: /* (fighter 5's) */
        if (BtlScript_IsSlotBusy(ch & 1, 0) || BtlScript_IsSlotBusy(ch & 1, 1)) {
            return;
        }
        break;
#endif
    }
#ifdef PORT
    {   /* BT3_SND_VERBOSE (testing): every stream started on a voice player */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (ch >= ADX_CH_VOICE0 && getenv("BT3_SND_VERBOSE") != NULL) {
            s32 k, st[6];
            for (k = 0; k < 6; k++) { /* (the six voice players' state as this one starts: 3 = playing; part 130: 6) */
                st[k] = (k < 2 || gPortAdxVoice23[k - 2].adxt != NULL) ? (s32)ADXT_GetStat(ADX_P(ADX_CH_VOICE0 + k).adxt) : -1;
            }
            printf("bt3: adx: voice channel %d file %#x (voice players now %d %d %d %d %d %d)%c", (int)ch, (unsigned)id,
                   (int)st[0], (int)st[1], (int)st[2], (int)st[3], (int)st[4], (int)st[5], 10);
        }
    }
#endif
    Adx_SetPan(ch, pan, pan);
    Adx_SetVolume(ch, vol);
    ADXT_Pause(ADX_P(ch).adxt, 0);
    File_StartAdxById(ADX_P(ch).adxt, id);
}

/* Stops a player. */
void Adx_Stop(s32 ch) {
    ADXT_Stop(ADX_P(ch).adxt);
}

/* Starts file `id` on a player in the paused state (Adx_Resume lets it out). */
void Adx_PlayPaused(s32 ch, s32 id, s32 vol, s32 pan) {
    Adx_SetPan(ch, pan, pan);
    Adx_SetVolume(ch, vol);
    ADXT_Pause(ADX_P(ch).adxt, 1);
    File_StartAdxById(ADX_P(ch).adxt, id);
}

/* Like Adx_PlayPaused, for a file given by name instead of AFS id (the movie soundtracks). */
void Adx_PlayFilePaused(s32 ch, char *fname, s32 vol, s32 pan) {
    Adx_SetPan(ch, pan, pan);
    Adx_SetVolume(ch, vol);
    ADXT_Pause(ADX_P(ch).adxt, 1);
    ADXT_StartFname(ADX_P(ch).adxt, fname);
}

/* Takes a player out of pause. */
void Adx_Resume(s32 ch) {
    ADXT_Pause(ADX_P(ch).adxt, 0);
}

/* Sets a player's volume (0..0x80, before channel gain and option). */
void Adx_SetVolume(s32 ch, s32 vol) {
    ADXT_HN adxt = ADX_P(ch).adxt;

    ADXT_SetOutVol(adxt, Adx_CalcOutVol(ch, vol));
}

/* Returns a player's ADXT status. */
s32 Adx_GetStat(s32 ch) {
    return ADXT_GetStat(ADX_P(ch).adxt);
}

/* Returns 1 when a player is stopped or has reached the end of its stream. */
s32 Adx_IsStopped(s32 ch) {
    s32 stopped;

    switch (Adx_GetStat(ch)) {
    case ADXT_STAT_STOP:
    case ADXT_STAT_PLAYEND:
        stopped = 1;
        break;
    default:
        stopped = 0;
        break;
    }
    return stopped;
}

/* Sets the pan of both output channels of a player (-0x40..0x40 each). */
void Adx_SetPan(s32 ch, s32 pan0, s32 pan1) {
    ADXT_SetOutPan(ADX_P(ch).adxt, 0, Adx_ConvPan(pan0));
    ADXT_SetOutPan(ADX_P(ch).adxt, 1, Adx_ConvPan(pan1));
}

/* One fade-out step: lowers a player's output level by 12 dB until it reaches mute. */
void Adx_FadeOutStep(s32 ch) {
    s32 min = ADX_OUTVOL_MUTE;
    s32 vol = ADXT_GetOutVol(ADX_P(ch).adxt);

    if (vol > min) {
        vol -= ADX_FADE_STEP;
        if (vol < ADX_OUTVOL_MUTE) {
            vol = ADX_OUTVOL_MUTE;
        }
        ADXT_SetOutVol(ADX_P(ch).adxt, vol);
    }
}

/* Switches every ADXT player between mono and stereo output. */
void Adx_SetMono(s32 mono) {
    ADXT_SetOutputMono(mono != 0);
}

/* Plays music file `id` on the BGM player. */
void Bgm_PlayEx(s32 id, s32 vol, s32 pan) {
    Adx_Play(ADX_CH_BGM, id, vol, pan);
}

/* Plays music file `id` at the default music volume, centred. */
void Bgm_Play(s32 id) {
    Bgm_PlayEx(id, 0x40, 0);
}

/* Stops the BGM player. */
void Bgm_Stop(void) {
    Adx_Stop(ADX_CH_BGM);
}

/* Sets the BGM volume. */
void Bgm_SetVolume(s32 vol) {
    Adx_SetVolume(ADX_CH_BGM, vol);
}

/* ADXT status of the BGM player. */
s32 Bgm_GetStat(void) {
    return Adx_GetStat(ADX_CH_BGM);
}

/* Returns 1 when the BGM player is stopped or finished. */
s32 Bgm_IsStopped(void) {
    return Adx_IsStopped(ADX_CH_BGM);
}

/* One fade-out step of the BGM player. */
void Bgm_FadeOutStep(void) {
    Adx_FadeOutStep(ADX_CH_BGM);
}

/* Plays file `id` on the second music player ("MAP"). */
void MapBgm_PlayEx(s32 id, s32 vol, s32 pan) {
    Adx_Play(ADX_CH_MAP, id, vol, pan);
}

/* Plays file `id` on the "MAP" player at the default music volume, centred. */
void MapBgm_Play(s32 id) {
    MapBgm_PlayEx(id, 0x40, 0);
}

/* Stops the "MAP" player. */
void MapBgm_Stop(void) {
    Adx_Stop(ADX_CH_MAP);
}

/* Sets the "MAP" player volume. */
void MapBgm_SetVolume(s32 vol) {
    Adx_SetVolume(ADX_CH_MAP, vol);
}

/* ADXT status of the "MAP" player. */
s32 MapBgm_GetStat(void) {
    return Adx_GetStat(ADX_CH_MAP);
}

/* Returns 1 when the "MAP" player is stopped or finished. */
s32 MapBgm_IsStopped(void) {
    return Adx_IsStopped(ADX_CH_MAP);
}

/* One fade-out step of the "MAP" player. */
void MapBgm_FadeOutStep(void) {
    Adx_FadeOutStep(ADX_CH_MAP);
}

/* Plays line `line` of character `chara` on voice player `voice`, from the voice set chosen in the options. */
void Voice_PlayCharaEx(s32 voice, s32 chara, s32 line, s32 vol, s32 pan) {
    s32 id;

    if (gSaveData->flags & SAVE_FLAG_ALT_VOICE) {
        id = VOICE_CHARA_BASE_ALT + (chara * VOICE_CHARA_LINES + line);
    } else {
        id = VOICE_CHARA_BASE + (chara * VOICE_CHARA_LINES + line);
    }
    Adx_Play(ADX_VOICE_CH(voice), id, vol, pan);
}

/* Plays a character voice line at full volume, centred. */
void Voice_PlayChara(s32 voice, s32 chara, s32 line) {
    Voice_PlayCharaEx(voice, chara, line, ADX_VOL_MAX, 0);
}

/* Plays file `id` on voice player `voice` (0 or 1). */
void Voice_Play(s32 voice, s32 id, s32 vol, s32 pan) {
    Adx_Play(ADX_VOICE_CH(voice), id, vol, pan);
}

/* Plays file `id` on a voice player at full volume, centred. */
void Voice_PlayDefault(s32 voice, s32 id) {
    Voice_Play(voice, id, ADX_VOL_MAX, 0);
}

/* Starts file `id` on a voice player in the paused state. */
void Voice_PlayPaused(s32 voice, s32 id, s32 vol, s32 pan) {
    Adx_PlayPaused(ADX_VOICE_CH(voice), id, vol, pan);
}

/* Starts file `id` paused on a voice player at full volume, centred. */
void Voice_PlayPausedDefault(s32 voice, s32 id) {
    Voice_PlayPaused(voice, id, ADX_VOL_MAX, 0);
}

/* Takes a voice player out of pause. */
void Voice_Resume(s32 voice) {
    Adx_Resume(ADX_VOICE_CH(voice));
}

/* Stops a voice player. */
void Voice_Stop(s32 voice) {
    Adx_Stop(ADX_VOICE_CH(voice));
}

/* ADXT status of a voice player. */
s32 Voice_GetStat(s32 voice) {
    return Adx_GetStat(ADX_VOICE_CH(voice));
}

/* Returns 1 when a voice player is stopped or finished. */
s32 Voice_IsStopped(s32 voice) {
    return Adx_IsStopped(ADX_VOICE_CH(voice));
}

/* One fade-out step of a voice player. */
void Voice_FadeOutStep(s32 voice) {
    Adx_FadeOutStep(ADX_VOICE_CH(voice));
}

/* Plays file `id` on streamed-SE player `se` (0 or 1). */
void StreamSe_Play(s32 se, s32 id, s32 vol, s32 pan) {
    Adx_Play(se + ADX_CH_SE0, id, vol, pan);
}

/* Plays file `id` on a streamed-SE player at volume 0x40, centred. */
void StreamSe_PlayDefault(s32 se, s32 id) {
    StreamSe_Play(se, id, 0x40, 0);
}

/* Starts file `id` on a streamed-SE player in the paused state. */
void StreamSe_PlayPaused(s32 se, s32 id, s32 vol, s32 pan) {
    Adx_PlayPaused(se + ADX_CH_SE0, id, vol, pan);
}

/* Starts file `id` paused on a streamed-SE player at volume 0x40, centred. */
void StreamSe_PlayPausedDefault(s32 se, s32 id) {
    StreamSe_PlayPaused(se, id, 0x40, 0);
}

/* Takes a streamed-SE player out of pause. */
void StreamSe_Resume(s32 se) {
    Adx_Resume(se + ADX_CH_SE0);
}

/* Stops a streamed-SE player. */
void StreamSe_Stop(s32 se) {
    Adx_Stop(se + ADX_CH_SE0);
}

/* ADXT status of a streamed-SE player. */
s32 StreamSe_GetStat(s32 se) {
    return Adx_GetStat(se + ADX_CH_SE0);
}

/* Returns 1 when a streamed-SE player is stopped or finished. */
s32 StreamSe_IsStopped(s32 se) {
    return Adx_IsStopped(se + ADX_CH_SE0);
}

/* One fade-out step of a streamed-SE player. */
void StreamSe_FadeOutStep(s32 se) {
    Adx_FadeOutStep(se + ADX_CH_SE0);
}

#ifdef PORT
/* Phase 1, sub-step 6b (part 59, the owner's request): a fighter stopped by another fighter's pre-cinematic (a power's, a
   transformation's) has its sounds paused with it, so that a connection cinematic stopped in the middle resumes with its
   voice and sounds still on its animation. Bit f of `frozen`: fighter f is stopped by a pre-cinematic (BtlChars_UpdateFreeze,
   Tag Team only; 0 otherwise). Paused: the fighter's voice player and its own sample bank (fighters 2 / 3: 0x40 / 0x80 when
   loaded, else the team's 0x10 / 0x20), each only when EVERY fighter using it is stopped (a shared one keeps playing for
   the one who is not). The common banks 4 / 8 (hits, explosions of everybody) are not paused. Presentation only: it
   follows the game's freeze, nothing of the fight reads it. The pause of a voice player is set again every frame (the
   battle's pause menu resumes all of them when it closes). */
extern void Snd_SetPause(s32 mask, s32 on);
extern s32 Snd_IsBankLoaded(u32 mask);
extern char *getenv(const char *);
extern int printf(const char *, ...);
void Adx_PortFreezeAudio(s32 frozen, s32 fighters) {
    static s32 sBanks; /* banks this paused */
    static s32 sVoices; /* voice channels this paused (bit = channel) */
    s32 users[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};   /* per voice channel: fighters using it (part 130: 10) */
    s32 bankUsers[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; /* per bank bit 0x10..0x200 (index 4..9) */
    s32 voices = 0, banks = 0, f, c;

    for (f = 0; f < fighters && f < 6; f++) { /* (part 130: fighters 4 / 5, banks 0x100 / 0x200 = 8 / 9) */
        s32 bank = f >= 2 && Snd_IsBankLoaded(0x40u << (f - 2)) ? 6 + (f - 2) : 4 + (f & 1);
        users[ADX_VOICE_CH(f)] |= 1 << f;
        bankUsers[bank] |= 1 << f;
    }
    for (c = 0; c < 10; c++) {
        if (users[c] != 0 && (users[c] & frozen) == users[c]) {
            voices |= 1 << c;
        }
        if (bankUsers[c] != 0 && (bankUsers[c] & frozen) == bankUsers[c]) {
            banks |= 1 << c;
        }
    }
    for (c = ADX_CH_VOICE0; c < 10; c++) {
        if (((voices | sVoices) >> c) & 1) {
            if ((c < ADX_PLAYER_COUNT || gPortAdxVoice23[c - ADX_PLAYER_COUNT].adxt != NULL) && ADX_P(c).adxt != NULL) {
                ADXT_Pause(ADX_P(c).adxt, (voices >> c) & 1);
            }
        }
    }
    if ((voices != sVoices || banks != sBanks) && getenv("BT3_TRACE_SEQ") != NULL) { /* (testing) */
        printf("bt3: freeze audio: fighters %d, voice channels paused %x, banks paused %x%c", (int)frozen, (unsigned)voices,
               (unsigned)banks, 10);
    }
    sVoices = voices;
    if (banks & ~sBanks) {
        Snd_SetPause(banks & ~sBanks, 1);
    }
    if (sBanks & ~banks) {
        Snd_SetPause(sBanks & ~banks, 0);
    }
    sBanks = banks;
}
#endif

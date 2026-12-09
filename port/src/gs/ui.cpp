// The settings window of the PC build: Dear ImGui over the finished picture. F1 opens and closes it, or START + SELECT
// of a controller, or the key and button of its Controls list (gs_input.c: PortInput_Hotkey).
// Everything it shows lives elsewhere (ui.h): the renderer's settings in gs_gpu.c, the bindings in gs_input.c.
// It runs on the render thread, which owns the window and its events.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h> // (part 200: the Lab slots' dates)
#include <algorithm> // (part cfg: std::sort, the ping's median)
#include <deque>         // (part idioma102: the window's lines in the chosen language)
#include <string>
#include <unordered_map>
#include <vector>
#include "imgui.h"
#include "imgui_internal.h" // ImGuiTabBar: the settings window as wide as its tabs
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"
#include "imgui_impl_opengl3.h"
#include "ui.h"
#include "namefont.h"
#include "../port_release.h"
#include "menu_text.h"
#include "menu_translation.h"
#include "../quit_dialog.h"
#include "net_chat.h"
#include "net_lobby.h"
#include "net_update.h"

static int sMeter = -1; // the meter (frame rate, connection): -1 not read yet
static bool meter_on(void);
static int sShowFps = -1, sShowPing = -1, sStatsCorner = -1, sPingCompact = -1; // (part cfg) the FPS / ping box: -1 not read yet
static void stats_read(void);
static int sGL; // 1: the OpenGL back end draws the window (ImGui's OpenGL3 backend, no SDL GPU device)
static char sGpuName[256];

extern "C" {
extern volatile int gPortNetMenuRequest;
extern float gPortExitFade;   // gs/net.c (part randsel): the online exit fade, 0..1
extern int gPortExitFadeDir;  // ... its way: 1 out, -1 in, 0 still
void Port_NetOptions(int rollback, int delay); // gs/net.c
void Port_NetRulesSet(int type, int dp, int time); // gs/net.c: the host's battle type, DP limit row, time limit
void Port_NetSpeedSet(int percent);                // ... and the match's speed, 100..200 (set before the rules)
int Port_NetSpeedStandard(void);                   // what a quick match runs at
void Port_NetNameSet(const char *name);         // gs/net.c: this player's name for the match
int Port_IsWide(void);                         // plat_stub.c: the picture is wider than 4:3
int Port_AspectMilli(void);
extern "C" int gPortTboTyping;                     // gs_input.c: a keypad of Tenkaichi Budokai Online takes text
extern "C" int PortInput_TboEvent(const SDL_Event *ev);
extern "C" void PortInput_TboClipboard(void);      // ... and its "Copy Code": onto the clipboard, from this thread
int Port_GameMode(void);                       // a11y_game.c: the game's progress mode (4 the main menu, 80 the port's screens)
const char *Port_OnlineBlocked(void);          // gs/net.c: an update is under way, no new online session (the line), or NULL
int Lobby_Active(void);                        // gs/net_lobby.c: this copy is in a lobby
int Port_Menus43(void);                       // plat_stub.c: the menus are shown at 4:3 in a wider picture
int Port_LateInput(void);                     // plat_stub.c: "Low input lag", the blanks are waited for before the pad read
void Port_LateInputSet(int on);
void Port_Menus43Set(int on);
int Port_MenusWide(void);                     // plat_stub.c: the menu layout "Widescreen" (beta)
void Port_MenusWideSet(int on);
int Port_HudLayout(void);                      // gs_draw.c: 2 = the HUD is about the middle of the screen
int GsDraw_HudShown(void);                     // ... and 1 while the game is drawing the HUD's side panels
const char *Port_NetName(int player);          // the name of the player of side 0 or 1 ("" outside a match)
int Port_HudSwap(void);                        // the two sides of the HUD are in each other's places on this copy
int Port_NetActive(void);
int Port_NetWatching4(void);                    // gs/net.c (part espect12b): this copy watches a session of 4
int Port_NetMe(void);                          // gs/net.c: this copy's side, 0 or 1
void *BtlChar_FindByObjId(int objId);          // the game: the fighter of a side, NULL outside a fight
int Port_NetStats(int *out);                   // gs/net.c: the meter's numbers of an online match
int Relay4_PingMs(void);                       // gs/net_relay4.c (part cfg): the worst link's round trip, session of 4
int Relay4_On(void);
int Port_LobbyOther(void);
extern unsigned gPortLiveBlanks;               // plat_stub.c: vertical blanks the game has gone through
int Port_RollCan(void);                        // gs/state.c
const char *Port_FileRoot(void);               // plat_file.c: the game's data folder
unsigned GsGl_StripTexture(const void *rgba, int w, int h); // gs_gl.c
void GsGl_StripTextureFree(unsigned id);
const char *PortStages_Dir(void);                          // plat_stages.c
const char *PortStages_Name(int index);
int PortStages_Count(void);
const char *PortSongs_Dir(void);                           // plat_songs.c
const char *PortSongs_Name(int index);
int PortSongs_Count(void);
int Port_Setting(const char *name, int def);   // plat_settings.c
void Port_SettingSave(const char *name, int value);
void Port_SettingText(const char *name, const char *def, char *out, int size);
void Port_SettingTextSave(const char *name, const char *value);
void Port_SettingsWrite(void);
int Port_ClashSquare(void);                    // gs_input.c: Square counts as a direction in clashes
void Port_ClashSquareSet(int on);
int Port_ClashSquareX(void);                   // what a press is worth, in quarters of a point (4, 6, 7, 8)
void Port_ClashSquareXSet(int quarters);
extern unsigned gGsFrame;                      // gs_core.c: the game frames walked so far (one per picture the game made)
extern int gsInterp;                           // gs_draw.c: in-between pictures on (1) / off (0); -1 before the first frame
void Port_SettingsWrite(void);
int Port_LobbyStartCode(int host, const char *code);         // gs/net.c: a code of the matchmaking service (a lobby's)
int Port_LobbyStartQuick(int queue);                         // a quick match: 0 single, 1 team, 2..4 DP battle of 10 / 15 / 20
void Port_LobbyQueuesAsk(void);                              // asks the service how many wait in each queue
void Port_LobbyHelloAsk(void);                               // asks it whether this release is new enough
int Port_LobbyRelease(int *min, int *latest);                // this release's number; the oldest let in and the newest (0: not known)
int Port_LobbyQueueWaiting(int queue);                       // ... as last heard, -1 if not known
const char *Port_LobbyCode(void);                            // the host's room code, "" until it is known
const char *Port_LobbyError(void);                           // why the matchmaking failed (state -3)
int Port_LobbyRelayed(void);                                 // the other player was reached through the relay
int Port_LobbyPoll(void);
int Port_LobbyCheckingData(void);                           // a start waits for this game's gameplay fingerprint
const char *Port_LobbyQuickRefusal(void);                   // why no quick match: NULL none, "" data being checked
void Port_LobbyCancel(void);
void Port_LobbyLaunch(void);
int Port_NetSpectating(void);                                // this copy watches a match
void Port_NetSpecLeave(void);                                // ... stop watching (at the game's next blank)
void Port_NetSpecViewSet(int view);                          // ... 0 player 1's view, 1 player 2's, 2 both (split)
int Port_NetSpecView(void);
int Port_NetSpecStatus(int *out);                            // ... catching up (%), waiting, desync blank
int Port_NetWatchers(void);                                  // how many watch this match (the players)
const char *Port_NetWatcher(int i);                          // ... their names
}
static bool sReady, sOpen;
static MenuTranslationOption sLanguages[256];
static int sLanguageCount, sLanguageChoice;
static bool sLanguageRestartPending;

// ---- (part idioma102) the settings window in the chosen language ----
// Every line of F1 is looked up by its English in the port catalog's "f1/" lines (port/<locale>.json, the same file as
// the online menus' lines: MenuTranslation_F1), English when there is none; port/tools/tbo_strings.py collects them
// from T("..."), TL("...") and N_("...") in this file and the files of its tabs. With English (no "f1/" lines) every
// call gives back the very pointer it was given: the window is exactly as before. The language does not change in a
// run (F1 > UI > Language restarts the game), so a line is looked up once and kept (by its address; the text is
// compared too, so a buffer whose text changes is looked up again).
//   T(text):   a line that is shown as it is (Text, tooltips, a combo's preview); printf's %d / %s are kept by the
//              catalog's check (a translation that loses one is not used).
//   TL(label): a widget's label: ImGui takes it for the widget's id too, so a translated label keeps the English as
//              its id ("Vídeo###Video"); a "##id" part of the English is not translated and is kept in that id.
//   TA(items, n): a combo's list of N_() lines.
static int sTrOn = -1; // -1 not known yet (the catalog not loaded), 0 English, 1 the chosen language's lines
static bool tr_on(void) {
    if (sTrOn < 0) {
        if (MenuTranslation_Locale() == NULL) {
            return false;
        }
        sTrOn = MenuTranslation_F1Count() > 0 ? 1 : 0;
    }
    return sTrOn > 0;
}
struct TrSeen {
    std::string en;
    const char *out;
};
static const char *T(const char *en) {
    static std::unordered_map<const void *, TrSeen> seen;
    if (en == NULL || en[0] == '\0' || !tr_on()) {
        return en;
    }
    auto it = seen.find(en);
    if (it != seen.end() && it->second.en == en) {
        return it->second.out;
    }
    const char *t = MenuTranslation_F1(en);
    TrSeen &s = seen[en];
    s.en = en;
    s.out = t != NULL ? t : en;
    return s.out;
}
static const char *TL(const char *en) {
    static std::unordered_map<const void *, TrSeen> seen;
    static std::deque<std::string> made; // (stable addresses)
    if (en == NULL || en[0] == '\0' || !tr_on()) {
        return en;
    }
    auto it = seen.find(en);
    if (it != seen.end() && it->second.en == en) {
        return it->second.out;
    }
    const char *hash = strstr(en, "##");
    std::string shown = hash != NULL ? std::string(en, (size_t)(hash - en)) : std::string(en);
    const char *t = shown.empty() ? NULL : MenuTranslation_F1(shown.c_str());
    TrSeen &s = seen[en];
    s.en = en;
    if (t == NULL) {
        s.out = en;
    } else {
        made.push_back(std::string(t) + (hash != NULL && strncmp(hash, "###", 3) == 0 ? std::string(hash) : "###" + std::string(en)));
        s.out = made.back().c_str();
    }
    return s.out;
}
// (the files of the window's other tabs: gs/mods_ui.cpp)
const char *Ui_Tr(const char *en) { return T(en); }
const char *Ui_TrLabel(const char *en) { return TL(en); }
static const char *const *TA(const char *const *items, int n) {
    static std::unordered_map<const void *, std::vector<const char *>> seen;
    if (!tr_on()) {
        return items;
    }
    std::vector<const char *> &v = seen[items];
    if ((int)v.size() != n) {
        v.resize((size_t)n);
        for (int i = 0; i < n; i++) {
            v[(size_t)i] = T(items[i]);
        }
    }
    return v.data();
}
static bool sNet;                              // the open window is the online screen (Dragon Net Battle), not the settings
// A spectator's own pause menu is the game's (src/menu/port_tbo.c, PortTbo_SpecDraw): Esc, or the test's moment, asks
// for it here; the controller's START and the key bound to it reach it through the pad.
extern "C" volatile int gPortSpecMenuAsk;
volatile int gPortSpecMenuAsk;
extern "C" void Port_UiNotice(const char *text);
extern "C" int Bt3TagTeam_AssistPromptView(int v); // (part 83: the clash assist prompt)
extern "C" const char *Bt3TagTeam_RevivePromptView(int v, int *warn); extern "C" int BtlScene_IsSingleView(void), Port_BattleQuadrants(void); extern "C" float Hud_PortReviveBreath(void); // (part 114) // (part 94: the ally revive's prompt / refusal)
extern "C" int Bt3TagTeam_FusionTimerView(int v); // (part 97: the fusion's countdown)
extern "C" int Bt3TtRec_ViewerText(char *text, int size, int *oosTick); // (part 151: the replay viewer's line, bt3_ttrec.c)
extern "C" int PortTas_Text(char *text, int size); // (part 174: the TAS tools' line, gs/tas.c)
extern "C" int PortTrainer_Text(char *out, int size); // (part 206, testing: BT3_TRAINER, port/src/bt3_trainer.c)
extern "C" int PortTrainer_Status(char *out, int size); // (part 213, testing: the scenario runner's line, bt3_trainer.c)
extern "C" int PortTrainer_Shown(void); // (part 213: either trainer line may be up)
// (part 175) the TAS panel's side of gs/tas.c
extern "C" int PortTas_NetEver(void), PortTas_Option(void), PortTas_Speed(void), PortTas_SpeedPercent(void), PortTas_CurrentSlot(void);
extern "C" void PortTas_OptionSet(int on), PortTas_SpeedSet(int percent, int write);
extern "C" int PortTas_SlotInfo(int k, int *clock);
static bool sTasOpen, sTasFocus; // (part 175) the TAS panel (Ctrl+Shift+F1) is up; it was just opened (on top of the settings window)
static bool sTasScan;            // (part 183) the movies' folder is read again (the panel was just opened)
// (part 200, S4) the slots' list, the configurable keys, Open movie's Delete / Rename (gs/tas.c)
extern "C" int PortTas_SlotDetail(int k, int *clock, long long *saved, char *who, int size);
extern "C" void PortTas_SlotSelect(int k), PortTas_SlotAct(int what);
extern "C" int PortTas_KeyCount(void), PortTas_KeyGet(int a), PortTas_KeySet(int a, int v, char *why, int size);
extern "C" int PortTas_KeyTaken(int a, int v, char *why, int size), PortTas_KeyClash(int a, char *why, int size);
extern "C" const char *PortTas_KeyLabel(int a);
extern "C" void PortTas_KeyName(int v, char *out, int size), PortTas_KeysDefault(void);
extern "C" int PortTas_MovieDelete(int i, char *why, int size), PortTas_MovieRename(int i, const char *base, char *why, int size);
extern "C" int PortTas_MovieOpBusy(void);
extern "C" int gPortLabTyping; // gs_input.c: no key is the game's while the panel takes one
static int sTasCapture = -1;     // (part 200) the Lab action whose key is being taken ("click, press the key"), -1 none
static char sTasKeyMsg[200];     // (part 200) the Keys tab's last line (taken / refused / cancelled)
static bool sTasKeyBad;          // (its colour: refused)
static bool sTasRenaming;        // (part 200) Open movie's Rename takes a name (the keyboard is the panel's)
// (part 202) the Macros tab (gs/tas.c "Macros"): a combined button
extern "C" int PortTas_MacroCount(void), PortTas_MacroGet(int i, int *on, int *trig, int *buttons, int *keep), PortTas_MacroInUse(int i);
extern "C" void PortTas_MacroSet(int i, int field, int v), PortTas_MacrosClear(void);
extern "C" int PortTas_MacroSetTrigger(int i, int v, char *why, int size), PortTas_MacroPadValue(int src), PortTas_MacroBlock(char *why, int size);
extern "C" void PortTas_MacroTrigName(int v, char *out, int size), PortTas_MacroButtonsName(int mask, char *out, int size);
extern "C" const char *PortTas_MacroButtonLabel(int k);
extern "C" int PortTas_MacroButtonBit(int k);
static int sMacroCapture = -1;   // (part 202) the macro whose trigger is being taken ("click, press the key or the button"), -1 none
static int sMacroEdit = 0;       // (part 202) the macro whose buttons are shown for editing
static char sMacroMsg[200];      // (part 202) the tab's last line
static bool sMacroBad;
extern "C" int PortTas_MovieScan(void), PortTas_MovieCount(void), PortTas_MovieInfo(int i, char *name, int nsize, char *line, int lsize);
extern "C" int PortTas_MovieChoose(int i), PortTas_MoviePending(char *name, int size), Bt3TtRec_DcPlayList(void);
extern "C" void PortTas_MovieCancel(void);
extern "C" void PortTas_RecRequest(int what); // (part 190: Start / End recording, gs/tas.c)
extern "C" int PortTas_RecInfo(int *blanks, int *rerec);
extern "C" int PortTas_MovieIsLab(int i), PortTas_MoviePlay(int i); // (part 195: a Lab recording played by the game itself, gs/tas.c)
extern "C" int PortTas_PlayInfo(int *blanks, int *total, int *rerec, int *oos, char *name, int size);
extern "C" int PortTas_PlayLine(char *text, int size, int *oos);
extern "C" void PortTas_PlayStop(void);
// (part 209, TAS_SAVESTATES_RECON.md "Parte 209") While a Lab movie plays, the settings of this window that can change
// what the game computes or reads are read-only (greyed) and say "Not while a Lab movie plays": the rules (Tech, Quick
// saving, Unlock everything, the main menu's Dragon Net Battle entry), the controls (bindings, controller, deadzones,
// Reset to defaults, the clash option, the Tag Team test controllers), the aspect ratio (the fight's camera) and the
// online window. The picture, the sound, the interface and the pace stay free. Always 0 with the Lab tools off / online.
extern "C" int PortTas_SettingsLocked(void);
extern "C" void PortTas_Say(const char *text); // (the Lab's yellow line, as F5 / F7 say it)
static bool sLabLock; // ... read once per frame where the windows are built
static void lab_lock_line(void) { // the window's line while it is so (red, as the Lab panel's refusals)
    if (sLabLock) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
        ImGui::TextWrapped(T("Not while a Lab movie plays: the settings that change the game are greyed until it ends "
                           "(Lab panel: Stop). Picture, sound and speed can still be changed."));
        ImGui::PopStyleColor();
        ImGui::Separator();
    }
}
extern "C" int Bt3TtRec_DcOn(void), Bt3TtRec_ViewerOn(void); // (part 154: the Data Center's replay list, its Tag Team page)
extern "C" int Bt3TtRec_DcText(char *title, int tsize, char *line, int lsize, char *keys, int ksize);
extern "C" void Bt3TagTeam_ViewRectGs(int v, int *x0, int *y0, int *x1, int *y1);
extern "C" int Bt3TagTeam_OverlayRectGs(int v, int *x0, int *y0, int *x1, int *y1); // (part 99: full screen follows)
// (part texto16) the overlay's fight texts are drawn from the snapshot the game's thread took with the frame's list
// (bt3_tagteam.c Bt3TagTeam_OverlayCapture): never the live fight state from here (the render thread), which the game frees
// after a fight (the owner's crash: a fight won fused, then the select: BtlScene_IsSingleView on the freed scene).
extern "C" int Bt3TagTeam_OvFusion(int v), Bt3TagTeam_OvAssist(int v), Bt3TagTeam_OvSingleView(void);
extern "C" const char *Bt3TagTeam_OvRevive(int v, int *warn);
extern "C" int Bt3TagTeam_OvRect(int v, int *x0, int *y0, int *x1, int *y1);
static void spec_view_next(void);               // watching a match: the next view (player 1, player 2, both)
void ModsUi_Tab(void);                          // gs/mods_ui.cpp: the settings window's Mods tab
void ModsUi_Draw(void);                         // ... the script mods' shapes over the picture
extern "C" int Mods_HudActive(void);            // gs/mods.c: they drew something at the last blank
static const char *spec_view_name(int view);
static int sForceTab = -1;                     // BT3_UI_OPEN=<tab>: open at start on that tab (testing)
static int sCapKind, sCapPlayer, sCapAction;   // waiting for a key (1) or a controller button (2) to bind
static Uint64 sCapUntil;                       // ... until then: a controller has no button that is not a binding, so the wait ends by itself
static bool sQuit;                             // the question before the game closes is up
static bool sQuitNo;                           // ... and Esc answered it: no
static bool sPadHold;                          // the controller does not work the window: a binding is waited for, or its button is still down
static int sTab;                               // the settings tab that is open (the shoulder buttons go to its neighbours)
static bool sPadTab;                           // the shoulder buttons changed the tab this frame
static SDL_GPUDevice *sDevice;
// The online chat (net_chat.c): its key opens a line to type, Enter sends it, Esc puts it away. (part chat13) Drawn in
// the game's style (the game's font and its message window), and also in a session of 4's room (lobby, select, fight,
// end menu), where the lines go through the meeting point: chat_box_* below.
static bool sChat;                             // a line is being typed
static bool sChatFocus;                        // ... and its field takes the keyboard next frame
static bool sChatKeyHeld;                      // ... and the key that opened it is still down (its letter is not typed)
static bool sChatSoon;                         // the last Enter came within a second of the line before: not sent
static char sChatBuf[CHAT_ROOM_BYTES + 1];
static bool sChatTeam;                         // (part chat13) the line goes to the partner ("team"), else to everybody
static int sChatSel = -1;                      // (part chat13) the line picked with Up / Down (to mute who said it), -1 none
static int sChatScroll;                        // (part chat13b) the open box's list: lines up from the newest (0 = the newest at the bottom)
static bool sChatReveal;                       // (part chat13b) ... the picked line is scrolled into sight on the next frame
static unsigned sChatSeenN;                    // (part chat13b) lines kept at the last frame (a new line keeps a scrolled view where it was)
static void chat_close(void);

/* Name strips (gamedata/stages/names.rgba and gamedata/songs/names.rgba): the names of the stages and tracks added
   from outside the disc, drawn by the port over the menu in the game's own lettering. Raw RGBA, a 12-byte header
   (w, h, count) and then `count` images of w x h stacked. */
static SDL_GPUTexture *sNameTex, *sSongTex;
static uint32_t sNameW, sNameH, sNameCount, sSongW, sSongH, sSongCount;

static uint8_t *read_strip(const char *path, size_t *bytes, uint32_t *w, uint32_t *h, uint32_t *count) {
    FILE *fp = fopen(path, "rb");
    uint32_t hdr[3];
    uint8_t *pix;

    if (fp == NULL) {
        return NULL;
    }
    if (fread(hdr, sizeof(hdr), 1, fp) != 1 || hdr[0] == 0 || hdr[1] == 0 || hdr[2] == 0) {
        fclose(fp);
        return NULL;
    }
    *w = hdr[0];
    *h = hdr[1];
    *count = hdr[2];
    *bytes = (size_t)hdr[0] * hdr[1] * hdr[2] * 4;
    pix = (uint8_t *)malloc(*bytes);
    if (pix == NULL || fread(pix, 1, *bytes, fp) != *bytes) {
        free(pix);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    return pix;
}

static SDL_GPUTexture *make_strip(uint8_t *pix, size_t bytes, uint32_t w, uint32_t h, uint32_t count) {
    SDL_GPUTextureCreateInfo ci;
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_GPUTransferBuffer *tb;
    SDL_GPUCommandBuffer *cmd;
    SDL_GPUCopyPass *cp;
    SDL_GPUTextureTransferInfo src;
    SDL_GPUTextureRegion dst;
    SDL_GPUTexture *tex;
    void *map;

    if (sGL) { // the OpenGL back end: a GL texture, its name carried in the pointer (ImGui's OpenGL3 backend takes it so)
        unsigned id = GsGl_StripTexture(pix, (int)w, (int)(h * count));
        free(pix);
        return (SDL_GPUTexture *)(intptr_t)id;
    }
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.width = w;
    ci.height = h * count;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tex = SDL_CreateGPUTexture(sDevice, &ci);
    if (tex == NULL) {
        free(pix);
        return NULL;
    }
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = (Uint32)bytes;
    tb = SDL_CreateGPUTransferBuffer(sDevice, &tbi);
    map = SDL_MapGPUTransferBuffer(sDevice, tb, false);
    memcpy(map, pix, bytes);
    SDL_UnmapGPUTransferBuffer(sDevice, tb);
    free(pix);
    cmd = SDL_AcquireGPUCommandBuffer(sDevice);
    cp = SDL_BeginGPUCopyPass(cmd);
    SDL_zero(src);
    src.transfer_buffer = tb;
    src.pixels_per_row = w;
    src.rows_per_layer = h * count;
    SDL_zero(dst);
    dst.texture = tex;
    dst.w = w;
    dst.h = h * count;
    dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(sDevice, tb);
    return tex;
}

static SDL_GPUTexture *load_strip(const char *env, const char *rel, uint32_t *w, uint32_t *h, uint32_t *count,
                                  const char *what) {
    const char *paths[3];
    uint8_t *pix = NULL;
    size_t bytes = 0;
    SDL_GPUTexture *tex;
    uint32_t i;

    char inData[600];
    // in the stages / songs folder (plat_extras.c); the environment variable names another file
    snprintf(inData, sizeof(inData), "%s", rel);
    paths[0] = getenv(env);
    paths[1] = inData;
    paths[2] = NULL;
    for (i = 0; i < 3 && pix == NULL; i++) {
        if (paths[i] != NULL) {
            pix = read_strip(paths[i], &bytes, w, h, count);
        }
    }
    if (pix == NULL) {
        return NULL;
    }
    tex = make_strip(pix, bytes, *w, *h, *count);
    if (tex != NULL) {
        fprintf(stderr, "bt3: %s overlay: %u names, %ux%u each\n", what, *count, *w, *h);
    }
    return tex;
}

// ---- the side bars ----
// Where the picture is narrower than the window (a 4:3 picture, or "Menus in 4:3", in a wide window) the sides are
// black, or with "Side bars: Border" a panel with a border along the picture. Two pictures: the border (trim.png),
// kept in proportion at the picture's edge and as high as the picture, and the plain panel (fill.png), stretched
// over the rest, so a bar of any width looks right. Both are drawn as they are on the left and mirrored on the right.
// The program carries a gold set (port/assets/bars, art by the project's owner: 34 x 720 and 126 x 720). A player
// replaces it by putting a trim.png and / or a fill.png of any size into a folder "bars" next to the game.
#include "bars_png.h"
static SDL_GPUTexture *sBarTrim, *sBarFill;
static int sBars = -1; // 0 black, 1 the border, 2 the border with the fight panels; -1 not read yet
static int sBarsTried;
static int sChatSize = -1; // 0 = compact, 1 = normal, 2 = large; -1 = not read yet

static float sBarTrimShape = 34.0f / 720.0f; // the border's width over its height

static SDL_GPUTexture *bar_texture(const char *file, const unsigned char *png, size_t size, float *shape) {
    SDL_Surface *s = SDL_LoadPNG(file), *rgba; // the player's own picture, if there is one
    if (s != NULL) {
        fprintf(stderr, "bt3: side bars: %s, %d x %d\n", file, s->w, s->h);
    } else {
        s = SDL_LoadPNG_IO(SDL_IOFromConstMem(png, size), true);
    }
    uint8_t *pix;
    size_t bytes;
    if (s == NULL) {
        return NULL;
    }
    rgba = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(s);
    if (rgba == NULL) {
        return NULL;
    }
    if (shape != NULL && rgba->h > 0) {
        *shape = (float)rgba->w / (float)rgba->h;
    }
    bytes = (size_t)rgba->w * rgba->h * 4;
    pix = (uint8_t *)malloc(bytes);
    for (int y = 0; pix != NULL && y < rgba->h; y++) {
        memcpy(pix + (size_t)y * rgba->w * 4, (const uint8_t *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
    }
    SDL_GPUTexture *tex = pix != NULL ? make_strip(pix, bytes, (uint32_t)rgba->w, (uint32_t)rgba->h, 1) : NULL;
    SDL_DestroySurface(rgba);
    return tex;
}

static bool bars_on(void) {
    if (sBars < 0) {
        sBars = Port_Setting("side_bars", 0);
        sBars = sBars < 0 ? 0 : sBars > 2 ? 2 : sBars;
    }
    return sBars != 0 && gUiPresentX > 0 && gUiPresentW > 0 && gUiPresentH > 0;
}

// For the fight panels (fight_panels_ui.cpp): textures of their own and the display faces.
static ImFont *sFontBold;
SDL_GPUTexture *Ui_Texture(uint8_t *pix, uint32_t w, uint32_t h) {
    return make_strip(pix, (size_t)w * h * 4, w, h, 1);
}
void Ui_TextureFree(SDL_GPUTexture *tex) {
    if (tex == NULL) {
        return;
    }
    if (sGL) {
        GsGl_StripTextureFree((unsigned)(intptr_t)tex);
    } else {
        SDL_ReleaseGPUTexture(sDevice, tex);
    }
}
ImFont *Ui_FontBold(void) { return sFontBold; }
static ImFont *sFontBattle; // (part 97) the "Battle font" of F1 > UI (fonts.tsv use 4: Anton), for the fusion's countdown
bool FightPanels_Draw(ImDrawList *dl, float lx, float rx, float y0, float y1, float bar, float trim);

// The fight panels' two faces ("Name font", "Form font" in the settings): fonts of the game's own list (fonts.tsv,
// as the Menu font and the Dialogue / UI font), checked as those are (menu_text.c) and saved by their id; "Default"
// is the first of the list that can be used. A choice is loaded into the font atlas between two frames (fonts_apply).
struct PanelFont {
    const char *setting;
    ImFont *font;
    int choice;  // in use (0: Default)
    int pending; // chosen, loaded before the next frame (-1: nothing)
};
static PanelFont sPanelFont[2] = {{"panel_name_font_id", NULL, 0, -1}, {"panel_form_font_id", NULL, 0, -1}};
ImFont *Ui_FontName(void) { return sPanelFont[0].font; }
ImFont *Ui_FontForm(void) { return sPanelFont[1].font; }

// A choice of the list as an ImGui font (NULL: none can be used).
static ImFont *panel_font_load(int choice) {
    char path[1400];
    ImGuiIO &io = ImGui::GetIO();
    for (int i = choice > 0 ? choice : 1; i < MenuText_FontCount(); i++) {
        if (MenuText_FontFile(i, path, sizeof(path))) {
            return io.Fonts->AddFontFromFileTTF(path, 48.0f);
        }
        if (choice > 0) {
            break;
        }
    }
    return NULL;
}

static void fonts_apply(void) {
    for (PanelFont &pf : sPanelFont) {
        if (pf.pending < 0) {
            continue;
        }
        ImFont *f = panel_font_load(pf.pending);
        if (f != NULL) {
            if (pf.font != NULL) {
                ImGui::GetIO().Fonts->RemoveFont(pf.font);
            }
            pf.font = f;
            pf.choice = pf.pending;
            Port_SettingSave(pf.setting, MenuText_FontId(pf.choice));
            Port_SettingsWrite();
        }
        pf.pending = -1;
    }
}

// A combo of the game's fonts; the choice is loaded before the next frame.
static void font_picker(const char *label, PanelFont &pf, const char *tip) {
    if (ImGui::BeginCombo(label, pf.choice > 0 ? MenuText_FontName(pf.choice) : T("Default"))) {
        if (ImGui::Selectable(TL("Default"), pf.choice == 0)) {
            pf.pending = 0;
        }
        for (int i = 1; i < MenuText_FontCount(); i++) {
            ImGui::PushID(i);
            if (ImGui::Selectable(MenuText_FontName(i), pf.choice == i)) {
                pf.pending = i;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("%s", tip);
}

static void bars_draw(void) {
    if (!sBarsTried) {
        sBarsTried = 1;
        sBarTrim = bar_texture("bars/trim.png", kBarsTrimPng, sizeof(kBarsTrimPng), &sBarTrimShape);
        sBarFill = bar_texture("bars/fill.png", kBarsFillPng, sizeof(kBarsFillPng), NULL);
    }
    if (sBarTrim == NULL || sBarFill == NULL) {
        return;
    }
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    float y0 = (float)gUiPresentY, y1 = y0 + (float)gUiPresentH;
    float bar = (float)gUiPresentX; // the width of each side
    float trim = (float)gUiPresentH * sBarTrimShape;
    float u0 = 0.0f;
    if (trim > bar) { // a bar narrower than the border: the border's inner part
        u0 = 1.0f - bar / trim;
        trim = bar;
    }
    float lx = (float)gUiPresentX, rx = lx + (float)gUiPresentW; // the picture's two edges
    ImTextureRef tt((ImTextureID)(intptr_t)sBarTrim), ft((ImTextureID)(intptr_t)sBarFill);
    if (bar > trim) {
        dl->AddImage(ft, ImVec2(lx - bar, y0), ImVec2(lx - trim, y1), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
        dl->AddImage(ft, ImVec2(rx + trim, y0), ImVec2(rx + bar, y1), ImVec2(1.0f, 0.0f), ImVec2(0.0f, 1.0f));
        // In a fight: each side's fighter over the plain panel, with the border along the picture at half its size
        // (in proportion, twice down the height) so the fighter has more room (asked for).
        const int tiles = 2;
        float thin = trim / tiles;
        if (sBars == 2 && FightPanels_Draw(dl, lx, rx, y0, y1, bar, thin)) {
            float th = (y1 - y0) / tiles;
            for (int i = 0; i < tiles; i++) {
                float a = y0 + th * i, b = a + th;
                dl->AddImage(tt, ImVec2(lx - thin, a), ImVec2(lx, b), ImVec2(u0, 0.0f), ImVec2(1.0f, 1.0f));
                dl->AddImage(tt, ImVec2(rx, a), ImVec2(rx + thin, b), ImVec2(1.0f, 0.0f), ImVec2(u0, 1.0f));
            }
            return;
        }
    }
    dl->AddImage(tt, ImVec2(lx - trim, y0), ImVec2(lx, y1), ImVec2(u0, 0.0f), ImVec2(1.0f, 1.0f));
    dl->AddImage(tt, ImVec2(rx, y0), ImVec2(rx + trim, y1), ImVec2(1.0f, 0.0f), ImVec2(u0, 1.0f));
}

static void load_strips(void) {
    char path[600];
    // The names of added stages and songs are drawn by this overlay, over the menu: from a strip of pre-rendered
    // names if the install script made one (names.rgba in the folder), else as text (frame_build). Either way the
    // game leaves the name to the overlay, so the flags are set whenever the overlay exists.
    snprintf(path, sizeof(path), "%s/names.rgba", PortStages_Dir());
    sNameTex = PortStages_Dir()[0] != '\0' ? load_strip("BT3_STAGE_NAMES", path, &sNameW, &sNameH, &sNameCount, "stage-name") : NULL;
    snprintf(path, sizeof(path), "%s/names.rgba", PortSongs_Dir());
    sSongTex = PortSongs_Dir()[0] != '\0' ? load_strip("BT3_SONG_NAMES", path, &sSongW, &sSongH, &sSongCount, "song-name") : NULL;
    if (sNameTex == NULL) { sNameCount = 0; }
    if (sSongTex == NULL) { sSongCount = 0; }
    gUiNameReady = 1;
    gUiSongReady = 1;
}

// The size of the windows drawn here: the style below and every width written in this file are for a picture 1080
// pixels high, and a taller one makes them that much larger (2880 x 1800: 1.67), times the player's "Menu size"
// (setting ui_scale, in percent, 100 by default). U() is a width or height of this file at that size.
static float sUiScale = 1.0f;
static int sUiScalePct = -1;  // (the setting, read once)
static ImGuiStyle sBaseStyle; // (as style() makes it)
static inline float U(float v) { return v * sUiScale; }

static void ui_scale_apply(void) {
    ImGuiIO &io = ImGui::GetIO();
    float s = io.DisplaySize.y > 1080.0f ? io.DisplaySize.y / 1080.0f : 1.0f;
    if (sUiScalePct < 0) {
        sUiScalePct = Port_Setting("ui_scale", 100);
    }
    s *= (float)sUiScalePct / 100.0f;
    s = s < 0.5f ? 0.5f : s > 4.0f ? 4.0f : s;
    if (s != sUiScale) {
        ImGuiStyle &st = ImGui::GetStyle();
        float base = st.FontSizeBase;
        sUiScale = s;
        st = sBaseStyle;
        st.FontSizeBase = base;
        st.ScaleAllSizes(s);
        st.FontScaleMain = s;
    }
}

static void style() {
    ImGuiStyle &st = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    st.WindowRounding = 10.0f;
    st.FrameRounding = 6.0f;
    st.GrabRounding = 6.0f;
    st.TabRounding = 6.0f;
    st.PopupRounding = 6.0f;
    st.WindowPadding = ImVec2(18.0f, 16.0f);
    st.FramePadding = ImVec2(10.0f, 6.0f);
    st.ItemSpacing = ImVec2(10.0f, 9.0f);
    st.WindowBorderSize = 0.0f;
    st.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    ImVec4 *c = st.Colors;
    const ImVec4 accent(0.96f, 0.55f, 0.13f, 1.0f), accentDim(0.96f, 0.55f, 0.13f, 0.55f);
    c[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.11f, 0.96f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = ImVec4(0.10f, 0.12f, 0.17f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.17f, 0.23f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.21f, 0.24f, 0.32f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.26f, 0.29f, 0.38f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.17f, 0.20f, 0.27f, 1.0f);
    c[ImGuiCol_ButtonHovered] = accentDim;
    c[ImGuiCol_ButtonActive] = accent;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = accent;
    c[ImGuiCol_Header] = ImVec4(0.96f, 0.55f, 0.13f, 0.30f);
    c[ImGuiCol_HeaderHovered] = accentDim;
    c[ImGuiCol_HeaderActive] = accent;
    c[ImGuiCol_Tab] = ImVec4(0.13f, 0.15f, 0.20f, 1.0f);
    c[ImGuiCol_TabHovered] = accentDim;
    c[ImGuiCol_TabSelected] = ImVec4(0.96f, 0.55f, 0.13f, 0.80f);
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.10f, 0.14f, 0.98f);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.03f);
    sBaseStyle = st;
    sUiScale = 1.0f;
}

static void language_init() {
    const char *override = getenv("BT3_MENU_LANG");
    char saved[16];
    sLanguageCount = MenuTranslation_Available(sLanguages, (int)(sizeof(sLanguages) / sizeof(sLanguages[0])));
    MenuTranslation_SystemDefault(sLanguages, sLanguageCount); // (part idioma102: none saved yet: the system's)
    Port_SettingText("menu_lang", "", saved, sizeof(saved));
    if (saved[0] == '\0' && MenuTranslation_Locale() != NULL) { // (settings not kept: the language loaded)
        snprintf(saved, sizeof(saved), "%s", MenuTranslation_Locale());
    }
    sLanguageChoice = 0;
    const char *preferred = override != NULL && override[0] != '\0' ? override : saved[0] != '\0' ? saved : "en";
    for (int i = 0; i < sLanguageCount; i++) if (strcmp(sLanguages[i].locale, preferred) == 0) sLanguageChoice = i;
}

extern "C" void Ui_LanguageChosen(const char *locale) {
    if (locale == NULL) return;
    for (int i = 0; i < sLanguageCount; i++) {
        if (strcmp(sLanguages[i].locale, locale) == 0) {
            sLanguageChoice = i;
            sLanguageRestartPending = false;
            break;
        }
    }
}

static void language_choose(int choice) {
    if (choice < 0 || choice >= sLanguageCount) return;
    MenuTranslation_SaveChoice(sLanguages[choice].locale);
    sLanguageChoice = choice;
    sLanguageRestartPending = true;
}

int Ui_Init(SDL_Window *window, SDL_GPUDevice *device, void *gl_context, const char *gpu_name) {
    static const char *fonts[] = { // a proportional system font if there is one; else the library's built-in font
        "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Regular.ttf", "C:\\Windows\\Fonts\\segoeui.ttf",
    };
    ImGui_ImplSDLGPU3_InitInfo info;

    snprintf(sGpuName, sizeof(sGpuName), "%s", gpu_name && gpu_name[0] ? gpu_name : "Unavailable");

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL; // no window-layout file next to the game
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad; // (a controller opens it too: START + SELECT)
    style();
    Update_Cleanup(); // (the files the last update replaced, kept until this start: gs/net_update.c)
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        FILE *fp = fopen(fonts[i], "rb");
        if (fp != NULL) {
            fclose(fp);
            io.Fonts->AddFontFromFileTTF(fonts[i], 18.0f);
            break;
        }
    }
    { // the fight panels' faces: the two chosen ones (sPanelFont), and the list's first where one cannot be had
        if (io.Fonts->Fonts.Size == 0) {
            io.Fonts->AddFontDefault(); // (the window's font stays the first)
        }
        sFontBold = panel_font_load(0);
        { // (part 97) the Battle font chosen in F1 > UI, or the list's first Battle font when "Original" is chosen
            int bc = MenuText_FontChoice(MenuText_SavedFontId("battle_font_id", MENU_TEXT_BATTLE));
            if (bc <= 0 || !MenuText_FontAvailable(bc, MENU_TEXT_BATTLE)) {
                bc = MenuText_FontChoice(MenuText_FirstFontId(MENU_TEXT_BATTLE));
            }
            char path[1400];
            if (bc > 0 && MenuText_FontFile(bc, path, sizeof(path))) {
                sFontBattle = io.Fonts->AddFontFromFileTTF(path, 64.0f);
            }
        }
        for (PanelFont &pf : sPanelFont) {
            pf.choice = MenuText_FontChoice(Port_Setting(pf.setting, 0));
            pf.font = panel_font_load(pf.choice);
        }
    }
    if (device == NULL) { // the OpenGL back end (gs_gl.c), with its context current
        sGL = 1;
        if (!ImGui_ImplSDL3_InitForOpenGL(window, (SDL_GLContext)gl_context) || !ImGui_ImplOpenGL3_Init("#version 330 core")) {
            return 0;
        }
    } else {
        if (!ImGui_ImplSDL3_InitForSDLGPU(window)) {
            return 0;
        }
        info.Device = device;
        info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(device, window);
        info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        if (!ImGui_ImplSDLGPU3_Init(&info)) {
            return 0;
        }
    }
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll, NULL, 0); // any connected controller works the window
    sDevice = device;
    sReady = true;
    language_init();
    load_strips(); /* the stage- and song-name overlays; the ready flags stay 0 if there is no strip */
    if (getenv("BT3_UI_OPEN") != NULL && !MenuTranslation_BootPending()) {
        sForceTab = atoi(getenv("BT3_UI_OPEN"));
        if (sForceTab == 9) { // testing: the online screen
            sForceTab = -1;
            gPortNetMenuRequest = 1;
        }
        if (sForceTab == 10) { // testing: the Tech tab (8 is the exit question's)
            sForceTab = 9;
        } else if (sForceTab == 11) { // testing: the Mods tab
            sForceTab = 8;
        } else if (sForceTab == 8) { // testing: the exit question
            sForceTab = -1;
            sQuit = true;
            PortQuit_Request();
        }
        sOpen = !sQuit;
        gPortOverlayOpen = 1;
    }
    return 1;
}

// The game gets nothing from keyboard or controller while the window, the exit question or (part upd102) the update's
// notice is up; and the button that closed either is not the game's.
static bool box_up(void);
static int box_event(const SDL_Event *ev);
static void input_owner(void) {
    static bool boxWas;
    int up = sOpen || sQuit || box_up();
    if (gPortOverlayOpen && !up) {
        PortInput_Swallow();
        if (boxWas) {
            PortInput_SwallowKeys(); // (part upd102: the notice's Enter, if it is bound to START, does not reach the menu)
        }
    }
    boxWas = box_up();
    gPortOverlayOpen = up;
}

static void set_open(bool open) {
    if (open && sChat) {
        chat_close();
    }
    sOpen = open;
    sNet = false;
    sCapKind = 0;
    gPortInputCapture = 0;
    input_owner();
}

static void capture(int kind, int player, int action) {
    sCapKind = kind; sCapPlayer = player; sCapAction = action; gPortInputCapture = 1;
    sCapUntil = SDL_GetTicks() + 5000;
    sPadHold = true;
}

// A controller button pressed in the window (not while it waits for a binding, a list is open or a field is edited).
static bool pad_pressed(ImGuiKey key) {
    return sCapKind == 0 && !sPadHold && !sQuit && !ImGui::IsAnyItemActive() &&
           !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) && ImGui::IsKeyPressed(key, false);
}

extern "C" void PortA11y_Say(const char *text, int flags);
extern "C" const char *PortA11y_Label(const char *label);
static void say_quit_button(int which, int flags);

int Ui_QuitAsk(void) {
    if (!sReady) {
        return 0;
    }
    if (sQuit) { return 1; }
    if (sOpen) { set_open(false); }
    sQuit = true;
    PortQuit_Request();
    input_owner();
    const char *translated = MenuTranslation_PortText(PORT_TEXT_QUIT_CONFIRM);
    PortA11y_Say(translated ? translated : PortA11y_Label("Close the game? Progress that was not saved is lost."), 1);
    say_quit_button(1, 0);
    PortA11y_Say(PortA11y_Label("Left and right choose, Enter confirms, Escape goes back to the game"), 0);
    return 1;
}

// The screen reader (a11y.c): it cannot see this window's question, which is drawn and not one of the game's screens,
// so the question, the button under the keyboard's focus and the keys are said here. Nothing while it is off.
static void say_quit_button(int which, int flags) {
    char text[128], pos[32];
    snprintf(pos, sizeof(pos), PortA11y_Label(", %d of %d"), which + 1, 2);
    snprintf(text, sizeof(text), "%s%s", PortA11y_Label(which == 0 ? "Exit" : "Cancel"), pos);
    PortA11y_Say(text, flags);
}

static void build_quit(void) {
    static int said = -1; // the button last said: 0 Exit, 1 Cancel
    ImGuiIO &io = ImGui::GetIO();
    bool stay = sQuitNo;
    int focus = -1;

    sQuitNo = false;
    if (!ImGui::IsPopupOpen(TL("Exit game"))) {
        ImGui::OpenPopup(TL("Exit game"));
    }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(TL("Exit game"), NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        const char *translated = MenuTranslation_PortText(PORT_TEXT_QUIT_CONFIRM);
        const char *kAsk = translated ? translated : "Close the game?\nUnsaved progress will be lost.";
        // the two buttons under the middle of the question (the window is as wide as its text)
        float line = ImGui::CalcTextSize(kAsk).x, pair = U(140.0f) * 2.0f + ImGui::GetStyle().ItemSpacing.x;
        ImGui::TextUnformatted(kAsk);
        ImGui::Spacing();
        if (line > pair) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (line - pair) * 0.5f);
        }
        if (ImGui::Button(TL("Exit"), ImVec2(U(140.0f), 0.0f))) {
            exit(0);
        }
        focus = ImGui::IsItemFocused() ? 0 : focus;
        ImGui::SameLine();
        if (ImGui::Button(TL("Cancel"), ImVec2(U(140.0f), 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            stay = true;
        }
        focus = ImGui::IsItemFocused() ? 1 : focus;
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetItemDefaultFocus(); // (on Cancel: a second press of the same button does not close the game)
            PortA11y_Say(translated ? translated : PortA11y_Label("Close the game? Progress that was not saved is lost."), 1);
            say_quit_button(1, 0);
            PortA11y_Say(PortA11y_Label("Left and right choose, Enter confirms, Escape goes back to the game"), 0);
            said = 1;
        } else if (focus >= 0 && focus != said) {
            say_quit_button(focus, 1);
            said = focus;
        }
        if (stay) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (stay) {
        sQuit = false;
        PortQuit_Dismiss();
        input_owner();
        PortA11y_Say(PortA11y_Label("Back to the game"), 1);
    }
}

// Dragon Net Battle: the first online window of the port, behind the main menu's item 4. Tenkaichi Budokai Online's
// screens (src/menu/port_tbo.c) do everything it does; it is opened from F1 > Online > Advanced, and listed in the
// main menu only when the player asks for it there (setting net_dnb_menu). Since 0.1.39 a match with a friend is a
// lobby's (gs/net_lobby.c), as on the screens: the Host tab opens a lobby (with a code, or on a port) with its rules,
// the Join tab joins one (its code, or its owner's address); the lobby itself is the screens' page, which the main
// menu opens as soon as this game is in one. There is no room of two and no "Watch" any more: a spectator is a
// lobby's member in a spectator's place. Quick match is as it was.
extern "C" {
extern volatile int gPortNetMenuRequest;
extern volatile int gPortNetWindowClose; // gs/state.c
}

static void net_open(void) {
    set_open(true);
    sNet = true;
    Port_LobbyHelloAsk(); // (once per opening: is there a newer release, and is this one still let in)
    gPortInputCapture = 1; // the game takes no input at all while this is open (it sits on the main menu behind it)
}

// Quick match (the third tab of the online screen): what stands under the queues.
static bool sNetBusy;   // the lobby is waiting or connecting
static int sQueue = -1; // the queue chosen: 0 single, 1 team, 2..4 DP battle of 10 / 15 / 20 DP

static void quick_status(int state, int &lastState, const char *name) {
    // A search ends by itself after three minutes: a window left open does not go on asking the service for hours,
    // and the player is told that nobody was there instead of being left to wonder. One press searches again.
    static const Uint64 kSearchMs = 180000;
    static Uint64 since;
    if (state == 3 && since != 0 && SDL_GetTicks() - since > kSearchMs) {
        Port_LobbyCancel();
        lastState = -5;
        state = 0;
    }
    if (state == 3 || state == 1) {
        ImGui::TextUnformatted(Port_LobbyCheckingData() ? T("Checking your game data... The search begins when it is done.")
                               : state == 1 ? T("Found a player. Connecting...") : T("Searching for a player in this queue..."));
        if (state == 3 && since != 0 && !Port_LobbyCheckingData()) {
            Uint64 left = kSearchMs - (SDL_GetTicks() - since);
            ImGui::TextDisabled(T("Searching for %d:%02d more. Leave the window open."), (int)(left / 60000), (int)(left / 1000 % 60));
        }
        if (ImGui::Button(TL("Cancel"), ImVec2(U(120.0f), 0.0f))) {
            Port_LobbyCancel();
            lastState = 0;
        }
        return;
    }
    if (lastState == -3) {
        ImGui::TextWrapped("%s", Port_LobbyError());
    } else if (lastState == -4) {
        ImGui::TextWrapped(T("The two games could not reach each other, directly or through the relay. Search again for another player."));
    } else if (lastState == -2) {
        ImGui::TextWrapped(T("The other player's game is a different version. Search again."));
    } else if (lastState == -5) {
        ImGui::TextWrapped(T("Nobody was searching this queue in the last three minutes. Search again, or try another queue."));
    }
    // Quick match is with strangers: the original disc's data only (gs/net.c refuses the search otherwise; said here
    // before it is asked for). With friends, by code or address, the same data on both sides is enough.
    const char *refused = Port_LobbyQuickRefusal();
    if (refused != NULL && refused[0] != '\0' && lastState != -3) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.35f, 1.0f));
        ImGui::TextWrapped("%s", refused);
        ImGui::PopStyleColor();
    } else if (refused != NULL) {
        ImGui::TextDisabled(T("Checking your game data..."));
    }
    ImGui::BeginDisabled(refused != NULL && refused[0] != '\0');
    bool search = ImGui::Button(lastState == -5 ? TL("Search again") : TL("Search for a match"), ImVec2(U(200.0f), 0.0f));
    ImGui::EndDisabled();
    if (search) {
        since = SDL_GetTicks() + 1;
        // The same for everyone in a quick match, whoever turns out to be the host: rollback of up to 8 frames and
        // the input delay measured from the connection. (The Host tab's own choices are for matches with someone
        // you can agree them with; a stranger's saved ones were not to be inherited unseen.)
        Port_NetOptions(Port_RollCan() ? 8 : 0, -2);
        Port_NetSpeedSet(Port_NetSpeedStandard()); // (every quick match: the competitive standard)
        Port_NetRulesSet(sQueue == 0 ? 0 : sQueue == 1 ? 1 : 2, sQueue >= 2 ? sQueue - 2 : 0, 4);
        Port_NetNameSet(name);
        Port_SettingTextSave("net_name", name);
        Port_SettingSave("net_queue", sQueue);
        Port_SettingsWrite();
        lastState = 0;
        Port_LobbyStartQuick(sQueue);
    }
}

static void build_net(void) {
    static char name[17] = "Player", address[64] = "", port[8] = "7000";
    static int tab, roll = -1, delay = 1, battle = -1, timeLimit = 3, speed = -1;
    static bool useCode = true;       // a lobby with a code (no port forwarding) or on a port
    static char roomCode[8] = "";     // the code to join with
    static int lastState = 0;         // what the search said last (for its messages after a failure)
    ImGuiIO &io = ImGui::GetIO();
    bool open = true;

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(U(560.0f), 0.0f), ImGuiCond_Appearing);
    if (pad_pressed(ImGuiKey_GamepadFaceRight)) { // Circle / B: out of the window, as its close button
        open = false;
    }
    if (ImGui::Begin(TL("Dragon Net Battle"), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
        {
            int min = 0, latest = 0, mine = Port_LobbyRelease(&min, &latest);
            if (min > mine) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.35f, 1.0f));
                ImGui::TextWrapped(T("Update available. Online servers are unreachable until you update."));
                ImGui::PopStyleColor();
                // (part rel101) <major>.<minor>.<patch> of a PORT_RELEASE (port_release.h): 144 = 0.1.44, 10001 = 1.0.1
                ImGui::TextDisabled(T("You have %d.%d.%d; %d.%d.%d or newer is needed. github.com/sippin42/tenkaichi-3-tag-team-decomp/releases"), mine / 10000,
                                    mine / 100 % 100, mine % 100, min / 10000, min / 100 % 100, min % 100);
                ImGui::Separator();
            } else if (latest > mine) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), T("Update available: release %d.%d.%d."), latest / 10000, latest / 100 % 100,
                                   latest % 100);
                ImGui::TextDisabled(T("F1 to update, or github.com/sippin42/tenkaichi-3-tag-team-decomp/releases"));
                ImGui::Separator();
            }
            if (Port_OnlineBlocked() != NULL) { // an update is under way (gs/net_update.c): no new session starts
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.35f, 1.0f));
                ImGui::TextWrapped("%s", Port_OnlineBlocked());
                ImGui::PopStyleColor();
                ImGui::Separator();
            }
        }
        ImGui::TextWrapped(T("Fight players on other computers. One of you opens a lobby, the others join it with its code or "
                           "the owner's address; its page (Tenkaichi Budokai Online) has the places, the rules and the matches."));
        ImGui::Spacing();
        ImGui::SetNextItemWidth(U(260.0f));
        {
            static bool read;
            if (!read) { // the name used last time
                read = true;
                Port_SettingText("net_name", "Player", name, sizeof(name));
            }
        }
        ImGui::InputText(TL("Player name"), name, sizeof(name));
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Port_SettingTextSave("net_name", name);
            Port_SettingsWrite();
        }
        ImGui::Spacing();
        sLabLock = PortTas_SettingsLocked() != 0; // (part 209: no session starts while a Lab movie plays)
        lab_lock_line();
        ImGui::BeginDisabled(sLabLock);
        if (ImGui::BeginTabBar("net")) {
            // BT3_UI_NET_TAB=host|quick|join (testing, with BT3_UI_OPEN=9): the online screen opens on that tab
            static const char *firstTab = getenv("BT3_UI_NET_TAB");
            static int firstFrames = 10; // (not on the tab bar's first frame alone: it has no tabs yet then)
            auto tabFlags = [](const char *which) {
                ImGuiTabItemFlags f = firstTab != NULL && strcmp(firstTab, which) == 0 ? ImGuiTabItemFlags_SetSelected : 0;
                return f;
            };
            if (ImGui::BeginTabItem(TL("Host"), NULL, tabFlags("host"))) {
                static const char *const kRoll[] = {N_("Off (wait for each other)"), N_("Up to 2 frames"), N_("Up to 4 frames"), N_("Up to 6 frames"), N_("Up to 8 frames")};
                tab = 0;
                ImGui::Checkbox(TL("Use a code (no port forwarding needed)"), &useCode);
                ImGui::SetItemTooltip(T("Your lobby gets a short code to tell the others, and the games find each other through a\n"
                                      "small matchmaking service. Works with most home routers. Without it the lobby is on a port,\n"
                                      "which must be reachable from the others (port forwarding or a virtual network)."));
                ImGui::BeginDisabled(useCode);
                ImGui::SetNextItemWidth(U(120.0f));
                ImGui::InputText(TL("Port"), port, sizeof(port), ImGuiInputTextFlags_CharsDecimal);
                ImGui::EndDisabled();
                if (roll < 0) { // the choices of last time (new names: the first ones' defaults were 4 frames and delay 1)
                    roll = Port_RollCan() ? Port_Setting("net_rollback2", 8) / 2 : 0;
                    delay = Port_Setting("net_delay2", -1) + 1; // 0 = automatic, else the delay + 1
                    if (roll < 0 || roll > 4) { roll = 4; }
                    if (delay < 0 || delay > 7) { delay = 0; }
                }
                ImGui::BeginDisabled(!Port_RollCan());
                ImGui::SetNextItemWidth(U(260.0f));
                ImGui::Combo(TL("Rollback"), &roll, TA(kRoll, 5), 5);
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip(T("With rollback your own moves come out at once and the game corrects itself when the\n"
                                      "other player's buttons arrive. More frames cope with a slower connection and cost\n"
                                      "more processor time. Off: both games wait for each other every frame."));
                }
                ImGui::SetNextItemWidth(U(260.0f));
                {
                    static const char *const kDelay[] = {N_("Automatic (from the connection)"), N_("0 frames"), N_("1 frame"), N_("2 frames"), N_("3 frames"),
                                                         N_("4 frames"), N_("5 frames"), N_("6 frames")};
                    ImGui::Combo(TL("Input delay"), &delay, TA(kDelay, 8), 8);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(T("How long after a press your own move comes out. A slow connection needs more, or the game\n"
                                      "has to guess too far ahead and stutters. Automatic measures the connection when the match\n"
                                      "starts: 1 frame on a good one, more on a slow one."));
                }
                {
                    // The match's rules: the game's own versus menu is not shown online, so they are chosen here.
                    static const char *const kBattle[] = {N_("Single battle"), N_("Team battle"), N_("DP battle (10 DP)"), N_("DP battle (15 DP)"), N_("DP battle (20 DP)")};
                    static const char *const kTime[] = {N_("60 seconds"), N_("90 seconds"), N_("180 seconds"), N_("240 seconds"), N_("No limit")};
                    if (battle < 0) {
                        battle = Port_Setting("net_battle", 0);
                        timeLimit = Port_Setting("net_time", 3);
                        if (battle < 0 || battle > 4) { battle = 0; }
                        if (timeLimit < 0 || timeLimit > 4) { timeLimit = 3; }
                    }
                    ImGui::Spacing();
                    ImGui::SetNextItemWidth(U(260.0f));
                    ImGui::Combo(TL("Battle"), &battle, TA(kBattle, 5), 5);
                    ImGui::SetNextItemWidth(U(260.0f));
                    ImGui::Combo(TL("Time limit"), &timeLimit, TA(kTime, 5), 5);
                    {
                        if (speed < 0) {
                            speed = Port_Setting("net_speed_host", Port_NetSpeedStandard()) /* (a new name with 0.1.31: the standard went from 120 to 114) */;
                        }
                        ImGui::SetNextItemWidth(U(260.0f));
                        ImGui::SliderInt(TL("Game speed"), &speed, 100, 150, "%d%%", ImGuiSliderFlags_AlwaysClamp);
                        ImGui::SetItemTooltip(T("How fast the match runs, for both players; the sound keeps its pitch.\n"
                                              "100%% is the game's own speed. %d%% is the competitive standard, and what\n"
                                              "quick matches run at.\n"
                                              "With a player on 0.1.29 only 100%% and 120%% are possible, with an older\n"
                                              "release only 100%%."), Port_NetSpeedStandard());
                    }
                }
                ImGui::TextDisabled(T("The lobby's first rules; its owner changes them on its page. Everyone needs the same game data."));
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(TL("Quick match"), NULL, tabFlags("quick"))) {
                static const char *const kQueue[] = {N_("Single battle"), N_("Team battle"), N_("DP battle (10 DP)"), N_("DP battle (15 DP)"), N_("DP battle (20 DP)")};
                static Uint64 asked;
                bool busy = sNetBusy; // (a search is under way: the queue is not changed under it)
                tab = 2;
                if (sQueue < 0) {
                    sQueue = Port_Setting("net_queue", 0);
                    if (sQueue < 0 || sQueue > 4) { sQueue = 0; }
                }
                {
                    // How many wait: asked when the tab is opened and then every thirty seconds, but only while the
                    // player is doing something here (a window left open all day asks nothing after two minutes),
                    // and not during a search (the search hears from the service anyway).
                    static Uint64 active;
                    bool moved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f || ImGui::IsAnyItemActive();
                    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !moved; k++) {
                        moved = ImGui::IsKeyDown((ImGuiKey)k);
                    }
                    if (moved || active == 0) {
                        active = SDL_GetTicks() + 1;
                    }
                    if (!sNetBusy && (asked == 0 || (SDL_GetTicks() - asked > 30000 && SDL_GetTicks() - active < 120000))) {
                        asked = SDL_GetTicks() + 1;
                        Port_LobbyQueuesAsk();
                    }
                }
                ImGui::TextWrapped(T("Be matched with whoever is searching the same queue. All quick matches have no time limit and run at %d%% speed, "
                                   "between games with the original disc's data."), Port_NetSpeedStandard());
                ImGui::BeginDisabled(busy);
                for (int i = 0; i < 5; i++) {
                    char label[80];
                    int n = Port_LobbyQueueWaiting(i);
                    if (n < 0) {
                        snprintf(label, sizeof(label), "%s", T(kQueue[i]));
                    } else {
                        snprintf(label, sizeof(label), T("%s   (%d searching)###q%d"), T(kQueue[i]), n, i);
                    }
                    ImGui::RadioButton(label, &sQueue, i);
                    UiA11y_Radio(sQueue == i);
                }
                ImGui::EndDisabled();
                ImGui::TextDisabled(T("The two games connect to each other directly when they can, as in most online fighting"));
                ImGui::TextDisabled(T("games: a player who inspects their own network traffic can see the other's address."));
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(TL("Join"), NULL, tabFlags("join"))) {
                tab = 1;
                ImGui::SetNextItemWidth(U(120.0f));
                ImGui::InputText(TL("Room code"), roomCode, sizeof(roomCode), ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank);
                ImGui::SameLine();
                if (ImGui::Button(TL("Paste"))) { // the letters and digits of what was copied, as capitals
                    char *clip = SDL_GetClipboardText();
                    size_t n = 0;
                    for (const char *c = clip; c != NULL && *c != '\0' && n + 1 < sizeof(roomCode); c++) {
                        if ((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z')) {
                            roomCode[n++] = (char)(*c >= 'a' ? *c - 32 : *c);
                        }
                    }
                    roomCode[n] = '\0';
                    SDL_free(clip);
                }
                ImGui::TextDisabled(T("or, without a code, the host's address and port:"));
                ImGui::BeginDisabled(roomCode[0] != '\0');
                ImGui::SetNextItemWidth(U(260.0f));
                ImGui::InputText(TL("Host's address"), address, sizeof(address));
                ImGui::SetNextItemWidth(U(120.0f));
                ImGui::InputText(TL("Port"), port, sizeof(port), ImGuiInputTextFlags_CharsDecimal);
                ImGui::EndDisabled();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
            if (firstTab != NULL && --firstFrames <= 0) {
                firstTab = NULL;
            }
        }
        ImGui::Spacing();
        {
            int state = Port_LobbyPoll();
            sNetBusy = state == 1 || state == 3;
            if (state == 5) { // the code or address was a lobby's: this game is its member; its screen is the game's
                Port_LobbyCancel(); // (the lobby has the socket now)
                const char *said = MenuTranslation_PortText(PORT_TEXT_LOBBY_JOINED);
                Port_UiNotice(said != NULL ? said : "You are in the lobby. Its screen opens from the main menu (Tenkaichi Budokai Online).");
                set_open(false);
                ImGui::EndDisabled(); // (part 209)
                ImGui::End();
                return;
            }
            if (state == 2) {
                Port_LobbyLaunch(); // the other player is there: the game turns into the session at its next blank
                set_open(false);
                sNet = false;
            }
            bool byCode = tab == 0 ? useCode : roomCode[0] != '\0';
            if (state != 0) {
                lastState = state;
            }
            if (tab == 2) {
                quick_status(state, lastState, name);
            } else if (state == 3 || state == 1) { // joining a code: asking the service, then reaching the lobby's owner
                ImGui::TextUnformatted(Port_LobbyCheckingData() ? T("Checking your game data... Connecting begins when it is done.")
                                       : state == 1 ? T("Found the lobby. Connecting to its owner...") : T("Looking for the lobby..."));
                if (ImGui::Button(TL("Cancel"), ImVec2(U(120.0f), 0.0f))) {
                    Port_LobbyCancel();
                    lastState = 0;
                }
            } else {
                if (lastState == -3) {
                    ImGui::TextWrapped("%s", Port_LobbyError());
                } else if (lastState == -4) {
                    ImGui::TextWrapped(T("The two games could not reach each other, directly or through the relay. "
                                       "Hosting on a port (with port forwarding or a virtual network such as Tailscale) still works."));
                }
                bool can = Port_OnlineBlocked() == NULL && (byCode ? (tab == 0 || strlen(roomCode) == 6) : atoi(port) > 0 && atoi(port) < 65536 && (tab == 0 || address[0] != '\0'));
                bool lobby = false; // a lobby was opened or joined: its page is the screens' (the main menu opens it)
                ImGui::BeginDisabled(!can);
                if (ImGui::Button(tab == 0 ? TL("Open a lobby") : TL("Join the lobby"), ImVec2(U(200.0f), 0.0f))) {
                    Port_NetNameSet(name);
                    Port_SettingTextSave("net_name", name);
                    lastState = 0;
                    if (tab == 0) {
                        if (roll < 0) {
                            roll = Port_RollCan() ? 4 : 0;
                        }
                        if (battle < 0) {
                            battle = 0;
                        }
                        if (speed < 0) {
                            speed = Port_NetSpeedStandard();
                        }
                        Port_SettingSave("net_speed_host", speed);
                        Port_SettingSave("net_battle", battle);
                        Port_SettingSave("net_time", timeLimit);
                        Port_SettingSave("net_rollback2", roll * 2);
                        Port_SettingSave("net_delay2", delay - 1);
                        Port_LobbyCancel();
                        Port_LobbyCreate(useCode ? 1 : 0, useCode ? 0 : atoi(port), battle, timeLimit, speed, roll * 2, delay); // (the lobby's delay: 0 automatic, else frames + 1, as here)
                        lobby = true;
                    } else if (byCode) {
                        Port_NetOptions(-1, -1);
                        Port_LobbyStartCode(0, roomCode); // (a lobby's code: Port_LobbyPoll says 5, below, and this game is its member)
                    } else {
                        Port_LobbyCancel();
                        Port_LobbyJoin(address, atoi(port));
                        lobby = true;
                    }
                    Port_SettingsWrite();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button(TL("Back"), ImVec2(U(120.0f), 0.0f))) {
                    open = false;
                }
                if (lobby) {
                    const char *said = MenuTranslation_PortText(PORT_TEXT_LOBBY_JOINED);
                    Port_UiNotice(said != NULL ? said : "You are in the lobby. Its screen opens from the main menu (Tenkaichi Budokai Online).");
                    set_open(false);
                    ImGui::EndDisabled(); // (part 209)
                    ImGui::End();
                    return;
                }
                if (state == -2) {
                    ImGui::TextWrapped(T("The other game is a different version. Everyone needs the same release."));
                } else if (state < 0) {
                    ImGui::TextWrapped(T("The search could not be started."));
                }
            }
        }
        ImGui::EndDisabled(); // (part 209)
        ImGui::Spacing();
        ImGui::TextDisabled(T("In a match both players get the same roster, with everything unlocked, and your own save is"));
        ImGui::TextDisabled(T("left alone. When the match ends everyone is back on the lobby's page."));
    }
    ImGui::End();
    if (!open) {
        Port_LobbyCancel();
        set_open(false);
    }
}

void Ui_Toggle(void) {
    if (sReady && !sQuit) {
        set_open(!sOpen);
    }
}

static void bind(int value) {
    if (sCapAction < PORT_ACTIONS && PortTas_SettingsLocked()) { // (part 209: a player's binding, while a Lab movie plays)
        PortTas_Say("Not while a Lab movie plays");
        return;
    }
    if (sCapAction == PORT_ACTIONS) { // the row "Open this window"
        if (sCapKind == 1) {
            *PortInput_OverlayKey() = value > 0 ? value : SDL_SCANCODE_F1; // (cleared = F1 again: a keyboard always has a way in)
        } else if (value < PORT_PAD_LT) { // (a button, not a trigger)
            *PortInput_OverlayPad() = value;
        }
    } else if (sCapAction == PORT_ACTIONS + 1) { // the row "Open online chat"
        if (sCapKind == 1) {
            *PortInput_ChatKey() = value > 0 ? value : SDL_SCANCODE_TAB;
        }
    } else if (sCapKind == 1) {
        PortInput_Keys(sCapPlayer)[sCapAction] = value;
    } else {
        PortInput_PadButtons(sCapPlayer)[sCapAction] = value;
    }
    PortInput_Save();
}

// (part chat13) Where the chat is: a session of 4's room (the meeting point's lobby / session: PortChat_Room 1 read only,
// 2 read and write; *mm a matchmaker's room), else a 2-copy match as before (3), else none (0).
static int chat_where(int *mm) {
    int m = 0, room = sReady ? PortChat_Room(&m) : 0;
    if (mm != NULL) {
        *mm = m;
    }
    if (room > 0) {
        return room;
    }
    return sReady && Port_NetActive() && !Port_NetSpectating() && !Port_NetWatching4() ? 3 : 0; // (espect12b: spectators read, never send)
}

static bool chat_can_open(void) {
    int w = chat_where(NULL);
    // (part chat13) in a room the box opens also with the chat off (it says how to turn it on) and read only (mute, on / off)
    return sReady && !sOpen && !sQuit && w != 0 && (w != 3 || PortChat_Enabled());
}

static void chat_open(void) {
    int mm = 0;
    sChat = true;
    sChatFocus = true;
    sChatKeyHeld = true;
    sChatSoon = false;
    sChatSel = -1;
    sChatScroll = 0;
    sChatSeenN = PortChat_Count();
    if (chat_where(&mm) != 3 && mm && !PortChat_Rivals()) {
        sChatTeam = true; // (Ranked / Quick with the rivals off: only the partner)
    }
    gPortChatTyping = 1;
    ImGui::GetIO().ClearInputKeys(); // (it saw none of the keys while the line was put away: no key is down for it)
}

static void chat_close(void) {
    sChat = false;
    sChatSel = -1;
    gPortChatTyping = 0;
    PortInput_SwallowKeys(); // (Enter, which sent the line, is START: not the game's until it is let go)
}

static const char *chat_tr(const char *en) { // (part chat13) the overlay's words in the chosen language (online_<lang>.json)
    const char *t = MenuTranslation_Line(en);
    return t != NULL ? t : en;
}

// (part chat13) Appends typed / pasted text to the line: whole UTF-8 characters, no control characters (a pasted line
// break is a space), at most CHAT_ROOM_CHARS characters in a room (CHAT_TEXT bytes in a 2-copy match).
static void chat_append(const char *in) {
    size_t n = strlen(sChatBuf);
    int chars = 0;
    for (const unsigned char *p = (const unsigned char *)sChatBuf; *p; p++) {
        chars += (*p & 0xC0) != 0x80;
    }
    bool room = chat_where(NULL) != 3;
    size_t maxBytes = room ? CHAT_ROOM_BYTES : CHAT_TEXT;
    for (const unsigned char *p = (const unsigned char *)in; *p;) {
        unsigned c = *p;
        int k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool ok = k != 0;
        for (int j = 1; ok && j < k; j++) {
            ok = (p[j] & 0xC0) == 0x80;
        }
        if (ok && k == 1 && (c < 0x20 || c == 0x7F)) {
            ok = false;
            if (c == '\n' || c == '\r' || c == '\t') {
                if (n + 1 <= maxBytes && (!room || chars < CHAT_ROOM_CHARS)) {
                    sChatBuf[n++] = ' ';
                    chars++;
                }
            }
        }
        if (!ok) {
            p++;
            continue;
        }
        if (n + (size_t)k > maxBytes || (room && chars >= CHAT_ROOM_CHARS)) {
            break;
        }
        memcpy(sChatBuf + n, p, (size_t)k);
        n += (size_t)k;
        chars++;
        p += k;
    }
    sChatBuf[n] = '\0';
}

// (part chat13) Up / Down: the next line of another player, older (dir -1) or newer (+1); past the newest: none.
static void chat_pick(int dir) {
    unsigned n = PortChat_Count(), first = n > 32 ? n - 32 : 0;
    int i = sChatSel < 0 ? (dir < 0 ? (int)n : -1) : sChatSel;
    for (i += dir; i >= (int)first && i < (int)n; i += dir) {
        PortChatLine l;
        if (PortChat_Line((unsigned)i, &l) && !l.mine && !l.notice && l.sender[0] != '\0') {
            sChatSel = i;
            sChatReveal = true; // (part chat13b: the list scrolls to it; the box keeps its size)
            return;
        }
    }
    if (dir > 0) {
        sChatSel = -1;
        sChatScroll = 0; // (past the newest: back to the newest lines)
    }
}

// The chat while a line is typed: the keyboard is the line's; Esc puts it away. 1 = the event was used.
// (part chat13) The line is the overlay's own (no ImGui field): Enter sends, Backspace, Ctrl+V pastes; in a room the chat
// key (Tab) changes the channel, Up / Down pick a line, Ctrl+M mutes / unmutes who said it, Ctrl+R the rivals (Ranked /
// Quick), Ctrl+O the whole chat on / off. In a 2-copy match the chat key closes as before and Ctrl+M mutes the rival.
static int chat_event(const SDL_Event *ev) {
    int key = *PortInput_ChatKey(), mm = 0, where = chat_where(&mm);
    if (ev->type == SDL_EVENT_KEY_UP && (int)ev->key.scancode == key) {
        sChatKeyHeld = false;
    }
    if (ev->type == SDL_EVENT_TEXT_INPUT) {
        if (!sChatKeyHeld && PortChat_Enabled() && where != 1) { // (sChatKeyHeld: the letter of the key that opened the line)
            chat_append(ev->text.text);
            sChatSoon = false;
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) { // (part chat13b) the wheel scrolls the list (up = older); nothing of it reaches the game
        float dy = ev->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev->wheel.y : ev->wheel.y;
        int step = dy >= 2.0f || dy <= -2.0f ? (int)dy : dy > 0.0f ? 1 : dy < 0.0f ? -1 : 0;
        sChatScroll = sChatScroll + step < 0 ? 0 : sChatScroll + step;
        sChatReveal = false;
        return 1;
    }
    if (ev->type != SDL_EVENT_KEY_DOWN) {
        return ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_EDITING || ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               ev->type == SDL_EVENT_MOUSE_BUTTON_UP;
    }
    SDL_Scancode sc = ev->key.scancode;
    bool ctrl = (ev->key.mod & SDL_KMOD_CTRL) != 0;
    if (sc == SDL_SCANCODE_PAGEUP || sc == SDL_SCANCODE_PAGEDOWN) { // (part chat13b) a few lines at a time
        sChatScroll = sChatScroll + (sc == SDL_SCANCODE_PAGEUP ? 3 : -3) < 0 ? 0 : sChatScroll + (sc == SDL_SCANCODE_PAGEUP ? 3 : -3);
        sChatReveal = false;
        return 1;
    }
    if (sc == SDL_SCANCODE_ESCAPE) {
        chat_close();
        return 1;
    }
    if (!ev->key.repeat && key > 0 && (int)sc == key && !sChatKeyHeld) {
        if (where == 3) {
            chat_close();
        } else if (mm && !PortChat_Rivals()) {
            sChatTeam = true;
            PortChat_Notice(chat_tr("Rivals are off: only your partner reads you (Ctrl+R)."));
        } else {
            sChatTeam = !sChatTeam;
        }
        return 1;
    }
    if (ctrl && !ev->key.repeat && sc == SDL_SCANCODE_O) {
        PortChat_EnabledSet(!PortChat_Enabled());
        if (PortChat_Enabled()) {
            PortChat_Notice(chat_tr("The chat is on."));
        }
        return 1;
    }
    if (!PortChat_Enabled()) {
        return 1;
    }
    if (ctrl && !ev->key.repeat && sc == SDL_SCANCODE_R && where != 3 && mm) {
        PortChat_RivalsSet(!PortChat_Rivals());
        if (!PortChat_Rivals()) {
            sChatTeam = true;
        }
        PortChat_Notice(chat_tr(PortChat_Rivals() ? "Rivals' lines: shown." : "Rivals' lines: hidden."));
        return 1;
    }
    if (ctrl && !ev->key.repeat && sc == SDL_SCANCODE_M) {
        if (where == 3) {
            PortChat_MutedSet(!PortChat_Muted());
        } else {
            PortChatLine l;
            if (sChatSel >= 0 && PortChat_Line((unsigned)sChatSel, &l) && !l.mine && !l.notice) {
                int on = !PortChat_NickMuted(l.sender);
                PortChat_NickMuteSet(l.sender, on);
                char line[160];
                SDL_snprintf(line, sizeof(line), chat_tr(on ? "Muted: %s" : "Not muted any more: %s"), l.sender);
                PortChat_Notice(line);
                sChatSel = -1;
            } else {
                PortChat_Notice(chat_tr("Pick a line with Up / Down first."));
            }
        }
        return 1;
    }
    if (ctrl && sc == SDL_SCANCODE_V && where != 1) {
        char *clip = SDL_GetClipboardText();
        if (clip != NULL) {
            chat_append(clip);
            SDL_free(clip);
        }
        return 1;
    }
    if (sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_DOWN) {
        if (where != 3) {
            chat_pick(sc == SDL_SCANCODE_UP ? -1 : 1);
        }
        return 1;
    }
    if (sc == SDL_SCANCODE_BACKSPACE) {
        size_t n = strlen(sChatBuf);
        while (n > 0 && ((unsigned char)sChatBuf[n - 1] & 0xC0) == 0x80) {
            n--;
        }
        sChatBuf[n > 0 ? n - 1 : 0] = '\0';
        return 1;
    }
    if ((sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && !ev->key.repeat) {
        const char *p = sChatBuf;
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0' || where == 1) {
            chat_close();
        } else if (where == 3 ? PortChat_Say(sChatBuf) : PortChat_RoomSay(sChatTeam ? 1 : 0, sChatBuf)) {
            sChatBuf[0] = '\0';
            chat_close();
        } else { // (too soon after the line before: kept, to be sent again; a room's notice says so)
            sChatSoon = true;
        }
        return 1;
    }
    return 1;
}

// (part 175) The TAS panel: Ctrl+Shift+F1 (part 178; it was Alt+F1, which the NVIDIA overlay takes for itself on the
// user's PC) opens and closes it anywhere offline (menus, the character select, a fight, the game's pause; over the
// settings window too). Online -- a session, a match, a lobby, or once a session ran in this program -- Ctrl+Shift+F1
// does nothing at all. The panel takes the mouse only: keyboard and controller stay the game's (F5 / F6 / F7 work with
// it up). Esc closes it (when the settings window is not up). Called before PortInput_Hotkey, which leaves
// Ctrl+Shift+F1 (and Alt+F1) alone.
static bool tas_offline(void) {
    return !PortTas_NetEver() && !Port_NetActive() && !Lobby_Active();
}

// (part 200) The Keys tab's "click, press the key" and Open movie's Rename end: the keyboard is the game's again once the
// keys held now are let go (the key taken, Enter that sent the name: not the game's).
static bool sTasRenameEsc; // (Esc while a name is typed: the panel closes the Rename window)
static void tas_capture_end(void) {
    sTasCapture = -1;
    gPortLabTyping = sTasRenaming || sMacroCapture >= 0 ? 1 : 0;
    PortInput_SwallowKeys();
}

static void tas_rename_end(void) {
    sTasRenaming = false;
    gPortLabTyping = sTasCapture >= 0 || sMacroCapture >= 0 ? 1 : 0;
    PortInput_SwallowKeys();
}

// (part 202) the Macros tab's "click, press the key or the controller button" ends: keyboard and controllers are the game's
// again once what is held now is let go (the key or the button taken: not the game's).
static void macro_capture_end(void) {
    sMacroCapture = -1;
    gPortLabTyping = sTasRenaming || sTasCapture >= 0 ? 1 : 0;
    gPortLabPadCapture = 0;
    PortInput_SwallowKeys();
    PortInput_Swallow();
}

static void macro_capture_begin(int i) {
    if (sTasCapture >= 0) {
        tas_capture_end();
    }
    sMacroCapture = i;
    gPortLabTyping = 1;
    gPortLabPadCapture = 1;
    snprintf(sMacroMsg, sizeof(sMacroMsg), "Macro %d: press a key, or a button of controller 1's controller (Esc cancels)", i + 1);
    sMacroBad = false;
}

static void macro_capture_take(int v) {
    sMacroBad = !PortTas_MacroSetTrigger(sMacroCapture, v, sMacroMsg, (int)sizeof(sMacroMsg));
    macro_capture_end();
}

static bool tas_modifier(int sc) {
    return sc == SDL_SCANCODE_LSHIFT || sc == SDL_SCANCODE_RSHIFT || sc == SDL_SCANCODE_LCTRL || sc == SDL_SCANCODE_RCTRL ||
           sc == SDL_SCANCODE_LALT || sc == SDL_SCANCODE_RALT || sc == SDL_SCANCODE_LGUI || sc == SDL_SCANCODE_RGUI;
}

int Ui_TasEvent(const SDL_Event *ev) {
    if (!sReady) {
        return 0;
    }
    if (sTasCapture >= 0 && (!sTasOpen || sOpen || sQuit)) { // (part 200: the panel went away while a key was being taken)
        tas_capture_end();
    }
    if (sTasRenaming && (!sTasOpen || sOpen || sQuit)) {
        tas_rename_end();
    }
    if (sMacroCapture >= 0 && (!sTasOpen || sOpen || sQuit || !tas_offline())) { // (part 202) the panel went away meanwhile
        macro_capture_end();
    }
    if (sMacroCapture >= 0) { // (part 202) the next key (no modifier kept) or controller 1's next button / trigger is the trigger
        if (ev->type == SDL_EVENT_KEY_DOWN) {
            int sc = (int)ev->key.scancode;
            if (!ev->key.repeat && sc == SDL_SCANCODE_ESCAPE) {
                snprintf(sMacroMsg, sizeof(sMacroMsg), "Cancelled: macro %d keeps its trigger", sMacroCapture + 1);
                sMacroBad = false;
                macro_capture_end();
            } else if (!ev->key.repeat && !tas_modifier(sc)) {
                macro_capture_take(sc);
            }
            return 1;
        }
        if (ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT || ev->type == SDL_EVENT_TEXT_EDITING) {
            return 1;
        }
        if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && ev->gaxis.value > 20000 &&
                                                          (ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ev->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))) {
            SDL_JoystickID mine = PortInput_PlayerPadId(0), which = ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? ev->gbutton.which : ev->gaxis.which;
            if (mine == 0) {
                snprintf(sMacroMsg, sizeof(sMacroMsg), "Controller 1 has no controller now (F1 > Controls): use a key, or Esc");
                sMacroBad = true;
            } else if (which != mine) {
                snprintf(sMacroMsg, sizeof(sMacroMsg), "That is not controller 1's controller: press one of its buttons, a key, or Esc");
                sMacroBad = true;
            } else {
                macro_capture_take(PortTas_MacroPadValue(ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? (int)ev->gbutton.button
                                                         : ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? PORT_PAD_LT : PORT_PAD_RT));
            }
            return 1;
        }
        if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
            return 1;
        }
    }
    if (sTasCapture >= 0) { // (part 200) the next key (with the modifiers held) becomes the action's; Esc cancels; before
                            // anything else sees it (F1, Ctrl+Shift+F1, Esc are refused as taken, not acted on)
        if (ev->type == SDL_EVENT_KEY_DOWN) {
            int sc = (int)ev->key.scancode;
            if (!ev->key.repeat && sc == SDL_SCANCODE_ESCAPE) {
                snprintf(sTasKeyMsg, sizeof(sTasKeyMsg), "Cancelled: \"%s\" keeps its key", PortTas_KeyLabel(sTasCapture));
                sTasKeyBad = false;
                tas_capture_end();
            } else if (!ev->key.repeat && !tas_modifier(sc)) {
                int mods = ((ev->key.mod & SDL_KMOD_SHIFT) ? 1 : 0) | ((ev->key.mod & SDL_KMOD_CTRL) ? 2 : 0) | ((ev->key.mod & SDL_KMOD_ALT) ? 4 : 0);
                sTasKeyBad = !PortTas_KeySet(sTasCapture, sc + 1024 * mods, sTasKeyMsg, (int)sizeof(sTasKeyMsg));
                tas_capture_end();
            }
            return 1;
        }
        if (ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT || ev->type == SDL_EVENT_TEXT_EDITING) {
            return 1;
        }
    }
    if (sTasRenaming) { // (part 200) the keyboard types the movie's new name (the panel's text field); Esc closes it
        if (ev->type == SDL_EVENT_KEY_DOWN && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
            sTasRenameEsc = true;
            return 1;
        }
        if (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT || ev->type == SDL_EVENT_TEXT_EDITING) {
            ImGui_ImplSDL3_ProcessEvent(ev);
            return 1;
        }
    }
    if (ev->type == SDL_EVENT_KEY_DOWN && ev->key.scancode == SDL_SCANCODE_F1 && (ev->key.mod & SDL_KMOD_CTRL) != 0 &&
        (ev->key.mod & SDL_KMOD_SHIFT) != 0) {
        if (gPortInputCapture || sQuit || !tas_offline()) {
            return 0; // (a binding being taken gets it as before; online: nothing)
        }
        if (!ev->key.repeat) {
            sTasOpen = !sTasOpen;
            sTasFocus = sTasOpen;
            sTasScan = sTasOpen;
            if (PortTas_RecInfo(nullptr, nullptr)) {
                PortInput_SwallowKeys(); // (part 190: a Shift bound to SELECT is not recorded while the panel's keys are held)
            }
        }
        return 1;
    }
    if (!sTasOpen || sOpen || sQuit) {
        return 0; // (with the settings window up, Ui_Event gives the mouse to both windows)
    }
    if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
        sTasOpen = false;
        return 1;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_BUTTON_UP || ev->type == SDL_EVENT_MOUSE_WHEEL ||
        ev->type == SDL_EVENT_MOUSE_MOTION) {
        ImGui_ImplSDL3_ProcessEvent(ev);
        return 1;
    }
    if (ev->type == SDL_EVENT_WINDOW_MOUSE_LEAVE || ev->type == SDL_EVENT_WINDOW_FOCUS_LOST || ev->type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        ImGui_ImplSDL3_ProcessEvent(ev); // (the panel's idea of where the mouse is)
    }
    return 0;
}

int Ui_Event(const SDL_Event *ev) {
    if (!sReady) {
        return 0;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_ADDED || ev->type == SDL_EVENT_GAMEPAD_REMOVED) { // (also while it is closed: its list of controllers)
        ImGui_ImplSDL3_ProcessEvent(ev);
        return 0;
    }
    // (part 209: not while a Lab movie plays: the keypad is the game's screen, which the movie's reads work)
    if (!sOpen && !sQuit && !sChat && !PortTas_SettingsLocked() && PortInput_TboEvent(ev)) { // typed on a keypad of Tenkaichi Budokai Online
        return 1;
    }
    if (sQuit && PortQuit_Active()) { // game dialog: keyboard and controller operate its native Yes / No plates
        if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat) {
            SDL_Scancode key = ev->key.scancode;
            if (key == SDL_SCANCODE_ESCAPE) { PortQuit_Action(PORT_QUIT_CANCEL); }
            else if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER || key == SDL_SCANCODE_SPACE) {
                PortQuit_Action(PORT_QUIT_CONFIRM);
            } else if (key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT ||
                       key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN) {
                if (PortQuit_Ready()) { say_quit_button(1 - PortQuit_Cursor(), 1); }
                PortQuit_Action(PORT_QUIT_MOVE);
            }
        } else if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            SDL_GamepadButton button = (SDL_GamepadButton)ev->gbutton.button;
            if (button == SDL_GAMEPAD_BUTTON_SOUTH) { PortQuit_Action(PORT_QUIT_CONFIRM); }
            else if (button == SDL_GAMEPAD_BUTTON_EAST) { PortQuit_Action(PORT_QUIT_CANCEL); }
            else if (button == SDL_GAMEPAD_BUTTON_DPAD_LEFT || button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT ||
                     button == SDL_GAMEPAD_BUTTON_DPAD_UP || button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) {
                if (PortQuit_Ready()) { say_quit_button(1 - PortQuit_Cursor(), 1); }
                PortQuit_Action(PORT_QUIT_MOVE);
            }
        }
        return 1;
    }
    if (box_up() && !sOpen && !sQuit) { // (part upd102) the update's notice: its keys and buttons are its own
        return box_event(ev);
    }
    if (sChat && !sOpen && !sQuit) {
        return chat_event(ev);
    }
    if (!sOpen && !sQuit && (Port_NetSpectating() || Port_NetWatching4()) && ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
        gPortSpecMenuAsk = 1; // a spectator's own pause menu (the game's, over the match: only on this screen)
        return 1;
    }
    if (!sOpen && !sQuit && Port_NetSpectating() &&
        ((ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && ev->key.scancode == SDL_SCANCODE_V) ||
         (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev->gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER))) {
        spec_view_next(); // (a spectator's keys and controller play nobody: the view is all they change)
        return 1;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && *PortInput_ChatKey() > 0 && (int)ev->key.scancode == *PortInput_ChatKey() &&
        chat_can_open()) {
        chat_open();
        return 1;
    }
    if (sQuit) { // fallback when the native dialog resource cannot be loaded
        if (ev->type == SDL_EVENT_KEY_DOWN && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
            sQuitNo = sQuitNo || !ev->key.repeat; // (taken away where it is drawn)
            return 1;
        }
        ImGui_ImplSDL3_ProcessEvent(ev);
        return ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT ||
               ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_BUTTON_UP || ev->type == SDL_EVENT_MOUSE_WHEEL;
    }
    if (!sOpen) {
        return 0;
    }
    if (sCapKind != 0) { // the next key or button is the binding; Esc leaves it as it was, Delete clears it
        bool done = false;
        if (ev->type == SDL_EVENT_KEY_DOWN) {
            if (ev->key.scancode == SDL_SCANCODE_DELETE || ev->key.scancode == SDL_SCANCODE_BACKSPACE) {
                bind(sCapKind == 1 ? 0 : -1);
            } else if (ev->key.scancode != SDL_SCANCODE_ESCAPE && sCapKind == 1) {
                bind((int)ev->key.scancode);
            }
            done = ev->key.scancode == SDL_SCANCODE_ESCAPE || ev->key.scancode == SDL_SCANCODE_DELETE ||
                   ev->key.scancode == SDL_SCANCODE_BACKSPACE || sCapKind == 1;
        } else if (sCapKind == 2 && ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            bind((int)ev->gbutton.button);
            done = true;
        } else if (sCapKind == 2 && ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && ev->gaxis.value > 20000 &&
                   (ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ev->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
            bind(ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? PORT_PAD_LT : PORT_PAD_RT);
            done = true;
        }
        if (done) {
            sCapKind = 0;
            gPortInputCapture = 0;
        }
        if (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP) {
            return 1;
        }
    } else if (ev->type == SDL_EVENT_KEY_DOWN && ev->key.scancode == SDL_SCANCODE_ESCAPE) {
        set_open(false);
        return 1;
    }
    ImGui_ImplSDL3_ProcessEvent(ev);
    return ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT ||
           ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_BUTTON_UP || ev->type == SDL_EVENT_MOUSE_WHEEL;
}

static const char *pad_source_name(int src) {
    static const char *names[] = {N_("A / Cross"), N_("B / Circle"), N_("X / Square"), N_("Y / Triangle"), N_("Back / Select"), N_("Guide"), N_("Start"),
                                  N_("Left stick click"), N_("Right stick click"), N_("Left shoulder"), N_("Right shoulder"), N_("D-pad up"),
                                  N_("D-pad down"), N_("D-pad left"), N_("D-pad right"), N_("Misc 1"), N_("Right paddle 1"), N_("Left paddle 1"),
                                  N_("Right paddle 2"), N_("Left paddle 2"), N_("Touchpad")};
    static char other[24];
    if (src == PORT_PAD_LT) { return T("Left trigger"); }
    if (src == PORT_PAD_RT) { return T("Right trigger"); }
    if (src < 0) { return "-"; }
    if (src < (int)(sizeof(names) / sizeof(names[0]))) { return T(names[src]); }
    snprintf(other, sizeof(other), T("Button %d"), src);
    return other;
}

static bool tab(const char *label, int index) {
    ImGuiTabItemFlags flags = sForceTab == index ? ImGuiTabItemFlags_SetSelected : 0;
    bool on = ImGui::BeginTabItem(label, NULL, flags);
    if (on && sForceTab < 0) {
        sTab = index;
    }
    return on;
}

static void video_tab(PortVideo &v) {
    static const struct { const char *name; int milli; } aspects[] = {{N_("4:3 (original)"), 1333}, {"16:10", 1600}, {"16:9", 1778}, {"21:9", 2389}, {"32:9", 3556}};
    char label[64];
    int best = 0, count = 0;

    snprintf(label, sizeof(label), "%dx  (%d x %d)", v.scale, 512 * v.scale, 448 * v.scale);
    if (ImGui::BeginCombo(TL("Internal resolution"), label)) {
        for (int n = 1; n <= 8; n++) {
            snprintf(label, sizeof(label), "%dx  (%d x %d)", n, 512 * n, 448 * n);
            if (ImGui::Selectable(label, n == v.scale)) { v.scale = n; }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("How finely the game is drawn. 1x is the PlayStation 2's own resolution.\nHigher is sharper and uses more video memory."));
    for (int i = 1; i < (int)(sizeof(aspects) / sizeof(aspects[0])); i++) {
        if (abs(aspects[i].milli - v.aspectMilli) < abs(aspects[best].milli - v.aspectMilli)) { best = i; }
    }
    ImGui::BeginDisabled(sLabLock); // (part 209: the fight's camera and effects are the game's state)
    if (ImGui::BeginCombo(TL("Aspect ratio"), T(aspects[best].name))) {
        for (int i = 0; i < (int)(sizeof(aspects) / sizeof(aspects[0])); i++) {
            if (ImGui::Selectable(T(aspects[i].name), i == best)) { v.aspectMilli = aspects[i].milli; }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(T("Wider than 4:3 shows more of the fight to the sides. Menus are stretched."));
    if (ImGui::BeginCombo(TL("2D filtering"), v.smooth2d ? T("Smooth") : T("Sharp (console)"))) {
        if (ImGui::Selectable(TL("Sharp (console)"), !v.smooth2d)) { v.smooth2d = 0; }
        if (ImGui::Selectable(TL("Smooth"), v.smooth2d != 0)) { v.smooth2d = 1; }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("How the display of a fight, the menus and text are drawn above 1x internal resolution.\n"
                          "Sharp: each of the PlayStation 2's pixels is a block. Smooth: as an emulator shows them.\n"
                          "No difference at 1x."));
    bool full = v.fullscreen != 0;
    if (ImGui::Checkbox(TL("Full screen"), &full)) { v.fullscreen = full; }
    ImGui::SameLine();
    ImGui::TextDisabled("(F11)");
    {
        bool vs = v.vsync != 0, fs = v.frameSkip != 0;
        if (ImGui::Checkbox(TL("V-sync"), &vs)) { v.vsync = vs; }
        ImGui::SetItemTooltip(T("Each picture waits for the display's refresh. Turn it on if the picture tears.\n"
                              "Off is the default: it adds a little delay."));
        if (ImGui::Checkbox(TL("Skip pictures instead of slowing down"), &fs)) { v.frameSkip = fs; }
        ImGui::SetItemTooltip(T("When this machine cannot show a picture in time, the game normally runs slower.\n"
                              "With this on it stays at full speed and leaves pictures out instead (choppier,\n"
                              "not slower). It helps where the graphics chip is the slow part. On by default."));
        {
            bool late = Port_LateInput() != 0;
            if (ImGui::Checkbox(TL("Low input lag (experimental)"), &late)) { Port_LateInputSet(late); }
            ImGui::SetItemTooltip(T("The game reads the controller, computes, and then waits before the picture is shown:\n"
                                  "about 33 ms in a fight. With this on the wait comes first, so the picture follows\n"
                                  "your press by the few milliseconds the machine needs. The game itself is unchanged.\n"
                                  "With Smooth motion as well: its in-between picture then follows your press at once and\n"
                                  "the full one a refresh later. Not used online. Off by default: on a machine that\n"
                                  "cannot keep up it may stutter where the original order would not."));
        }
        {
            extern int Port_Setting(const char *name, int def);
            extern void Port_SettingSave(const char *name, int value);
            bool thr = Port_Setting("render_thread", Port_Setting("tagteam", 0) != 0 ? 1 : 0) != 0; // (Tag Team: on by default, gs_core.c)
            if (ImGui::Checkbox(TL("Render on a second processor core (experimental, after a restart)"), &thr)) {
                Port_SettingSave("render_thread", thr ? 1 : 0);
                Port_SettingsWrite(); /* (kept outside the window's own values: written here, or it was lost at the end) */
            }
            ImGui::SetItemTooltip(T("The picture is prepared and shown on a core of its own while the game computes the next\n"
                                  "moment: faster where the processor is the slow part (older or low-power machines).\n"
                                  "The same picture and the same game. Takes effect when the game is started again.\n"
                                  "Not with the OpenGL renderer, and not on machines with two cores or fewer."));
        }
    }
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (v.display > count) { v.display = 0; }
    snprintf(label, sizeof(label), "%s", v.display == 0 ? T("Chosen by the desktop") : SDL_GetDisplayName(displays[v.display - 1]));
    if (ImGui::BeginCombo(TL("Display"), label)) {
        if (ImGui::Selectable(TL("Chosen by the desktop"), v.display == 0)) { v.display = 0; }
        for (int i = 0; i < count; i++) {
            snprintf(label, sizeof(label), "%d: %s", i + 1, SDL_GetDisplayName(displays[i]));
            if (ImGui::Selectable(label, v.display == i + 1)) { v.display = i + 1; }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("Takes effect the next time the game starts."));
    SDL_free(displays);
    {   // which renderer draws the game: Vulkan (the default) or OpenGL 3.3, for machines without a working Vulkan
        static const char *const kApi[] = {"Vulkan", "OpenGL"};
        static int api = -1;
        if (api < 0) {
            api = Port_Setting("gpu_api", 0) == 1 ? 1 : 0;
        }
        if (ImGui::Combo(TL("Renderer"), &api, kApi, 2)) {
            Port_SettingSave("gpu_api", api);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("Takes effect the next time the game starts. Both draw the same picture; Vulkan is faster.\n"
                              "If the chosen one cannot start, the game tries the other."));
        if (api != (sGL ? 1 : 0)) {
            ImGui::TextDisabled(T("Running now: %s. %s from the next start."), kApi[sGL ? 1 : 0], kApi[api]);
        }
        ImGui::TextWrapped(T("Active GPU: %s"), sGpuName);
    }
    {
        // In-between pictures (gs_draw.c): the fight is computed 30 times a second, as on the console; with this
        // on one more picture is drawn between each two. The game itself, its replays and online play are the same.
        static const char *kSmooth[] = { N_("Off (30, as the console)"), N_("60 pictures a second"), N_("120 pictures a second"), N_("240 pictures a second") };
        int smooth = gsInterp < 0 ? 0 : gsInterp > 3 ? 3 : gsInterp;
        ImGui::SetNextItemWidth(U(416.0f));
        if (ImGui::Combo(TL("Smooth motion"), &smooth, TA(kSmooth, 4), 4)) {
            gsInterp = smooth;
            Port_SettingSave("interp", gsInterp);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("Experimental. The game computes a fight 30 times a second. With this, more pictures are\n"
                              "drawn between each two. The fight itself does not change, and neither does online play.\n"
                              "The newest picture reaches the screen later: 17 ms at 60, 25 ms at 120, 29 ms at 240.\n"
                              "Choose what your screen can show. F9 switches it off and on."));
    }
    {
        // The size of these windows, the chat and the notices: larger with a taller picture by itself (sUiScale)
        static int steps = 20; // (in fives of a percent; while it is dragged)
        char shown[16];
        snprintf(shown, sizeof(shown), "%d%%%%", steps * 5);
        ImGui::SetNextItemWidth(U(416.0f));
        ImGui::SliderInt(TL("Menu size"), &steps, 10, 40, shown, ImGuiSliderFlags_AlwaysClamp);
        int pct = steps * 5;
        if (ImGui::IsItemDeactivatedAfterEdit()) { // (applied on letting go: the slider would move under the pointer)
            sUiScalePct = pct;
            Port_SettingSave("ui_scale", pct);
            Port_SettingsWrite();
        } else if (!ImGui::IsItemActive()) {
            steps = (sUiScalePct < 0 ? 100 : sUiScalePct) / 5;
        }
        ImGui::SetItemTooltip(T("The size of this window, the online windows, the chat and the notices. They already grow\n"
                              "with a picture taller than 1080 pixels; this makes them larger or smaller than that."));
    }
    {
        bool on = meter_on();
        if (ImGui::Checkbox(TL("Show frame rate, and the connection in an online match"), &on)) {
            sMeter = on;
            Port_SettingSave("meter", sMeter);
            Port_SettingsWrite();
        }
    }
    { // (part cfg) the player's FPS / ping box (stats_draw): in the game's style, in a corner of the picture
        stats_read();
        bool fps = sShowFps != 0, ping = sShowPing != 0, compact = sPingCompact != 0;
        if (ImGui::Checkbox(TL("Show FPS"), &fps)) {
            sShowFps = fps;
            Port_SettingSave("show_fps", sShowFps);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("The frames shown per second, in a corner of the picture."));
        ImGui::SameLine();
        if (ImGui::Checkbox(TL("Show ping"), &ping)) {
            sShowPing = ping;
            Port_SettingSave("show_ping", sShowPing);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("The connection's round trip in an online session (in a session of 4: the slowest link),\n"
                              "in the same corner. Steadied over the last 5 seconds."));
        ImGui::SameLine();
        if (ImGui::Checkbox(TL("Short ping"), &compact)) {
            sPingCompact = compact;
            Port_SettingSave("ping_compact", sPingCompact);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("The ping as \"45 ms\" only."));
        static const char *const kCorner[] = {N_("Top left"), N_("Top right"), N_("Bottom left"), N_("Bottom right")};
        int corner = sStatsCorner;
        ImGui::SetNextItemWidth(U(160.0f));
        if (ImGui::Combo(TL("FPS / ping corner"), &corner, TA(kCorner, 4), 4) && corner != sStatsCorner) {
            sStatsCorner = corner;
            Port_SettingSave("stats_corner", sStatsCorner);
            Port_SettingsWrite();
        }
    }
    ImGui::Spacing();
    if (v.texPackCount > 0) {
        bool on = v.texPack != 0;
        snprintf(label, sizeof(label), T("Texture pack (%d textures)"), v.texPackCount);
        if (ImGui::Checkbox(label, &on)) { v.texPack = on; }
        ImGui::SetItemTooltip(T("Replacement textures from the folder \"textures\" next to the game."));
    } else {
        ImGui::BeginDisabled();
        bool off = false;
        ImGui::Checkbox(TL("Texture pack (none found)"), &off);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(T("Put a pack's files (PCSX2 naming, .dds or .png) into a folder \"textures\" next to the game."));
    }
}

static void effects_tab(PortVideo &v) {
    static const struct { const char *name, *tip; } fx[7] = {
        {N_("Outline"), N_("The black line around the fighters.")},
        {N_("See-through tint"), N_("The tint that shows a fighter behind scenery.")},
        {N_("Depth tint"), N_("The haze that colours distant things.")},
        {N_("Glare and glow"), N_("The bloom around bright things and the sky's glare.")},
        {N_("Distance blur"), N_("The soft focus on distant scenery.")},
        {N_("Movement blur"), N_("The blur of the scenery while the view turns or moves fast.")},
        {N_("Weather"), N_("The haze of dust or mist that drifts over some stages (Desert and Rocky Area at noon, Rocky Area\n"
                    "in the evening, Kami's Lookout; Glacier, Muscle Tower and the Time Chamber have a little of it too).\n"
                    "A faint tint, made of big soft sprites over the whole picture: off, those stages run as fast as the\n"
                    "others (a fifth faster at 3x).")},
    };
    for (int i = 0; i < 7; i++) {
        bool on = !((v.fxOff >> i) & 1);
        if (ImGui::Checkbox(TL(fx[i].name), &on)) { v.fxOff = (v.fxOff & ~(1 << i)) | (on ? 0 : 1 << i); }
        ImGui::SetItemTooltip("%s", T(fx[i].tip));
        if (i == 6 && on) { /* Weather on: how much of it (fx_off bit 128: half the sprites) */
            static const char *const amount[2] = {N_("Full"), N_("Light")};
            int light = (v.fxOff >> 7) & 1;
            ImGui::Indent();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (ImGui::Combo(TL("Weather amount"), &light, TA(amount, 2), 2)) { v.fxOff = (v.fxOff & ~128) | (light ? 128 : 0); }
            ImGui::SetItemTooltip(T("Light: half of the haze's sprites, a thinner haze; about half of what switching it off gains."));
            ImGui::Unindent();
        }
    }
    ImGui::Spacing();
    ImGui::SliderInt(TL("Glow strength"), &v.glow, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip(T("The glow around characters and things (a Super Saiyan's hair, auras).\n"
                          "100%% is what the PlayStation 2 draws; the default here is 60%%."));
    ImGui::SliderInt(TL("Glare strength"), &v.glare, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip(T("The glare of the sky and the stage's light.\n"
                          "100%% is what the PlayStation 2 draws; the default here is 60%%."));
    bool sharp = v.sharpBlur != 0;
    if (ImGui::Checkbox(TL("Sharp stage blur"), &sharp)) { v.sharpBlur = sharp; }
    ImGui::SetItemTooltip(T("On: the stage's blur keeps the detail of the internal resolution (crisper, as other\n"
                          "emulators show it upscaled). Off: as soft as the PlayStation 2 draws it. No difference at 1x."));
}

// ---- the automatic update (gs/net_update.c) ----
// (Based on PR #107 by JosephLlacchua: the in-game download, its progress bar, the restart into the new version.)
// (part upd102, the owner: "que se busquen automáticamente seguido si tenés el juego abierto", "cada 5 minutos", "un
// cartel con botones de actualizar y reiniciar", automatic updates on by default and with an option to change it.)
// GitHub is asked for the newest published release a few seconds after start and then every 5 minutes while the game
// is open, unless "Check for updates" (update_check) is off: then nothing is asked by itself (F1 > Misc > Check now
// still asks). Not during an online session (asked again once it is over). An ask that fails waits longer before the
// next (10, 20, 40 minutes, at most an hour); GitHub's "not now" (403 / 429: 60 asks an hour for a connection without
// an account) at least 30 minutes; at most UPD_AUTO_MAX automatic asks a run (and net_update.c's own cap on every ask).
// Once a newer release is found it is not asked for again in this run (F1's Check now can).
// A newer release (its full number: 1.0.2; a local "dev" build is offered nothing):
//   - "Download updates automatically" (update_auto, on unless 0; a settings file without the key has it on) downloads
//     it in the background (not during an online session, nor in the online screens: it waits), checks it, and then
//     the notice offers Restart now / Later. A failed download is tried again twice (2 and 10 minutes later), then
//     the notice says so (Try again / Later).
//   - off: the notice offers Update / Later; Update downloads it (the notice shows how far; Hide puts it away), then
//     Restart now / Later.
//   - Later: no notice and no line over the menus for that version until the game is started again (F1 keeps its
//     buttons). The game never restarts by itself: only Restart now (the notice's or F1's) installs it.
// THE NOTICE (update_box): in the game's style (its message window and font, as the chat: no ImGui window), worked
// with the keyboard (arrows, Enter / Space, Esc) and a controller (D-pad / left stick, A / Cross, B / Circle); while it
// is up the game below gets nothing from either (gPortOverlayOpen, as the settings window). Only in the menus
// (gPortMenuMode), never in a fight, an online session or the online screens (mode 80), a Lab recording or movie, the
// first start's language list, with the settings window, the exit question, the chat or the Lab panel up: one that
// becomes due meanwhile waits for the next menu. All of it is the host program's: nothing of the game's state, nothing
// a rollback, a replay or a Lab recording sees.
// Not when nobody is looking (the offscreen and dummy video drivers); BT3_UPDATE_CHECK=1 / 0 says otherwise.
// Testing: BT3_UPDATE_AUTO=1 presses Update now and Restart now by itself; BT3_UPDATE_EVERY=<seconds> instead of 300
// between asks; BT3_UPDATE_TEST_KEYS="<key>@<seconds>,..." presses the notice's keys (L / R move, A choose, B close),
// each that long after the notice (or its last key) was shown; BT3_UPDATE_TEST_CHECKNOW=<seconds>: F1's Check now
// pressed that long after the start.
extern "C" int gPortMenuMode; // headless.c: the menus run (Progress_Main), 0 in a fight
static int sUpdCheck = -1;   // the setting update_check (asks by itself); -1 not read yet
static int sUpdAuto = -1;    // (part upd102) the setting update_auto (downloads by itself)
static Uint64 sUpdSince;     // when the game was first ready
static Uint64 sUpdNextAt;    // (part upd102) when the next automatic ask is due
static int sUpdFails;        // automatic asks that failed in a row
static int sUpdAutoAsks;     // automatic asks made in this run
static bool sUpdWaiting;     // an ask of this file's is out: its result sets the next one's time
static bool sUpdManual;      // F1's Check now was pressed: its result is shown there
static Uint64 sUpdManualAt;  // ... when (it can be pressed again 10 s later)
static char sUpdLaterVer[32]; // "Later" for this version: no notice nor line until the next start
static int sUpdPhase;        // the last download / install was: 1 automatic, 2 the player's download, 3 the player's restart
static int sUpdDlTries;      // automatic downloads tried in this run
static Uint64 sUpdDlAt;      // the next automatic download not before this
static bool sUpdNotes;       // "What's new" is open
static bool sUpdTold;        // the result of the last start's update was put over the picture
static char sUpdWhy[256];    // Restart now could not be done: why
static void set_notice(const char *text, Uint64 ms);
enum { UPD_AUTO_MAX = 300 };

// {version} and {percent} of a port catalog line put in (the English when the language has none)
static void upd_fill(char *out, size_t size, const char *id, const char *english, const char *version, int percent) {
    const char *line = MenuTranslation_PortText(id);
    char num[16];
    size_t n = 0;

    if (line == NULL || line[0] == '\0') {
        line = english;
    }
    SDL_snprintf(num, sizeof(num), "%d", percent);
    for (size_t i = 0; line[i] != '\0' && n + 1 < size; i++) {
        const char *put = SDL_strncmp(line + i, "{version}", 9) == 0 ? version : SDL_strncmp(line + i, "{percent}", 9) == 0 ? num : NULL;
        if (put != NULL) {
            for (size_t k = 0; put[k] != '\0' && n + 1 < size; k++) {
                out[n++] = put[k];
            }
            i += 8;
        } else {
            out[n++] = line[i];
        }
    }
    out[n] = '\0';
}

static int upd_percent(const UpdateStatus &u) {
    return u.total > 0 ? (int)(u.got * 100 / u.total) : 0;
}

static bool upd_online(void) { // an online session or a lobby is on: it is never interrupted
    return Port_NetActive() || Lobby_Active() || Port_NetSpectating() || Port_NetWatching4() || Relay4_On();
}

// (part upd102) ... or the online screens are up (a search may be under way): no download starts there either
static bool upd_online_area(void) {
    return upd_online() || Port_GameMode() == 80;
}

static bool upd_later(const char *version) { // "Later" was chosen for this version
    return version[0] != '\0' && SDL_strcmp(sUpdLaterVer, version) == 0;
}

static void upd_restart(void) {
    sUpdWhy[0] = '\0';
    if (upd_online()) {
        SDL_strlcpy(sUpdWhy, T("Finish the online session first."), sizeof(sUpdWhy));
        return;
    }
    Update_Install(); // (in a thread: update_tick starts the new version when it is done)
}

static void upd_download(int phase) { // (Update now / Update / Try again: the player's; or the automatic one)
    sUpdPhase = phase;
    Update_Download();
}

// (part upd102) F1 > Misc > Check now: asks GitHub at once (not twice within 10 s); its result is shown there
static void upd_check_now(void) {
    Uint64 now = SDL_GetTicks();
    if (sUpdManualAt != 0 && now - sUpdManualAt < 10000) {
        return;
    }
    sUpdManualAt = now;
    sUpdManual = true;
    sUpdWhy[0] = '\0';
    if (Update_CheckAgain()) {
        sUpdWaiting = true;
        fprintf(stderr, "bt3: update: F1 > Check now\n");
    }
}

// ---- (part upd102) THE NOTICE over the menus ----
enum { BOX_NONE, BOX_OFFER, BOX_PAGE, BOX_DOWNLOADING, BOX_READY, BOX_INSTALLING, BOX_FAILED };
static int sBoxKind;          // the notice shown now (BOX_NONE: none)
static int sBoxSel;           // its chosen button
static bool sBoxHidden;       // Hide, during the player's download (it comes back when the download is done)
static Uint64 sBoxSince;      // when it was shown (or its last key)
static char sBoxVer[32];      // the version it is about
static int sBoxAxis;          // the left stick's last side (-1, 0, 1): a push moves once
static const char *sBoxWait;  // why a notice that is due waits (logged once)
static const char *const kBoxName[] = {"none", "offer", "page", "downloading", "ready", "installing", "failed"};
static const char *const kBoxText[][2] = { // each notice's line: its id in the port catalog, its English
    {"", ""},
    {PORT_TEXT_UPDATE_BOX_OFFER, "Version {version} is available. Do you want to update now? Your saves and settings are kept."},
    {PORT_TEXT_UPDATE_BOX_PAGE, "Version {version} is available, but it cannot be installed from the game. Download it from its page."},
    {PORT_TEXT_UPDATE_BOX_DOWNLOADING, "Downloading version {version}: {percent}%"},
    {PORT_TEXT_UPDATE_BOX_READY, "Version {version} is downloaded and ready. Restart the game to start using it."},
    {PORT_TEXT_UPDATE_BOX_INSTALLING, "Installing version {version}..."},
    {PORT_TEXT_UPDATE_BOX_FAILED, "The update to version {version} could not be completed. Check your connection and try again."},
};
static bool box_up(void) {
    return sBoxKind != BOX_NONE;
}

// The notice the update's state asks for (where it may be shown is box_place's)
static int box_want(const UpdateStatus &u) {
    if (u.latest[0] == '\0' || upd_later(u.latest)) {
        return BOX_NONE;
    }
    switch (u.state) {
    case UPD_AVAILABLE:
        if (!u.canInstall) {
            return BOX_PAGE;
        }
        return sUpdAuto && sUpdCheck ? BOX_NONE : BOX_OFFER; // (automatic: it is being, or will be, downloaded)
    case UPD_DOWNLOADING:
    case UPD_VERIFYING:
        return sUpdPhase == 2 && !sBoxHidden ? BOX_DOWNLOADING : BOX_NONE;
    case UPD_READY:
        return BOX_READY;
    case UPD_INSTALLING:
    case UPD_INSTALLED:
        return sUpdPhase == 3 ? BOX_INSTALLING : BOX_NONE;
    case UPD_FAILED:
        return sUpdPhase == 2 || sUpdPhase == 3 || (sUpdPhase == 1 && (sUpdDlTries >= 3 || !sUpdAuto || !sUpdCheck)) ? BOX_FAILED : BOX_NONE;
    default:
        return BOX_NONE;
    }
}

// Where it may be shown: the menus only. NULL: here; else why not (for the log).
static const char *box_place(void) {
    int mode = Port_GameMode();
    if (!sReady || mode < 1) {
        return "the game is starting";
    }
    if (upd_online()) {
        return "an online session";
    }
    if (mode == 80) {
        return "the online screens";
    }
    if (!gPortMenuMode) {
        return "a fight";
    }
    if (PortTas_RecInfo(nullptr, nullptr) || PortTas_SettingsLocked()) {
        return "a Lab recording or movie";
    }
    if (MenuTranslation_BootPending()) {
        return "the language list";
    }
    if (sOpen || sQuit || sChat || sTasOpen || gPortExitFade > 0.0f) {
        return "a window of the port";
    }
    return NULL;
}

// The notice's buttons (labels in the chosen language), left to right; the count
static int box_buttons(int kind, const UpdateStatus &u, char (*label)[64]) {
    int n = 0;
    auto add = [&](const char *id, const char *english) { upd_fill(label[n++], 64, id, english, "", 0); };
    switch (kind) {
    case BOX_OFFER: add(PORT_TEXT_UPDATE_BTN_UPDATE, "Update"); add(PORT_TEXT_UPDATE_BTN_LATER, "Later"); break;
    case BOX_PAGE: add(PORT_TEXT_UPDATE_BTN_PAGE, "Open the page"); add(PORT_TEXT_UPDATE_BTN_LATER, "Later"); break;
    case BOX_DOWNLOADING: add(PORT_TEXT_UPDATE_BTN_HIDE, "Hide"); break;
    case BOX_READY: add(PORT_TEXT_UPDATE_BTN_RESTART, "Restart now"); add(PORT_TEXT_UPDATE_BTN_LATER, "Later"); break;
    case BOX_FAILED:
        if (u.canInstall) {
            add(PORT_TEXT_UPDATE_BTN_RETRY, "Try again");
        }
        add(PORT_TEXT_UPDATE_BTN_LATER, "Later");
        break;
    default: break;
    }
    return n;
}

static void box_say_button(void) { // (the screen reader: the button under the cursor)
    UpdateStatus u;
    char label[2][64];
    Update_Status(&u);
    int n = box_buttons(sBoxKind, u, label);
    if (sBoxSel < n) {
        char text[128], pos[32];
        snprintf(pos, sizeof(pos), PortA11y_Label(", %d of %d"), sBoxSel + 1, n);
        snprintf(text, sizeof(text), "%s%s", label[sBoxSel], pos);
        PortA11y_Say(text, 1);
    }
}

// act: 0 move left, 1 move right, 2 choose, 3 close (Esc / B: the last button, Later or Hide)
static void box_act(int act) {
    UpdateStatus u;
    char label[2][64];
    Update_Status(&u);
    int n = box_buttons(sBoxKind, u, label);
    if (n == 0) {
        return; // (installing: nothing to choose)
    }
    if (act == 0 || act == 1) {
        int sel = act == 0 ? sBoxSel - 1 : sBoxSel + 1;
        sel = sel < 0 ? 0 : sel >= n ? n - 1 : sel;
        if (sel != sBoxSel) {
            sBoxSel = sel;
            box_say_button();
        }
        return;
    }
    int which = act == 3 ? n - 1 : sBoxSel;
    bool last = which == n - 1; // (Later / Hide: always the last)
    fprintf(stderr, "bt3: update box: %s: \"%s\" (%s)\n", kBoxName[sBoxKind], label[which], act == 3 ? "close" : "choose");
    if (sBoxKind == BOX_DOWNLOADING) {
        sBoxHidden = true;
    } else if (last) {
        SDL_strlcpy(sUpdLaterVer, u.latest, sizeof(sUpdLaterVer)); // Later: not again for this version in this run
    } else if (sBoxKind == BOX_OFFER || sBoxKind == BOX_FAILED) {
        sBoxHidden = false;
        upd_download(2);
    } else if (sBoxKind == BOX_PAGE) {
        SDL_OpenURL(u.page);
        SDL_strlcpy(sUpdLaterVer, u.latest, sizeof(sUpdLaterVer));
    } else if (sBoxKind == BOX_READY) {
        sUpdPhase = 3;
        upd_restart();
    }
}

static void input_owner(void);

// The keyboard's and the controllers' events while the notice is up: 1 = its own (not the game's, not the window's)
static int box_event(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        switch (ev->key.scancode) {
        case SDL_SCANCODE_LEFT: case SDL_SCANCODE_UP: box_act(0); return 1;
        case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_DOWN: box_act(1); return 1;
        case SDL_SCANCODE_TAB: box_act(sBoxSel == 0 ? 1 : 0); return 1;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
            if (!ev->key.repeat) { box_act(2); }
            return 1;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE:
            if (!ev->key.repeat) { box_act(3); }
            return 1;
        default: return 0;
        }
    }
    if (ev->type == SDL_EVENT_KEY_UP) {
        return 1;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (ev->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: case SDL_GAMEPAD_BUTTON_DPAD_UP: box_act(0); return 1;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: case SDL_GAMEPAD_BUTTON_DPAD_DOWN: box_act(1); return 1;
        case SDL_GAMEPAD_BUTTON_SOUTH: box_act(2); return 1;
        case SDL_GAMEPAD_BUTTON_EAST: box_act(3); return 1;
        default: return 1;
        }
    }
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        return 1;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)) {
        int side = ev->gaxis.value < -20000 ? -1 : ev->gaxis.value > 20000 ? 1 : 0;
        if (side != 0 && side != sBoxAxis) {
            box_act(side < 0 ? 0 : 1);
        }
        if (side != 0 || (ev->gaxis.value > -8000 && ev->gaxis.value < 8000)) {
            sBoxAxis = side;
        }
        return 1;
    }
    return 0;
}

// Every frame: which notice is up (and the game's input given to it or back)
static void box_tick(void) {
    UpdateStatus u;
    Update_Status(&u);
    int want = box_want(u);
    const char *why = want != BOX_NONE ? box_place() : NULL;
    if (sBoxKind == BOX_INSTALLING && (u.state == UPD_INSTALLING || u.state == UPD_INSTALLED)) {
        why = NULL; // (once installing, it stays up until the game restarts)
        want = BOX_INSTALLING;
    }
    if (why != NULL) {
        if (why != sBoxWait) {
            fprintf(stderr, "bt3: update box: %s waits (%s)\n", kBoxName[want], why);
        }
        sBoxWait = why;
        want = BOX_NONE;
    } else {
        sBoxWait = NULL;
    }
    if (want != sBoxKind) {
        sBoxKind = want;
        sBoxSel = 0;
        sBoxAxis = 0;
        sBoxSince = SDL_GetTicks();
        SDL_strlcpy(sBoxVer, u.latest, sizeof(sBoxVer));
        fprintf(stderr, "bt3: update box: %s%s%s\n", kBoxName[want], want != BOX_NONE ? " " : "", want != BOX_NONE ? u.latest : "");
        input_owner();
        if (want != BOX_NONE) { // (the screen reader: what it says, then the button)
            char text[512];
            upd_fill(text, sizeof(text), kBoxText[want][0], kBoxText[want][1], u.latest, upd_percent(u));
            PortA11y_Say(text, 1);
            box_say_button();
        }
    }
    { // (testing) BT3_UPDATE_TEST_KEYS: the notice's keys pressed by themselves
        static const char *next;
        static bool read;
        if (!read) {
            read = true;
            next = SDL_getenv("BT3_UPDATE_TEST_KEYS");
        }
        if (sBoxKind != BOX_NONE && next != NULL && *next != '\0') {
            char key = next[0];
            int secs = next[1] == '@' ? SDL_atoi(next + 2) : 0;
            if (SDL_GetTicks() - sBoxSince >= (Uint64)secs * 1000) {
                const char *comma = SDL_strchr(next, ',');
                next = comma != NULL ? comma + 1 : "";
                sBoxSince = SDL_GetTicks();
                fprintf(stderr, "bt3: update box: (test) key %c\n", key);
                box_act(key == 'L' ? 0 : key == 'R' ? 1 : key == 'A' ? 2 : 3);
            }
        }
    }
}

static void chat_window(ImDrawList *dl, ImVec2 a, ImVec2 b, float k, float alpha);
static void chat_text(ImDrawList *dl, ImFont *f, float size, ImVec2 at, ImU32 col, const char *s, const char *e, float wrap, float alpha);

// The notice, drawn: the picture dimmed, the game's message window in the middle (as the chat's: navy, the pale frame
// and its corner brackets), its title in the box headings' orange, the line in white, a bar while it downloads, and
// its buttons as the game's plates (the chosen one lit orange), the keys under them, small and pale.
static void update_box_draw(void) {
    UpdateStatus u;
    char text[512], title[128], keys[128], label[2][64];
    ImGuiIO &io = ImGui::GetIO();
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ImFont *font = Ui_FontBold() != NULL ? Ui_FontBold() : ImGui::GetFont();
    float W = io.DisplaySize.x, H = io.DisplaySize.y, k = H / 640.0f;

    Update_Status(&u);
    upd_fill(title, sizeof(title), PORT_TEXT_UPDATE_BOX_TITLE, "New version of the game", u.latest, 0);
    upd_fill(text, sizeof(text), kBoxText[sBoxKind][0], kBoxText[sBoxKind][1], sBoxVer, upd_percent(u));
    upd_fill(keys, sizeof(keys), PORT_TEXT_UPDATE_BOX_KEYS, "Enter / A: choose     Esc / B: close", "", 0);
    int n = box_buttons(sBoxKind, u, label);
    if (n == 0) {
        keys[0] = '\0';
    }
    float fs = H * 0.034f;
    fs = fs < 14.0f ? 14.0f : fs;
    float big = fs * 1.2f, small = fs * 0.74f, pad = fs * 1.0f;
    float w = W * 0.5f;
    w = w < fs * 24.0f ? fs * 24.0f : w;
    w = w > W - 20.0f ? W - 20.0f : w;
    float textW = w - 2.0f * pad;
    float textH = font->CalcTextSizeA(fs, FLT_MAX, textW, text).y;
    bool bar = sBoxKind == BOX_DOWNLOADING || sBoxKind == BOX_INSTALLING;
    float barH = bar ? fs * 0.9f : 0.0f;
    float btnH = n > 0 ? fs * 1.9f : 0.0f;
    float keysH = keys[0] ? small * 1.6f : 0.0f;
    float h = pad + big * 1.5f + textH + fs * 0.8f + barH + (bar ? fs * 0.5f : 0.0f) + btnH + keysH + pad * 0.7f;
    ImVec2 a((W - w) * 0.5f, (H - h) * 0.5f), b(a.x + w, a.y + h);
    const ImU32 white = IM_COL32(255, 255, 255, 255), orange = IM_COL32(246, 176, 72, 255), pale = IM_COL32(190, 200, 220, 255);

    dl->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, IM_COL32(0, 0, 0, 110)); // (the menu below, dimmed: it waits)
    chat_window(dl, a, b, k, 1.0f);
    float y = a.y + pad;
    chat_text(dl, font, big, ImVec2(a.x + pad, y), orange, title, NULL, 0.0f, 1.0f);
    y += big * 1.5f;
    dl->AddLine(ImVec2(a.x + pad, y - big * 0.3f), ImVec2(b.x - pad, y - big * 0.3f), IM_COL32(205, 218, 245, 120), 1.0f * k);
    chat_text(dl, font, fs, ImVec2(a.x + pad, y), white, text, NULL, textW, 1.0f);
    y += textH + fs * 0.8f;
    if (bar) { // the download's bar (installing: full)
        float pct = sBoxKind == BOX_INSTALLING || u.state >= UPD_VERIFYING ? 1.0f : (float)upd_percent(u) / 100.0f;
        ImVec2 p0(a.x + pad, y), p1(b.x - pad, y + barH * 0.6f);
        dl->AddRectFilled(p0, p1, IM_COL32(10, 16, 40, 230), barH * 0.3f);
        if (pct > 0.0f) {
            dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + (p1.x - p0.x) * pct, p1.y), IM_COL32(255, 214, 96, 255), IM_COL32(246, 150, 40, 255),
                                        IM_COL32(246, 150, 40, 255), IM_COL32(255, 214, 96, 255));
        }
        dl->AddRect(p0, p1, IM_COL32(205, 218, 245, 200), barH * 0.3f, 0, 1.0f * k);
        y += barH + fs * 0.5f;
    }
    if (n > 0) { // the plates, side by side in the middle
        float bw[2], total = 0.0f, gap = fs * 1.2f;
        for (int i = 0; i < n; i++) {
            bw[i] = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label[i]).x + fs * 2.4f;
            bw[i] = bw[i] < w * 0.3f ? w * 0.3f : bw[i];
            total += bw[i] + (i > 0 ? gap : 0.0f);
        }
        float x = (W - total) * 0.5f;
        for (int i = 0; i < n; i++) {
            bool on = i == sBoxSel;
            ImVec2 q0(x, y), q1(x + bw[i], y + btnH * 0.8f);
            if (on) {
                dl->AddRectFilledMultiColor(q0, q1, IM_COL32(255, 196, 84, 245), IM_COL32(255, 196, 84, 245), IM_COL32(214, 110, 24, 245),
                                            IM_COL32(214, 110, 24, 245));
                dl->AddRect(q0, q1, IM_COL32(255, 250, 220, 255), 3.0f * k, 0, 2.0f * k);
            } else {
                dl->AddRectFilledMultiColor(q0, q1, IM_COL32(40, 60, 120, 230), IM_COL32(40, 60, 120, 230), IM_COL32(20, 32, 78, 230),
                                            IM_COL32(20, 32, 78, 230));
                dl->AddRect(q0, q1, IM_COL32(150, 166, 205, 200), 3.0f * k, 0, 1.2f * k);
            }
            ImVec2 ext = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label[i]);
            chat_text(dl, font, fs, ImVec2(x + (bw[i] - ext.x) * 0.5f, y + (btnH * 0.8f - ext.y) * 0.5f), on ? white : pale, label[i], NULL, 0.0f, 1.0f);
            x += bw[i] + gap;
        }
        y += btnH;
    }
    if (keys[0]) {
        ImVec2 ext = font->CalcTextSizeA(small, FLT_MAX, 0.0f, keys);
        chat_text(dl, font, small, ImVec2((W - ext.x) * 0.5f, y + small * 0.2f), pale, keys, NULL, 0.0f, 1.0f);
    }
}

static void update_tick(void) {
    if (sUpdCheck < 0) {
        sUpdCheck = Port_Setting("update_check", 1) != 0;
        sUpdAuto = Port_Setting("update_auto", 1) != 0; // (part upd102: on for a settings file without the key)
    }
    if (!sReady) {
        return;
    }
    {
        UpdateStatus u;
        Update_Status(&u);
        if (u.state == UPD_INSTALLED) { // the files are swapped: the new version starts, this one closes
            static bool gone;
            if (!gone) {
                gone = true;
                Port_SettingsWrite();
                if (Update_Relaunch()) {
                    exit(0); // (as closing the window does)
                }
                SDL_strlcpy(sUpdWhy, "The update is installed, but the new version could not be started: close the game and start it again.",
                            sizeof(sUpdWhy));
            }
        }
    }
    if (!sUpdTold) { // the update installed before this start
        const char *ver;
        char line[256];
        sUpdTold = true;
        if (Update_LastResult(&ver) > 0) {
            upd_fill(line, sizeof(line), PORT_TEXT_UPDATE_DONE, "Updated to {version}.", ver, 0);
            set_notice(line, 10000);
        }
    }
    Uint64 now = SDL_GetTicks();
    if (sUpdSince == 0) {
        sUpdSince = now;
        sUpdNextAt = now + 4000; // (the first ask a few seconds after start)
    }
    // (part upd102) the asks: at start, then every 5 minutes; longer after a failure
    {
        static int every = -1, allowed = -1;
        if (every < 0) {
            const char *e = SDL_getenv("BT3_UPDATE_EVERY");
            every = e != NULL && SDL_atoi(e) >= 5 ? SDL_atoi(e) : 300;
        }
        int checked = Update_Checked();
        if (sUpdWaiting && checked != UPD_CHECK_RUNNING) { // an ask of this file's ended: the next one's time
            Uint64 wait = (Uint64)every * 1000;
            sUpdWaiting = false;
            if (checked == UPD_CHECK_FAILED || checked == UPD_CHECK_LIMITED) {
                sUpdFails++;
                wait <<= sUpdFails < 4 ? sUpdFails : 4;
                wait = wait > 3600000 ? 3600000 : wait;
                if (checked == UPD_CHECK_LIMITED && wait < 1800000) {
                    wait = 1800000;
                }
            } else {
                sUpdFails = 0;
            }
            sUpdNextAt = now + wait;
            if (sUpdCheck) {
                fprintf(stderr, "bt3: update check: the next automatic ask in %d s\n", (int)(wait / 1000));
            }
        }
        if (allowed < 0) {
            const char *drv = SDL_GetCurrentVideoDriver(), *env = SDL_getenv("BT3_UPDATE_CHECK");
            bool seen = drv == NULL || (SDL_strcmp(drv, "offscreen") != 0 && SDL_strcmp(drv, "dummy") != 0);
            allowed = env != NULL ? SDL_atoi(env) != 0 : seen;
        }
        UpdateStatus u;
        Update_Status(&u);
        if (allowed && sUpdCheck && checked != UPD_CHECK_DEV && !sUpdWaiting && now >= sUpdNextAt && !upd_online() &&
            (u.state == UPD_IDLE || u.state == UPD_NONE)) {
            if (sUpdAutoAsks >= UPD_AUTO_MAX) {
                sUpdNextAt = ~(Uint64)0;
                fprintf(stderr, "bt3: update check: %d automatic asks in this run: no more until the next start\n", UPD_AUTO_MAX);
            } else {
                sUpdAutoAsks++;
                sUpdNextAt = now + (Uint64)every * 1000;
                if (Update_CheckAgain()) {
                    sUpdWaiting = true;
                }
            }
        }
    }
    // (part upd102) the automatic download: not in an online session nor the online screens (it waits for them to end)
    {
        UpdateStatus u;
        Update_Status(&u);
        if (sUpdAuto && sUpdCheck && u.canInstall && !upd_later(u.latest) && sUpdDlTries < 3 && now >= sUpdDlAt && !upd_online_area() &&
            (u.state == UPD_AVAILABLE || (u.state == UPD_FAILED && sUpdPhase == 1))) {
            sUpdDlTries++;
            sUpdDlAt = now + (sUpdDlTries == 1 ? 120000 : 600000); // (if it fails: tried again 2, then 10 minutes later)
            fprintf(stderr, "bt3: update: downloading %s by itself (automatic updates, try %d)\n", u.latest, sUpdDlTries);
            upd_download(1);
        }
    }
    { // (testing) BT3_UPDATE_TEST_CHECKNOW=<seconds>: F1's Check now pressed that long after the start
        static int at = -2;
        if (at == -2) {
            const char *e = SDL_getenv("BT3_UPDATE_TEST_CHECKNOW");
            at = e != NULL ? SDL_atoi(e) : -1;
        }
        if (at >= 0 && now - sUpdSince >= (Uint64)at * 1000) {
            at = -1;
            upd_check_now();
        }
    }
    if (SDL_getenv("BT3_UPDATE_AUTO") != NULL && SDL_atoi(SDL_getenv("BT3_UPDATE_AUTO")) != 0) { // (testing)
        UpdateStatus u;
        Update_Status(&u);
        if (u.state == UPD_AVAILABLE && u.canInstall) {
            upd_download(2);
        } else if (u.state == UPD_READY && !upd_online()) {
            sUpdPhase = 3;
            upd_restart();
        }
    }
    box_tick();
}

// The line over the main menu and the online screens (empty: none now).
static void update_line(char *out, size_t size) {
    UpdateStatus u;
    int mode = Port_GameMode();

    out[0] = '\0';
    if (!sReady || sOpen || box_up() || (mode != 4 && mode != 80)) { // (part upd102: not under the notice)
        return;
    }
    Update_Status(&u);
    if (u.state == UPD_AVAILABLE && !upd_later(u.latest)) {
        upd_fill(out, size, PORT_TEXT_UPDATE_AVAILABLE, "Update {version} available. F1 to update.", u.latest, 0);
    } else if (u.state == UPD_DOWNLOADING || u.state == UPD_VERIFYING) {
        upd_fill(out, size, PORT_TEXT_UPDATE_DOWNLOADING, "Downloading update {version}: {percent}%", u.latest, upd_percent(u));
    } else if (u.state == UPD_READY && !upd_later(u.latest)) { // (part upd102: Later on the notice: not again)
        upd_fill(out, size, PORT_TEXT_UPDATE_READY, "Update {version} is ready. F1 > Restart now.", u.latest, 0);
    }
}

// The top of the settings window: what there is to update, and the buttons.
static void update_panel(void) {
    UpdateStatus u;
    const char *ver;
    int last = Update_LastResult(&ver);
    const ImVec4 gold(1.0f, 0.85f, 0.3f, 1.0f), red(1.0f, 0.55f, 0.35f, 1.0f), green(0.45f, 0.85f, 0.5f, 1.0f);

    Update_Status(&u);
    if (last > 0 && u.state < UPD_AVAILABLE) {
        ImGui::TextColored(green, T("Updated to %s."), ver);
        ImGui::Separator();
    }
    if (u.state < UPD_AVAILABLE) {
        return;
    }
    // the line that says where it stands
    if (u.state == UPD_AVAILABLE) {
        ImGui::TextColored(gold, T("Update %s available (this is %s)."), u.latest, u.current);
    } else if (u.state == UPD_DOWNLOADING) {
        ImGui::TextColored(gold, T("Downloading %s: %d%% (%.1f of %.1f MB). You can go on playing."), u.latest, upd_percent(u), (double)u.got / 1e6,
                           (double)u.total / 1e6);
        ImGui::ProgressBar((float)upd_percent(u) / 100.0f, ImVec2(-1.0f, 0.0f), "");
    } else if (u.state == UPD_VERIFYING) {
        ImGui::TextColored(gold, T("Checking the download of %s (its signature)..."), u.latest);
        ImGui::ProgressBar(1.0f, ImVec2(-1.0f, 0.0f), "");
    } else if (u.state == UPD_READY) {
        ImGui::TextColored(green, T("Update %s is downloaded and verified."), u.latest);
    } else if (u.state == UPD_INSTALLING || u.state == UPD_INSTALLED) {
        ImGui::TextColored(gold, T("Installing %s..."), u.latest);
    } else if (u.state == UPD_FAILED) {
        ImGui::PushStyleColor(ImGuiCol_Text, red);
        ImGui::TextWrapped(T("The update to %s was not installed: %s"), u.latest, u.why);
        ImGui::PopStyleColor();
    }
    // the buttons
    if (u.state == UPD_AVAILABLE && u.canInstall) {
        if (ImGui::Button(TL("Update now"))) {
            sBoxHidden = false;
            upd_download(2);
        }
        ImGui::SetItemTooltip(T("Downloads the new version in the background and checks its signature; you go on playing\n"
                              "meanwhile (online play waits only while it downloads). Then Restart now installs it.\n"
                              "Your saves, settings, game data, mods and texture packs are not touched."));
        ImGui::SameLine();
        if (!upd_later(u.latest)) {
            if (ImGui::Button(TL("Later"))) {
                SDL_strlcpy(sUpdLaterVer, u.latest, sizeof(sUpdLaterVer));
            }
            ImGui::SetItemTooltip(T("No reminder over the menus until the next start."));
            ImGui::SameLine();
        }
    } else if (u.state == UPD_READY) {
        bool busy = upd_online();
        if (busy) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button(TL("Restart now"))) {
            sUpdPhase = 3;
            upd_restart();
        }
        if (busy) {
            ImGui::EndDisabled();
        }
        ImGui::SetItemTooltip(busy ? T("Not during an online session: finish it first.")
                                   : T("Installs the update over the game's folder and starts the new version (if anything\n"
                                     "goes wrong, every file is put back). Your saves and settings are not touched."));
        ImGui::SameLine();
    } else if (u.state == UPD_FAILED && u.canInstall) {
        if (ImGui::Button(TL("Try again"))) {
            sBoxHidden = false;
            upd_download(2);
        }
        ImGui::SameLine();
    }
    if (ImGui::Button(sUpdNotes ? TL("Hide what's new") : TL("What's new"))) {
        sUpdNotes = !sUpdNotes;
    }
    ImGui::SameLine();
    if (ImGui::Button(TL("Release page"))) {
        SDL_OpenURL(u.page);
    }
    ImGui::SetItemTooltip(T("Opens the release page in your browser. To update by hand, copy the new files over the old ones."));
    if (!u.canInstall && u.cannot[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", u.cannot);
        ImGui::PopStyleColor();
    }
    if (Port_OnlineBlocked() != NULL && u.state != UPD_INSTALLED) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", Port_OnlineBlocked());
        ImGui::PopStyleColor();
    }
    if (sUpdWhy[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, red);
        ImGui::TextWrapped("%s", sUpdWhy);
        ImGui::PopStyleColor();
    }
    if (sUpdNotes) {
        const char *notes = Update_Notes();
        ImGui::BeginChild("notes", ImVec2(0.0f, U(180.0f)), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", notes[0] != '\0' ? notes : T("(The release has no notes.)"));
        ImGui::EndChild();
    }
    ImGui::Separator();
}

static void misc_tab(void) {
    {
        bool chk = sUpdCheck != 0;
        if (ImGui::Checkbox(TL("Check for updates"), &chk)) {
            sUpdCheck = chk;
            Port_SettingSave("update_check", sUpdCheck);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("Asks GitHub for the newest release when the game starts and every 5 minutes while it is open\n"
                              "(not during an online session). Off: nothing is asked by itself; Check now still asks."));
        ImGui::SameLine();
        ImGui::TextDisabled(T("(installed: %s)"), Update_Version()); // (PR #107: the version that is running)
        ImGui::SetItemTooltip(T("The version of Tenkaichi3Decomp currently running (\"dev\": built locally, never offered updates)."));
        // (part upd102) automatic updates: on by default, also for a settings file without the key
        bool autoOn = sUpdAuto != 0;
        if (!sUpdCheck) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Checkbox(TL("Automatic updates"), &autoOn)) {
            sUpdAuto = autoOn;
            Port_SettingSave("update_auto", sUpdAuto);
            Port_SettingsWrite();
        }
        if (!sUpdCheck) {
            ImGui::EndDisabled();
        }
        ImGui::SetItemTooltip(T("On: a new version is downloaded by itself in the background (not during an online session), and then\n"
                              "a notice in the menus offers Restart now / Later. Off: the notice offers Update / Later first.\n"
                              "The game never restarts by itself. Your saves, settings, game data and mods are not touched."));
        // (part upd102) Check now, and what it found
        UpdateStatus u;
        Update_Status(&u);
        int checked = Update_Checked();
        bool busy = checked == UPD_CHECK_RUNNING || (u.state >= UPD_DOWNLOADING && u.state <= UPD_INSTALLED) ||
                    (sUpdManualAt != 0 && SDL_GetTicks() - sUpdManualAt < 10000);
        if (busy) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button(TL("Check for updates now"))) {
            upd_check_now();
        }
        if (busy) {
            ImGui::EndDisabled();
        }
        ImGui::SetItemTooltip(T("Asks GitHub now whether there is a newer version of the game."));
        if (sUpdManual) {
            const ImVec4 grey = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), gold(1.0f, 0.85f, 0.3f, 1.0f), green(0.45f, 0.85f, 0.5f, 1.0f),
                         red(1.0f, 0.55f, 0.35f, 1.0f);
            ImGui::SameLine();
            switch (checked) {
            case UPD_CHECK_RUNNING: ImGui::TextColored(grey, T("Checking...")); break;
            case UPD_CHECK_LATEST: ImGui::TextColored(green, T("You have the latest version (%s)."), u.current); break;
            case UPD_CHECK_NEWER: ImGui::TextColored(gold, T("Version %s is available (see the top of this window)."), u.latest); break;
            case UPD_CHECK_LIMITED: ImGui::TextColored(red, T("GitHub does not answer this connection for now (too many checks). Try again later.")); break;
            case UPD_CHECK_DEV: ImGui::TextColored(grey, T("This is a development build (%s): it is not offered updates."), u.current); break;
            case UPD_CHECK_FAILED: ImGui::TextColored(red, T("Could not check for updates (no connection?). Try again later.")); break;
            default: break;
            }
        }
    }
    // the start of the game (PR #50): read by FirstRun_Main, so they count from the next start
    static int sSkipLogos = -1, sSkipIntro = -1, sSkipCopy = -1;
    if (sSkipLogos < 0) {
        sSkipLogos = Port_Setting("skip_logos", 0) != 0;
        sSkipIntro = Port_Setting("skip_intro", 0) != 0;
        sSkipCopy = Port_Setting("skip_copyright", 0) != 0;
    }
    bool logos = sSkipLogos != 0, intro = sSkipIntro != 0, copy = sSkipCopy != 0;
    ImGui::Spacing();
    if (ImGui::Checkbox(TL("Skip logos"), &logos)) {
        sSkipLogos = logos;
        Port_SettingSave("skip_logos", sSkipLogos);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("Start without the publisher and developer logos. From the next start of the game."));
    if (ImGui::Checkbox(TL("Skip intro video"), &intro)) {
        sSkipIntro = intro;
        Port_SettingSave("skip_intro", sSkipIntro);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("Start without the opening movie. From the next start of the game."));
    if (ImGui::Checkbox(TL("Skip copyright page"), &copy)) {
        sSkipCopy = copy;
        Port_SettingSave("skip_copyright", sSkipCopy);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("The page of legal text shown for five seconds before the title screen, every time."));
    bool hidePointer = Port_Setting("hide_pointer", 1) != 0;
    if (ImGui::Checkbox(TL("Hide the mouse pointer during play"), &hidePointer)) {
        Port_SettingSave("hide_pointer", hidePointer);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("The pointer is hidden over the game and shown in this window, the online windows, the\n"
                          "question before the game closes and while a chat line is typed."));
    bool quickSave = Port_Setting("save_quick", 1) != 0;
    ImGui::BeginDisabled(sLabLock); // (part 209: the game's memory card pages or not)
    if (ImGui::Checkbox(TL("Quick saving"), &quickSave)) {
        Port_SettingSave("save_quick", quickSave);
        Port_SettingsWrite();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(T("Save and load without the memory card pages: no question, no waiting, a small card in the\n"
                          "corner while it saves, and the save loaded at start without a page. Load in the options\n"
                          "still asks first, then loads at once. A missing card, a full card or a failed save is\n"
                          "still shown. Online the game's own pages always run. Off: the game's own pages."));
}

// F1 > Online: the settings of online play (Tenkaichi Budokai Online's screens are the way in: the game's main menu), and
// under Advanced the old Dragon Net Battle window, which the screens have replaced (it is kept for testing and for
// whoever still wants it: the same connections, in a plain window).
// (Since 0.1.39 spectators are a lobby's members in its spectators' places, whom its owner lets in or removes: the
// row "Let others watch your matches", for the rooms of two, went with them.)
static void online_tab(void) {
    bool desyncEnds = Port_Setting("net_desync_end", 0) != 0;
    if (ImGui::Checkbox(TL("End an online match on a desync"), &desyncEnds)) {
        Port_SettingSave("net_desync_end", desyncEnds);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("The two games compare what they compute. Off: when they no longer agree you are told, and the match\n"
                          "goes on (the two screens may then show different fights). On: the match ends there."));
    bool chat = PortChat_Enabled() != 0;
    if (ImGui::Checkbox(TL("Online chat"), &chat)) {
        PortChat_EnabledSet(chat);
    }
    ImGui::SetItemTooltip(T("Text with the other player of an online match. Tab opens a line (setting key_chat), Enter sends it,\n"
                          "Esc puts it away; while it is typed the keyboard does not play, a controller does. Off: no lines\n"
                          "are shown or sent. A player without it sees nothing.\n"
                          "(part chat13) In an online room of 4 (Lobby, Quick Match, Ranked: the room, the character select,\n"
                          "the map vote, the fight and the end menu) Tab changes the channel (Everybody / Partner), Up / Down\n"
                          "pick a line, Ctrl+M mutes who said it (until the game closes), Ctrl+O turns the chat on / off."));
    if (chat) {
        bool rivals = PortChat_Rivals() != 0;
        if (ImGui::Checkbox(TL("Chat with the rivals (Ranked / Quick Match)"), &rivals)) {
            PortChat_RivalsSet(rivals);
        }
        ImGui::SetItemTooltip(T("Off: in Ranked and Quick Match only your partner's lines are shown and you write to him only\n"
                              "(Ctrl+R in the chat box does the same)."));
        if (sChatSize < 0) {
            sChatSize = Port_Setting("chat_size", 1);
            if (sChatSize < 0 || sChatSize > 2) sChatSize = 1;
        }
        static const char *const kChatSizes[] = {N_("Compact"), N_("Normal"), N_("Large")};
        int size = sChatSize;
        if (ImGui::Combo(TL("Chat size"), &size, TA(kChatSizes, 3), 3)) {
            sChatSize = size;
            Port_SettingSave("chat_size", sChatSize);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("How wide the online chat is and how many lines it shows (while typing / otherwise).\n"
                              "Compact: 4 / 2, narrower.\n"
                              "Normal: 6 / 4.\n"
                              "Large: 8 / 6, wider, for large screens."));
    }
    ImGui::Spacing();
    if (getenv("BT3_UI_ADVANCED") != NULL) { // (testing, with BT3_UI_OPEN=7: the section opened, for a picture of it)
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    }
    if (ImGui::CollapsingHeader(TL("Advanced"))) {
        ImGui::TextWrapped(T("Dragon Net Battle is the first online window of this port. Tenkaichi Budokai Online (the main "
                           "menu) does everything it does: lobbies by code or by address, and quick matches."));
        ImGui::BeginDisabled(Port_NetActive() != 0 || sLabLock); // (part 209: no session while a Lab movie plays)
        if (ImGui::Button(TL("Open Dragon Net Battle"))) {
            gPortNetMenuRequest = 1; // (opened in place of this window at the next frame: frame_build)
            set_open(false);
        }
        ImGui::EndDisabled();
        bool listed = Port_Setting("net_dnb_menu", 0) != 0;
        ImGui::BeginDisabled(sLabLock); // (part 209: an entry more in the game's main menu)
        if (ImGui::Checkbox(TL("List Dragon Net Battle in the main menu"), &listed)) {
            Port_SettingSave("net_dnb_menu", listed ? 1 : 0);
            Port_SettingsWrite();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(T("Shows the entry beside Tenkaichi Budokai Online the next time the main menu is opened."));
    }
}

// (part idioma102) F1 > UI > Language > "Restart now": why it cannot be pressed now (NULL: it can). Never in an online
// session, a lobby, while watching or in the online menus (a search may be under way), while the Lab records or plays,
// in a fight or a replay: only in the menus.
static bool upd_online(void);
static const char *language_restart_block(void) {
    if (upd_online() || Port_GameMode() == 80) {
        return T("Not during an online session, a lobby or a match you watch, nor in the online menus.");
    }
    if (PortTas_RecInfo(nullptr, nullptr) || PortTas_SettingsLocked()) {
        return T("Not while the Lab records or plays.");
    }
    if (!gPortMenuMode || Bt3TtRec_ViewerOn()) {
        return T("Not during a fight or a replay: go back to the menus first.");
    }
    return NULL;
}

// The game closes and starts again by itself, in the language just chosen (the settings written first). The same
// start of the program again as an online session's (gs/net.c Port_Restart: this program, the same folder and
// environment; with settings that are not kept, BT3_MENU_LANG carries the choice).
extern "C" void Port_Restart(const char *language); // gs/net.c
static void language_restart(void) {
    fprintf(stderr, "bt3: language: restart now in %s (F1 > UI > Language)\n", sLanguages[sLanguageChoice].locale);
    Port_SettingsWrite();
    Port_Restart(sLanguages[sLanguageChoice].locale);
}

static void ui_tab(PortVideo &v) {
    if (sLanguageCount > 0) {
        bool overridden = getenv("BT3_MENU_LANG") != NULL && getenv("BT3_MENU_LANG")[0] != '\0';
        ImGui::BeginDisabled(overridden || Port_NetActive());
        if (ImGui::BeginCombo(TL("Language"), sLanguages[sLanguageChoice].name)) {
            for (int i = 0; i < sLanguageCount; i++) {
                if (ImGui::Selectable(sLanguages[i].name, i == sLanguageChoice) && i != sLanguageChoice) language_choose(i);
                if (i == sLanguageChoice) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", T("Game language based on available translations."));
        { // (testing) BT3_TEST_LANG_CHOOSE=<locale>: chosen in this combo by itself, once, when it is not the one in use
            static const char *want = getenv("BT3_TEST_LANG_CHOOSE");
            if (want != NULL && !overridden) {
                for (int i = 0; i < sLanguageCount; i++) {
                    if (strcmp(sLanguages[i].locale, want) == 0 && i != sLanguageChoice) {
                        fprintf(stderr, "bt3: language: (test) %s chosen in F1\n", want);
                        language_choose(i);
                    }
                }
                want = NULL;
            }
            static int labRec = -1; // (testing) BT3_TEST_LAB_REC=1: the Lab's Start recording, once (Restart now greyed)
            if (labRec < 0) {
                labRec = getenv("BT3_TEST_LAB_REC") != NULL;
            }
            if (labRec) {
                labRec = 0;
                PortTas_RecRequest(1);
            }
            static int videoTouch = -1; // (testing) BT3_TEST_VIDEO_TOUCH=1: after a language is chosen, a video setting
            if (videoTouch < 0) {       // changed once (Sharp stage blur), as a player would (the H1 case, part idioma102)
                videoTouch = getenv("BT3_TEST_VIDEO_TOUCH") != NULL;
            }
            if (videoTouch && sLanguageRestartPending) {
                videoTouch = 0;
                v.sharpBlur = !v.sharpBlur;
                fprintf(stderr, "bt3: language: (test) Sharp stage blur changed after the choice\n");
            }
        }
        bool alwaysPrompt = Port_Setting("language_prompt_always", 0) != 0;
        if (ImGui::Checkbox(TL("Show language selector at startup"), &alwaysPrompt)) {
            Port_SettingSave("language_prompt_always", alwaysPrompt);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip("%s", T("Show the language list at every normal startup when more than one language is available."));
        if (sLanguageRestartPending) {
            // (part idioma102) the button beside the yellow line, which says it all: no "Later" (the owner)
            const char *block = language_restart_block();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(1.0f, 0.86f, 0.35f, 1.0f), "%s", T("Language saved. It will apply on the next launch."));
            ImGui::SameLine();
            ImGui::BeginDisabled(block != NULL);
            if (ImGui::Button(TL("Restart now##language"))) {
                language_restart();
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", block != NULL ? block
                                                      : T("Closes the game and opens it again in the new language. Your settings are saved;\n"
                                                          "progress the game has not saved is lost, as when you close it."));
            }
            if (block != NULL) {
                ImGui::TextDisabled("%s", block);
            }
            { // (testing) BT3_TEST_LANG_RESTART=1: the button pressed by itself once it can be
                static int test = -1;
                if (test < 0) {
                    test = getenv("BT3_TEST_LANG_RESTART") != NULL && atoi(getenv("BT3_TEST_LANG_RESTART")) != 0;
                }
                if (test && block == NULL) {
                    test = 0;
                    language_restart();
                }
            }
        }
        ImGui::Separator();
    }
    if (ImGui::BeginCombo(TL("Menu font"), MenuText_FontName(v.menuFont))) {
        for (int i = 0; i < MenuText_FontCount(); i++) {
            if (!MenuText_FontAvailable(i, MENU_TEXT_MENU)) { continue; }
            ImGui::PushID(i);
            if (ImGui::Selectable(MenuText_FontName(i), v.menuFont == i)) { v.menuFont = i; }
            if (v.menuFont == i) { ImGui::SetItemDefaultFocus(); }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("Original uses the game's sprites. Other fonts replace matching menu labels immediately.\nBattle announcements have their own setting below."));
    if (ImGui::BeginCombo(TL("Battle font"), MenuText_FontName(v.battleFont))) {
        for (int i = 0; i < MenuText_FontCount(); i++) {
            if (!MenuText_FontAvailable(i, MENU_TEXT_BATTLE)) { continue; }
            ImGui::PushID(i);
            if (ImGui::Selectable(MenuText_FontName(i), v.battleFont == i)) { v.battleFont = i; }
            if (v.battleFont == i) { ImGui::SetItemDefaultFocus(); }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("Choose original battle announcements and HUD text, or any battle font listed in fonts.tsv."));
    if (ImGui::BeginCombo(TL("Dialogue / UI font"), MenuText_FontName(v.textFont))) {
        for (int i = 0; i < MenuText_FontCount(); i++) {
            if (!MenuText_FontAvailable(i, MENU_TEXT_DIALOGUE)) { continue; }
            ImGui::PushID(i);
            if (ImGui::Selectable(MenuText_FontName(i), v.textFont == i)) { v.textFont = i; }
            if (v.textFont == i) { ImGui::SetItemDefaultFocus(); }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(T("Replace the shared font used by dialogue, subtitles and ordinary UI text.\n"
                          "Original keeps the game's glyphs. Text placement, colors, shadows and icons are preserved."));
    static const char *const kHud[] = {N_("At the screen's edges"), N_("At the edges, long health bars"), N_("In the middle, as in 4:3")};
    ImGui::Combo(TL("HUD Style"), &v.hudLayout, TA(kHud, 3), 3);
    ImGui::SetItemTooltip(T("Where a fight's health bars and gauges sit in a picture wider than 4:3.\n"
                          "Long health bars: the bars reach from the edges to the timer.\n"
                          "In the middle: the original 4:3 arrangement, next to the timer."));
    {
        static const char *const kMenus[] = {N_("Stretched"), "4:3", N_("Widescreen (beta)")};
        int m = Port_Menus43() ? 1 : Port_MenusWide() ? 2 : 0;
        if (ImGui::Combo(TL("Menus"), &m, TA(kMenus, 3), 3)) {
            Port_Menus43Set(m == 1);
            Port_MenusWideSet(m == 2);
            Port_SettingSave("menus_43", m == 1);
            Port_SettingSave("menus_wide", m == 2);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("How the menus fill a picture wider than 4:3 (fights keep the wide picture):\n"
                              "Stretched: the 4:3 menus stretched to the width.\n"
                              "4:3: at their own shape, with the side bars at the sides.\n"
                              "Widescreen (beta): at their own shape across the whole width, the backdrops filling it,\n"
                              "each menu's parts against the side they belong to."));
    }
    {
        static const char *const kBars[] = {N_("Black"), N_("Border"), N_("Fighter panels")};
        int b = sBars < 0 ? 0 : sBars;
        if (ImGui::Combo(TL("Side bars"), &b, TA(kBars, 3), 3)) {
            sBars = b;
            Port_SettingSave("side_bars", sBars);
            Port_SettingsWrite();
        }
        ImGui::SetItemTooltip(T("What fills the sides where the picture is narrower than the window:\n"
                              "a 4:3 picture, or the menus with \"Menus: 4:3\", in a wide window.\n"
                              "Fighter panels: the border, and in a fight each side's fighter with its name and form.\n"
                              "Your own: a folder \"bars\" next to the game with trim.png (the strip along the\n"
                              "picture, kept in proportion) and fill.png (stretched over the rest). Read at start."));
    }
    if (sBars == 2) { // the fighter panels' faces
        font_picker(TL("Name font"), sPanelFont[0], T("The fighter's name down the panel. The game's fonts, as for the Menu font\n"
                                                "(a font of your own: add it to fonts/fonts.tsv). Default: the first of the list."));
        font_picker(TL("Form font"), sPanelFont[1], T("The form under the portrait. The game's fonts, as for the Menu font.\n"
                                                "Default: the first of the list."));
    }
}

extern "C" int gPortMusicFollows; // snd_adx.c: 1 = looping music is sped up or slowed down with the game

static void audio_tab(PortVideo &v) {
    ImGui::SliderInt(TL("Music"), &v.music, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt(TL("Sound effects"), &v.effects, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip(T("Hits, blasts, menu sounds. Takes effect with the next sound that starts."));
    ImGui::SliderInt(TL("Voices"), &v.voices, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip(T("The fighters' voices in a fight and the spoken lines outside one."));
    ImGui::SliderInt(TL("Stage sounds"), &v.stage, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip(T("A stage's background sound (wind, water) and its own effects."));
    {
        bool follows = gPortMusicFollows > 0;
        ImGui::Spacing();
        if (ImGui::Checkbox(TL("Music follows game speed"), &follows)) {
            gPortMusicFollows = follows;
            Port_SettingSave("music_follows_speed", follows);
            Port_SettingsWrite(); // (in the file at once: it was lost at the end unless another setting was written after it)
        }
        ImGui::SetItemTooltip(T("When the game runs at another speed than 100%% (an online match, the Cheats tab):\n"
                              "off, the music plays as it is; on, it is sped up or slowed down with the game,\n"
                              "at its own pitch, as an emulator does. Spoken lines always follow the game."));
    }
}

// Cheats. "Unlock everything" is the game's own leftover debug function (Save_UnlockAll, which nothing in the game
// calls): the request is set here and carried out on the game's side at the next vertical blank (headless.c).
extern "C" {
extern volatile int gPortUnlockAll, gPortUnlockDone;
}

extern "C" int Port_GameSpeed(void);          // plat_stub.c: the player's own game speed, percent; never used online
extern "C" void Port_GameSpeedSet(int percent);
extern "C" void Port_AudioRefresh(void);

// The community's fixes of the game's fighting mechanics (port/src/bt3_zcounter2.c, bt3_bombardment.c): each one on or
// off, read when a fight starts (src/battle/btl_char_mgr.c). Off, the game's own code runs, unchanged. Never online
// (both players would have to agree on them) and never in a replay (it was recorded with the game's own rules).
static void tech_tab(void) {
    ImGui::TextWrapped(T("Fixes for the original game's fighting mechanics, made by the community. Each one changes how fights "
                       "play, so they are off by default. They apply from the next fight, offline only: online matches and "
                       "replays always use the game's original rules."));
    ImGui::Spacing();
    ImGui::BeginDisabled(sLabLock); // (part 209: the next fight's rules)
    bool z = Port_Setting("tech_zcounter2", 0) != 0;
    if (ImGui::Checkbox(TL("Z Counter fix"), &z)) {
        Port_SettingSave("tech_zcounter2", z);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("Keeps a valid Z Counter (Up + attack, timed) that the original game loses when your movement\n"
                          "changes your hitbox in the same frame the attack arrives. The input timing, cooldown and\n"
                          "requirements stay the original ones; it only checks the counter against your pose at the\n"
                          "moment you pressed it."));
    bool b = Port_Setting("tech_bombardment", 0) != 0;
    if (ImGui::Checkbox(TL("Bombardment fix"), &b)) {
        Port_SettingSave("tech_bombardment", b);
        Port_SettingsWrite();
    }
    ImGui::SetItemTooltip(T("In a chain of smash Ki blasts with dashes between them, body contact with the opponent could\n"
                          "stop the dash one frame before the next smash blast is ready, breaking the chain. With this,\n"
                          "that one stop waits one frame, only when the next smash blast is exactly one frame away.\n"
                          "Ki costs, timing (six frames) and priorities stay the original ones."));
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped(T("From the community's \"BT3 PS2 Port Gameplay Source\" v0.3.1 (Z Counter 2 v0.9.0, Bombardment v2.2)."));
    ImGui::PopStyleColor();
    // (part 115, the user: the Tag Team rules -- New mechanics, Revive, Fusion, Fusion buffs, Fusion time, CPU assists
    // clashes -- are not F1 settings: they go to the game's own Tag Team menu (LOCAL_MENU_PROPOSAL.md). The part 108 / 112
    // section that was here is removed; the settings keys and their BT3_* overrides still work, bt3_newmech.c.)
}

static void cheats_tab(void) {
    {
        int speed = Port_GameSpeed();
        if (ImGui::SliderInt(TL("Game speed"), &speed, 50, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            Port_GameSpeedSet(speed);
            Port_AudioRefresh();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Port_SettingsWrite(); // (when the slider is let go: the speed was lost at the end unless another setting was written)
        }
        ImGui::SetItemTooltip(T("How fast the game runs outside online play (the sound keeps its pitch). 100%% is the game's own;\n"
                              "114%% is what competitive play uses. An online match never uses this value:\n"
                              "its speed is the host's or the queue's."));
        ImGui::SameLine();
        if (ImGui::Button(TL("Reset"))) {
            Port_GameSpeedSet(100);
            Port_AudioRefresh();
            Port_SettingsWrite();
        }
        ImGui::Separator();
        ImGui::Spacing();
    }
    ImGui::TextWrapped(T("Unlock everything: all characters, stages, music and items, and the largest amount of Zenni. "
                       "This is a debug function the game's developers left in."));
    ImGui::Spacing();
    ImGui::TextWrapped(T("It also empties your records list, and it becomes permanent the next time the game saves. "
                       "Use it after your save has been loaded (from the main menu on)."));
    ImGui::Spacing();
    ImGui::BeginDisabled(sLabLock); // (part 209: it changes the save in memory)
    if (ImGui::Button(TL("Unlock everything..."))) {
        ImGui::OpenPopup(TL("Unlock everything?"));
    }
    ImGui::EndDisabled();
    if (gPortUnlockDone) {
        ImGui::SameLine();
        ImGui::TextUnformatted(T("Done."));
    }
    if (ImGui::BeginPopupModal(TL("Unlock everything?"), NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(T("Your records list will be emptied. This cannot be undone once the game saves."));
        ImGui::Spacing();
        ImGui::BeginDisabled(sLabLock); // (part 209: a movie started while the question was up)
        if (ImGui::Button(TL("Unlock"), ImVec2(U(140.0f), 0.0f))) {
            gPortUnlockAll = 1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(TL("Cancel"), ImVec2(U(140.0f), 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// The Controls tab's part for the sticks: each stick of the player's controller as it is now (the dot), its deadzone
// (the shaded middle: a circle, or the game's own square), what the game is given for it (the ring, and in numbers),
// the triggers, and the settings for these and for vibration. For seeing a stick that drifts and choosing a deadzone
// that covers it.
static void sticks_panel(int player) {
    static const char *const kStick[2] = {N_("Left stick"), N_("Right stick")}, *const kTrigger[2] = {N_("Left trigger"), N_("Right trigger")};
    static const char *const kDir[5] = {"", N_("up"), N_("down"), N_("left"), N_("right")};
    const float R = U(42.0f), box = 2.0f * R + U(8.0f);
    const ImU32 colZone = ImGui::GetColorU32(ImGuiCol_Text, 0.22f);
    const ImU32 colRaw = ImGui::GetColorU32(ImGuiCol_Text), colGame = ImGui::GetColorU32(ImVec4(1.0f, 0.75f, 0.2f, 1.0f));
    int *dead = PortInput_Deadzone(player), *vib = PortInput_Vibration(player);
    PortStickView view;
    char label[64];

    PortInput_StickView(player, &view);
    if (!ImGui::BeginTable("sticks", 2)) {
        return;
    }
    float top = 0.0f;
    for (int s = 0; s < 2; s++) {
        ImGui::TableNextColumn();
        if (s == 0) {
            top = ImGui::GetCursorScreenPos().y;
        } else { // (the second cell would start lower by the text offset of the first one's last line)
            ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, top));
        }
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 at = ImGui::GetCursorScreenPos(), c(at.x + box * 0.5f, at.y + box * 0.5f);
        ImGui::Dummy(ImVec2(box, box));
        dl->AddCircleFilled(c, R, ImGui::GetColorU32(ImGuiCol_FrameBg), 48);
        if (dead[s] < 0) { // the game's own: each axis by itself, 50 of 127.5
            float h = R * 50.0f / 127.5f;
            dl->AddRectFilled(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), colZone);
        } else if (dead[s] > 0) {
            dl->AddCircleFilled(c, R * (float)dead[s] / 100.0f, colZone, 48);
        }
        dl->AddLine(ImVec2(c.x - R, c.y), ImVec2(c.x + R, c.y), ImGui::GetColorU32(ImGuiCol_Border));
        dl->AddLine(ImVec2(c.x, c.y - R), ImVec2(c.x, c.y + R), ImGui::GetColorU32(ImGuiCol_Border));
        dl->AddCircle(c, R, ImGui::GetColorU32(ImGuiCol_Border), 48);
        if (view.connected) {
            dl->AddCircle(ImVec2(c.x + view.game[s][0] * R, c.y + view.game[s][1] * R), 5.5f, colGame, 16, 1.5f);
            dl->AddCircleFilled(ImVec2(c.x + view.raw[s][0] * R, c.y + view.raw[s][1] * R), 3.0f, colRaw, 12);
        }
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, top));
        ImGui::BeginGroup();
        ImGui::AlignTextToFramePadding(); // (in both cells: the second one's lines start that much lower anyway)
        if (view.connected) {
            ImGui::Text(view.dir[s] != 0 ? "%s: %s" : "%s", T(kStick[s]), T(kDir[view.dir[s]]));
            ImGui::Text(T("stick  %+.2f %+.2f"), view.raw[s][0], view.raw[s][1]);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(colGame), T("game   %+.2f %+.2f"), view.game[s][0], view.game[s][1]);
        } else {
            ImGui::TextUnformatted(T(kStick[s]));
            ImGui::TextDisabled(T("no controller"));
            ImGui::TextDisabled(" ");
        }
        ImGui::SetNextItemWidth(U(100.0f));
        snprintf(label, sizeof(label), "%s##%d", T("Deadzone"), s);
        ImGui::BeginDisabled(sLabLock); // (part 209)
        ImGui::SliderInt(label, &dead[s], -1, PORT_DEADZONE_MAX, dead[s] < 0 ? T("Original") : "%d%%", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            PortInput_Save();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(T("How far the stick has to be moved before the game is told anything (the shaded middle).\n"
                              "Original: the game's own, 39%% for left / right and for up / down separately, a square.\n"
                              "0%% to 90%%: a round one of that size instead; from its edge the value grows evenly\n"
                              "to full at full tilt, and the stick counts as a direction half way between the two.\n"
                              "The white dot is the stick, the ring what the game is given; after the stick's name,\n"
                              "the direction the game takes it for. Choose a size that covers where the dot rests\n"
                              "when the stick is let go."));
        ImGui::EndGroup();
    }
    for (int s = 0; s < 2; s++) {
        ImGui::TableNextColumn();
        snprintf(label, sizeof(label), "%d%%%s", (int)(view.trigger[s] * 100.0f + 0.5f), view.triggerHeld[s] ? T(" pressed") : "");
        ImGui::ProgressBar(view.trigger[s], ImVec2(U(144.0f), 0.0f), label);
        ImGui::SetItemTooltip(T("A trigger counts as pressed from %d%% on. The game is told pressed or not, nothing between."),
                              (PORT_TRIGGER_AT * 100 + 16383) / 32767);
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextUnformatted(T(kTrigger[s]));
    }
    ImGui::EndTable();
    bool on = vib[0] != 0;
    if (ImGui::Checkbox(TL("Vibration"), &on)) {
        vib[0] = on;
        PortInput_Save();
    }
    ImGui::SetItemTooltip(T("The game's own vibration (hits, clashes, charging), on this player's controller.\n"
                          "The game's Options > Controller > Vibration has to be on as well: it is, unless you turned it off.\n"
                          "The game gives none in a replay or for a side the computer plays."));
    ImGui::BeginDisabled(!on);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(U(160.0f));
    ImGui::SliderInt(TL("Strength"), &vib[1], 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        PortInput_Save();
    }
    ImGui::SameLine();
    if (ImGui::Button(TL("Test"))) {
        PortInput_VibrationTest(player);
    }
    ImGui::SetItemTooltip(T("Half a second of both motors at this strength."));
    ImGui::EndDisabled();
    if (view.connected && !view.canVibrate) {
        ImGui::SameLine();
        ImGui::TextDisabled(T("(this controller has none)"));
    }
}

static void controls_tab(void) {
    static int player = getenv("BT3_UI_PLAYER") != NULL ? (atoi(getenv("BT3_UI_PLAYER")) - 1) & 3 : 0; // (testing: open on player n)
    char label[96];
    int count = 0;

    // (part 122) players 3 and 4: controllers only (the keyboard is players 1 and 2's)
    for (int pl = 0; pl < 4; pl++) {
        char name[16];
        snprintf(name, sizeof(name), T("Player %d"), pl + 1);
        if (pl > 0) {
            ImGui::SameLine();
        }
        ImGui::RadioButton(name, &player, pl);
        UiA11y_Radio(player == pl);
    }
    int *slot = PortInput_PadSlot(player), *keys = PortInput_Keys(player), *pads = PortInput_PadButtons(player);
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    if (*slot < 0) {
        snprintf(label, sizeof(label), "%s", T("None"));
    } else if (*slot < count) {
        snprintf(label, sizeof(label), "%d: %s", *slot + 1, SDL_GetGamepadNameForID(ids[*slot]));
    } else {
        snprintf(label, sizeof(label), T("Controller %d (not connected)"), *slot + 1);
    }
    ImGui::BeginDisabled(sLabLock); // (part 209: the controller and Reset to defaults)
    ImGui::SetNextItemWidth(U(300.0f));
    if (ImGui::BeginCombo(TL("Controller"), label)) {
        if (ImGui::Selectable(TL("None"), *slot < 0)) { *slot = -1; PortInput_Save(); }
        for (int i = 0; i < (count > 4 ? count : 4); i++) {
            if (i < count) {
                snprintf(label, sizeof(label), "%d: %s", i + 1, SDL_GetGamepadNameForID(ids[i]));
            } else {
                snprintf(label, sizeof(label), T("Controller %d (not connected)"), i + 1);
            }
            if (ImGui::Selectable(label, *slot == i)) { *slot = i; PortInput_Save(); }
        }
        ImGui::EndCombo();
    }
    SDL_free(ids);
    ImGui::SameLine();
    if (ImGui::Button(TL("Reset to defaults"))) {
        PortInput_ResetDefaults(player);
        PortInput_Save();
    }
    ImGui::EndDisabled();
    if (ImGui::CollapsingHeader(TL("Sticks, triggers and vibration"), ImGuiTreeNodeFlags_DefaultOpen)) {
        sticks_panel(player);
    }
    if (Port_Setting("tagteam", 0) != 0 && ImGui::CollapsingHeader(TL("Tag Team test controllers (testing)"))) {
        // (playtest 2026-11-09f #0: with two controllers, an extra fighter on the same controller as player 1 or 2; both
        // fighters on it obey it at once. Takes effect at the next fight's start.)
        // (playtest 2026-11-09f, the owner's request: EACH of the four fighters CPU / controller 1 / controller 2, e.g.
        // controller 1 on fighters 1 and 3, controller 2 on fighters 2 and 4, no CPU at all)
        static const char *const kWho[4] = {N_("Fighter 1 (player 1)"), N_("Fighter 2 (player 2)"), N_("Fighter 3 (player 1's partner)"),
                                            N_("Fighter 4 (player 2's partner)")};
        static const char *const kKey[4] = {"test_pad_actor0", "test_pad_actor1", "test_pad_actor2", "test_pad_actor3"};
        // (part 122: players 3 / 4's controllers too)
        static const char *const kPad[6] = {N_("As the game sets it"), N_("Controller 1"), N_("Controller 2"), N_("Controller 3"), N_("Controller 4"), N_("CPU")};
        static const int kVal[6] = {-1, 0, 1, 2, 3, 9};
        ImGui::BeginDisabled(sLabLock); // (part 209: read at a fight's start)
        for (int f = 0; f < 4; f++) {
            int v = Port_Setting(kKey[f], -1);
            int cur = v >= 0 && v <= 3 ? v + 1 : v == 9 ? 5 : 0;
            ImGui::SetNextItemWidth(U(220.0f));
            if (ImGui::BeginCombo(TL(kWho[f]), T(kPad[cur]))) {
                for (int k = 0; k < 6; k++) {
                    if (ImGui::Selectable(T(kPad[k]), cur == k)) {
                        Port_SettingSave(kKey[f], kVal[k]);
                        Port_SettingsWrite();
                    }
                }
                ImGui::EndCombo();
            }
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled(T("A testing tool: fighters on the same controller move with it, all at once. \"As the game sets it\":"));
        ImGui::TextDisabled(T("fighters 1 / 2 as chosen in the menus, 3 / 4 CPU. Takes effect when the next fight starts."));
    }
    ImGui::TextDisabled(T("Choose a binding, then press the new key or button. Esc keeps it, Delete clears it;"));
    ImGui::TextDisabled(T("with a controller, press nothing for five seconds to keep it."));
    // (never lower than a few rows: in a small window the tab scrolls as a whole instead)
    if (ImGui::BeginTable("bindings", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0.0f, ImGui::GetContentRegionAvail().y > U(140.0f) ? ImGui::GetContentRegionAvail().y : U(140.0f)))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(TL("Action"));
        ImGui::TableSetupColumn(TL("Keyboard"));
        ImGui::TableSetupColumn(TL("Controller"));
        ImGui::TableHeadersRow();
        {   // what opens and closes this window (not a player's: one for the program)
            const int a = PORT_ACTIONS;
            bool waitKey = sCapKind == 1 && sCapAction == a, waitPad = sCapKind == 2 && sCapAction == a;
            int key = *PortInput_OverlayKey(), pad = *PortInput_OverlayPad();
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("Open this window"));
            ImGui::TableNextColumn();
            snprintf(label, sizeof(label), "%s##k%d", waitKey ? T("press a key...") : key > 0 ? SDL_GetScancodeName((SDL_Scancode)key) : "-", a);
            if (ImGui::Button(label, ImVec2(-FLT_MIN, 0.0f))) {
                capture(1, player, a);
            }
            ImGui::TableNextColumn();
            snprintf(label, sizeof(label), "%s##p%d", waitPad ? T("press a button...") : pad >= 0 ? pad_source_name(pad) : "START + SELECT", a);
            if (ImGui::Button(label, ImVec2(-FLT_MIN, 0.0f))) {
                capture(2, player, a);
            }
        }
        {   // what opens the online chat (not a player's: one for the program)
            const int a = PORT_ACTIONS + 1;
            bool waitKey = sCapKind == 1 && sCapAction == a;
            int key = *PortInput_ChatKey();
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("Open online chat"));
            ImGui::TableNextColumn();
            snprintf(label, sizeof(label), "%s##k%d", waitKey ? T("press a key...") : key > 0 ? SDL_GetScancodeName((SDL_Scancode)key) : "Tab", a);
            if (ImGui::Button(label, ImVec2(-FLT_MIN, 0.0f))) {
                capture(1, player, a);
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("-");
        }
        ImGui::BeginDisabled(sLabLock); // (part 209: the players' bindings; the two rows above are the program's)
        for (int a = 0; a < PORT_ACTIONS; a++) {
            bool waitKey = sCapKind == 1 && sCapPlayer == player && sCapAction == a;
            bool waitPad = sCapKind == 2 && sCapPlayer == player && sCapAction == a;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T(PortInput_ActionLabel(a)));
            ImGui::TableNextColumn();
            if (player >= 2) { // (part 122: players 3 / 4 play with a controller only)
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled(a == 0 ? T("controller only") : "-");
            } else {
                snprintf(label, sizeof(label), "%s##k%d", waitKey ? T("press a key...") : keys[a] > 0 ? SDL_GetScancodeName((SDL_Scancode)keys[a]) : "-", a);
                if (ImGui::Button(label, ImVec2(-FLT_MIN, 0.0f))) {
                    capture(1, player, a);
                }
            }
            ImGui::TableNextColumn();
            if (a < PORT_PAD_BUTTONS) {
                snprintf(label, sizeof(label), "%s##p%d", waitPad ? T("press a button...") : pad_source_name(pads[a]), a);
                if (ImGui::Button(label, ImVec2(-FLT_MIN, 0.0f))) {
                    capture(2, player, a);
                }
            } else {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled(a < 20 ? T("Left stick") : T("Right stick"));
            }
        }
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
}

static void build(void) {
    PortVideo v, was;
    ImGuiIO &io = ImGui::GetIO();
    bool open = true;

    GsGpu_GetSettings(&v);
    was = v;
    if (sCapKind == 2 && SDL_GetTicks() > sCapUntil) { // nothing was pressed: the binding stays
        sCapKind = 0;
        gPortInputCapture = 0;
    }
    sLabLock = PortTas_SettingsLocked() != 0; // (part 209)
    if (sLabLock && sCapKind != 0 && sCapAction < PORT_ACTIONS) { // (a player's binding waited for when the movie started: kept)
        sCapKind = 0;
        gPortInputCapture = 0;
    }
    if (pad_pressed(ImGuiKey_GamepadFaceRight)) { // Circle / B: out of the window
        open = false;
    }
    if (sForceTab < 0 && (pad_pressed(ImGuiKey_GamepadL1) || pad_pressed(ImGuiKey_GamepadR1))) {
        sForceTab = (sTab + (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? 9 : 1)) % 10;
        sPadTab = true;
    }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    // (760 high where the picture has the room: the Controls tab's sticks and its list of bindings together)
    { // (a large "Menu size" in a small window: no larger than the window)
        float sw = U(640.0f), sh = io.DisplaySize.y >= U(800.0f) ? U(760.0f) : U(600.0f);
        ImGui::SetNextWindowSize(ImVec2(sw < io.DisplaySize.x * 0.96f ? sw : io.DisplaySize.x * 0.96f,
                                        sh < io.DisplaySize.y * 0.94f ? sh : io.DisplaySize.y * 0.94f), ImGuiCond_Appearing);
    }
    if (ImGui::Begin(TL("Settings"), &open, ImGuiWindowFlags_NoCollapse)) {
        PortLobbyView lv;
        bool inLobby = Port_LobbyView(&lv) && lv.inMatch;
        if (inLobby) { // a lobby's match: the ways back (the owner: for everyone) and out
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), T("Lobby%s%s"), lv.code[0] != '\0' ? " " : "", lv.code);
            if (lv.owner) {
                ImGui::SameLine();
                if (ImGui::Button(TL("Back to the lobby"))) {
                    Port_LobbyDo(LOBBY_BACK, 0, 0);
                    open = false;
                }
                ImGui::SetItemTooltip(T("Ends the match for everyone: all go back to the lobby window, where the rules can be changed."));
            }
            ImGui::SameLine();
            if (ImGui::Button(lv.owner ? TL("Close the lobby") : TL("Leave the lobby"))) {
                Port_LobbyDo(LOBBY_LEAVE, 0, 0);
                open = false;
            }
            ImGui::SetItemTooltip(lv.owner ? T("Ends the match and the lobby for everyone.") : T("Back to the main menu. A player leaving ends the match; a spectator leaving changes nothing for the others."));
            ImGui::Separator();
        }
        if (Port_NetSpectating()) { // watching a match: whose view, and the way out
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), T("Spectating %s vs %s"), Port_NetName(0), Port_NetName(1));
            ImGui::SameLine();
            if (ImGui::Button(TL("Change view"))) {
                spec_view_next();
            }
            ImGui::SetItemTooltip(T("Player 1's view, player 2's, or both (split screen). Also V or R1 while watching."));
            if (!inLobby) { // (in a lobby: "Leave the lobby", above)
                ImGui::SameLine();
                if (ImGui::Button(TL("Stop watching"))) {
                    Port_NetSpecLeave();
                    open = false;
                }
            }
            ImGui::TextDisabled(T("View: %s"), spec_view_name(Port_NetSpecView()));
            ImGui::Separator();
        }
        update_panel();
        lab_lock_line(); // (part 209)
        // the tabs in a region of their own, above a last line that is always there
        ImGui::BeginChild("body", ImVec2(0.0f, -ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y), ImGuiChildFlags_NavFlattened);
        if (ImGui::BeginTabBar("tabs")) {
            if (tab(TL("Video"), 0)) { video_tab(v); ImGui::EndTabItem(); }
            if (tab(TL("Effects"), 1)) { effects_tab(v); ImGui::EndTabItem(); }
            if (tab(TL("Audio"), 2)) { audio_tab(v); ImGui::EndTabItem(); }
            if (tab(TL("UI"), 3)) { ui_tab(v); ImGui::EndTabItem(); }
            if (tab(TL("Controls"), 4)) {
                ImGui::BeginDisabled(sLabLock); // (part 209: the clash option, read by the game's clash prompt)
                bool cs = Port_ClashSquare() != 0;
                if (ImGui::Checkbox(TL("Clashes: Square counts as a direction"), &cs)) {
                    Port_ClashSquareSet(cs);
                }
                ImGui::SetItemTooltip(T("In a clash of two beams or two rushes the game counts newly pressed directions:\n"
                                      "turning the stick, or tapping the d-pad. With this on, each press of Square\n"
                                      "counts as one of them while the clash lasts, as a tap of the d-pad does.\n"
                                      "It only changes your own pad, so it can be used in online play."));
                if (cs) {
                    static const int kQuarters[] = {4, 6, 7, 8, 9};
                    static const char *const kWorth[] = {"1", "1.5", "1.75", "2", "2.25"};
                    int at = 4;
                    for (int i = 0; i < 5; i++) {
                        if (kQuarters[i] == Port_ClashSquareX()) {
                            at = i;
                        }
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(U(80.0f));
                    if (ImGui::Combo(TL("per press"), &at, kWorth, 5)) {
                        Port_ClashSquareXSet(kQuarters[at]);
                    }
                    ImGui::SetItemTooltip(T("What one press of Square is worth. The d-pad has four buttons to tap in turn and the\n"
                                          "stick four directions a turn; Square is one button. 1 is a single d-pad tap.\n"
                                          "Never more than one a frame, which is the most the game counts from any pad."));
                }
                ImGui::EndDisabled();
                ImGui::Separator();
                controls_tab();
                ImGui::EndTabItem();
            }
            if (tab(TL("Cheats"), 5)) { cheats_tab(); ImGui::EndTabItem(); }
            if (tab(TL("Misc"), 6)) { misc_tab(); ImGui::EndTabItem(); }
            if (tab(TL("Online"), 7)) { online_tab(); ImGui::EndTabItem(); }
            if (tab(TL("Mods"), 8)) { ModsUi_Tab(); ImGui::EndTabItem(); }
            if (tab(TL("Tech"), 9)) { tech_tab(); ImGui::EndTabItem(); }
            { // the window as wide as its row of tabs needs, at the menu's size (all in sight, none squeezed)
                ImGuiTabBar *bar = ImGui::GetCurrentContext()->CurrentTabBar;
                ImGuiWindow *win = ImGui::FindWindowByName(TL("Settings")); // (the tabs' content is a child: the window itself)
                float need = bar != NULL && bar->WidthAllTabsIdeal > 0.0f ? bar->WidthAllTabsIdeal - bar->BarRect.GetWidth() : 0.0f;
                if (win != NULL && need > 0.5f) {
                    float w = win->Size.x + need + U(2.0f), most = io.DisplaySize.x * 0.96f;
                    ImGui::SetWindowSize(TL("Settings"), ImVec2(w < most ? w : most, win->Size.y));
                }
            }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        if (sPadTab) { // (a tab chosen with the shoulder buttons)
            sPadTab = false;
            sTab = sForceTab;
            sForceTab = -1;
        } else if (ImGui::GetFrameCount() > 3) {
            sForceTab = -1;
        }
        ImGui::Separator();
        if (ImGui::Button(TL("Exit game"))) {
            Ui_QuitAsk();
        }
        if ((io.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0) {
            ImGui::SameLine();
            ImGui::TextDisabled(T("D-pad: move   Cross / A: choose   Circle / B: back   L1 / R1: tab"));
        }
    }
    ImGui::End();
    if (memcmp(&v, &was, sizeof(v)) != 0) {
        GsGpu_SetSettings(&v);
    }
    if (!open) {
        set_open(false);
    }
}

static bool sBuilt; // this frame has something to draw: the window, or the line over the picture

void Ui_DrawAgain(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target) {
    ImDrawData *dd = sReady && sBuilt ? ImGui::GetDrawData() : NULL; // (sBuilt: Ui_Draw made a picture this frame)
    SDL_GPUColorTargetInfo ti;
    SDL_GPURenderPass *pass;

    if (dd == NULL || dd->CmdListsCount == 0 || dd->DisplaySize.x <= 0.0f || dd->DisplaySize.y <= 0.0f) {
        return;
    }
    ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd);
    SDL_zero(ti);
    ti.texture = target;
    ti.load_op = SDL_GPU_LOADOP_LOAD;
    ti.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(cmd, &ti, 1, NULL);
    ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, pass);
    SDL_EndGPURenderPass(pass);
}

static char sNotice[256];
static Uint64 sNoticeUntil;
static volatile int sNoticeNew;

static void set_notice(const char *text, Uint64 ms) { // (from this thread: shown at once, for `ms`)
    SDL_strlcpy(sNotice, text, sizeof(sNotice));
    sNoticeUntil = SDL_GetTicks() + ms;
}

extern "C" void Port_UiNotice(const char *text) {
    SDL_strlcpy(sNotice, text != NULL ? text : "", sizeof(sNotice));
    sNoticeNew = 1;
}

// A line in the middle of the screen, the picture behind it dimmed, while the game's thread waits inside a blank
// (the start of an online match, gs/net.c): drawn by the frames it shows meanwhile (Gs_HoldFrame). `ms` > 0: the
// wait is over; the line stays that long more, over the game's own pictures and without the dimming. NULL: gone.
static char sBanner[256];
static Uint64 sBannerUntil; // 0: while the game waits
extern "C" void Port_UiBanner(const char *text, int ms) {
    if (text != NULL) {
        SDL_strlcpy(sBanner, text, sizeof(sBanner));
    }
    if (text == NULL && ms <= 0) {
        sBanner[0] = '\0';
    }
    sBannerUntil = ms > 0 ? SDL_GetTicks() + (Uint64)ms : 0;
}
// (part tv15) the TV's replay loading: a bar under the banner's line (0..1), < 0 none
static float sBannerBar = -1.0f;
extern "C" void Port_UiBannerProgress(float fraction) {
    sBannerBar = fraction < 0.0f ? -1.0f : fraction > 1.0f ? 1.0f : fraction;
}

// The save icon (quick saving, src/sys/mcflow_a.c): a small memory card in the bottom right corner of the picture
// while the game saves, at least a second, then it fades. Set from the game's thread: 1 saving, 0 saved, -1 the
// game's own window took over (an error: the icon goes at once).
static volatile int sSaving;
static Uint64 sSaveFrom, sSaveEnd; // (0: not shown; the end, 0 while it saves)
extern "C" void Port_UiSaving(int state) {
    sSaving = state;
}

static bool save_icon_on(Uint64 now) {
    int state = sSaving;
    if (state > 0 && (sSaveFrom == 0 || sSaveEnd != 0)) {
        sSaveFrom = now;
        sSaveEnd = 0;
    }
    if (sSaveFrom != 0 && sSaveEnd == 0 && (state <= 0 || now - sSaveFrom > 15000)) { // (or a flow left half-way)
        sSaveEnd = state < 0 || now > sSaveFrom + 1000 ? now : sSaveFrom + 1000;
        if (state == 0) {
            PortA11y_Say(PortA11y_Label("Saved"), 0);
        }
    }
    if (sSaveEnd != 0 && now >= sSaveEnd + 400) {
        sSaveFrom = 0;
    }
    return sSaveFrom != 0;
}

static void save_icon_draw(Uint64 now) {
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    float h = (float)gUiPresentH * 0.055f, w = h * 0.78f;
    float x1 = (float)(gUiPresentX + gUiPresentW) - h * 0.6f, y1 = (float)(gUiPresentY + gUiPresentH) - h * 0.6f;
    float x0 = x1 - w, y0 = y1 - h;
    float a = sSaveEnd != 0 && now > sSaveEnd ? 1.0f - (float)(now - sSaveEnd) / 400.0f // fading
                                               : 0.7f + 0.3f * cosf((float)(now - sSaveFrom) * 0.006f); // saving: it pulses
    a = a < 0.0f ? 0.0f : a;
    auto col = [a](int r, int g, int b, int alpha) { return IM_COL32(r, g, b, (int)((float)alpha * a)); };
    ImVec2 card[5] = {ImVec2(x0, y0), ImVec2(x1 - w * 0.28f, y0), ImVec2(x1, y0 + w * 0.28f), ImVec2(x1, y1), ImVec2(x0, y1)};
    dl->AddConvexPolyFilled(card, 5, col(20, 24, 40, 210));
    dl->AddPolyline(card, 5, col(255, 255, 255, 235), ImDrawFlags_Closed, h * 0.06f > 1.5f ? h * 0.06f : 1.5f);
    for (int i = 0; i < 3; i++) { // the contacts
        float cx = x0 + w * (0.17f + 0.19f * (float)i);
        dl->AddRectFilled(ImVec2(cx, y0 + h * 0.1f), ImVec2(cx + w * 0.1f, y0 + h * 0.3f), col(255, 255, 255, 220));
    }
    dl->AddRectFilled(ImVec2(x0 + w * 0.18f, y0 + h * 0.48f), ImVec2(x1 - w * 0.18f, y1 - h * 0.14f), col(245, 140, 35, 235), h * 0.05f);
}

// Watching a match (gs/net.c, a spectator): a line at the top, whose match and whose view, and how to change it.
static const char *spec_view_name(int view) {
    static char text[48];
    if (view == 2) {
        return T("both (split screen)");
    }
    SDL_snprintf(text, sizeof(text), "%s", Port_NetName(view)[0] != '\0' ? Port_NetName(view) : view == 0 ? T("player 1") : T("player 2"));
    return text;
}

static void spec_view_next(void) {
    Port_NetSpecViewSet((Port_NetSpecView() + 1) % 3);
}

// For the players: who watches their match (small, in the top right corner).
static void watchers_line(void) {
    ImGuiIO &io = ImGui::GetIO();
    char text[200];
    int n = Port_NetWatchers();
    size_t at = (size_t)SDL_snprintf(text, sizeof(text), "%d watching: ", n);
    for (int i = 0; i < n && at < sizeof(text); i++) {
        at += (size_t)SDL_snprintf(text + at, sizeof(text) - at, "%s%s", i > 0 ? ", " : "", Port_NetWatcher(i));
    }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - U(6.0f), U(6.0f)), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    if (ImGui::Begin("##watchers", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::SetWindowFontScale(0.85f);
        ImGui::TextDisabled("%s", text);
        ImGui::SetWindowFontScale(1.0f);
    }
    ImGui::End();
}

// The meter: frames shown and the game's speed, and in an online match the connection. A setting (Video tab).
static bool meter_on(void) {
    if (sMeter < 0) {
        sMeter = getenv("BT3_METER") != NULL ? atoi(getenv("BT3_METER")) != 0 : Port_Setting("meter", 0) != 0;
    }
    return sMeter != 0;
}
static float sFps, sSpeed; // different pictures shown per second; the game's vertical blanks per second as a share of 60
static unsigned sWorstMs;   // the longest gap between two pictures in the last half second (an uneven pace shows here)

static void meter_count(void) { // once per frame shown
    static Uint64 t0, last;
    static unsigned frames, blanks0, worst, shown;
    Uint64 now = SDL_GetTicks();
    /* (playtest 2026-11-09 after part 43: only different pictures are counted -- a game frame shown a second time is
       not one more; in-between pictures are, as they differ. The worst gap is between different pictures too.) */
    if (gGsFrame == shown && gsInterp <= 0) {
        return;
    }
    shown = gGsFrame;
    frames++;
    if (last != 0 && now - last > worst) {
        worst = (unsigned)(now - last);
    }
    last = now;
    if (t0 == 0) {
        t0 = now;
        blanks0 = gPortLiveBlanks;
    } else if (now - t0 >= 500) {
        sWorstMs = worst;
        worst = 0;
        sFps = (float)frames * 1000.0f / (float)(now - t0);
        sSpeed = (float)(gPortLiveBlanks - blanks0) * 1000.0f / (float)(now - t0) / 60.0f * 100.0f;
        {   // (part vegito16, measuring) BT3_METER_LOG=1: the meter's numbers in the log, every half second
            static int logOn = -1;
            if (logOn < 0) {
                logOn = getenv("BT3_METER_LOG") != NULL;
            }
            if (logOn) {
                fprintf(stderr, "meter: blank %u fps %.1f speed %.1f worst %u ms\n", gPortLiveBlanks, sFps, sSpeed, sWorstMs);
            }
        }
        frames = 0;
        blanks0 = gPortLiveBlanks;
        t0 = now;
    }
}

// (part cfg) THE FPS / PING BOX for the player (the owner, 2026-11-27): one box in the game's own style (the Battle font,
// outlined, as the fusion's countdown; no window), inside the game's picture (gUiPresent*: 4:3, 16:9 and Stretched alike),
// in one of its 4 corners. Two switches of their own: the frame rate, and the ping of an online session (1 vs 1: the
// connection's, Port_NetStats; the session of 4 met at the meeting point: the worst of this copy's links, Relay4_PingMs),
// and a short form of the ping ("45 ms"). The ping is the median of the last ~5 s (a sample every 250 ms). Settings
// (F1 > Video): show_fps, show_ping (0 / 1, off unless chosen), stats_corner (0 top left, 1 top right (default), 2 bottom
// left, 3 bottom right), ping_compact (0 / 1). Drawing and reading only: no game state, nothing a rollback sees. The
// meter above (the diagnostics window) is as it was. BT3_TEST_PING_MS=<ms> (testing) shows that ping without a session;
// BT3_TEST_STATS_FILE=<file> (testing, pictures) takes the four settings from that file, "fps ping corner compact" (four
// numbers), read again every 200 ms.
// (its settings: declared at the top of this file)
static void stats_read(void) {
    const char *file = SDL_getenv("BT3_TEST_STATS_FILE");
    if (file != NULL && file[0] != '\0') {
        static Uint64 last;
        Uint64 now = SDL_GetTicks();
        if (last == 0 || now - last >= 200) {
            int f = 0, p = 0, c = 1, k = 0;
            FILE *fp = fopen(file, "rb");
            last = now;
            if (fp != NULL) {
                if (fscanf(fp, "%d %d %d %d", &f, &p, &c, &k) == 4) {
                    sShowFps = f != 0;
                    sShowPing = p != 0;
                    sStatsCorner = c < 0 || c > 3 ? 1 : c;
                    sPingCompact = k != 0;
                }
                fclose(fp);
            }
        }
        if (sShowFps >= 0) {
            return;
        }
    }
    if (sShowFps < 0) {
        sShowFps = Port_Setting("show_fps", 0) != 0;
        sShowPing = Port_Setting("show_ping", 0) != 0;
        sStatsCorner = Port_Setting("stats_corner", 1);
        sStatsCorner = sStatsCorner < 0 || sStatsCorner > 3 ? 1 : sStatsCorner;
        sPingCompact = Port_Setting("ping_compact", 0) != 0;
    }
}
static bool stats_on(void) {
    stats_read();
    return sShowFps != 0 || sShowPing != 0;
}
// The ping now: >= 0 ms; -2 online but not measured yet; -1 not in an online session.
static int ping_now(void) {
    int n[10];
    const char *t = SDL_getenv("BT3_TEST_PING_MS");
    if (t != NULL && t[0] != '\0') {
        return atoi(t);
    }
    if (Port_NetStats(n)) {
        return n[0] >= 0 ? n[0] : -2;
    }
    int r = Relay4_PingMs();
    return r >= 0 ? r : Relay4_On() ? -2 : -1;
}
static int ping_shown(void) { // the median of the last 20 samples (5 s); -1 / -2 as ping_now
    static int ring[20], count, at;
    static Uint64 last;
    static int shown = -1;
    Uint64 now = SDL_GetTicks();
    if (last != 0 && now - last < 250) {
        return shown;
    }
    last = now;
    int p = ping_now();
    if (p < 0) {
        count = at = 0;
        shown = p;
        return shown;
    }
    ring[at] = p;
    at = (at + 1) % 20;
    count = count < 20 ? count + 1 : 20;
    int v[20];
    for (int i = 0; i < count; i++) {
        v[i] = ring[i];
    }
    std::sort(v, v + count);
    shown = v[count / 2];
    return shown;
}
static void stats_draw(void) {
    char lines[2][32];
    int nl = 0;
    if (gUiPresentW <= 0 || gUiPresentH <= 0) {
        return;
    }
    if (sShowFps) {
        snprintf(lines[nl++], sizeof(lines[0]), "%.0f FPS", sFps);
    }
    if (sShowPing) {
        int p = ping_shown();
        if (p >= 0) {
            snprintf(lines[nl++], sizeof(lines[0]), sPingCompact ? "%d ms" : "Ping %d ms", p);
        } else if (p == -2) {
            snprintf(lines[nl++], sizeof(lines[0]), "%s", sPingCompact ? "-- ms" : "Ping -- ms");
        }
    }
    if (nl == 0) {
        return;
    }
    float px = (float)gUiPresentX, py = (float)gUiPresentY, pw = (float)gUiPresentW, ph = (float)gUiPresentH;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ImFont *font = sFontBattle != NULL ? sFontBattle : ImGui::GetFont();
    float size = ph * 0.034f;
    size = size < 14.0f ? 14.0f : size;
    float o = size * 0.06f < 1.0f ? 1.0f : size * 0.06f;
    float margin = size * 0.6f, step = size * 1.05f;
    bool right = sStatsCorner == 1 || sStatsCorner == 3, bottom = sStatsCorner >= 2;
    for (int i = 0; i < nl; i++) {
        ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, lines[i]);
        float x = right ? px + pw - margin - ext.x : px + margin;
        float y = bottom ? py + ph - margin - (float)(nl - i) * step : py + margin + (float)i * step;
        for (int ox = -1; ox <= 1; ox++) {
            for (int oy = -1; oy <= 1; oy++) {
                if (ox != 0 || oy != 0) {
                    dl->AddText(font, size, ImVec2(x + (float)ox * o, y + (float)oy * o), IM_COL32(0, 0, 0, 235), lines[i]);
                }
            }
        }
        dl->AddText(font, size, ImVec2(x, y), IM_COL32(255, 236, 120, 255), lines[i]);
    }
}

static void meter_draw(void) {
    int n[10];
    ImGui::SetNextWindowPos(ImVec2(U(8.0f), U(8.0f)), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (ImGui::Begin("##meter", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings)) {
        // a fight shows 30 frames a second and the menus 60, as on the console; the speed is what should stay at 100%
        ImGui::Text("%.0f fps   speed %.0f%%   worst %u ms", sFps, sSpeed, sWorstMs);
        if (Port_NetStats(n)) {
            if (n[0] >= 0) {
                ImGui::Text("ping %d ms%s", n[0], Port_LobbyRelayed() ? " (relay)" : "");
            } else {
                ImGui::TextUnformatted("ping ...");
            }
            if (n[5] > 0) {
                ImGui::Text("rollbacks %d/s, %.1f frames", n[1], (float)n[2] / 10.0f);
            } else {
                ImGui::TextUnformatted("rollback off");
            }
            ImGui::Text("waited %d ms/s (%d times)", n[4], n[3]);
            if (n[8] == 1) { // gs/net.c wait_end: input packets came, without the frame this copy needed
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  the other player's game is behind");
            } else if (n[8] == 2) { // nothing came for most of the wait
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  nothing arrived from the other player");
            }
            ImGui::Text("delay %d%s, rollback up to %d", n[6], n[7] ? " (auto)" : "", n[5]);
            if (n[9] != 0) { // the desync check found the two games apart (the match goes on)
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "desync since frame %d", n[9]);
            }
        }
    }
    ImGui::End();
}

// The name of an added stage or song as text, in the rectangle the menu gives (the strip images' place): cream
// letters with a dark outline, as tall as the rectangle allows, centred for a stage and from the left for a song.
static void name_text(ImDrawList *dl, const char *text, float x, float y, float w, float h, bool centre) {
    ImFont *font = ImGui::GetFont();
    float size = h * (centre ? 0.42f : 0.72f);
    ImVec2 ext = font->CalcTextSizeA(size, 10000.0f, 0.0f, text);
    if (ext.x > w * 0.96f && ext.x > 0.0f) { // a long name: smaller, to fit
        size *= w * 0.96f / ext.x;
        ext = font->CalcTextSizeA(size, 10000.0f, 0.0f, text);
    }
    float tx = centre ? x + (w - ext.x) * 0.5f : x + h * 0.15f, ty = y + (h - ext.y) * 0.5f, o = size * 0.07f + 1.0f;
    for (int k = 0; k < 8; k++) {
        static const float dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1}, dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
        dl->AddText(font, size, ImVec2(tx + dx[k] * o, ty + dy[k] * o), IM_COL32(40, 20, 0, 255), text);
    }
    dl->AddText(font, size, ImVec2(tx, ty), IM_COL32(255, 236, 170, 255), text);
}

/* Names in the game's own lettering (namefont.c): a name with no picture in a strip is put together from the letters
   of the disc's name pictures, once, and kept as a texture while it is the one shown (a few are kept, for going up
   and down a list). */
struct FontName {
    SDL_GPUTexture *tex; // NULL: this name cannot be drawn that way (a character the disc's names do not have)
    int style, w, h, choice, resolution;
    char text[64];
    bool used;
};
static FontName sFontNames[12];
static unsigned sFontNext;

static const FontName *font_name(int style, const char *text) {
    int choice = MenuText_GetFont();
    if (choice == 0) {
        for (int i = 1; i < MenuText_FontCount(); i++) {
            if (MenuText_FontAvailable(i, MENU_TEXT_MENU)) { choice = i; break; }
        }
    }
    int resolution = choice ? 4 : 1; // (a font's strip: 4 times the disc's, for a window larger than the game's picture)
    if (text == NULL || text[0] == '\0' || (choice == 0 && !NameFont_Ready())) { // (not ready: asked again next frame)
        return NULL;
    }
    for (FontName &n : sFontNames) {
        if (n.used && n.style == style && n.choice == choice && n.resolution == resolution && strncmp(n.text, text, sizeof(n.text) - 1) == 0) {
            return n.tex != NULL ? &n : NULL;
        }
    }
    FontName &n = sFontNames[sFontNext++ % (sizeof(sFontNames) / sizeof(sFontNames[0]))];
    if (n.used && n.tex != NULL) {
        if (sGL) {
            GsGl_StripTextureFree((unsigned)(intptr_t)n.tex);
        } else {
            SDL_ReleaseGPUTexture(sDevice, n.tex);
        }
    }
    n.tex = NULL;
    n.w = n.h = 0;
    n.used = true;
    n.style = style;
    n.choice = choice; n.resolution = resolution;
    SDL_strlcpy(n.text, text, sizeof(n.text));
    unsigned char *pix;
    if (choice) {
        pix = style == NF_STAGE ? MenuText_RenderStage(n.text, resolution, &n.w, &n.h) :
                                  MenuText_RenderSong(n.text, style == NF_SONG_LIT, resolution, &n.w, &n.h);
    } else {
        pix = NameFont_Compose(style, n.text, &n.w, &n.h);
    }
    if (pix != NULL) {
        n.tex = make_strip(pix, (size_t)n.w * n.h * 4, (uint32_t)n.w, (uint32_t)n.h, 1); // (frees pix)
    }
    if (choice) { n.w /= resolution; n.h /= resolution; }
    return n.tex != NULL ? &n : NULL;
}

/* Draws such a name over the place of the disc's name picture: (x, y) is the corner of that picture's row in the
   window, kx and ky are window pixels per pixel of the row (512 wide). A name longer than the row is made smaller
   to fit, about the row's middle line; a stage name stays in the middle, a song name keeps its left edge. */
static void font_draw(ImDrawList *dl, const FontName *n, float x, float y, float kx, float ky, bool centre) {
    float k = n->w > 512 ? 512.0f / (float)n->w : 1.0f;
    float w = (float)n->w * kx * k, h = (float)n->h * ky * k;
    float x0 = centre ? x + (512.0f * kx - w) * 0.5f : x;
    float y0 = y + ((float)n->h * ky - h) * 0.5f;
    dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)n->tex), ImVec2(x0, y0), ImVec2(x0 + w, y0 + h));
}

// The online chat, in the lower left corner. Put away, it shows the newest lines for a few seconds each, fading out, and
// takes no input. While a line is typed it shows the last ones and the line.
// (part chat13) In the game's style, not an ImGui window (the owner's rule for everything the player sees): the game's
// message window (the navy box with the pale frame and its corner brackets of the end-of-fight menu's boxes) and the
// game's font (the first of fonts.tsv, the Menu font's face), letters with the HUD's dark edge. In a session of 4's
// room: each line with its sender coloured by side (this player, the partner, a rival; a spectator's place grey), the
// partner channel's lines marked, the meeting point's notices in yellow; the box shows the channel ("Everybody" /
// "Partner") and the keys. In the lobby's room it sits above the help panel; in a fight, as before (lower left).
enum { CHAT_SHOWN_MS = 8000, CHAT_FADE_MS = 2000 };

static bool chat_recent(void) {
    PortChatLine l;
    unsigned n = PortChat_Count();
    return n > 0 && PortChat_Line(n - 1, &l) && SDL_GetTicks() - l.atMs < CHAT_SHOWN_MS;
}

// Text with the HUD's dark edge (8 copies one pixel round it, then the letters), wrapped at `wrap` (0: one line).
static void chat_text(ImDrawList *dl, ImFont *f, float size, ImVec2 at, ImU32 col, const char *s, const char *e, float wrap, float alpha) {
    float o = size > 22.0f ? 2.0f : 1.0f;
    ImU32 edge = IM_COL32(0, 0, 0, (int)(220.0f * alpha));
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx != 0 || dy != 0) {
                dl->AddText(f, size, ImVec2(at.x + dx * o, at.y + dy * o), edge, s, e, wrap);
            }
        }
    }
    dl->AddText(f, size, at, col, s, e, wrap);
}

// The game's message window: navy, half see-through, a pale frame and a bracket at each corner (as the end-of-fight
// menu's boxes, src/menu/port_netend.c, drawn with the battle's menu engine).
static void chat_window(ImDrawList *dl, ImVec2 a, ImVec2 b, float k, float alpha) {
    float r = 4.0f * k, br = 10.0f * k, t = 1.4f * k;
    dl->AddRectFilledMultiColor(a, b, IM_COL32(28, 46, 98, (int)(225 * alpha)), IM_COL32(28, 46, 98, (int)(225 * alpha)),
                                IM_COL32(16, 26, 64, (int)(235 * alpha)), IM_COL32(16, 26, 64, (int)(235 * alpha)));
    ImU32 frame = IM_COL32(205, 218, 245, (int)(235 * alpha));
    dl->AddRect(a, b, frame, r, 0, t);
    ImVec2 in0(a.x + 3.0f * k, a.y + 3.0f * k), in1(b.x - 3.0f * k, b.y - 3.0f * k);
    dl->AddLine(in0, ImVec2(in0.x + br, in0.y), frame, t);
    dl->AddLine(in0, ImVec2(in0.x, in0.y + br), frame, t);
    dl->AddLine(ImVec2(in1.x, in0.y), ImVec2(in1.x - br, in0.y), frame, t);
    dl->AddLine(ImVec2(in1.x, in0.y), ImVec2(in1.x, in0.y + br), frame, t);
    dl->AddLine(ImVec2(in0.x, in1.y), ImVec2(in0.x + br, in1.y), frame, t);
    dl->AddLine(ImVec2(in0.x, in1.y), ImVec2(in0.x, in1.y - br), frame, t);
    dl->AddLine(in1, ImVec2(in1.x - br, in1.y), frame, t);
    dl->AddLine(in1, ImVec2(in1.x, in1.y - br), frame, t);
}

static void chat_draw(void) {
    ImGuiIO &io = ImGui::GetIO();
    if (sChatSize < 0) {
        sChatSize = Port_Setting("chat_size", 1);
        if (sChatSize < 0 || sChatSize > 2) sChatSize = 1;
    }
    int mm = 0, where = chat_where(&mm);
    bool room = where == 1 || where == 2;
    int rowsTyping = 6, rowsPassive = 4; // Normal: as the chat always was
    float wFactor = 0.42f, minW = 320.0f, maxW = 100000.0f, sizeK = 1.0f;
    if (sChatSize == 0) { // Compact
        rowsTyping = 4;
        rowsPassive = 2;
        wFactor = 0.28f;
        minW = 240.0f;
        maxW = 380.0f;
        sizeK = 0.85f;
    } else if (sChatSize == 2) { // Large
        rowsTyping = 8;
        rowsPassive = 6;
        wFactor = 0.52f;
        minW = 400.0f;
        sizeK = 1.2f;
    }
    float H = io.DisplaySize.y, W = io.DisplaySize.x;
    float w = W * wFactor;
    if (w < U(minW)) w = U(minW);
    if (w > U(maxW)) w = U(maxW);
    if (w > W - 20.0f) w = W - 20.0f;
    ImFont *font = Ui_FontBold() != NULL ? Ui_FontBold() : ImGui::GetFont();
    float fs = H * 0.030f * sizeK, k = H / 640.0f;
    if (fs < 13.0f) fs = 13.0f;
    float small = fs * 0.78f, pad = fs * 0.55f, gap = fs * 0.22f;
    // (part chat13b) open, the box lists every line kept (32) in a fixed-height list that scrolls; put away, the newest few
    unsigned n = PortChat_Count(), rows = sChat ? 32u : (unsigned)rowsPassive, first = n > rows ? n - rows : 0;
    Uint64 now = SDL_GetTicks();
    // (the lobby's room: above its help panel; elsewhere where the chat always was)
    float bottom = room && !Port_NetActive() ? H * 0.745f : H * 0.86f;
    float sbW = sChat ? 5.0f * k : 0.0f; // (part chat13b) the scroll mark's room on the right
    float x0 = W * 0.02f, textW = w - 2.0f * pad - (sChat ? sbW * 2.2f : 0.0f);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const char *names[2] = {Port_NetName(Port_NetMe()), Port_NetName(!Port_NetMe())};

    // The lines to show, newest last, each with its height (wrapped).
    struct Row { PortChatLine l; char head[96]; float headW, h, alpha; unsigned idx; };
    static Row list[40];
    int count = 0;
    float linesH = 0.0f;
    bool enabled = PortChat_Enabled() != 0;
    for (unsigned i = first; enabled && i < n && count < 40; i++) {
        Row &r = list[count];
        if (!PortChat_Line(i, &r.l)) {
            continue;
        }
        r.alpha = 1.0f;
        r.idx = i;
        if (!sChat) {
            Uint64 age = now - r.l.atMs;
            if (age >= CHAT_SHOWN_MS) {
                continue;
            }
            if (age > CHAT_SHOWN_MS - CHAT_FADE_MS) {
                r.alpha = (float)(CHAT_SHOWN_MS - age) / (float)CHAT_FADE_MS;
            }
        }
        if (r.l.notice) {
            r.head[0] = '\0';
        } else {
            const char *sender = r.l.sender[0] != '\0' ? r.l.sender : (names[r.l.mine ? 0 : 1][0] != '\0' ? names[r.l.mine ? 0 : 1] : (r.l.mine ? "You" : "Rival"));
            if (!r.l.team) {
                SDL_snprintf(r.head, sizeof(r.head), "%s:", sender);
            } else {
                SDL_snprintf(r.head, sizeof(r.head), "[%s] %s:", chat_tr("Partner"), sender);
            }
        }
        r.headW = r.head[0] ? font->CalcTextSizeA(fs, FLT_MAX, 0.0f, r.head).x + fs * 0.3f : 0.0f;
        // the text wraps under the head: its first line is shorter by the head's width (an indent of the same width)
        float tw = textW - r.headW > fs * 4.0f ? textW - r.headW : textW;
        r.h = font->CalcTextSizeA(fs, FLT_MAX, tw, r.l.text).y;
        if (r.h < fs) r.h = fs;
        linesH += r.h + gap;
        count++;
    }
    bool typing = sChat;
    if (!typing && count == 0) {
        return;
    }
    // (part chat13b) The open box's list: always rowsTyping lines high (the box never grows); the rows shown end sChatScroll
    // rows above the newest; Up / Down bring the picked line into sight, the wheel / PageUp / PageDown move it.
    int vStart = 0, vEnd = count - 1;
    float areaH = (fs + gap) * (float)rowsTyping;
    if (typing) {
        if (sChatScroll > 0 && n > sChatSeenN) {
            sChatScroll += (int)(n - sChatSeenN); // (a new line: a scrolled view stays where it was)
        }
        sChatSeenN = n;
        int selRow = -1;
        for (int i = 0; i < count && sChatSel >= 0; i++) {
            if (list[i].idx == (unsigned)sChatSel) {
                selRow = i;
            }
        }
        for (int pass = 0; pass < 2 && count > 0; pass++) {
            if (sChatScroll > count - 1) {
                sChatScroll = count - 1;
            }
            if (sChatScroll < 0) {
                sChatScroll = 0;
            }
            vEnd = count - 1 - sChatScroll;
            float h = list[vEnd].h + gap;
            vStart = vEnd;
            while (vStart > 0 && h + list[vStart - 1].h + gap <= areaH) {
                vStart--;
                h += list[vStart].h + gap;
            }
            while (vStart == 0 && vEnd < count - 1 && h + list[vEnd + 1].h + gap <= areaH) { // (the oldest at the top: the list is full)
                vEnd++;
                h += list[vEnd].h + gap;
                sChatScroll--;
            }
            if (!sChatReveal || selRow < 0) {
                break;
            }
            if (selRow > vEnd) {
                sChatScroll = count - 1 - selRow;
            } else if (selRow < vStart) {
                float hh = list[selRow].h + gap;
                int e = selRow;
                while (e < count - 1 && hh + list[e + 1].h + gap <= areaH) {
                    e++;
                    hh += list[e].h + gap;
                }
                sChatScroll = count - 1 - e;
            } else {
                break;
            }
        }
        sChatReveal = false;
        linesH = areaH;
    }

    // the keys, small, as the game's button helps (pale): measured first (they wrap in a narrow box)
    char k1[200] = "", k2[320] = "";
    if (typing && room) {
        if (where == 1) {
            SDL_snprintf(k1, sizeof(k1), "%s", chat_tr("Esc: close"));
        } else {
            SDL_snprintf(k1, sizeof(k1), "%s   %s   %s", chat_tr("Enter: send"), chat_tr("Tab: channel"), chat_tr("Esc: close"));
        }
        PortChatLine pl;
        bool picked = sChatSel >= 0 && PortChat_Line((unsigned)sChatSel, &pl) && !pl.notice;
        SDL_snprintf(k2, sizeof(k2), "%s   %s   %s%s%s   %s", chat_tr("Up/Down: pick a line"), chat_tr("Wheel: scroll"),
                     picked && PortChat_NickMuted(pl.sender) ? chat_tr("Ctrl+M: unmute") : chat_tr("Ctrl+M: mute"),
                     mm ? "   " : "", mm ? (PortChat_Rivals() ? chat_tr("Ctrl+R: hide rivals") : chat_tr("Ctrl+R: show rivals")) : "",
                     enabled ? chat_tr("Ctrl+O: chat off") : chat_tr("Ctrl+O: chat on"));
    } else if (typing) {
        SDL_snprintf(k1, sizeof(k1), "%s", sChatSoon ? "1 line/s: Enter to send" : "Enter: send   Esc/Tab: close   Ctrl+V: paste   Ctrl+M: mute");
    }
    float k1H = k1[0] ? font->CalcTextSizeA(small, FLT_MAX, textW, k1).y : 0.0f;
    float k2H = k2[0] ? font->CalcTextSizeA(small, FLT_MAX, textW, k2).y : 0.0f;
    float headerH = typing ? fs * 1.25f : 0.0f;
    float inputH = typing && where != 1 && enabled ? fs * 1.5f : 0.0f;
    float footH = typing ? k1H + k2H + small * 0.3f : 0.0f;
    float offH = typing && !enabled ? fs * 1.4f : 0.0f;
    float boxH = pad + headerH + linesH + inputH + footH + offH + pad * 0.6f;
    ImVec2 a(x0, bottom - boxH), b(x0 + w, bottom);
    float boxAlpha = 1.0f;
    if (!typing) {
        boxAlpha = 0.0f;
        for (int i = 0; i < count; i++) {
            boxAlpha = list[i].alpha > boxAlpha ? list[i].alpha : boxAlpha;
        }
        boxAlpha *= 0.62f; // (put away: lighter, as the old card)
    }
    chat_window(dl, a, b, k, boxAlpha);
    float y = a.y + pad;
    const ImU32 white = IM_COL32(255, 255, 255, 255), orange = IM_COL32(246, 176, 72, 255), yellow = IM_COL32(255, 238, 90, 255);
    if (typing) { // the header: "Chat" and the channel, as the box headings of the game (orange)
        char head[128];
        if (room) {
            SDL_snprintf(head, sizeof(head), "%s  -  %s%s", chat_tr("Chat"), sChatTeam ? chat_tr("Partner") : chat_tr("Everybody"),
                         where == 1 ? "" : "");
        } else {
            SDL_snprintf(head, sizeof(head), "%s%s", chat_tr("Chat"), PortChat_Muted() ? "  -  muted" : "");
        }
        chat_text(dl, font, fs, ImVec2(a.x + pad, y), orange, head, NULL, 0.0f, 1.0f);
        if (where == 1) { // read only: said on the right
            const char *ro = chat_tr("Read only");
            float rw = font->CalcTextSizeA(small, FLT_MAX, 0.0f, ro).x;
            chat_text(dl, font, small, ImVec2(b.x - pad - rw, y + (fs - small) * 0.5f), IM_COL32(190, 200, 220, 255), ro, NULL, 0.0f, 1.0f);
        }
        y += headerH;
    }
    float listTop = y;
    if (typing) { // (part chat13b) only the list's own rows, clipped to it
        dl->PushClipRect(ImVec2(a.x, listTop - gap * 0.5f), ImVec2(b.x, listTop + areaH), true);
        if (vStart > 0 || vEnd < count - 1) { // the scroll mark: a pale track and its thumb, as the box's frame
            float tx0 = b.x - pad * 0.45f - sbW, tx1 = b.x - pad * 0.45f, ty0 = listTop, ty1 = listTop + areaH - gap;
            float t0 = ty0 + (ty1 - ty0) * (float)vStart / (float)count, t1 = ty0 + (ty1 - ty0) * (float)(vEnd + 1) / (float)count;
            if (t1 - t0 < fs * 0.6f) {
                t1 = t0 + fs * 0.6f > ty1 ? ty1 : t0 + fs * 0.6f;
                t0 = t1 - fs * 0.6f;
            }
            dl->AddRectFilled(ImVec2(tx0, ty0), ImVec2(tx1, ty1), IM_COL32(6, 12, 34, 200), 2.0f * k);
            dl->AddRect(ImVec2(tx0, ty0), ImVec2(tx1, ty1), IM_COL32(120, 150, 210, 180), 2.0f * k, 0, 1.0f);
            dl->AddRectFilled(ImVec2(tx0 + 1.0f, t0 + 1.0f), ImVec2(tx1 - 1.0f, t1 - 1.0f), IM_COL32(205, 218, 245, 235), 2.0f * k);
        }
    }
    for (int i = typing ? vStart : 0; i <= (typing ? vEnd : count - 1); i++) {
        Row &r = list[i];
        float al = r.alpha;
        int ai = (int)(255.0f * al);
        bool sel = typing && sChatSel >= 0 && (unsigned)sChatSel == r.idx;
        if (sel) {
            dl->AddRectFilled(ImVec2(a.x + pad * 0.4f, y - gap * 0.4f), ImVec2(a.x + pad + textW + pad * 0.3f, y + r.h + gap * 0.4f), IM_COL32(90, 120, 200, 120), 3.0f * k);
        }
        if (r.l.notice) {
            chat_text(dl, font, fs, ImVec2(a.x + pad, y), IM_COL32(255, 238, 90, ai), r.l.text, NULL, textW, al);
        } else {
            ImU32 nameCol = r.l.mine ? IM_COL32(90, 215, 255, ai)          // this player: cyan (as before)
                            : !room ? IM_COL32(255, 209, 72, ai)            // the rival of a 2-copy match: gold (as before)
                            : r.l.from >= 4 ? IM_COL32(190, 190, 190, ai)   // (a spectator's place)
                            : r.l.rival ? IM_COL32(255, 140, 90, ai)        // a rival (Ranked / Quick)
                                        : IM_COL32(150, 235, 130, ai);      // the partner / another player of a code lobby
            if (room && !r.l.mine && !r.l.rival && r.l.from < 4 && !mm) {
                nameCol = IM_COL32(255, 209, 72, ai); // (a code lobby: who is a rival is the leader's choice; gold as the 2-copy rival)
            }
            if (sel && PortChat_NickMuted(r.l.sender)) {
                nameCol = IM_COL32(150, 150, 150, ai);
            }
            chat_text(dl, font, fs, ImVec2(a.x + pad, y), nameCol, r.head, NULL, 0.0f, al);
            float tw = textW - r.headW > fs * 4.0f ? textW - r.headW : textW;
            float tx = textW - r.headW > fs * 4.0f ? a.x + pad + r.headW : a.x + pad;
            float ty = textW - r.headW > fs * 4.0f ? y : y + fs;
            chat_text(dl, font, fs, ImVec2(tx, ty), r.l.team ? IM_COL32(205, 255, 190, ai) : IM_COL32(255, 255, 255, ai), r.l.text, NULL, tw, al);
        }
        y += r.h + gap;
    }
    if (typing) {
        dl->PopClipRect();
        y = listTop + areaH;
    }
    (void)white;
    if (typing && !enabled) {
        chat_text(dl, font, fs, ImVec2(a.x + pad, y), yellow, chat_tr("The chat is off. Ctrl+O turns it on."), NULL, textW, 1.0f);
        y += offH;
    }
    if (inputH > 0.0f) { // the line: a darker field, the channel's mark, what is typed and the caret
        ImVec2 fa(a.x + pad * 0.6f, y), fb(b.x - pad * 0.6f, y + fs * 1.3f);
        dl->AddRectFilled(fa, fb, IM_COL32(6, 12, 34, 230), 3.0f * k);
        dl->AddRect(fa, fb, IM_COL32(120, 150, 210, 200), 3.0f * k, 0, 1.0f * k);
        char mark[48];
        SDL_snprintf(mark, sizeof(mark), "%s >", room ? (sChatTeam ? chat_tr("Partner") : chat_tr("Everybody")) : ">");
        if (!room) {
            SDL_strlcpy(mark, ">", sizeof(mark));
        }
        float mx = fa.x + pad * 0.5f, my = fa.y + fs * 0.15f;
        chat_text(dl, font, fs, ImVec2(mx, my), sChatTeam && room ? IM_COL32(150, 235, 130, 255) : orange, mark, NULL, 0.0f, 1.0f);
        float tx = mx + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, mark).x + fs * 0.35f, room_w = fb.x - pad * 0.5f - tx;
        // only the end of a long line is shown (the field is one line)
        const char *s = sChatBuf;
        while (*s && font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s).x > room_w - fs * 0.5f) {
            s++;
            while (((unsigned char)*s & 0xC0) == 0x80) {
                s++;
            }
        }
        chat_text(dl, font, fs, ImVec2(tx, my), white, s, NULL, 0.0f, 1.0f);
        if ((now / 500) % 2 == 0) { // the caret
            float cx = tx + font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s).x + 1.0f;
            dl->AddRectFilled(ImVec2(cx, my + fs * 0.1f), ImVec2(cx + 2.0f * k, my + fs * 0.95f), white);
        }
        if (room) { // characters left, small, on the right of the field when it gets near the cap
            int chars = 0;
            for (const unsigned char *p = (const unsigned char *)sChatBuf; *p; p++) {
                chars += (*p & 0xC0) != 0x80;
            }
            if (chars >= CHAT_ROOM_CHARS - 20) {
                char left[16];
                SDL_snprintf(left, sizeof(left), "%d", CHAT_ROOM_CHARS - chars);
                float lw = font->CalcTextSizeA(small, FLT_MAX, 0.0f, left).x;
                chat_text(dl, font, small, ImVec2(fb.x - pad * 0.4f - lw, fa.y - small * 1.05f), IM_COL32(200, 210, 230, 255), left, NULL, 0.0f, 1.0f);
            }
        }
        y += inputH;
    }
    if (typing) {
        ImU32 pale = IM_COL32(200, 212, 235, 255);
        chat_text(dl, font, small, ImVec2(a.x + pad, y + small * 0.15f), pale, k1, NULL, textW, 1.0f);
        if (k2[0]) {
            chat_text(dl, font, small, ImVec2(a.x + pad, y + small * 0.15f + k1H), pale, k2, NULL, textW, 1.0f);
        }
    }
}

// Builds this frame's picture of the overlay (the settings or the online window, the line over the picture).
// false: there is nothing to draw. The same for both back ends; each then draws ImGui's data its own way.
// (part 175) The TAS panel (Ctrl+Shift+F1 since part 178, Ui_TasEvent): the option, its keys, the slots and the TAS speed. Its own small
// window at the top right, mouse only (no keyboard / controller navigation: those stay the game's while it is up).
static void tas_panel(void) {
    ImGuiIO &io = ImGui::GetIO();
    const ImVec4 gold(1.0f, 0.85f, 0.3f, 1.0f);
    bool open = true;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - U(12.0f), U(12.0f)), ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    if (sTasFocus) {
        sTasFocus = false;
        ImGui::SetNextWindowFocus(); // (on top of the settings window when that is up)
    }
    if (ImGui::Begin("Lab##lab", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav |
                                                   ImGuiWindowFlags_NoSavedSettings)) {
        { // (part 183) its size follows its tab: kept inside the picture on the right
            ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
            if (pos.x + size.x > io.DisplaySize.x && size.x < io.DisplaySize.x) {
                ImGui::SetWindowPos(ImVec2(io.DisplaySize.x - size.x - U(12.0f) > 0.0f ? io.DisplaySize.x - size.x - U(12.0f) : 0.0f, pos.y));
            }
        }
        bool on = PortTas_Option() != 0;
        // (part 195) a Lab movie playing (or ended, Back still possible): nothing here may throw its feeding out of order
        char playName[160];
        int playAt = 0, playLen = 0, playRerec = 0, playOos = -1;
        int playing = PortTas_PlayInfo(&playAt, &playLen, &playRerec, &playOos, playName, (int)sizeof(playName));
        ImGui::BeginDisabled(playing == 1);
        if (ImGui::Checkbox("Lab tools", &on)) {
            PortTas_OptionSet(on);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (on) {
            ImGui::TextColored(gold, "on");
        } else {
            ImGui::TextDisabled("off: F5 / F6 / F7 do nothing");
        }

        // (part 183) two tabs, so that the panel fits a small window: the tools as before, and "Open movie"
        static bool moviesWas;
        bool movies = false, tabs = ImGui::BeginTabBar("lab_tabs");
        if (tabs && ImGui::BeginTabItem("Tools")) {
            // (part 190) Start / End recording (gs/tas.c PortTas_Rec*): the controllers from a state of this moment on;
            // loading a state saved during the recording rewinds it there. Only with Lab tools on (offline: the panel is).
            ImGui::SeparatorText("Recording");
            {
                int blanks = 0, rerec = 0;
                if (PortTas_RecInfo(&blanks, &rerec)) {
                    int sec = blanks / 60;
                    ImGui::TextColored(gold, "Recording  %d:%02d", sec / 60, sec % 60);
                    ImGui::SameLine();
                    ImGui::TextDisabled("%d re-record%s", rerec, rerec == 1 ? "" : "s");
                    ImGui::BeginDisabled(!on);
                    if (ImGui::Button("End recording")) {
                        PortTas_RecRequest(2);
                    }
                    ImGui::EndDisabled();
                    ImGui::TextDisabled(on ? "Loading a state saved since the start rewinds the recording there."
                                           : "Turn Lab tools on to end it.");
                } else {
                    ImGui::BeginDisabled(!on || playing == 1);
                    if (ImGui::Button("Start recording")) {
                        PortTas_RecRequest(1);
                    }
                    ImGui::EndDisabled();
                    ImGui::TextDisabled(playing == 1 ? "Not while a Lab movie plays." : "Records the controllers from here on; kept in saves/lab_movies.");
                }
            }
            // (part 200, S4) the 10 slots with their data (fighters, fight clock, date); a click chooses one, Save / Load act on
            // it (as the keys do: refused while a Lab movie plays). Slots 11 and 12 (a recording's start, the state before a
            // movie) are the Lab's own and never listed. Tabs of their own (Slots, Speed): the panel fits a 640-high window.
            ImGui::EndTabItem();
        }
        if (tabs && ImGui::BeginTabItem("Slots")) {
            ImGui::TextDisabled("Saved and loaded anywhere (menus too); kept in saves/lab_states. Click a slot to choose it."); // (part 188)
            int cur = PortTas_CurrentSlot();
            ImGui::BeginDisabled(!on);
            if (ImGui::BeginTable("lab_slots", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
                ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, U(44.0f));
                ImGui::TableSetupColumn("Fight time", ImGuiTableColumnFlags_WidthFixed, U(96.0f));
                ImGui::TableSetupColumn("Saved", ImGuiTableColumnFlags_WidthFixed, U(116.0f));
                ImGui::TableSetupColumn("Fighters", ImGuiTableColumnFlags_WidthFixed, U(300.0f));
                ImGui::TableHeadersRow();
                for (int k = 0; k < 10; k++) {
                    int clock = 0;
                    long long saved = 0;
                    char who[200], label[16], when[40] = "";
                    int info = PortTas_SlotDetail(k, &clock, &saved, who, (int)sizeof(who));
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    snprintf(label, sizeof(label), "%s%d##slot%d", k == cur ? "> " : "  ", k + 1, k);
                    if (k == cur) {
                        ImGui::PushStyleColor(ImGuiCol_Text, gold);
                    }
                    if (ImGui::Selectable(label, k == cur, ImGuiSelectableFlags_SpanAllColumns)) {
                        PortTas_SlotSelect(k);
                    }
                    if (k == cur) {
                        ImGui::PopStyleColor();
                    }
                    ImGui::TableNextColumn();
                    if (info == 1) {
                        ImGui::Text("%d:%02d", clock / 60, clock % 60);
                    } else if (info == 3) { // (part 188: a state taken outside a Tag Team fight)
                        ImGui::TextUnformatted("menus");
                    } else if (info == 2) { // (part 183: a file this version cannot load)
                        ImGui::TextDisabled("other version");
                    } else {
                        ImGui::TextDisabled("empty");
                    }
                    ImGui::TableNextColumn();
                    if (saved > 0) {
                        time_t t = (time_t)saved;
                        struct tm *tm = localtime(&t);
                        if (tm != NULL) {
                            strftime(when, sizeof(when), "%Y-%m-%d %H:%M", tm);
                        }
                    }
                    ImGui::TextUnformatted(when);
                    ImGui::TableNextColumn();
                    if (who[0] != '\0') {
                        ImGui::TextWrapped("%s", who);
                    } else if (info == 3) {
                        ImGui::TextDisabled("(outside a Tag Team fight)");
                    } else if (info == 1) {
                        ImGui::TextDisabled("(not known)");
                    }
                }
                ImGui::EndTable();
            }
            {
                char save[48], load[48], ks[32], kl[32];
                PortTas_KeyName(PortTas_KeyGet(0), ks, (int)sizeof(ks));
                PortTas_KeyName(PortTas_KeyGet(1), kl, (int)sizeof(kl));
                snprintf(save, sizeof(save), "Save to slot %d", cur + 1);
                snprintf(load, sizeof(load), "Load slot %d", cur + 1);
                ImGui::BeginDisabled(playing == 1);
                if (ImGui::Button(save)) {
                    PortTas_SlotAct(1);
                }
                ImGui::SameLine();
                if (ImGui::Button(load)) {
                    PortTas_SlotAct(2);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (playing == 1) {
                    ImGui::TextDisabled("Not while a Lab movie plays.");
                } else {
                    ImGui::TextDisabled("(keys %s / %s; Keys tab)", ks, kl);
                }
            }
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        if (tabs && ImGui::BeginTabItem("Speed")) {
            {
                int speed = PortTas_Speed();
                ImGui::SetNextItemWidth(U(200.0f));
                if (ImGui::SliderInt("Speed", &speed, 10, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
                    PortTas_SpeedSet(speed, 0);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    PortTas_SpeedSet(speed, 1); // (written to the settings file when the slider is let go)
                }
                static const int kPresets[] = {100, 50, 25, 10};
                for (int i = 0; i < 4; i++) {
                    char label[16];
                    snprintf(label, sizeof(label), "%d%%", kPresets[i]);
                    if (i > 0) {
                        ImGui::SameLine();
                    }
                    if (ImGui::SmallButton(label)) {
                        PortTas_SpeedSet(kPresets[i], 1);
                    }
                }
                if (on) {
                    ImGui::TextDisabled("Pace now: %d%% (Game speed %d%% x %d%%)", Port_GameSpeed() * PortTas_SpeedPercent() / 100, Port_GameSpeed(),
                                        PortTas_SpeedPercent());
                } else {
                    ImGui::TextDisabled("Used while Lab tools are on.");
                }
                char kd[32], ku[32], kh[32];
                PortTas_KeyName(PortTas_KeyGet(4), kd, (int)sizeof(kd));
                PortTas_KeyName(PortTas_KeyGet(5), ku, (int)sizeof(ku));
                PortTas_KeyName(PortTas_KeyGet(6), kh, (int)sizeof(kh));
                ImGui::TextDisabled("Keys: %s 10 down, %s 10 up, %s back to 100%% (Keys tab)", kd, ku, kh); // (part 200)
            }
            ImGui::EndTabItem();
        }
        // (part 200, S4) the Lab's keys: click one, press the new key (with Shift / Ctrl / Alt if wanted); Esc cancels.
        // gs/tas.c refuses a key another Lab action, a controller (F1 > Controls) or the port has; kept as lab_key_* in the
        // settings file. While a key is taken no key reaches the game (gPortLabTyping).
        bool keysShown = false;
        if (tabs && ImGui::BeginTabItem("Keys")) {
            keysShown = true;
            ImGui::TextDisabled("Click a key, then press the new one (Shift / Ctrl / Alt held count). Esc cancels.");
            if (ImGui::BeginTable("lab_keys", 3, ImGuiTableFlags_SizingFixedFit)) {
                ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, U(210.0f));
                ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthFixed, U(150.0f));
                ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, U(230.0f));
                for (int a = 0; a < PortTas_KeyCount(); a++) {
                    char name[48], btn[80], clash[160];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(PortTas_KeyLabel(a));
                    ImGui::TableNextColumn();
                    if (sTasCapture == a) {
                        snprintf(btn, sizeof(btn), "Press a key...##key%d", a);
                        ImGui::PushStyleColor(ImGuiCol_Text, gold);
                        bool click = ImGui::Button(btn, ImVec2(U(140.0f), 0.0f));
                        ImGui::PopStyleColor();
                        if (click) { // (clicked again: cancelled)
                            snprintf(sTasKeyMsg, sizeof(sTasKeyMsg), "Cancelled: \"%s\" keeps its key", PortTas_KeyLabel(a));
                            sTasKeyBad = false;
                            tas_capture_end();
                        }
                    } else {
                        PortTas_KeyName(PortTas_KeyGet(a), name, (int)sizeof(name));
                        snprintf(btn, sizeof(btn), "%s##key%d", name, a);
                        if (ImGui::Button(btn, ImVec2(U(140.0f), 0.0f))) {
                            sTasCapture = a;
                            gPortLabTyping = 1;
                            snprintf(sTasKeyMsg, sizeof(sTasKeyMsg), "Press the new key for \"%s\" (Esc cancels)", PortTas_KeyLabel(a));
                            sTasKeyBad = false;
                        }
                    }
                    ImGui::TableNextColumn();
                    if (PortTas_KeyClash(a, clash, (int)sizeof(clash))) {
                        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.25f, 1.0f), "%s", clash);
                    }
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted("This panel (fixed)");
                ImGui::TableNextColumn();
                ImGui::TextColored(gold, "Ctrl+Shift+F1");
                ImGui::TableNextColumn();
                ImGui::TextDisabled("Esc closes it too");
                ImGui::EndTable();
            }
            if (ImGui::Button("Restore defaults")) {
                if (sTasCapture >= 0) {
                    tas_capture_end();
                }
                PortTas_KeysDefault();
                snprintf(sTasKeyMsg, sizeof(sTasKeyMsg), "Keys back to their defaults");
                sTasKeyBad = false;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("F5 save, F7 load, F6 / Shift+F6 slot, Keypad - / + / * speed");
            if (sTasKeyMsg[0] != '\0') {
                if (sTasKeyBad) {
                    ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.25f, 1.0f), "Refused: %s", sTasKeyMsg);
                } else {
                    ImGui::TextColored(gold, "%s", sTasKeyMsg);
                }
            }
            ImGui::TextDisabled(on ? "The keys work with Lab tools on, offline. While a Lab movie plays only the slot and speed keys do."
                                   : "Lab tools are off: the keys do nothing.");
            ImGui::EndTabItem();
        }
        if (!keysShown && sTasCapture >= 0) { // (another tab chosen while a key was being taken)
            tas_capture_end();
        }
        // (part 202) Macros: a combined button. Each macro: a trigger (a key, or a button / trigger of controller 1's
        // controller: click, press it), two or more of the game's buttons (boxes), on / off, and "Also keeps its function"
        // (a controller trigger is swallowed while it acts unless that is on). While its trigger is held the game reads the
        // buttons pressed together on controller 1 (gs/tas.c macro_apply). Kept as lab_macro_* in the settings file.
        bool macrosShown = false;
        if (tabs && ImGui::BeginTabItem("Macros")) {
            const ImVec4 red(1.0f, 0.3f, 0.25f, 1.0f);
            char why[120];
            int block = PortTas_MacroBlock(why, (int)sizeof(why));
            macrosShown = true;
            ImGui::TextDisabled("While the trigger is held, controller 1 presses all the macro's buttons together.");
            if (block == 0) {
                ImGui::TextColored(gold, "Macros work now (Lab tools on, offline).");
            } else if (block == 5) {
                ImGui::TextColored(gold, "Waiting for a key or a button...");
            } else {
                ImGui::TextColored(red, "%s: macros do nothing.", why);
            }
            if (sMacroEdit < 0 || sMacroEdit >= PortTas_MacroCount()) {
                sMacroEdit = 0;
            }
            if (ImGui::BeginTable("lab_macros", 5, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
                ImGui::TableSetupColumn("Macro", ImGuiTableColumnFlags_WidthFixed, U(70.0f));
                ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, U(30.0f));
                ImGui::TableSetupColumn("Trigger (click, press)", ImGuiTableColumnFlags_WidthFixed, U(196.0f));
                ImGui::TableSetupColumn("Buttons", ImGuiTableColumnFlags_WidthFixed, U(190.0f));
                ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, U(70.0f));
                ImGui::TableHeadersRow();
                for (int i = 0; i < PortTas_MacroCount(); i++) {
                    int mon = 0, trig = 0, btns = 0, keep = 0;
                    int ready = PortTas_MacroGet(i, &mon, &trig, &btns, &keep);
                    char label[48], tn[64], bn[160];
                    ImGui::PushID(i);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    snprintf(label, sizeof(label), "%sMacro %d", i == sMacroEdit ? "> " : "  ", i + 1);
                    if (i == sMacroEdit) {
                        ImGui::PushStyleColor(ImGuiCol_Text, gold);
                    }
                    ImGui::AlignTextToFramePadding();
                    if (ImGui::Selectable(label, i == sMacroEdit, ImGuiSelectableFlags_AllowOverlap)) {
                        sMacroEdit = i;
                    }
                    if (i == sMacroEdit) {
                        ImGui::PopStyleColor();
                    }
                    ImGui::TableNextColumn();
                    bool b = mon != 0;
                    if (ImGui::Checkbox("##on", &b)) {
                        PortTas_MacroSet(i, 0, b ? 1 : 0);
                        sMacroEdit = i;
                    }
                    ImGui::TableNextColumn();
                    if (sMacroCapture == i) {
                        ImGui::PushStyleColor(ImGuiCol_Text, gold);
                        bool click = ImGui::Button("Press a key or button...", ImVec2(U(188.0f), 0.0f));
                        ImGui::PopStyleColor();
                        if (click) { // (clicked again: cancelled)
                            snprintf(sMacroMsg, sizeof(sMacroMsg), "Cancelled: macro %d keeps its trigger", i + 1);
                            sMacroBad = false;
                            macro_capture_end();
                        }
                    } else {
                        PortTas_MacroTrigName(trig, tn, (int)sizeof(tn));
                        snprintf(label, sizeof(label), "%s##trig", tn);
                        if (ImGui::Button(label, ImVec2(U(188.0f), 0.0f))) {
                            macro_capture_begin(i);
                            sMacroEdit = i;
                        }
                    }
                    ImGui::TableNextColumn();
                    PortTas_MacroButtonsName(btns, bn, (int)sizeof(bn));
                    ImGui::AlignTextToFramePadding();
                    if (btns == 0) {
                        ImGui::TextDisabled("none (edit below)");
                    } else {
                        ImGui::TextWrapped("%s", bn);
                    }
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    if (PortTas_MacroInUse(i)) {
                        ImGui::TextColored(gold, "IN USE");
                    } else if (!mon) {
                        ImGui::TextDisabled("off");
                    } else if (!ready) {
                        ImGui::TextColored(red, "incomplete");
                    } else {
                        ImGui::TextDisabled("ready");
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            { // the buttons of the macro chosen in the list (a click on "Macro N")
                int mon = 0, trig = 0, btns = 0, keep = 0, i = sMacroEdit;
                PortTas_MacroGet(i, &mon, &trig, &btns, &keep);
                char head[64];
                snprintf(head, sizeof(head), "Macro %d: buttons (two or more)", i + 1);
                ImGui::SeparatorText(head);
                static const char *const kRows[4] = {"D-pad", "Face", "Left", "Right / other"};
                if (ImGui::BeginTable("lab_macro_btns", 5, ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("r", ImGuiTableColumnFlags_WidthFixed, U(96.0f));
                    for (int c = 0; c < 4; c++) {
                        ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthFixed, U(92.0f));
                    }
                    for (int r = 0; r < 4; r++) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextDisabled("%s", kRows[r]);
                        for (int c = 0; c < 4; c++) {
                            int k = r * 4 + c, bit = PortTas_MacroButtonBit(k);
                            bool v = (btns & bit) != 0;
                            char cl[32];
                            ImGui::TableNextColumn();
                            snprintf(cl, sizeof(cl), "%s##mb%d_%d", PortTas_MacroButtonLabel(k), i, k);
                            if (ImGui::Checkbox(cl, &v)) {
                                PortTas_MacroSet(i, 2, v ? (btns | bit) : (btns & ~bit));
                                btns = v ? (btns | bit) : (btns & ~bit);
                            }
                        }
                    }
                    ImGui::EndTable();
                }
                bool k = keep != 0, pad = trig >= PortTas_MacroPadValue(0);
                ImGui::BeginDisabled(!pad);
                if (ImGui::Checkbox("Also keeps its function", &k)) {
                    PortTas_MacroSet(i, 3, k ? 1 : 0);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextDisabled(pad ? (k ? "(the trigger's own button reaches the game too)" : "(the trigger's own button does not reach the game)")
                                        : "(a key trigger only adds the buttons)");
            }
            if (ImGui::Button("Restore defaults##macros")) {
                if (sMacroCapture >= 0) {
                    macro_capture_end();
                }
                PortTas_MacrosClear();
                snprintf(sMacroMsg, sizeof(sMacroMsg), "No macros (cleared)");
                sMacroBad = false;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("clears the four macros");
            if (sMacroMsg[0] != '\0') {
                if (sMacroBad) {
                    ImGui::TextColored(red, "Refused: %s", sMacroMsg);
                } else {
                    ImGui::TextColored(gold, "%s", sMacroMsg);
                }
            }
            ImGui::TextDisabled("Only with Lab tools on, offline; never online, while a Lab movie or a replay plays.");
            ImGui::EndTabItem();
        }
        if (!macrosShown && sMacroCapture >= 0) { // (another tab chosen while a trigger was being taken)
            macro_capture_end();
        }
        // (part 183) Open movie: the files of saves/lab_movies (gs/tas.c PortTas_Movie*); the one chosen plays in the replay
        // viewer from Data Center > Replay (src/menu/menu_za_d.c), at once when that list is up.
        if (tabs && ImGui::BeginTabItem("Open movie")) {
            static int sel = -1;
            char name[160], line[200], want[160];
            movies = true;
            if (!moviesWas) {
                sTasScan = true; // (the folder read again each time the tab is shown)
            }
            if (sTasScan) {
                sTasScan = false;
                PortTas_MovieScan();
                sel = -1;
            }
            int count = PortTas_MovieCount();
            if (count == 0) {
                ImGui::TextDisabled("No movie yet: Start / End recording (Tools) keeps one in saves/lab_movies,");
                ImGui::TextDisabled("and so does each Tag Team fight played with Lab tools on.");
            } else {
                if (ImGui::BeginChild("lab_movies", ImVec2(U(440.0f), U(170.0f)), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoNav)) {
                    for (int i = 0; i < count; i++) {
                        int st = PortTas_MovieInfo(i, name, (int)sizeof(name), line, (int)sizeof(line));
                        ImGui::PushID(i);
                        if (st != 1) {
                            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        }
                        if (ImGui::Selectable(name, sel == i)) {
                            sel = i;
                        }
                        ImGui::TextDisabled("    %s", line);
                        if (st != 1) {
                            ImGui::PopStyleColor();
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
            }
            if (sel >= count) {
                sel = -1;
            }
            // (part 195) a Lab recording (.bt3m) is played by the game itself from its start state, from any screen
            bool lab = sel >= 0 && PortTas_MovieIsLab(sel) != 0;
            if (playing == 1) {
                int a = playAt / 60, t = playLen / 60;
                ImGui::TextColored(gold, "Playing: %s", playName);
                ImGui::TextDisabled("    %d:%02d / %d:%02d   %d re-record%s", a / 60, a % 60, t / 60, t % 60, playRerec, playRerec == 1 ? "" : "s");
                if (playOos >= 0) {
                    ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.25f, 1.0f), "Out of sync from %d:%02d", playOos / 3600, playOos / 60 % 60);
                }
                if (ImGui::Button("Stop")) {
                    PortTas_PlayStop();
                }
                ImGui::SameLine();
                ImGui::TextDisabled("back to where you were before the movie");
                ImGui::TextDisabled("The controllers and F5 / F7 do nothing while it plays; SELECT hides its line.");
            } else {
            ImGui::BeginDisabled(sel < 0 || (lab && !on));
            if (ImGui::Button("Play")) {
                PortTas_MovieChoose(sel);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Refresh")) {
                sTasScan = true;
            }
            { // (part 200) Delete (asks first) / Rename the chosen file of saves/lab_movies; not while a Lab movie plays or is recorded
                static char renameBuf[104], renameExt[8], renameWhy[200];
                static bool renameFocus;
                bool busy = PortTas_MovieOpBusy() != 0;
                ImGui::SameLine();
                ImGui::BeginDisabled(sel < 0 || busy);
                if (ImGui::Button("Delete")) {
                    ImGui::OpenPopup("Delete movie##lab");
                }
                ImGui::SameLine();
                if (ImGui::Button("Rename")) {
                    char nm[160], ln[200];
                    PortTas_MovieInfo(sel, nm, (int)sizeof(nm), ln, (int)sizeof(ln));
                    size_t len = strlen(nm);
                    snprintf(renameExt, sizeof(renameExt), "%s", len > 5 ? nm + len - 5 : "");
                    if (len > 5) {
                        nm[len - 5] = '\0';
                    }
                    snprintf(renameBuf, sizeof(renameBuf), "%s", nm);
                    renameWhy[0] = '\0';
                    renameFocus = true;
                    sTasRenaming = true;
                    sTasRenameEsc = false;
                    gPortLabTyping = 1;
                    ImGui::GetIO().ClearInputKeys();
                    ImGui::OpenPopup("Rename movie##lab");
                }
                ImGui::EndDisabled();
                if (busy) {
                    ImGui::SameLine();
                    ImGui::TextDisabled(PortTas_RecInfo(nullptr, nullptr) ? "(not while recording)" : "(not while a Lab movie plays)");
                }
                if (ImGui::BeginPopupModal("Delete movie##lab", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav)) {
                    char nm[160], ln[200];
                    bool ok = sel >= 0 && PortTas_MovieInfo(sel, nm, (int)sizeof(nm), ln, (int)sizeof(ln)) != 0;
                    ImGui::Text("Delete %s?", ok ? nm : "?");
                    ImGui::TextDisabled("The file is removed from saves/lab_movies for good.");
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.15f, 0.12f, 1.0f));
                    if (ImGui::Button("Delete##yes") && ok) {
                        char why[200];
                        PortTas_MovieDelete(sel, why, (int)sizeof(why));
                        sTasScan = true;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::PopStyleColor();
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel##no") || !ok) {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
                if (ImGui::BeginPopupModal("Rename movie##lab", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav)) {
                    bool done = false, go = false;
                    ImGui::TextUnformatted("New name (in saves/lab_movies):");
                    if (renameFocus) {
                        renameFocus = false;
                        ImGui::SetKeyboardFocusHere();
                    }
                    ImGui::SetNextItemWidth(U(300.0f));
                    go = ImGui::InputText("##rename", renameBuf, sizeof(renameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                    ImGui::SameLine();
                    ImGui::TextUnformatted(renameExt);
                    if (renameWhy[0] != '\0') {
                        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.25f, 1.0f), "%s", renameWhy);
                    }
                    go = ImGui::Button("Rename##yes") || go;
                    ImGui::SameLine();
                    done = ImGui::Button("Cancel##no") || sTasRenameEsc || !sTasRenaming || sel < 0;
                    if (go && !done && PortTas_MovieRename(sel, renameBuf, renameWhy, (int)sizeof(renameWhy))) {
                        sTasScan = true;
                        done = true;
                    }
                    if (done) {
                        sTasRenameEsc = false;
                        if (sTasRenaming) {
                            tas_rename_end();
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                } else if (sTasRenaming) { // (the window went away some other way)
                    tas_rename_end();
                }
            }
            if (playing == 2) {
                ImGui::TextColored(gold, "Movie ended: %s", playName);
                if (ImGui::Button("Back")) {
                    PortTas_PlayStop();
                }
                ImGui::SameLine();
                ImGui::TextDisabled("to where you were before it (or go on playing from here)");
            }
            }
            if (playing == 1) {
                // (no old movie chosen while a Lab movie plays)
            } else if (lab) {
                ImGui::TextDisabled(on ? "Play: the game plays it now, from its start state (any screen)."
                                       : "Turn Lab tools on to play a Lab recording.");
            } else if (PortTas_MoviePending(want, (int)sizeof(want))) {
                ImGui::TextColored(gold, "Chosen: %s", want);
                ImGui::SameLine();
                if (ImGui::SmallButton("Cancel")) {
                    PortTas_MovieCancel();
                }
                ImGui::TextDisabled("It plays when Data Center > Replay is open.");
            } else if (Bt3TtRec_DcPlayList()) {
                ImGui::TextDisabled("Play: it plays now, in the replay viewer.");
            } else {
                ImGui::TextDisabled("Play: it plays from Data Center > Replay, in the replay viewer.");
            }
            ImGui::EndTabItem();
        }
        if (tabs) {
            ImGui::EndTabBar();
        }
        moviesWas = movies;
        // (a "Macros" section goes here later)
    }
    ImGui::End();
    if (!open) {
        sTasOpen = false;
    }
}

static bool frame_build(void) {
    PortInput_TboClipboard();
    { // (part chat13, testing) BT3_TEST_CHAT_OPEN="<s>:<text>": <s> seconds after this copy is first in a room, the chat box
      // opens with <text> typed (not sent), for pictures of it; BT3_TEST_CHAT_PICK=1 picks the newest line of another player
        static int state = 0; // 0 not read, 1 waiting, 2 done
        static Uint64 since;
        static const char *spec;
        if (state == 0) {
            spec = SDL_getenv("BT3_TEST_CHAT_OPEN"); // (SDL: UTF-8 on Windows too)
            state = spec != NULL && strchr(spec, ':') != NULL ? 1 : 2;
        }
        if (state == 1 && chat_where(NULL) != 0) {
            if (since == 0) {
                since = SDL_GetTicks();
            } else if (SDL_GetTicks() - since >= (Uint64)atoi(spec) * 1000u && !sChat && chat_can_open()) {
                chat_open();
                sChatKeyHeld = false;
                sChatBuf[0] = '\0';
                chat_append(strchr(spec, ':') + 1);
                if (getenv("BT3_TEST_CHAT_PICK") != NULL) {
                    for (int p = 0, np = atoi(getenv("BT3_TEST_CHAT_PICK")); p < (np > 1 ? np : 1); p++) chat_pick(-1); // (chat13b: N lines up)
                }
                state = 3;
                since = SDL_GetTicks();
            }
        }
        if (state == 3 && getenv("BT3_TEST_CHAT_OPEN_FOR") != NULL && SDL_GetTicks() - since >= (Uint64)atoi(getenv("BT3_TEST_CHAT_OPEN_FOR")) * 1000u) {
            if (sChat) { // (BT3_TEST_CHAT_OPEN_FOR=<s>: put away after that long, the line not sent)
                chat_close();
            }
            state = 2;
        }
    }
    { // a keypad of Tenkaichi Budokai Online takes text: the system's text input is on for it (letters as typed)
        static SDL_Window *on = NULL;
        SDL_Window *want = (gPortTboTyping && !sOpen && !sQuit && !sChat) || (sTasRenaming && sTasOpen) ||
                                   (sChat && !sOpen && !sQuit) // (part chat13: the chat's line is the overlay's own, no ImGui field)
                               ? SDL_GetKeyboardFocus()
                               : NULL; // (part 200: a movie's new name)
        if (want != on) {
            if (on != NULL) { SDL_StopTextInput(on); }
            if (want != NULL) { SDL_StartTextInput(want); }
            on = want;
        }
    }
    if (sQuit && !PortQuit_Active() && !PortQuit_Failed()) {
        sQuit = false;
        input_owner();
        PortA11y_Say(PortA11y_Label("Back to the game"), 1);
    }
    if (sReady && gPortNetWindowClose) { // back from an online session: the window it was started from closes
        gPortNetWindowClose = 0;
        gPortNetMenuRequest = 0;
        set_open(false);
    } else if (sReady && gPortNetMenuRequest) { // Dragon Net Battle was chosen in the game's main menu
        gPortNetMenuRequest = 0;
        net_open();
    }
    { // BT3_SPEC_PAUSE_AT=<seconds>: testing, a spectator's own pause menu (the game's) opens that long into its match
        static Uint64 since;
        static bool done;
        if (!done && getenv("BT3_SPEC_PAUSE_AT") != NULL && sReady && Port_NetSpectating() && !sOpen) {
            if (since == 0) {
                since = SDL_GetTicks();
            } else if (SDL_GetTicks() - since > (Uint64)atoi(getenv("BT3_SPEC_PAUSE_AT")) * 1000) {
                done = true;
                gPortSpecMenuAsk = 1;
            }
        }
    }
    update_tick();
    char updLine[256];
    update_line(updLine, sizeof(updLine)); // (the update's line over the main menu and the online screens)
    bool notice = sNotice[0] != '\0' && SDL_GetTicks() < sNoticeUntil;
    if (sNoticeNew) { // (set from the game's side: the time starts when it is first drawn)
        sNoticeNew = 0;
        sNoticeUntil = SDL_GetTicks() + 6000;
        notice = sNotice[0] != '\0';
    }
    // the name of a stage added from outside the disc, over the stage select (a strip of pre-rendered names)
    bool nameOn = gUiNameReady != 0 && gUiNameIdx >= 0 && gUiNameIdx < PortStages_Count();
    bool songOn = gUiSongReady != 0 && gUiSongIdx >= 0 && gUiSongIdx < PortSongs_Count(); // (the same for an added song)
    bool overlay = nameOn || songOn;
    bool meter = sReady && meter_on();
    bool stats = sReady && stats_on(); // (part cfg) the player's FPS / ping box
    // (part 238) the players' names of an online fight are drawn in the fight's own HUD now, in the game's style (Battle
    // font, the HUD's colours: port/src/bt3_hudinfo.c), no longer here
    bool bars = sReady && bars_on();
    // (part randsel) the online session's exit fade (gs/net.c: out while this copy's leave waits, in after the session ended)
    bool fade = false;
    {
        float dt = ImGui::GetIO().DeltaTime > 0.0f && ImGui::GetIO().DeltaTime < 0.25f ? ImGui::GetIO().DeltaTime : 1.0f / 60.0f;
        if (gPortExitFadeDir != 0) {
            gPortExitFade += (float)gPortExitFadeDir * dt / 0.35f;
            if (gPortExitFade >= 1.0f) {
                gPortExitFade = 1.0f;
            } else if (gPortExitFade <= 0.0f) {
                gPortExitFade = 0.0f;
                gPortExitFadeDir = 0;
            }
        }
        fade = sReady && gPortExitFade > 0.0f;
    }
    // (part chat13) a session of 4's room (its spectators read it too), or a 2-copy match (a spectator has no one to talk to)
    int chatWhere = chat_where(NULL);
    bool online = sReady && chatWhere != 0 && (PortChat_Enabled() || (sChat && chatWhere != 3));
    if (sChat && !online) { // (the match ended while a line was typed)
        chat_close();
    }
    bool chat = online && (sChat || chat_recent());
    if (sBanner[0] != '\0' && sBannerUntil != 0 && SDL_GetTicks() >= sBannerUntil) {
        sBanner[0] = '\0';
    }
    bool banner = sReady && sBanner[0] != '\0';
    Uint64 now = SDL_GetTicks();
    bool saving = save_icon_on(now) && sReady && gUiPresentW > 0 && gUiPresentH > 0;
    bool watched = sReady && Port_NetWatchers() > 0 && !sOpen;  // a player's: who watches the match
    bool mods = sReady && Mods_HudActive();                      // the script mods drew over the picture (gs/mods.c)
    bool ttrec = sReady && (Bt3TtRec_DcOn() || Bt3TtRec_ViewerOn()); // (part 154: the replay list's / the viewer's lines)
    char tasLine[8];
    bool tas = sReady && PortTas_Text(tasLine, (int)sizeof(tasLine)); // (part 174: the TAS tools' line, gs/tas.c)
    // (part 213) the trainer's testing lines (BT3_TRAINER / a scenario) are a reason to draw a frame too: alone they were
    // never shown (part 206's line only appeared together with another overlay)
    bool trainer = sReady && PortTrainer_Shown();
    {
        char playLine[8];
        int playOos = -1;
        tas = tas || (sReady && PortTas_PlayLine(playLine, (int)sizeof(playLine), &playOos)); // (part 195: a Lab movie's line)
    }
    PortTas_NetEver(); // (part 175: noted once an online session or match is on, for good)
    if (sTasOpen && !tas_offline()) { // (part 175: online the TAS panel is gone)
        sTasOpen = false;
    }
    if ((!sTasOpen || sQuit) && sTasCapture >= 0) { // (part 200: no key taken, no name typed once the panel is gone)
        tas_capture_end();
    }
    if ((!sTasOpen || sQuit) && sTasRenaming) {
        tas_rename_end();
    }
    if ((!sTasOpen || sQuit) && sMacroCapture >= 0) { // (part 202: no trigger taken once the panel is gone)
        macro_capture_end();
    }
    tas = tas || (sTasOpen && !sQuit);
    meter_count();
    sBuilt = false;
    bool upd = updLine[0] != '\0';
    bool updBox = sReady && box_up(); // (part upd102) the update's notice
    UiA11y_Frame(sReady && sOpen && !sQuit, !sQuit); // (the screen reader in the windows: ui_a11y.cpp)
    if (!sReady || (!sOpen && !sQuit && !notice && !overlay && !meter && !stats && !bars && !chat && !banner && !saving && !watched && !upd && !updBox && !mods && !ttrec && !tas && !trainer && !fade)) {
        return false;
    }
    if (sPadHold && sCapKind != 2) { // a binding was taken: the controller works the window again once nothing is held
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        bool held = false;
        for (int i = 0; i < count; i++) {
            SDL_Gamepad *g = SDL_GetGamepadFromID(ids[i]);
            for (int b = 0; g != NULL && b < SDL_GAMEPAD_BUTTON_COUNT; b++) {
                held = held || SDL_GetGamepadButton(g, (SDL_GamepadButton)b);
            }
        }
        SDL_free(ids);
        sPadHold = held;
    }
    // (the button that becomes the binding would also press the row it is bound in; while a chat line is typed the
    // controller is the game's)
    if (sPadHold || (sChat && !sOpen)) {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    } else {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    }
    sBuilt = true;
    if (sGL) {
        ImGui_ImplOpenGL3_NewFrame();
    } else {
        ImGui_ImplSDLGPU3_NewFrame();
    }
    ImGui_ImplSDL3_NewFrame();
    ui_scale_apply(); // (the window's size is known from here)
    fonts_apply(); // (a face chosen for the fight panels, between two frames)
    ImGui::NewFrame();
    // The mouse pointer is hidden over the game's picture and shown with a window of this file that takes the mouse:
    // the settings, the online windows, the question before the game closes, a chat line being typed (setting
    // hide_pointer, on unless 0). The SDL back end hides it for this cursor at the next frame.
    if (!sOpen && !sQuit && !sChat && !sTasOpen && Port_Setting("hide_pointer", 1) != 0) { // (part 175: the TAS panel takes the mouse)
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    }
    if (bars) {
        bars_draw();
    }
    ModsUi_Draw(); // (the script mods' shapes over the picture: gs/mods_ui.cpp)
    if (sOpen) {
        if (sNet) {
            build_net();
        } else {
            build();
        }
    }
    UiA11y_End(); // (what the window's focus is on, said; the windows after this one are not read)
    if (sTasOpen && !sQuit) {
        tas_panel(); // (part 175)
    }
    if (sQuit && PortQuit_Failed()) {
        build_quit();
    }
    if (meter) {
        meter_draw();
    }
    if (stats) {
        stats_draw();
    }
    if (chat) {
        chat_draw();
    }
    if (fade) { // (part randsel) black over everything, presentation only (nothing of the game's state)
        ImVec2 ds = ImGui::GetIO().DisplaySize;
        ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ds, IM_COL32(0, 0, 0, (int)(gPortExitFade * 255.0f)));
    }
    if (banner) { // the start of an online match (Port_UiBanner): in the middle, large, outlined
        ImGuiIO &io = ImGui::GetIO();
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        ImFont *font = ImGui::GetFont();
        float size = ImGui::GetFontSize() * (io.DisplaySize.y >= 900.0f ? 2.0f : 1.6f);
        float wrap = io.DisplaySize.x * 0.8f;
        ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, wrap, sBanner);
        float x = (io.DisplaySize.x - extent.x) * 0.5f, y = (io.DisplaySize.y - extent.y) * 0.5f;
        if (sBannerUntil == 0) { // still waiting: the picture dimmed
            dl->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, IM_COL32(0, 0, 0, 150));
        }
        dl->AddRectFilled(ImVec2(x - size, y - size * 0.6f), ImVec2(x + extent.x + size, y + extent.y + size * 0.6f), IM_COL32(10, 14, 40, 210),
                          size * 0.4f);
        for (int ox = -1; ox <= 1; ox++) {
            for (int oy = -1; oy <= 1; oy++) {
                if (ox != 0 || oy != 0) {
                    dl->AddText(font, size, ImVec2(x + (float)ox * 2.0f, y + (float)oy * 2.0f), IM_COL32(0, 0, 0, 230), sBanner, NULL, wrap);
                }
            }
        }
        dl->AddText(font, size, ImVec2(x, y), IM_COL32(255, 236, 120, 255), sBanner, NULL, wrap);
        if (sBannerBar >= 0.0f) { // (part tv15) the replay's loading bar: the game's orange on a dark track, outlined
            float bw = io.DisplaySize.x * 0.5f, bh = size * 0.55f, bx = (io.DisplaySize.x - bw) * 0.5f, by = y + extent.y + size * 1.1f;
            dl->AddRectFilled(ImVec2(bx - 3.0f, by - 3.0f), ImVec2(bx + bw + 3.0f, by + bh + 3.0f), IM_COL32(0, 0, 0, 230), bh * 0.5f);
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), IM_COL32(20, 30, 70, 255), bh * 0.4f);
            if (sBannerBar > 0.0f) {
                dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * sBannerBar, by + bh), IM_COL32(255, 150, 30, 255), bh * 0.4f);
                dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * sBannerBar, by + bh * 0.45f), IM_COL32(255, 210, 90, 255), bh * 0.4f);
            }
            char pct[16];
            SDL_snprintf(pct, sizeof(pct), "%d%%", (int)(sBannerBar * 100.0f + 0.5f));
            ImVec2 pe = font->CalcTextSizeA(size * 0.6f, FLT_MAX, 0.0f, pct);
            dl->AddText(font, size * 0.6f, ImVec2(bx + (bw - pe.x) * 0.5f, by + (bh - pe.y) * 0.5f), IM_COL32(255, 255, 255, 255), pct);
        }
    }
    { // (part 97) the teammate fusion's countdown, "Fusion 0:42" in the Battle font (F1 > UI, the typeface the game's battle
      // announcements use there), at the bottom right of each view that shows the fused fighter (its own view and its
      // merged teammate's), scaled to the view: 1 view, halves and quadrants alike. Clear of the gauges (top), the game's
      // command rows (lower left) and the prompts (centre). Red in the last 10 seconds.
        for (int v = 0; v < 4; v++) {
            int left = Bt3TagTeam_OvFusion(v); // (part texto16: the snapshot)
            if (left < 0) {
                continue;
            }
            int gx0, gy0, gx1, gy1;
            if (!Bt3TagTeam_OvRect(v, &gx0, &gy0, &gx1, &gy1)) { // (part 99: a full-screen view takes the text along)
                continue;
            }
            float px = (float)gUiPresentX, py = (float)gUiPresentY, pw = (float)gUiPresentW, ph = (float)gUiPresentH;
            float x1 = px + (float)(gx1 - 0x7000) / 8192.0f * pw;
            float y0 = py + (float)(gy0 - 0x7200) / 7168.0f * ph, y1 = py + (float)(gy1 - 0x7200) / 7168.0f * ph;
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = sFontBattle != NULL ? sFontBattle : ImGui::GetFont();
            int sec = (left + 29) / 30;
            char text[32];
            snprintf(text, sizeof(text), "Fusion %d:%02d", sec / 60, sec % 60);
            float size = (y1 - y0) * 0.075f;
            size = size < 16.0f ? 16.0f : size;
            ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            float x = x1 - ext.x - size * 0.6f, y = y1 - ext.y - size * 0.45f;
            float o = size * 0.06f < 1.0f ? 1.0f : size * 0.06f;
            for (int ox = -1; ox <= 1; ox++) {
                for (int oy = -1; oy <= 1; oy++) {
                    if (ox != 0 || oy != 0) {
                        dl->AddText(font, size, ImVec2(x + (float)ox * o, y + (float)oy * o), IM_COL32(0, 0, 0, 235), text);
                    }
                }
            }
            dl->AddText(font, size, ImVec2(x, y), sec <= 10 ? IM_COL32(255, 90, 70, 255) : IM_COL32(255, 236, 120, 255), text);
        }
    }
    { // (part 151) the Tag Team replay viewer's line (port/src/bt3_ttrec.c Bt3TtRec_ViewerText): which fighter is followed,
      // the fight's time, paused / 2x, the buttons; and "OUT OF SYNC" in red under it once a tick did not match the recording
        char text[192];
        int oos = -1;
        if (Bt3TtRec_ViewerText(text, (int)sizeof(text), &oos) && gUiPresentW > 0 && gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.028f;
            size = size < 14.0f ? 14.0f : size;
            for (int line = 0; line < 2; line++) {
                char oosText[64];
                const char *t = text;
                ImU32 col = IM_COL32(255, 255, 255, 255);
                if (line == 1) {
                    if (oos < 0) {
                        break;
                    }
                    snprintf(oosText, sizeof(oosText), "OUT OF SYNC  (from tick %d)", oos);
                    t = oosText;
                    col = IM_COL32(255, 70, 60, 255);
                } else if (text[0] == '\0') {
                    continue; // (part 187: SELECT hid the line)
                }
                ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, t);
                float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
                float y = (float)gUiPresentY + (float)gUiPresentH * 0.93f - (line == 0 ? 0.0f : size * 1.3f);
                dl->AddRectFilled(ImVec2(x - size * 0.4f, y - size * 0.15f), ImVec2(x + ext.x + size * 0.4f, y + ext.y + size * 0.15f),
                                  IM_COL32(0, 0, 0, 150), size * 0.2f);
                dl->AddText(font, size, ImVec2(x, y), col, t);
            }
        }
    }
    { // (part 195) a Lab movie being played (gs/tas.c PortTas_PlayLine): the replay viewer's kind of line at the bottom (time
      // played / its length, re-records, "SELECT: hide"; SELECT hides it) and the red OUT OF SYNC line, shown when hidden too
        char text[192];
        int oos = -1;
        if (PortTas_PlayLine(text, (int)sizeof(text), &oos) && gUiPresentW > 0 && gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.028f;
            size = size < 14.0f ? 14.0f : size;
            for (int line = 0; line < 2; line++) {
                char oosText[64];
                const char *t = text;
                ImU32 col = IM_COL32(255, 255, 255, 255);
                if (line == 1) {
                    if (oos < 0) {
                        break;
                    }
                    snprintf(oosText, sizeof(oosText), "OUT OF SYNC  (from %d:%02d)", oos / 3600, oos / 60 % 60);
                    t = oosText;
                    col = IM_COL32(255, 70, 60, 255);
                } else if (text[0] == '\0') {
                    continue; // (SELECT hid the line)
                }
                ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, t);
                float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
                float y = (float)gUiPresentY + (float)gUiPresentH * 0.93f - (line == 0 ? 0.0f : size * 1.3f);
                dl->AddRectFilled(ImVec2(x - size * 0.4f, y - size * 0.15f), ImVec2(x + ext.x + size * 0.4f, y + ext.y + size * 0.15f),
                                  IM_COL32(0, 0, 0, 150), size * 0.2f);
                dl->AddText(font, size, ImVec2(x, y), col, t);
            }
        }
    }
    { // (part 174) the TAS tools' line (gs/tas.c PortTas_Text): "State saved to slot 3", "No state in slot 3", the slot
      // chosen with F6...: at the top of the picture for a few seconds, drawn as the replay viewer's line
        char text[192];
        if (PortTas_Text(text, (int)sizeof(text)) && gUiPresentW > 0 && gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.030f;
            size = size < 14.0f ? 14.0f : size;
            ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
            float y = (float)gUiPresentY + (float)gUiPresentH * 0.12f;
            dl->AddRectFilled(ImVec2(x - size * 0.4f, y - size * 0.15f), ImVec2(x + ext.x + size * 0.4f, y + ext.y + size * 0.15f),
                              IM_COL32(0, 0, 0, 160), size * 0.2f);
            dl->AddText(font, size, ImVec2(x, y), IM_COL32(255, 236, 120, 255), text);
        }
    }
    { // (part 206, testing: BT3_TRAINER) the technique validator's last line (port/src/bt3_trainer.c PortTrainer_Text):
      // the same text as its stdout line, under the TAS line; nothing without BT3_TRAINER
        char text[192];
        if (PortTrainer_Text(text, (int)sizeof(text)) && gUiPresentW > 0 && gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.030f;
            size = size < 14.0f ? 14.0f : size;
            ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
            float y = (float)gUiPresentY + (float)gUiPresentH * 0.12f + size * 1.5f;
            dl->AddRectFilled(ImVec2(x - size * 0.4f, y - size * 0.15f), ImVec2(x + ext.x + size * 0.4f, y + ext.y + size * 0.15f),
                              IM_COL32(0, 0, 0, 160), size * 0.2f);
            dl->AddText(font, size, ImVec2(x, y), IM_COL32(140, 230, 255, 255), text);
        }
    }
    { // (part 213, testing: BT3_TRAINER_SCENARIO / BT3_TRAINER_DEV) the scenario runner's line (port/src/bt3_trainer.c
      // PortTrainer_Status): mode, cycle, clip tick, the clip's buttons of fighter 0; a testing tool (T3 draws the
      // player's own screen in the game's style); nothing without a scenario
        char text[192];
        if (PortTrainer_Status(text, (int)sizeof(text)) && gUiPresentW > 0 && gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.026f;
            size = size < 13.0f ? 13.0f : size;
            ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
            float y = (float)gUiPresentY + (float)gUiPresentH * 0.86f;
            dl->AddRectFilled(ImVec2(x - size * 0.4f, y - size * 0.15f), ImVec2(x + ext.x + size * 0.4f, y + ext.y + size * 0.15f),
                              IM_COL32(0, 0, 0, 160), size * 0.2f);
            dl->AddText(font, size, ImVec2(x, y), IM_COL32(255, 255, 255, 255), text);
        }
    }
    { // (part 154) the Data Center's replay list (port/src/bt3_ttrec.c Bt3TtRec_DcText): on the Tag Team page its title and
      // slot, what the slot holds and the buttons; on the game's page only the button to the Tag Team page
        char title[96], line[128], keys[96];
        if (Bt3TtRec_DcText(title, (int)sizeof(title), line, (int)sizeof(line), keys, (int)sizeof(keys)) && gUiPresentW > 0 &&
            gUiPresentH > 0) {
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            float size = (float)gUiPresentH * 0.034f;
            size = size < 15.0f ? 15.0f : size;
            const char *rows[3] = {title, line, keys};
            const float at[3] = {0.035f, 0.035f + 0.045f, 0.93f};
            for (int r = 0; r < 3; r++) {
                if (rows[r][0] == '\0') {
                    continue;
                }
                float s = r == 0 ? size * 1.15f : size;
                ImVec2 ext = font->CalcTextSizeA(s, FLT_MAX, 0.0f, rows[r]);
                float x = (float)gUiPresentX + ((float)gUiPresentW - ext.x) * 0.5f;
                float y = (float)gUiPresentY + (float)gUiPresentH * at[r];
                dl->AddRectFilled(ImVec2(x - s * 0.4f, y - s * 0.15f), ImVec2(x + ext.x + s * 0.4f, y + ext.y + s * 0.15f),
                                  IM_COL32(0, 0, 0, 160), s * 0.2f);
                dl->AddText(font, s, ImVec2(x, y), r == 0 ? IM_COL32(255, 220, 90, 255) : IM_COL32(255, 255, 255, 255), rows[r]);
            }
        }
    }
    { // (part 83, the clash assist prompt, decision D1) "L3 + R3  ASSIST" in the quadrant of a human who may join its
      // teammate's beam struggle right now (bt3_tagteam.c Bt3TagTeam_AssistPromptView). The quadrant: the GS 2D
      // rectangle of the view (0x7000..0x9000 x 0x7200..0x8E00) mapped onto the picture's window rectangle.
        for (int v = 0; v < 4; v++) {
            int warn = 0;
            // (part 94: the ally revive's prompt, or why a press was refused, the same box; red for a refusal)
            const char *revive = Bt3TagTeam_OvRevive(v, &warn); // (part texto16: the snapshot)
            bool reviveWord = false;
            if (revive != NULL && (strncmp(revive, "REVIVE", 6) == 0 || strncmp(revive, "L2 +", 4) == 0)) {
                // (part 114, the user: the revive's prompt and refusals never while one view fills the screen of a
                // split fight -- a cinematic, the fusion's dance, a transformation --, only over the ordinary quadrants)
                if (Bt3TagTeam_OvSingleView()) { // (Port_BattleQuadrants() && BtlScene_IsSingleView(), taken with the snapshot)
                    revive = NULL;
                } else if (revive[0] == 'L') {
                    // (part 114: the prompt's buttons are the game's own icons, drawn by the HUD at the bottom centre
                    // (hud_a.c Hud_PortRevivePrompt, ending just left of the centre); here only the word, just right
                    // of it, in the Battle font)
                    reviveWord = true;
                }
            }
            if (!Bt3TagTeam_OvAssist(v) && revive == NULL) {
                continue;
            }
            int gx0, gy0, gx1, gy1;
            if (!Bt3TagTeam_OvRect(v, &gx0, &gy0, &gx1, &gy1)) { // (part 99: a full-screen view takes the text along)
                continue;
            }
            float px = (float)gUiPresentX, py = (float)gUiPresentY, pw = (float)gUiPresentW, ph = (float)gUiPresentH;
            float x0 = px + (float)(gx0 - 0x7000) / 8192.0f * pw, x1 = px + (float)(gx1 - 0x7000) / 8192.0f * pw;
            float y0 = py + (float)(gy0 - 0x7200) / 7168.0f * ph, y1 = py + (float)(gy1 - 0x7200) / 7168.0f * ph;
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            ImFont *font = ImGui::GetFont();
            const char *text = revive != NULL ? revive : "L3 + R3  ASSIST";
            if (revive == NULL) { // (part 279, the user: the clash assist prompt as the revive one: the game's L3 + R3 icons
                                  // at the bottom centre, drawn by the HUD (hud_a.c Hud_PortRevivePrompt), and here the word)
                reviveWord = true;
            }
            if (reviveWord) { // (part 114: "REVIVE" right of the HUD's icons: the same baseline, a small margin)
                ImFont *bf = sFontBattle != NULL ? sFontBattle : font;
                float wsize = (y1 - y0) * 0.035f;
                wsize = wsize < 11.0f ? 11.0f : wsize;
                const char *word = revive == NULL ? "ASSIST" : "REVIVE"; // (part 279)
                int wa = 255; // (part 116, the user: the word stays fixed -- no fade; part 114 made it follow the icons' breathing)
                ImVec2 wex = bf->CalcTextSizeA(wsize, FLT_MAX, 0.0f, word);
                float wx = x0 + (x1 - x0) * (262.0f / 512.0f);
                float wy = y0 + (y1 - y0) * (418.0f / 448.0f) - wex.y * 0.5f;
                float o = wsize * 0.06f < 1.0f ? 1.0f : wsize * 0.06f;
                for (int ox = -1; ox <= 1; ox++) {
                    for (int oy = -1; oy <= 1; oy++) {
                        if (ox != 0 || oy != 0) {
                            dl->AddText(bf, wsize, ImVec2(wx + (float)ox * o, wy + (float)oy * o), IM_COL32(0, 0, 0, 235), word);
                        }
                    }
                }
                dl->AddText(bf, wsize, ImVec2(wx, wy), IM_COL32(255, 236, 120, wa), word);
                continue;
            }
            if (revive != NULL && (warn || strncmp(revive, "FUSION: WAITING", 15) == 0)) {
                // (part 99, user: the requester's "waiting for your partner" and the refusal notices (fusion / revive)
                // look like the fusion's countdown: the Battle font (F1 > UI, Anton), its outline style, small, at the
                // bottom centre of the view, a small margin above its lower edge; never over the countdown at the
                // bottom right (the countdown keeps its place: the notice shrinks to fit left of it))
                ImFont *bf = sFontBattle != NULL ? sFontBattle : font;
                float nsize = (y1 - y0) * 0.05f;
                nsize = nsize < 13.0f ? 13.0f : nsize;
                ImVec2 nex = bf->CalcTextSizeA(nsize, FLT_MAX, 0.0f, text);
                float right = x1 - (x1 - x0) * 0.02f;
                if (Bt3TagTeam_OvFusion(v) >= 0) { // (the countdown's box, as it is drawn below)
                    float tsize = (y1 - y0) * 0.075f;
                    tsize = tsize < 16.0f ? 16.0f : tsize;
                    ImVec2 tex = bf->CalcTextSizeA(tsize, FLT_MAX, 0.0f, "Fusion 0:00");
                    right = x1 - tex.x - tsize * 0.6f - nsize * 0.6f;
                }
                float cx = (x0 + x1) * 0.5f;
                float half = right - cx; // (room right of the centre)
                if (nex.x * 0.5f > half && half > 0.0f) {
                    nsize *= half / (nex.x * 0.5f);
                    nex = bf->CalcTextSizeA(nsize, FLT_MAX, 0.0f, text);
                }
                float nx = cx - nex.x * 0.5f, ny = y1 - nex.y - nsize * 0.3f;
                float o = nsize * 0.06f < 1.0f ? 1.0f : nsize * 0.06f;
                for (int ox = -1; ox <= 1; ox++) {
                    for (int oy = -1; oy <= 1; oy++) {
                        if (ox != 0 || oy != 0) {
                            dl->AddText(bf, nsize, ImVec2(nx + (float)ox * o, ny + (float)oy * o), IM_COL32(0, 0, 0, 235), text);
                        }
                    }
                }
                dl->AddText(bf, nsize, ImVec2(nx, ny), warn ? IM_COL32(255, 90, 70, 255) : IM_COL32(255, 236, 120, 255), text);
                continue;
            }
            // (part 98, user: "ALREADY USED BY YOUR TEAM" much too big: a refusal is a small notice, ~60 % of a prompt)
            float size = (y1 - y0) * (warn ? 0.045f : 0.075f);
            size = size < (warn ? 12.0f : 14.0f) ? (warn ? 12.0f : 14.0f) : size;
            ImVec2 ext = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            float x = (x0 + x1 - ext.x) * 0.5f, y = y0 + (y1 - y0) * 0.70f;
            float pulse = 0.75f + 0.25f * sinf((float)now * 0.008f);
            dl->AddRectFilled(ImVec2(x - size * 0.6f, y - size * 0.3f), ImVec2(x + ext.x + size * 0.6f, y + ext.y + size * 0.3f),
                              IM_COL32(10, 14, 40, 190), size * 0.3f);
            for (int ox = -1; ox <= 1; ox++) {
                for (int oy = -1; oy <= 1; oy++) {
                    if (ox != 0 || oy != 0) {
                        dl->AddText(font, size, ImVec2(x + (float)ox * 2.0f, y + (float)oy * 2.0f), IM_COL32(0, 0, 0, 230), text);
                    }
                }
            }
            dl->AddText(font, size, ImVec2(x, y), warn ? IM_COL32(255, 110, 90, 255) : IM_COL32(255, 236, 120, (int)(255.0f * pulse)), text);
        }
    }
    if (saving) {
        save_icon_draw(now);
    }
    if (watched) {
        watchers_line();
    }
    if (upd) { // the update's line (update_line): at the top, over the main menu and the online screens
        ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.035f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(0.80f);
        if (ImGui::Begin("##update", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                               ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s", updLine);
        }
        ImGui::End();
    }
    if (updBox) { // (part upd102) the update's notice, over everything of the menus
        update_box_draw();
    }
    if (notice) { // a line over the picture for a few seconds (the end of an online match)
        ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.12f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(0.85f);
        if (ImGui::Begin("##notice", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                                               ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextUnformatted(sNotice);
        }
        ImGui::End();
    }
    if (overlay && gUiPresentW > 0 && gUiPresentH > 0) {
        /* Each name's rectangle is in the game's 512x448 pixels: map it through the picture's rectangle in the
           window (the letterbox gs_gpu.c just blitted into). */
        float sx = (float)gUiPresentW / 512.0f;
        float sy = (float)gUiPresentH / 448.0f;
        // Stage/song names belong to the game picture, behind settings and other windows,
        // including added names rendered while Menu font is Original.
        ImDrawList *dl = ImGui::GetBackgroundDrawList();

        if (nameOn) {
            const FontName *fn = font_name(NF_STAGE, PortStages_Name(gUiNameIdx));
            float x = (float)gUiPresentX + (float)gUiNameX * sx, y = (float)gUiPresentY + (float)gUiNameY * sy;
            if (fn != NULL) {
                float kx = (float)gUiNameW * sx / 384.0f, ky = (float)gUiNameH * sy / 48.0f;
                font_draw(dl, fn, x - 64.0f * kx, y + (1.5f - 14.0f) * ky, kx, ky, true);
            } else {
                name_text(dl, PortStages_Name(gUiNameIdx), x, y, (float)gUiNameW * sx, (float)gUiNameH * sy, true);
            }
        }
        if (songOn) {
            const FontName *fn = font_name(gUiSongLit ? NF_SONG_LIT : NF_SONG, PortSongs_Name(gUiSongIdx));
            float x = (float)gUiPresentX + (float)gUiSongX * sx, y = (float)gUiPresentY + (float)gUiSongY * sy;
            if (fn != NULL) {
                font_draw(dl, fn, x, y, (float)gUiSongW * sx / 512.0f, (float)gUiSongH * sy / 32.0f, false);
            } else {
                name_text(dl, PortSongs_Name(gUiSongIdx), x, y, (float)gUiSongW * sx, (float)gUiSongH * sy, false);
            }
        }
    }
    ImGui::Render();
    return true;
}

void Ui_Draw(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target) {
    if (!sGL && frame_build()) {
        Ui_DrawAgain(cmd, target);
    }
}

// The OpenGL back end's turn: over the presented picture, just before the buffers are swapped.
void Ui_DrawGL(void) {
    if (sGL && frame_build()) {
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
}

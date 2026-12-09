/*
 * Online play, first step: two copies of the game kept in step by exchanging the pads' input (branch netplay).
 *
 * Both copies run the same game from the first vertical blank on. Each has ONE local player (the host is player 1,
 * the one who joins player 2); at every vertical blank a copy sends its player's input for that blank to the other
 * and does not go on before it has the other's input for it ("lockstep"). The game then reads the two pads from
 * here on both machines, so both simulate the same thing. Nothing is predicted and nothing is rewound yet: a slow
 * connection makes both games wait. Rewinding (port/src/gs/state.c) comes on top of this.
 *
 *   BT3_NET_HOST=<port>             wait for the other copy on this UDP port, be player 1
 *   BT3_NET_JOIN=<address>:<port>   connect to a host, be player 2
 *   BT3_NET_DELAY=<n>               a player's input takes effect n blanks after it was made (default 2): the time
 *                                   the other side has to receive it without the game having to wait
 *   BT3_NET_SCRIPT=<file>           testing: the local player's input comes from a table (36 bytes per blank: pad
 *                                   1, pad 2; written by BT3_PAD_TABLE=<file> during an ordinary run), not from
 *                                   the keyboard or a controller
 *   BT3_NET_LOSS=<percent>, BT3_NET_LAG=<ms>   testing: drop that share of the packets sent / hold each one back
 *   BT3_VIEW=0|1                    testing: show that player's view full screen in a two-player battle (what a
 *                                   connected copy does with its own player's)
 *
 * A packet carries the sender's input for the last 16 blanks, so a lost packet is covered by the next ones; while
 * a copy waits it sends its own latest packet again every few milliseconds.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
#endif
#include "gs_internal.h"

extern int Port_PadRead(int socket, unsigned char *data); /* gs_input.c: the keyboard and the controllers */
void Port_NetLeave(void);

enum { PAD = 18, RING = 4096, REDUNDANT = 16, MAGIC = 0x4E335442 /* "BT3N" */ };
enum { T_HELLO = 1, T_HELLO_ACK = 2, T_INPUT = 3, T_BYE = 4, T_PING = 5, T_PONG = 6, T_CONFIG = 7, T_CONFIG_ACK = 8,
       T_PUNCH = 9 /* nothing to read: sent so that the sender's router lets the other side's packets in (room codes) */,
       T_CHAT = 10 /* a line of text between the players (net_chat.c): its number, its length, its bytes. Not part of
                      the game: a copy without the chat ignores it, so NET_VERSION stays */,
       T_FPRINT = 12 /* the sender's gameplay fingerprint (fprint_send, below); a copy without it ignores it */ };
/* The version of what goes over the line. The greeting and its answer carry it, and two copies that differ do not
   start a match (the input packets changed with version 2: times for the ping were added; a copy that read them
   the old way took them for input). 1 was releases 0.1.8 and 0.1.9, which said no version. */
enum { NET_VERSION = 6, IN_HEAD = 44 }; /* 3 (0.1.15): the host's battle rules travel with its choices.
   4 (0.1.34): a session's start-up no longer follows the player's "Skip logos" / "Skip intro video" (0.1.32 and
   0.1.33 with either on computed another start-up than the other side and the two never agreed again: such a copy
   must not be let into a match); the input packets carry the sender's check value (sync_*, below), 12 bytes more
   in their head; the goodbye can say why.
   5: a session's start-up is run with nothing pressed and without waiting for the other side, which then is not
   sent the start-up's input; the two meet at the character select (T_ARRIVED). A copy of 4 would wait for input
   that does not come.
   6 (0.1.39): lobbies replace the rooms of two (a friend is played in a lobby; Tenkaichi Budokai Online has no
   Create Room and no Watch), and a peer without a gameplay fingerprint is refused (FP_PEER_REQUIRED). Nothing a
   0.1.38 game sends is taken: the matchmaking service's queues and codes are kept apart by this number, and by
   address each side says "another version" (a lobby's owner refuses the greeting; a 0.1.38 host of two answers
   the lobby member's spectator question with SPEC_NO_VERSION, net_lobby.c). */
static int sVersionBad; /* the other side answered with another version */
static const uint32_t kVersion = NET_VERSION;
#include "net_match.h"
#include "net_relay.h"
#include "net_chat.h"
#include "net_lobby.h"
#include "net_update.h"
#include "net_relay4.h"
#include "net_tv.h" /* (part tv15) */
#include "../port_release.h"
static int sLobbyOther;

/* What the meter shows (ui.cpp): the round trip time, and per second how often the game went back, how far, and
   how often and for how long it waited for the other player. */
static uint32_t sEchoTs, sEchoAtMs;     /* the other side's last send time and when it arrived here */
static int sPingMs = -1;
static unsigned sSecRoll, sSecRollTicks, sSecWaits, sSecWaitMs, sSecTicks;
static int sShown[6] = {0, 0, 0, 0, 0, 0}; /* ping, rollbacks, depth x 10, waits, ms waited, why (wait_why): of the last second */

static uint32_t now_ms(void) {
    return (uint32_t)(SDL_GetTicksNS() / 1000000ull) | 1u; /* (never 0: 0 means "no time yet") */
}

/* What the host chose in the Dragon Net Battle window (-1: not said; the environment or the defaults decide).
   The host's answer to the greeting carries its input delay and rollback limit, and the joining side takes them:
   the delay has to be the same on both sides. (The rollback limit is each side's own business, the two ways of
   playing work against each other; the host's is only the other side's starting value.) */
static int sOptRoll = -1, sOptDelay = -1;
static int sCfgGot, sCfgDelay, sCfgRoll;
static int sGone; /* the other player said goodbye (2: because its check found the two games apart); a lobby's match
                     ends (net_lobby.c, NetIo_End): 3 back to the lobby, 4 the lobby was closed, 5 this player left it */
static char sGoneNote[160];
extern void Port_UiNotice(const char *text); /* ui.cpp: a line over the picture for a few seconds */
extern void Port_UiBanner(const char *text, int ms); /* ui.cpp: a line in the middle while the game waits */
extern void Gs_HoldFrame(void);                      /* gs_draw.c: the last picture again, with that line on it */
extern const char *MenuTranslation_PortText(const char *id);
static void session_hold(void);

static int sAutoDelay;
static int sOptAuto;      /* the host asked for the input delay to be chosen from the line's ping */
static int sSetupRtt = -1; /* the smallest round trip measured while setting up, ms */
static int sCfgAcked;

void Port_TestSlow(int what, int amount);

void Port_NetOptions(int rollback, int delay) {
    sOptRoll = rollback;
    sOptAuto = delay == -2; /* -2: automatic; -1: not said; else the delay in blanks */
    sOptDelay = delay >= 0 ? delay : -1;
}

#define NAME_LEN 20
static char sNames[2][NAME_LEN], sMyName[NAME_LEN] = "Player";

void Port_NetNameSet(const char *name) {
    /* (through a copy: the menus pass the buffer of Port_NetNameGet(), this one, and snprintf into its own source is
       undefined: glibc left it empty, the name gone from a quick match on Linux until the next start) */
    char copy[NAME_LEN];
    snprintf(copy, sizeof(copy), "%s", name != NULL && name[0] != '\0' ? name : "Player");
    memcpy(sMyName, copy, sizeof(sMyName));
}

/* A match found with a room code (the lobby, below): the local port the lobby's socket had, which the session's
   socket takes again, and for the host the address the other player's greeting came from. */
static int sCodeLocalPort, sCodePunchSet;
/* The lobby's socket, handed to the session that follows (a match found with a room code, begun without a restart).
   It is not closed and opened again on the same port: while it is closed, packets from the other side meet a
   closed port, the system answers "unreachable", and a relay stops passing that player's packets on (seen with
   Cloudflare's: the match's greeting never arrived). It also keeps the routers' view of the conversation whole. */
static int sHandSock = -1, sFromLobby;
int Port_LobbyRelayed(void);
static struct sockaddr_in sCodePunch;
/* A lobby's match (net_lobby.c, NetIo_Go): a second address to knock at (the host) or to greet (the one who joins):
   the other player's own public address beside the one the lobby's owner sees it under. Port 0: none. */
static struct sockaddr_in sCodePunch2, sJoinAlt;
static int sGoPending; /* a lobby's session has been asked for and has not begun yet */

/* The match's rules, chosen by the host in the lobby window (the game's own versus menu is not shown in a session):
   the battle type as the versus menu leaves it (0 single, 1 team, 2 DP battle), the row of the DP limit list
   (0..2: 10, 15, 20) and the time limit as the battle settings keep it (save rule 0: 0..4 = 60, 90, 180, 240
   seconds, none). One word: type | dp << 4 | time << 8. The host's travels with its other choices (T_HELLO_ACK,
   T_CONFIG); headless.c applies it on both sides when the session enters the versus mode. */
static uint32_t sRules = 3u << 8; /* single battle, 240 seconds: the game's defaults */

/* The match's seed. A session is a fresh start of the program on both sides with the same fixed seed (plat_sys.c),
   so the game's random numbers were the same in every session: "Random" at the character select gave the same
   fighters in the same order every time (reported: Yajirobe, then Cooler). The host draws a number when it starts,
   it travels behind the host's other choices (T_HELLO_ACK, T_CONFIG), and both copies seed the game's generator
   with it at the same point, where the session enters the versus mode (headless.c). 0 = leave the generator as it
   is. BT3_NET_SEED=<n> on the host: that number (tests; 0 for the sequence every session had before). */
static uint32_t sSeed;

unsigned Port_NetSeed(void) {
    return sSeed;
}

static void seed_draw(void) {
    const char *e = getenv("BT3_NET_SEED");
    if (e != NULL) {
        sSeed = (uint32_t)strtoul(e, NULL, 0);
    } else {
        do {
            sSeed = SDL_rand_bits() ^ (uint32_t)SDL_GetTicksNS() ^ (uint32_t)(SDL_GetPerformanceCounter() >> 7);
        } while (sSeed == 0);
    }
}

/* Each player's own two battle options of the game's option menu (save 0x1694: the camera type; 0x1698: the
   screen shake; they become BattleOption.optA / optB of the player's side, battle_load.c). A session starts from
   an empty save on both sides, so both sides had the defaults. Each copy now reads its player's own from his save
   and tells the other; both then set side 0 to the host's and side 1 to the joiner's, the same on both copies
   (the cameras are part of the game's state). Sent behind the name in the greeting and in its answers, with a
   mark: a copy of 0.1.25 or earlier does not send them and does not read them, and then neither side uses them.
   OPT_MARK | camera | shake << 8. */
int Port_NetActive(void);
#define OPT_MARK 0x4F500000u
static uint32_t sOpts[2]; /* by player: 0 = not known */

static uint32_t own_options(void) {
    const char *root = (getenv)("BT3_SAVES") != NULL ? (getenv)("BT3_SAVES") : "saves"; /* (part viewfix: the C library's: a session changes it) */
    const char *carried = getenv("BT3_NET_OPTS"); /* (across the restart into the session: the save folder is the session's by then) */
    char path[600];
    unsigned char w[8];
    uint32_t a = 0, b = 0;
    FILE *fp;

    if (carried != NULL) {
        return OPT_MARK | ((uint32_t)strtoul(carried, NULL, 0) & 0xFFFFu);
    }
    snprintf(path, sizeof(path), "%s/card1/BASLUS-21678DBZT3/BASLUS-21678DBZT3", root);
    fp = fopen(path, "rb");
    if (fp != NULL) {
        if (fseek(fp, 0x1694, SEEK_SET) == 0 && fread(w, 1, 8, fp) == 8) {
            a = w[0] | (uint32_t)w[1] << 8 | (uint32_t)w[2] << 16 | (uint32_t)w[3] << 24;
            b = w[4] | (uint32_t)w[5] << 8 | (uint32_t)w[6] << 16 | (uint32_t)w[7] << 24;
        }
        fclose(fp);
    }
    return OPT_MARK | (a > 15 ? 0 : a) | (b > 15 ? 0 : b) << 8; /* (anything else: the defaults) */
}

static void opts_take(int player, const uint8_t *at) {
    uint32_t v;
    memcpy(&v, at, 4);
    if ((v & 0xFFFF0000u) == OPT_MARK) {
        sOpts[player] = v;
    }
}

/* For the game (BattleSetup_DefaultOptions): the two sides' options of an online match. 0 = not both known. */
int Port_NetSideOptions(int *camera, int *shake) {
    int i;
    if (!Port_NetActive() || sOpts[0] == 0 || sOpts[1] == 0) {
        return 0;
    }
    for (i = 0; i < 2; i++) {
        /* (the other side's word is whatever its program sent: only the values the options menu can set go into
           the game, the camera distance 0..2 and the shake on or off; anything else is the default) */
        camera[i] = (int)(sOpts[i] & 0xFF) > 2 ? 0 : (int)(sOpts[i] & 0xFF);
        shake[i] = (int)(sOpts[i] >> 8 & 0xFF) > 1 ? 0 : (int)(sOpts[i] >> 8 & 0xFF);
    }
    {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "bt3: net: a battle is set up with each side's own camera type and screen shake\n");
        }
    }
    return 1;
}

/* The match's speed, a percentage of the game's own (100 to 200). It is the vertical blanks' pace (plat_stub.c)
   and nothing of the game's state: every step is computed as always, there are just more of them a second; the
   sound keeps its pitch (snd_adx.c). The host's choice, like the other rules, in the rules word:
     bits 16..23  the percentage (0 = not said)
     bit 12       "120%", which is all 0.1.29 knows of this; set beside the number when the number is 120
   What the one who joins knows is in the capability word of its greeting (CAP_MARK | 1: bit 12; | 2: the number;
   0.1.28 and earlier send none). The host takes back what the other does not know before it answers, so the two
   never run at different paces: a 0.1.29 gets 120% or 100%, anything older 100%.
   NET_SPEED_STANDARD is what a quick match runs at and what the Host tab starts from. Competitive play of this
   game is "120% on the PAL version in Dolphin"; on this (the USA) version's scale the players settled on 114%
   after trying the sliders of 0.1.30 (told by the maintainer, 2026-10-12). */
#define RULE_FAST 0x1000u
#define RULE_SPEED_SHIFT 16
#define CAP_MARK 0x43410000u
#define NET_SPEED_STANDARD 114
static int sWantSpeed = NET_SPEED_STANDARD;

static uint32_t speed_bits(int percent) {
    return (uint32_t)percent << RULE_SPEED_SHIFT | (percent == 120 ? RULE_FAST : 0);
}

void Port_NetRulesSet(int type, int dp, int time) {
    sRules = (uint32_t)(type < 0 || type > 2 ? 0 : type) | (uint32_t)(dp < 0 || dp > 2 ? 0 : dp) << 4 | (uint32_t)(time < 0 || time > 4 ? 3 : time) << 8 |
             speed_bits(sWantSpeed);
}

void Port_NetSpeedSet(int percent) {
    sWantSpeed = percent < 100 ? 100 : percent > 200 ? 200 : percent;
    sRules = (sRules & ~(RULE_FAST | 0xFFu << RULE_SPEED_SHIFT)) | speed_bits(sWantSpeed);
}

int Port_NetSpeedStandard(void) {
    return NET_SPEED_STANDARD;
}

static int rules_speed(void) {
    int percent = (int)(sRules >> RULE_SPEED_SHIFT & 0xFF);
    return percent >= 100 && percent <= 200 ? percent : (sRules & RULE_FAST) != 0 ? 120 : 100;
}

int Port_NetSession(void);
/* 1000 = the game's own pace; only ever the match's, never the player's own setting. */
int Port_NetSpeedMilli(void) {
    return Port_NetSession() || Port_NetActive() ? rules_speed() * 10 : 1000;
}

void Port_NetRules(int *type, int *dp, int *time) {
    *type = (int)(sRules & 15) > 2 ? 0 : (int)(sRules & 15);
    *dp = (int)(sRules >> 4 & 15) > 2 ? 0 : (int)(sRules >> 4 & 15);
    *time = (int)(sRules >> 8 & 15) > 4 ? 3 : (int)(sRules >> 8 & 15);
}

/* The input delay for a line with this round trip. A blank is 16.7 ms; the other side's input for a blank is
   entered `delay` blanks ahead and takes half the round trip plus up to a blank (it waits for the next look at
   the socket) to arrive, so the game runs about ceil(trip / 2 / 16.7 + 1) - delay blanks on guesses. The delay
   is what keeps that at 4 or under: 1 on a good line (up to about 130 ms), more beyond, 6 at most. */
static int auto_delay(int rttMs) {
    int ticks, delay;
    if (rttMs < 0) {
        return 2;
    }
    {
        int blankUs = 16683 * 1000 / Port_NetSpeedMilli(); /* (a blank is shorter at 120%) */
        ticks = (rttMs * 1000 / 2 + blankUs - 1) / blankUs + 1; /* ceil(one way in blanks) + 1 */
    }
    delay = ticks - 4;
    return delay < 1 ? 1 : delay > 6 ? 6 : delay;
}

static int sMode = -1; /* 0 off, 1 host, 2 join */
static int sSock = -1, sMe, sDelay = 2, sConnected, sLoss, sLagMs;
static struct sockaddr_in sPeer;
static uint8_t sIn[2][RING][PAD]; /* [player][blank % RING] */
static uint32_t sHave[2];         /* inputs known for blanks below this */
static uint32_t sTick;            /* the blank the game is in */
static FILE *sScript;
static uint64_t sWaitNs, sWaits;

static const uint8_t kIdle[PAD] = {0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80};

/* rollback (roll_tick) */
extern int Port_RollCan(void), Port_RollSave(void); /* gs/state.c */
extern void Port_RollBack(int k);
extern int gPortResim;
int Port_NetWarp(void);
static int sRollMax, sResim, sRollBegun;
static uint8_t sUsed[RING][PAD]; /* what the other player's pad read in each blank */
static uint32_t sChecked;        /* blanks below this were given the other player's real input */
static uint32_t sLive;           /* during a re-run: the blank that was the present when it began */
static uint32_t sResimFrom;      /* and the first blank it runs again */
static unsigned sRollbacks, sRollTicks, sStalls;
/* Keeping the two copies together in time: each says in its packets how many blanks it is beyond the input it
   has from the other (sTheirAhead). On an even line both numbers are the same; the copy whose clock is ahead has
   the larger one, by twice the difference of the clocks. That copy lets its blanks come a little later until the
   two agree (plat_stub.c's pacing grid is moved), so that neither does all the guessing and going back. */
static int32_t sTheirAhead, sMyAhead;
static int sBalance;  /* (mine - theirs), smoothed, in 1/16 blank */
static unsigned sSlowed;
extern unsigned gPortPaceShiftNs;

/* BT3_NET_LATENCY=<ms>: testing, a line that takes that long one way. What is sent waits in a queue. */
static int sLatencyMs;
static struct { uint64_t due; int n; uint8_t data[IN_HEAD + 16 * PAD]; } sQueue[256];
static unsigned sQueueHead, sQueueTail;

/* Every packet of a match goes out and comes in through these two: the host of a match found with a room code may
   hold a relay address (net_relay.c), and then the other player's packets can arrive wrapped by the relay and must
   go back the same way. Without a relay they are plain sendto / recvfrom. */
static int sStatOut, sStatIn, sStatInVia, sStatOutVia, sStatErr, sStatOther, sStatBytes;
static void net_stat(void) { /* BT3_RELAY_LOG: packets out and in, a line a second */
    static uint64_t last;
    uint64_t now = SDL_GetTicks();
    if (now - last >= 1000 && getenv("BT3_RELAY_LOG") != NULL) {
        if (sStatOut + sStatIn > 0) {
            fprintf(stderr, "bt3: net: packets out %d (%d through the relay, %d failed, %d bytes), in %d (%d through the relay, %d of the relay's own)\n", sStatOut,
                    sStatOutVia, sStatErr, sStatBytes, sStatIn, sStatInVia, sStatOther);
        }
        sStatOut = sStatIn = sStatInVia = sStatOutVia = sStatErr = sStatOther = sStatBytes = 0;
        last = now;
    }
}

/* BT3_TEST_FIREWALL=1 (testing): this copy's socket lets in only what comes from an address it has sent to, as a
   stateful firewall does (Windows' with no rule for the game): what a game must cope with on the other side. */
static struct sockaddr_in sFwSent[64];
static int sFwCount = -1, sFwNext;

static int fw_on(void) {
    if (sFwCount == -1) {
        sFwCount = getenv("BT3_TEST_FIREWALL") != NULL && atoi(getenv("BT3_TEST_FIREWALL")) != 0 ? 0 : -2;
    }
    return sFwCount >= 0;
}

static void fw_sent(const struct sockaddr_in *to) {
    int i;
    if (!fw_on()) {
        return;
    }
    for (i = 0; i < sFwCount; i++) {
        if (sFwSent[i].sin_addr.s_addr == to->sin_addr.s_addr && sFwSent[i].sin_port == to->sin_port) {
            return;
        }
    }
    if (sFwCount < 64) {
        sFwSent[sFwCount++] = *to;
    } else {
        sFwSent[sFwNext++ % 64] = *to;
    }
}

static int fw_drops(const struct sockaddr_in *from) {
    int i;
    if (!fw_on()) {
        return 0;
    }
    for (i = 0; i < sFwCount; i++) {
        if (sFwSent[i].sin_addr.s_addr == from->sin_addr.s_addr && sFwSent[i].sin_port == from->sin_port) {
            return 0;
        }
    }
    return 1;
}

static void net_send(const void *buf, int n, const struct sockaddr_in *to) {
    fw_sent(to);
    sStatOut++;
    sStatBytes += n;
    if (Relay_IsPeer(to)) {
        sStatOutVia++;
        Relay_Send(sSock, buf, n, to);
    } else if (sendto(sSock, (const char *)buf, n, 0, (const struct sockaddr *)to, sizeof(*to)) != n) {
        sStatErr++;
    }
}

/* The gameplay fingerprint (plat_fprint.c: one number for the data a fight is computed from) goes to the other side
   with the greetings, in a packet of its own: {MAGIC, T_FPRINT, FP_MARK, low half, high half}. Two games whose data
   differ (a modified disc image on one side, or another one on each) compute two different fights: the match ended
   as a desync at the fight's first moments.
   The rule (docs/port/README.md, "Online: whose data may meet"): a quick match (strangers) needs the original disc's
   data (Port_LobbyStartQuick); with friends (a room code, a lobby, an address, watching) the two need the same data,
   modified or not. A game never begins to connect before its own fingerprint is known (fp_known: the lobby's start
   waits for it, state 6, and so does net_start), so a copy of this release always sends one.
   A copy that sends none: 0.1.37 (NET_VERSION 5 as well, nothing else in its greetings told it from 0.1.37.1 to
   0.1.38.9, which send one), or a 0.1.37.1 to 0.1.38.9 that connected before its own was computed. Those were let
   in while FP_PEER_REQUIRED was 0; from 0.1.39 (NET_VERSION 6: every copy of it sends one) a peer, a spectator or
   a lobby's member without one is refused. BT3_TEST_FPRINT=<hex>: testing, this copy claims that value
   (plat_fprint.c); BT3_TEST_FPRINT=off: it sends none, as 0.1.37 did; BT3_TEST_FP_REQUIRED=0: FP_PEER_REQUIRED off
   for this copy. */
enum { FP_MARK = 0x46505231, FP_PEER_REQUIRED = 1 };
extern int Port_DataFingerprint(unsigned long long *out); /* plat_fprint.c */
extern int Port_DataFingerprintNeed(void);
extern int Port_DataFingerprintOriginal(void);
extern const char *Port_DataFingerprintText(void);
static const char kDataDiffer[] = "Your game data and the other player's are not the same (a modified disc image or mods on one side): "
                                  "an online match needs the same on both.";
static const char kDataUnsaid[] = "The other player's game did not say which game data it has (release 0.1.37, or it was still checking "
                                  "its data): both need 0.1.38 or newer.";
static int sDataBad;  /* the other side's fingerprint differs from this side's */
static int sFpHeard;  /* the other side's fingerprint has come (this session) */

static int fprint_mine(unsigned long long *fp) {
    const char *t = getenv("BT3_TEST_FPRINT");
    if (t != NULL && strcmp(t, "off") == 0) {
        return 0; /* (testing: as 0.1.37, which neither sends nor compares) */
    }
    return Port_DataFingerprint(fp) == 1;
}

/* 1: this game's fingerprint is known. Else it is being computed (and is started if this run had not). */
static int fp_known(void) {
    return Port_DataFingerprintNeed() == 1;
}

/* A peer that sends no fingerprint is refused (see FP_PEER_REQUIRED), when this side has one to compare. */
static int fp_required(void) {
    unsigned long long fp;
    const char *t = getenv("BT3_TEST_FP_REQUIRED");
    return (t != NULL ? atoi(t) != 0 : FP_PEER_REQUIRED) && fprint_mine(&fp);
}

/* Why this game cannot search for a quick match ("" it can: its data are the original disc's), in `out`. */
static const char *fp_quick_refusal(char *out, size_t size) {
    const char *t = Port_DataFingerprintText(), *m = strstr(t, "modified:");
    if (Port_DataFingerprint(NULL) == 1 && Port_DataFingerprintOriginal() == 1) {
        return "";
    }
    snprintf(out, size, "Quick match needs the original disc's data, and your game data are not the disc's%s%s%s. With friends "
             "(a room code, a lobby or an address) you can play when both have the same data.",
             m != NULL ? " (" : "", m != NULL ? m + 10 : "", m != NULL ? ")" : "");
    return out;
}

static void fprint_send(const struct sockaddr_in *to) {
    unsigned long long fp;
    uint32_t pkt[5] = {MAGIC, T_FPRINT, FP_MARK, 0, 0};
    if (fprint_mine(&fp)) {
        pkt[3] = (uint32_t)fp;
        pkt[4] = (uint32_t)(fp >> 32);
        net_send(pkt, (int)sizeof(pkt), to);
    }
}

/* 1: this T_FPRINT says that the other side's data are not this side's. */
static int fprint_differs(const uint8_t *pkt, int n) {
    static unsigned long long said;
    unsigned long long mine, theirs;
    uint32_t v[3];
    if (n < 20) {
        return 0;
    }
    memcpy(v, pkt + 8, 12);
    if (v[0] != FP_MARK) {
        return 0;
    }
    sFpHeard = 1;
    if (!fprint_mine(&mine)) {
        return 0;
    }
    theirs = (unsigned long long)v[1] | (unsigned long long)v[2] << 32;
    if (theirs == mine) {
        return 0;
    }
    if (theirs != said) { /* (once: the packet comes again and again) */
        said = theirs;
        fprintf(stderr, "bt3: net: the other player's game data are not this game's (gameplay fingerprint %016llx, this one %016llx)\n", theirs, mine);
    }
    return 1;
}

static int net_recv(uint8_t *pkt, int size, struct sockaddr_in *from) {
    Relay_Tick(sSock);
    net_stat();
    for (;;) {
        socklen_t fromLen = sizeof(*from);
        uint8_t *data = NULL;
        int len = 0, n = (int)recvfrom(sSock, (char *)pkt, size, 0, (struct sockaddr *)from, &fromLen), kind;
        if (n <= 0) {
            return n;
        }
        kind = Relay_Unwrap(pkt, n, from, &data, &len);
        if (kind == 2) {
            if (fw_drops(from)) {
                continue; /* (BT3_TEST_FIREWALL: unasked for) */
            }
            Relay_SawDirect(from);
            sStatIn++;
            return n;
        }
        if (kind == 0) {
            sStatOther++;
        }
        if (kind == 1) {
            sStatIn++;
            sStatInVia++;
            memmove(pkt, data, (size_t)len);
            return len;
        }
    }
}

static void queue_flush(void) {
    uint64_t now = SDL_GetTicksNS();
    while (sQueueHead != sQueueTail && sQueue[sQueueHead % 256].due <= now) {
        net_send(sQueue[sQueueHead % 256].data, sQueue[sQueueHead % 256].n, &sPeer);
        sQueueHead++;
    }
}

static void send_to_peer(const void *buf, int n) {
    if (sLoss != 0 && (rand() % 100) < sLoss) {
        return;
    }
    {   /* testing: BT3_NET_MUTE_AT=<blank>: from that blank this game's packets stop reaching the other one (the way
           from here to there failing, as the other side sees it: its game stops hearing this one) */
        static int muteAt = -2;
        extern unsigned Port_NetTick(void);
        if (muteAt == -2) {
            muteAt = getenv("BT3_NET_MUTE_AT") != NULL ? atoi(getenv("BT3_NET_MUTE_AT")) : -1;
        }
        if (muteAt >= 0 && sConnected && Port_NetTick() >= (unsigned)muteAt) {
            return;
        }
    }
    if (sLatencyMs > 0 && n <= (int)sizeof(sQueue[0].data) && sQueueTail - sQueueHead < 256) {
        sQueue[sQueueTail % 256].due = SDL_GetTicksNS() + (uint64_t)sLatencyMs * 1000000ull;
        sQueue[sQueueTail % 256].n = n;
        memcpy(sQueue[sQueueTail % 256].data, buf, (size_t)n);
        sQueueTail++;
        return;
    }
    net_send(buf, n, &sPeer);
}

/* Do the two copies still compute the same game? Only button presses are exchanged, so nothing else would say:
   two copies that have come apart go on, each with its own fight, for good. Every SYNC_EVERY blanks each copy
   notes a number made of what must be the same on both (Port_NetDigest, headless.c: where the game is, and in a
   fight both fighters' health and position and the clock). A note counts once the blank is sure: every blank
   before it was run with the other player's real input (with rollback a blank is run on a guess first and noted
   again each time it is run again). The newest sure note travels in every input packet; a copy that has a sure
   note of its own for the same blank compares, and when they differ the match ends on both sides with a message
   saying so. A dozen bytes a packet and a few hundred bytes hashed twice a second. */
enum { SYNC_EVERY = 32, SYNC_SLOTS = 64, BYE_APART = 0x41504152 };
/* Why a game says goodbye (the T_BYE word; a release before 0.1.38.9 sends 0 or BYE_APART, and shows every other
   word as "left the match"): its player left the match (the menus), its program was closed, or it stopped hearing
   the other game (QUIET_NS without the input it waited for). The other side's screen and log say which. */
enum { BYE_LEFT = 0x5446454C, BYE_QUIT = 0x54495551, BYE_LOST = 0x54534F4C };
static uint32_t sByeHeard; /* the word of the goodbye heard (0: none, or an older release's) */
static int sByeSent;       /* this session's goodbye has gone out */
static void bye_at_exit(void);
typedef struct { uint32_t tick; uint64_t value; } SyncNote;
static SyncNote sSyncMine[SYNC_SLOTS], sSyncTheirs[SYNC_SLOTS];
static uint32_t sSyncOutTick, sByeWhy;
static unsigned sSyncCompared; /* (for the log: notes of the two copies compared since the last line) */
static uint64_t sSyncOutValue;
extern unsigned long long Port_NetDigest(void); /* headless.c */
static void ended(const char *why, unsigned tick);
/* Spectators (below): every sure note of the match, by blank / SYNC_EVERY (the host's own; a spectator's copy of
   the host's, and its own) */
typedef struct { uint64_t *v; uint8_t *has; uint32_t cap; } NoteLog;
static NoteLog sNotesSure, sNotesOwn;
static void note_put(NoteLog *l, uint32_t tick, uint64_t v);

/* When the two copies' notes differ, the match goes on (as before 0.1.34, when nothing compared them): the player
   is told once that the two screens may now show different fights, and the log says where it began and, as the
   session ends, how many comparisons differed. The setting net_desync_end=1 (or BT3_NET_DESYNC_END=1) ends the
   match instead, as 0.1.34 to 0.1.37 did. A copy of those releases still ends it, and says so to this one. */
static uint32_t sApartAt;   /* the first blank whose notes differed (0: none in this session) */
static unsigned sApartCount;

static int desync_ends(void) {
    extern int Port_Setting(const char *name, int def);
    if (getenv("BT3_NET_DESYNC_END") != NULL) {
        return atoi(getenv("BT3_NET_DESYNC_END")) != 0;
    }
    return Port_Setting("net_desync_end", 0) != 0;
}

/* The game is at the start of blank `tick` (run for the first time or again). */
static void sync_note(uint32_t tick) {
    if (tick % SYNC_EVERY == 0) {
        SyncNote *m = &sSyncMine[tick / SYNC_EVERY % SYNC_SLOTS];
        m->tick = tick;
        m->value = Port_NetDigest();
    }
}

/* Every blank up to `sure` is as it will stay (and the game is not being run again): what goes out next, and the
   other copy's notes that can be compared now. */
static void sync_check(uint32_t sure, unsigned tick) {
    uint32_t at = sure - sure % SYNC_EVERY;
    int k;

    if (at != 0 && sSyncMine[at / SYNC_EVERY % SYNC_SLOTS].tick == at) {
        sSyncOutTick = at;
        sSyncOutValue = sSyncMine[at / SYNC_EVERY % SYNC_SLOTS].value;
        if (sMode == 1 || (sMode == 2 && Lobby_ServesSpectators())) {
            note_put(&sNotesSure, at, sSyncOutValue); /* (what spectators compare with, for the whole match) */
        }
    }
    if (getenv("BT3_TEST_APART") != NULL && tick == (unsigned)atoi(getenv("BT3_TEST_APART"))) {
        sSyncOutValue ^= 1; /* testing: from that blank on this copy claims another game than it has, once */
    }
    for (k = 0; k < SYNC_SLOTS; k++) {
        SyncNote *o = &sSyncTheirs[k];
        if (o->tick != 0 && o->tick <= sure) {
            const SyncNote *m = &sSyncMine[k];
            uint32_t was = o->tick;
            int differ = m->tick == was && m->value != o->value;
            o->tick = 0;
            sSyncCompared += m->tick == was;
            if (differ) {
                sApartCount++;
                if (sApartAt == 0) {
                    sApartAt = was;
                    fprintf(stderr, "bt3: net: the two games differ at blank %u (this copy %016llx, the other %016llx)\n", (unsigned)was,
                            (unsigned long long)m->value, (unsigned long long)o->value);
                    if (desync_ends()) {
                        sByeWhy = BYE_APART;
                        ended("The two games no longer agree (desync): the match has ended.", tick);
                    }
                    Port_UiNotice("The two games no longer agree (desync): your screen and the other player's may now show different fights.");
                }
            }
        }
    }
}

static void gone(unsigned tick);

/* A wait for the other player's input (roll_tick, Port_NetBeginTick) that lasted 100 ms or more goes to the log with
   what came from the other side meanwhile: input packets that did not yet carry the blank this copy needs (the
   other game is behind this one: its machine is slow or stood still for a moment), or nothing at all for most of
   the wait (the line held the packets back, or the other game stood still and sent nothing). The other copy's log
   says which of the two machines it was: its slow frames are in it (gs_core.c). The meter shows the same per second.
   gPortNetWaitNs: the time waited, for the slow-frame report (a frame that only waited is not a slow machine). */
enum { WAIT_NOTE_MS = 100, WAIT_NOTES = 200, WHY_BEHIND = 1, WHY_SILENT = 2 };
static unsigned sInPkts;        /* input packets taken */
static uint64_t sInLastNs;      /* when the last one came */
static uint64_t sInGapNs;       /* the longest time without one since the wait began */
static unsigned sWaitNotes;     /* lines written in this session */
static uint64_t sSecWaitMaxNs;  /* the longest wait of this second, and why it was */
static int sSecWaitWhy;
uint64_t gPortNetWaitNs;

typedef struct { uint64_t t0; unsigned pkts; } WaitMark;

static WaitMark wait_begin(uint64_t t0) {
    WaitMark w;
    w.t0 = t0;
    w.pkts = sInPkts;
    sInGapNs = sInLastNs != 0 && t0 > sInLastNs ? t0 - sInLastNs : 0;
    return w;
}

static void wait_end(WaitMark w, unsigned tick) {
    uint64_t now = SDL_GetTicksNS(), took = now - w.t0, gap = sInGapNs;
    unsigned got = sInPkts - w.pkts;
    int why;

    gPortNetWaitNs += took;
    if (now > sInLastNs && now - sInLastNs > gap) {
        gap = now - sInLastNs;
    }
    why = gap * 10 >= took * 8 ? WHY_SILENT : WHY_BEHIND;
    if (took > sSecWaitMaxNs) {
        sSecWaitMaxNs = took;
        sSecWaitWhy = why;
    }
    if (took < (uint64_t)WAIT_NOTE_MS * 1000000ull || sWaitNotes >= WAIT_NOTES) {
        return;
    }
    sWaitNotes++;
    if (why == WHY_SILENT) {
        fprintf(stderr, "bt3: net: waited %u ms at blank %u for the other player's input: nothing came from them for %u ms (the line held it back, "
                        "or their game stood still); ping %d ms\n", (unsigned)(took / 1000000ull), tick, (unsigned)(gap / 1000000ull), sPingMs);
    } else {
        fprintf(stderr, "bt3: net: waited %u ms at blank %u for the other player's input: %u packets came meanwhile without it (their game is "
                        "behind this one; they say they are %d blanks ahead); ping %d ms\n", (unsigned)(took / 1000000ull), tick, got, (int)sTheirAhead, sPingMs);
    }
}

/* The meeting at the end of a session's start-up (warp_tick, meet): the blank at which each copy reached the
   character select. A copy that is waiting sends {MAGIC, T_ARRIVED, blank, 0}; one that has arrived answers each such
   greeting with {..., 1}, so a lost packet costs a resend and the two never go on answering each other. */
enum { T_ARRIVED = 11 };
enum { T_LOBBY_INVITE = 40, LOBBY_CAP = 0x4C4F4231 }; /* (net_lobby.c) */
static uint32_t sMyArrival, sTheirArrival; /* (0: not yet) */
static int sMet;
static char sBannerSaid[NAME_LEN + 8]; /* what session_banner last put up (empty: nothing yet in this session) */

static void send_inputs(void) {
    uint8_t pkt[IN_HEAD + REDUNDANT * PAD];
    uint32_t tsend = now_ms(), techo = sEchoTs, thold = sEchoTs != 0 ? tsend - sEchoAtMs : 0;
    uint32_t magic = MAGIC, type = T_INPUT, n = sHave[sMe] < REDUNDANT ? sHave[sMe] : REDUNDANT, base = sHave[sMe] - n, i;
    int32_t ahead = (int32_t)sTick - (int32_t)sHave[!sMe]; /* how far this copy is beyond the input it has from the other */

    memcpy(pkt, &magic, 4);
    memcpy(pkt + 4, &type, 4);
    memcpy(pkt + 8, &base, 4);
    memcpy(pkt + 12, &n, 4);
    sMyAhead = ahead;
    memcpy(pkt + 16, &ahead, 4);
    memcpy(pkt + 20, &tsend, 4); /* for the ping: when this left, */
    memcpy(pkt + 24, &techo, 4); /* the other side's last such time that arrived here, */
    memcpy(pkt + 28, &thold, 4); /* and how long ago that was */
    memcpy(pkt + 32, &sSyncOutTick, 4); /* the check: the newest blank this copy is sure of, */
    memcpy(pkt + 36, &sSyncOutValue, 8); /* and what the game was at it (Port_NetDigest) */
    for (i = 0; i < n; i++) {
        memcpy(pkt + IN_HEAD + i * PAD, sIn[sMe][(base + i) % RING], PAD);
    }
    send_to_peer(pkt, (int)(IN_HEAD + n * PAD));
}

/* The lines of text that are due to go to the other player (net_chat.c: each is sent a few times). */
static void chat_send(void) {
    uint8_t pkt[16 + CHAT_TEXT];
    uint32_t head[4] = {MAGIC, T_CHAT};
    int len;

    while (sConnected && (len = PortChat_Outgoing(now_ms(), &head[2], (char *)pkt + 16)) > 0) {
        head[3] = (uint32_t)len;
        memcpy(pkt, head, 16);
        send_to_peer(pkt, 16 + len);
    }
}

/* ---------------------------------------------------------------------------------------------------------------
 * Spectators (the first stage of the lobbies; docs/port/README.md, "Spectators").
 *
 * A third game can watch a match. It connects to the host and is told the match's set-up (what the one who joins
 * is told: the rules and speed, the seed, both players' options and names), then sent the input of both players
 * for every blank from the session's first, as the host has it CONFIRMED (its own, and the other player's as it
 * arrived; never a guess). A session is computed from its first blank out of nothing but that input, so the
 * spectator's copy computes the same match: the character select, every battle, the rematches. It runs about a
 * second behind the host (SPEC_BUFFER); one that is further behind (it came in mid-match, or the line held it up)
 * runs blanks without picture until it has caught up. The host keeps the whole match's input (36 bytes a blank,
 * fewer in the packets), so a spectator can come at any time. The check values (sync_check) of the host travel
 * with the input, and a spectator compares them with its own: a spectator that computes another fight says so.
 *
 * Nothing here waits for anything or is waited for: the host sends a spectator at most SPEC_BURST packets a blank
 * whatever it is owed, and forgets one that has not answered for SPEC_QUIET_NS. The packets:
 *   T_SPEC_HELLO  spectator -> host   {SPEC_VERSION, NET_VERSION, fingerprint mark, low, high, name, flags}: flag 1,
 *                                      only asking (the spectator's lobby): the host answers and keeps nothing
 *   T_SPEC_WAIT   host -> spectator   no match has begun yet (the host's lobby, or its set-up): ask again
 *   T_SPEC_READY  host -> spectator   (to a lobby's question) the match is on, come in
 *   T_SPEC_NO     host -> spectator   {why: SPEC_NO_*}
 *   T_SPEC_SETUP  host -> spectator   {SPEC_VERSION, NET_VERSION, delay, rules, seed, options of both players,
 *                                      flags, blanks known, the two names}
 *   T_SPEC_DATA   host -> spectator   {first blank, blanks, blanks known, ...} + blanks + check values (spec_data)
 *   T_SPEC_ACK    spectator -> host   {blanks it has in a row, 1 if a packet came that it could not use}
 *   T_SPEC_BYE    either way          the match is over / the spectator leaves
 *   T_SPEC_LIST   host -> the other player   {count, names}: who watches (for the players' screens)
 * A copy without spectators (0.1.38.7 and older) ignores all of them: an old host never answers, and after
 * SPEC_ASK_NS the spectator says why that may be. Nothing the two players send each other has changed.
 *
 * The blanks of T_SPEC_DATA, a byte per step: 0x80 | n: the next n + 1 blanks are the same as the one before; 1, 2
 * or 3: the pads that changed follow (bit 0 player 1, bit 1 player 2, PAD bytes each). A packet's first blank is
 * always whole (3), so that every packet can be read by itself.
 * ------------------------------------------------------------------------------------------------------------- */
enum { T_SPEC_HELLO = 20, T_SPEC_WAIT = 21, T_SPEC_NO = 22, T_SPEC_SETUP = 23, T_SPEC_DATA = 24, T_SPEC_ACK = 25, T_SPEC_BYE = 26, T_SPEC_LIST = 27,
       T_SPEC_READY = 28 };
enum { SPEC_VERSION = 1, SPEC_MAX = 6, SPEC_HEAD = 32, SPEC_PAYLOAD = 1150, SPEC_BURST = 2, SPEC_BUFFER = 60, SPEC_MAX_BLANKS = 1000000 };
enum { SPEC_NO_VERSION = 1, SPEC_NO_DATA = 2, SPEC_NO_FULL = 3, SPEC_NO_OFF = 4, SPEC_NO_PLAIN = 5, SPEC_NO_PLAYER = 6, SPEC_NO_LOBBY = 7 };
#define SPEC_QUIET_NS 8000000000ull  /* silent this long: the spectator is gone / the host is gone */
#define SPEC_ASK_NS 10000000000ull   /* no answer at all this long: nobody hosts there, or a release without spectators */
#define SPEC_LAG_BLANKS (60u * 60u)   /* a spectator that has been there a minute and is still a minute behind is let go */

static uint8_t *sLog; /* both players' input by blank (PAD bytes each), every blank below sLogN (host and spectator) */
static uint32_t sLogN, sLogCap;

static int log_room(uint32_t n) {
    if (n > SPEC_MAX_BLANKS) {
        return 0;
    }
    if (n > sLogCap) {
        uint32_t cap = sLogCap != 0 ? sLogCap : 65536;
        uint8_t *p;
        while (cap < n) {
            cap *= 2;
        }
        p = (uint8_t *)realloc(sLog, (size_t)cap * 2 * PAD);
        if (p == NULL) {
            return 0;
        }
        sLog = p;
        sLogCap = cap;
    }
    return 1;
}

static void note_put(NoteLog *l, uint32_t tick, uint64_t v) {
    uint32_t i = tick / SYNC_EVERY;
    if (i >= SPEC_MAX_BLANKS / SYNC_EVERY) {
        return;
    }
    if (i >= l->cap) {
        uint32_t cap = l->cap != 0 ? l->cap : 1024;
        uint64_t *nv;
        uint8_t *nh;
        while (cap <= i) {
            cap *= 2;
        }
        nv = (uint64_t *)realloc(l->v, (size_t)cap * sizeof(uint64_t));
        if (nv == NULL) {
            return;
        }
        l->v = nv;
        nh = (uint8_t *)realloc(l->has, cap);
        if (nh == NULL) {
            return;
        }
        memset(nh + l->cap, 0, cap - l->cap);
        l->has = nh;
        l->cap = cap;
    }
    l->v[i] = v;
    l->has[i] = 1;
}

static int note_get(const NoteLog *l, uint32_t tick, uint64_t *v) {
    uint32_t i = tick / SYNC_EVERY;
    if (tick % SYNC_EVERY != 0 || i >= l->cap || !l->has[i]) {
        return 0;
    }
    *v = l->v[i];
    return 1;
}

/* The host's spectators. */
typedef struct {
    int on;
    struct sockaddr_in addr;
    char name[NAME_LEN];
    uint32_t acked, next;                              /* it has every blank below acked; the next blank to send */
    uint32_t noteNext;                                 /* the next check value to send (a blank) */
    uint64_t heardNs, movedNs, rewoundNs, sentNs, sinceNs;
} Watcher;
static Watcher sWatch[SPEC_MAX];
static int sSpecOpen;        /* host: the match's set-up is final, spectators are let in */
static int sSpecAllow = -1;  /* host: spectators allowed (Port_NetSpectatorsAllow; -1: the setting says) */
static char sWatchName[SPEC_MAX][NAME_LEN]; /* who watches: the host's own list, or the host's word (T_SPEC_LIST) */
static int sWatchCount, sListDirty;
static uint64_t sListSentNs;

/* The spectator's side. */
static uint32_t sSpecHead;                 /* the blanks the host has (its last word) */
static uint64_t sSpecHeardNs, sSpecAckNs, sSpecGapNs;
static int sSpecSkip;                      /* running blanks without picture to catch up */
/* How far behind the host the spectator runs (its buffer, in blanks): short while the host's blanks come evenly,
   longer after this copy ran out of them (a stall of the line or of the host), shorter again after a quiet while.
   (It began as a fixed second, SPEC_BUFFER: the view was a second late.) */
enum { SPEC_LEAD_MIN = 18, SPEC_LEAD_START = 24, SPEC_LEAD_STEP = 12, SPEC_LEAD_QUIET = 900 };
static int sSpecLead = SPEC_LEAD_START;
static unsigned sSpecLeadSince;            /* the blank it last ran out at, or grew shorter at */
static unsigned sSpecLeadLog;
static int sSpecNudge;                     /* this blank runs without picture and pacing: a little ahead (behind by a lot) */
static int sSpecSetup, sSpecWaits, sSpecNo, sSpecEnded;
static uint32_t sSpecApartAt;
static unsigned sSpecCompared, sSpecDiffered;
/* What the spectator shows of the fight. A session's battle is always the game's two-player battle, with both
   players' cameras computed on every copy; each player's copy shows its own one full screen (Port_NetView,
   btl_cam.c BtlCam_UpdateOverride), and which one it shows is only drawing (the two players' copies show different
   ones and compute the same fight). The spectator chooses: 0 player 1's view, 1 player 2's, 2 both, the screen
   split as in a two-player game on one machine (the same battle: nothing is loaded differently). */
static int sSpecView;
static int sSpecResyncs, sSpecRejoin;      /* following again from the start after a desync */
static char sSpecTarget[160];              /* "address:port" of the host (for following again) */
static uint64_t sSpecDrawNs;
static unsigned sSpecSkipped;
static int sSpecNoticed;                   /* the end of watching has been told (ended) */
static volatile int sSpecLeaveAsked;       /* the window's "Stop watching" (done on the game's thread) */

/* The window (ui.cpp): stop watching; switch whose view is shown. */
void Port_NetSpecLeave(void) {
    sSpecLeaveAsked = 1;
}
void Port_NetSpecViewSet(int view) {
    sSpecView = view < 0 || view > 2 ? 0 : view;
}
int Port_NetSpecView(void) {
    return sSpecView;
}

static int spec_allowed(void) {
    extern int Port_Setting(const char *name, int def);
    if (Lobby_InMatch()) {
        return 1; /* (a lobby's match: its spectators are the lobby's, whatever this player's setting) */
    }
    if (getenv("BT3_NET_SPECTATORS") != NULL) {
        return atoi(getenv("BT3_NET_SPECTATORS")) != 0;
    }
    return sSpecAllow >= 0 ? sSpecAllow : Port_Setting("net_spectators", 1) != 0;
}

void Port_NetSpectatorsAllow(int on) {
    sSpecAllow = on != 0;
}

/* 1 while this copy watches a match. */
int Port_NetSpectating(void) {
    return sMode == 3;
}

static int same_addr(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

/* For the players' screens (ui.cpp): how many watch this match, and their names. */
int Port_NetWatchers(void) {
    return Port_NetActive() && sMode != 3 ? sWatchCount : 0;
}
const char *Port_NetWatcher(int i) {
    return i >= 0 && i < sWatchCount ? sWatchName[i] : "";
}

/* For the spectator's line (ui.cpp): 0 not watching; else 1 and out = catching up (percent, -1 not), waiting for
   the host's blanks (1), the blank this copy came apart from the host's at (0: it has not). */
int Port_NetSpecStatus(int *out) {
    if (sMode != 3 || !sSpecSetup) {
        return 0;
    }
    out[0] = sSpecSkip && sSpecHead != 0 ? (int)((uint64_t)sTick * 100 / sSpecHead) : -1;
    out[1] = sTick >= sLogN;
    out[2] = (int)sSpecApartAt;
    return 1;
}

static void spec_list_make(void) {
    int i;
    sWatchCount = 0;
    for (i = 0; i < SPEC_MAX; i++) {
        if (sWatch[i].on) {
            memcpy(sWatchName[sWatchCount++], sWatch[i].name, NAME_LEN);
        }
    }
    sListDirty = 1;
}

/* The other player is told who watches (when that changes, and every two seconds while anyone does). */
static void spec_list_send(void) {
    uint32_t pkt[3 + SPEC_MAX * NAME_LEN / 4] = {MAGIC, T_SPEC_LIST, (uint32_t)sWatchCount};
    int i;
    for (i = 0; i < sWatchCount; i++) {
        memcpy((uint8_t *)pkt + 12 + i * NAME_LEN, sWatchName[i], NAME_LEN);
    }
    net_send(pkt, 12 + sWatchCount * NAME_LEN, &sPeer);
    sListSentNs = SDL_GetTicksNS();
    sListDirty = 0;
}

static void spec_drop(int i, const char *why) {
    fprintf(stderr, "bt3: net: spectator %d (%s) %s\n", i + 1, sWatch[i].name, why);
    sWatch[i].on = 0;
    spec_list_make();
}

static void spec_no(const struct sockaddr_in *to, uint32_t why) {
    uint32_t no[3] = {MAGIC, T_SPEC_NO, why};
    net_send(no, sizeof(no), to);
}

/* Is this greeting of a spectator one this game can take? 0 yes, else SPEC_NO_*. (Also the lobby's, below.) */
static uint32_t spec_check(const uint8_t *pkt, int n) {
    uint32_t v[5];
    unsigned long long mine;
    if (n < 28 + NAME_LEN) {
        return SPEC_NO_VERSION;
    }
    memcpy(v, pkt + 8, 20);
    if (v[0] != SPEC_VERSION || v[1] != NET_VERSION) {
        return SPEC_NO_VERSION;
    }
    if (v[2] == FP_MARK && fprint_mine(&mine) && ((unsigned long long)v[3] | (unsigned long long)v[4] << 32) != mine) {
        return SPEC_NO_DATA;
    }
    if (v[2] != FP_MARK && fp_required()) {
        return SPEC_NO_DATA; /* (says no data: a copy of 0.1.37, see FP_PEER_REQUIRED) */
    }
    return spec_allowed() ? 0 : SPEC_NO_OFF;
}

static void spec_setup_send(const struct sockaddr_in *to) {
    uint32_t s[11 + 2 * NAME_LEN / 4] = {MAGIC, T_SPEC_SETUP, SPEC_VERSION, NET_VERSION, (uint32_t)sDelay, sRules, sSeed, sOpts[0], sOpts[1], 1, sLogN};
    memcpy(&s[11], sNames[0], NAME_LEN);
    memcpy(&s[11 + NAME_LEN / 4], sNames[1], NAME_LEN);
    net_send(s, sizeof(s), to);
}

/* The host: a spectator's greeting. */
static void spec_hello(const uint8_t *pkt, int n, const struct sockaddr_in *from) {
    uint32_t why = sMode == 1 || Lobby_ServesSpectators() ? spec_check(pkt, n) : SPEC_NO_PLAYER;
    uint64_t now = SDL_GetTicksNS();
    int i, free = -1;

    if (why == 0 && !Port_NetSession()) {
        why = SPEC_NO_PLAIN;
    }
    if (why == 0 && Lobby_Active() && !Lobby_IsMember(from)) {
        why = SPEC_NO_LOBBY; /* (a lobby's match is watched by its members, through its owner) */
    }
    if (why != 0) {
        spec_no(from, why);
        return;
    }
    if (sSpecOpen && n >= 32 + NAME_LEN && (pkt[28 + NAME_LEN] & 1)) { /* a lobby's question: is there room? */
        for (i = 0; i < SPEC_MAX && sWatch[i].on && !same_addr(&sWatch[i].addr, from); i++) {
        }
        if (i == SPEC_MAX) {
            spec_no(from, SPEC_NO_FULL);
            return;
        }
    }
    if (!sSpecOpen || (n >= 32 + NAME_LEN && (pkt[28 + NAME_LEN] & 1))) {
        uint32_t wait[3] = {MAGIC, sSpecOpen ? T_SPEC_READY : T_SPEC_WAIT, SPEC_VERSION};
        net_send(wait, sizeof(wait), from); /* (a lobby's question: answered, nothing kept) */
        return;
    }
    for (i = 0; i < SPEC_MAX; i++) {
        if (sWatch[i].on && same_addr(&sWatch[i].addr, from)) {
            sWatch[i].heardNs = now;
            spec_setup_send(from); /* (its greeting came again: the answer was lost) */
            return;
        }
        if (!sWatch[i].on && free < 0) {
            free = i;
        }
    }
    if (free < 0) {
        spec_no(from, SPEC_NO_FULL);
        return;
    }
    memset(&sWatch[free], 0, sizeof(sWatch[free]));
    sWatch[free].on = 1;
    sWatch[free].addr = *from;
    memcpy(sWatch[free].name, pkt + 28, NAME_LEN);
    sWatch[free].name[NAME_LEN - 1] = '\0';
    for (i = 0; sWatch[free].name[i] != '\0'; i++) { /* (shown on the players' screens: printable only) */
        if ((unsigned char)sWatch[free].name[i] < 0x20 || sWatch[free].name[i] == 0x7F) {
            sWatch[free].name[i] = '?';
        }
    }
    sWatch[free].heardNs = sWatch[free].movedNs = sWatch[free].sinceNs = now;
    fprintf(stderr, "bt3: net: spectator %d (%s) is watching from blank %u of %u\n", free + 1, sWatch[free].name, 0u, (unsigned)sLogN);
    spec_list_make();
    spec_setup_send(from);
}

/* The host: what the confirmed input has become (every blank both players' input is known for). */
static void spec_log_update(void) {
    uint32_t sure = sHave[0] < sHave[1] ? sHave[0] : sHave[1];
    while (sLogN < sure && sure - sLogN < RING && log_room(sLogN + 1)) {
        memcpy(sLog + (size_t)sLogN * 2 * PAD, sIn[0][sLogN % RING], PAD);
        memcpy(sLog + (size_t)sLogN * 2 * PAD + PAD, sIn[1][sLogN % RING], PAD);
        sLogN++;
    }
}

/* Blanks from `from` on, at most `most` of them, into `out` (at most `room` bytes); how many in *count. */
static int spec_encode(uint32_t from, uint32_t most, uint8_t *out, int room, uint32_t *count) {
    uint32_t t = from, stop = sLogN - from > most ? from + most : sLogN;
    int n = 0;
    while (t < stop) {
        const uint8_t *cur = sLog + (size_t)t * 2 * PAD, *prev = cur - 2 * PAD;
        int mask, need;
        if (t == from) {
            mask = 3;
        } else if (memcmp(cur, prev, 2 * PAD) == 0) {
            uint32_t r = 1;
            while (t + r < stop && r < 128 && memcmp(cur + (size_t)r * 2 * PAD, cur + ((size_t)r - 1) * 2 * PAD, 2 * PAD) == 0) {
                r++;
            }
            if (n + 1 > room) {
                break;
            }
            out[n++] = (uint8_t)(0x80 | (r - 1));
            t += r;
            continue;
        } else {
            mask = (memcmp(cur, prev, PAD) != 0) | (memcmp(cur + PAD, prev + PAD, PAD) != 0) << 1;
        }
        need = 1 + ((mask & 1) + (mask >> 1)) * PAD;
        if (n + need > room) {
            break;
        }
        out[n++] = (uint8_t)mask;
        if (mask & 1) {
            memcpy(out + n, cur, PAD);
            n += PAD;
        }
        if (mask & 2) {
            memcpy(out + n, cur + PAD, PAD);
            n += PAD;
        }
        t++;
    }
    *count = t - from;
    return n;
}

/* A T_SPEC_DATA packet: {first blank, blanks, blanks known, check values, bytes of blanks, 0}, the blanks, then
   the host's sure check values (blank, value: 12 bytes each) from the first not yet sent, as far as the packet's
   blanks go (one becomes sure only when the host has run its blank with both players' input: those of the newest
   blanks come with a later packet). A packet spans at most SPEC_NOTES check values' worth of blanks, so that
   the spectator can compare every one of them. */
enum { SPEC_NOTES = 16 };
static void spec_data(Watcher *w, uint64_t now) {
    uint8_t pkt[SPEC_HEAD + SPEC_PAYLOAD + SPEC_NOTES * 12];
    uint32_t head[8], count = 0, at;
    int len = spec_encode(w->next, SPEC_NOTES * SYNC_EVERY, pkt + SPEC_HEAD, SPEC_PAYLOAD, &count), notes = 0;

    if (w->noteNext < w->next - w->next % SYNC_EVERY) { /* (after a rewind: from the blanks it gets again) */
        w->noteNext = w->next - w->next % SYNC_EVERY;
    }
    for (at = w->noteNext; at < w->next + count && notes < SPEC_NOTES; at += SYNC_EVERY) {
        uint64_t v;
        if (at == 0) {
            continue;
        }
        if (!note_get(&sNotesSure, at, &v)) {
            break; /* (not sure yet on the host: in a later packet) */
        }
        memcpy(pkt + SPEC_HEAD + len + notes * 12, &at, 4);
        memcpy(pkt + SPEC_HEAD + len + notes * 12 + 4, &v, 8);
        notes++;
    }
    w->noteNext = at;
    head[0] = MAGIC;
    head[1] = T_SPEC_DATA;
    head[2] = w->next;
    head[3] = count;
    head[4] = sLogN;
    head[5] = (uint32_t)notes;
    head[6] = (uint32_t)len;
    head[7] = 0;
    memcpy(pkt, head, SPEC_HEAD);
    net_send(pkt, SPEC_HEAD + len + notes * 12, &w->addr);
    w->next += count;
    w->sentNs = now;
}

/* The host of a room code: the spectators the matchmaking service has told of (net_match.c, Match_Watchers). Each
   new one is let through this side's relay (if it holds one) and knocked at for ten seconds, so that this side's
   router lets its greeting in (as the host does for the other player). Called by the lobby and by spec_pump. */
enum { WATCH_KNOCK = 16 };
static struct sockaddr_in sKnock[WATCH_KNOCK];
static uint64_t sKnockUntil[WATCH_KNOCK], sKnockLast;
static int sKnockGen;

static void watch_service(void) {
    char addr[MATCH_WATCH_ADDRS][64];
    uint64_t now = SDL_GetTicksNS();
    int gen, n = Match_Watchers(addr, MATCH_WATCH_ADDRS, &gen), i, k;

    if (sSock < 0 || Match_SocketBusy()) {
        return;
    }
    if (gen != sKnockGen) {
        sKnockGen = gen;
        for (i = 0; i < n; i++) {
            struct sockaddr_in a;
            char text[64], *colon;
            int seen = strncmp(addr[i], "seen=", 5) == 0;
            memset(&a, 0, sizeof(a));
            a.sin_family = AF_INET;
            snprintf(text, sizeof(text), "%s", seen ? addr[i] + 5 : addr[i]);
            colon = seen ? NULL : strrchr(text, ':');
            if (colon != NULL) {
                *colon = '\0';
                a.sin_port = htons((uint16_t)atoi(colon + 1));
            }
            if (strncmp(text, "relay=", 6) == 0 || inet_pton(AF_INET, text, &a.sin_addr) != 1) {
                continue;
            }
            Relay_Permit(sSock, &a);
            if (seen || a.sin_port == 0) {
                continue;
            }
            for (k = 0; k < WATCH_KNOCK && !(sKnockUntil[k] != 0 && same_addr(&sKnock[k], &a)); k++) {
            }
            if (k == WATCH_KNOCK) { /* (a new one: in the first free place, or the oldest) */
                int pick = 0;
                for (k = 0; k < WATCH_KNOCK; k++) {
                    if (sKnockUntil[k] < sKnockUntil[pick]) {
                        pick = k;
                    }
                }
                k = pick;
                sKnock[k] = a;
            }
            sKnockUntil[k] = now + 10000000000ull;
        }
    }
    if (now - sKnockLast >= 200000000ull) {
        uint32_t punch[2] = {MAGIC, T_PUNCH};
        sKnockLast = now;
        for (k = 0; k < WATCH_KNOCK; k++) {
            if (sKnockUntil[k] > now) {
                net_send(punch, sizeof(punch), &sKnock[k]);
            }
        }
    }
}

/* The host: what is due to each spectator. Called with every look at the socket (receive), done at most every
   16 ms: a spectator that is live gets a packet every other blank or so, one with nothing new a packet every half
   second (to be heard), and those that are catching up SPEC_BURST packets every 16 ms between them all (about
   140 KB a second at the most, whatever their number: the host's line is the players' match first). */
static void spec_pump(void) {
    static uint64_t last;
    static int turn;
    uint64_t now = SDL_GetTicksNS();
    int i, k, budget = SPEC_BURST;

    if (!(sMode == 1 || Lobby_ServesSpectators()) || now - last < 16000000ull) {
        return;
    }
    if (now - last > 1000000000ull) { /* (this copy was away a while, loading: the spectators' silence says nothing) */
        for (i = 0; i < SPEC_MAX; i++) {
            sWatch[i].heardNs = now;
        }
    }
    last = now;
    if (sMode != 3) { /* (a lobby's owner that watches passes on what its host sent it) */
        spec_log_update();
    }
    if (sFromLobby) {
        watch_service(); /* (a room code: spectators the service has told of) */
    }
    turn++;
    for (k = 0; k < SPEC_MAX; k++) {
        Watcher *w = &sWatch[(turn + k) % SPEC_MAX];
        uint32_t behind;
        i = (turn + k) % SPEC_MAX;
        if (!w->on) {
            continue;
        }
        if (now > w->heardNs && now - w->heardNs > SPEC_QUIET_NS) {
            spec_drop(i, "stopped answering: no longer sent the match");
            continue;
        }
        if (now - w->sinceNs > 60000000000ull && sLogN - w->acked > SPEC_LAG_BLANKS) {
            spec_drop(i, "does not keep up (a minute behind): no longer sent the match");
            continue;
        }
        if (w->next > w->acked && now - w->movedNs > 500000000ull && now - w->rewoundNs > 500000000ull) {
            w->next = w->acked; /* nothing taken for half a second: from what it has, again */
            w->noteNext = w->acked - w->acked % SYNC_EVERY;
            w->rewoundNs = now;
        }
        behind = sLogN - w->next;
        if (behind == 0) {
            if (now - w->sentNs >= 500000000ull) {
                spec_data(w, now);
            }
        } else if (behind > 240) {
            while (budget > 0 && w->next < sLogN) {
                spec_data(w, now);
                budget--;
            }
        } else if (now - w->sentNs >= 30000000ull) {
            spec_data(w, now);
        }
    }
    if (sConnected && sMode != 3 && (sListDirty || (sWatchCount > 0 && now - sListSentNs > 2000000000ull))) {
        spec_list_send();
    }
}

static void spec_ack_send(int gap) {
    uint32_t ack[4] = {MAGIC, T_SPEC_ACK, sLogN, (uint32_t)gap};
    if (sLoss != 0 && (rand() % 100) < sLoss) {
        return; /* (testing: BT3_NET_LOSS) */
    }
    net_send(ack, sizeof(ack), &sPeer);
    sSpecAckNs = SDL_GetTicksNS();
}

extern int Port_SessionCan(void); /* gs/state.c */
static void spec_compare(uint32_t at) {
    uint64_t mine, theirs;
    if (!note_get(&sNotesOwn, at, &mine) || !note_get(&sNotesSure, at, &theirs)) {
        return;
    }
    sNotesOwn.has[at / SYNC_EVERY] = 2; /* (compared: not again) */
    sSpecCompared++;
    sSyncCompared++;
    if (mine == theirs) {
        return;
    }
    sSpecDiffered++;
    if (sSpecApartAt == 0) {
        sSpecApartAt = at;
        fprintf(stderr, "bt3: net: spectating: this game differs from the host's at blank %u (this copy %016llx, the host %016llx)\n", (unsigned)at,
                (unsigned long long)mine, (unsigned long long)theirs);
        if (sSpecResyncs < 1 && Port_SessionCan() && getenv("BT3_SPEC_NORESYNC") == NULL) {
            sSpecResyncs++;
            sSpecRejoin = 1; /* followed again from the start (Port_LobbyAuto), once */
            Port_UiNotice("Spectating: this screen no longer shows the players' fight (desync). Following the match again from the start...");
        } else {
            Port_UiNotice("Spectating: this screen no longer shows the players' fight (desync). The players' match is not affected.");
        }
    }
}

/* The spectator: blanks from the host. */
static void spec_take(const uint8_t *pkt, int n) {
    uint32_t h[6], t, end, k;
    uint8_t cur[2 * PAD];
    int i = SPEC_HEAD, stop;

    if (n < SPEC_HEAD) {
        return;
    }
    memcpy(h, pkt + 8, 24); /* first, blanks, known, check values, bytes of blanks, 0 */
    if (h[4] > (uint32_t)(n - SPEC_HEAD) || h[3] > SPEC_NOTES || SPEC_HEAD + h[4] + h[3] * 12 > (uint32_t)n) {
        return;
    }
    stop = SPEC_HEAD + (int)h[4];
    sSpecHead = h[2] > sSpecHead ? h[2] : sSpecHead;
    for (k = 0; k < h[3]; k++) { /* the host's check values: compared with this copy's as both are known */
        uint32_t at;
        uint64_t v, had;
        memcpy(&at, pkt + stop + k * 12, 4);
        memcpy(&v, pkt + stop + k * 12 + 4, 8);
        if (at != 0 && at % SYNC_EVERY == 0 && !note_get(&sNotesSure, at, &had)) {
            note_put(&sNotesSure, at, v);
            spec_compare(at);
        }
    }
    if (h[1] == 0) {
        return;
    }
    if (h[0] > sLogN) { /* a packet before it went missing: say so (at most every 50 ms) */
        uint64_t now = SDL_GetTicksNS();
        if (now - sSpecGapNs > 50000000ull) {
            sSpecGapNs = now;
            spec_ack_send(1);
        }
        return;
    }
    end = h[0] + h[1];
    for (t = h[0]; t < end && i < stop;) {
        uint8_t b = pkt[i++];
        uint32_t r = 1;
        if (b & 0x80) {
            if (t == h[0]) {
                return; /* (not a packet this program makes) */
            }
            r = (uint32_t)(b & 0x7F) + 1;
        } else {
            if ((t == h[0] && b != 3) || b == 0 || b > 3 || i + ((b & 1) + (b >> 1)) * PAD > stop) {
                return;
            }
            if (b & 1) {
                memcpy(cur, pkt + i, PAD);
                i += PAD;
            }
            if (b & 2) {
                memcpy(cur + PAD, pkt + i, PAD);
                i += PAD;
            }
        }
        for (k = 0; k < r && t < end; k++, t++) {
            if (t == sLogN) {
                if (!log_room(sLogN + 1)) {
                    return;
                }
                memcpy(sLog + (size_t)sLogN * 2 * PAD, cur, 2 * PAD);
                sLogN++;
            }
        }
    }
}

/* A packet of the spectators' kind. Returns 1 if it was for this copy. */
static int spec_packet(const uint8_t *pkt, int n, const struct sockaddr_in *from, uint32_t type) {
    int serving = sMode == 1 || Lobby_ServesSpectators(); /* (a lobby's owner passes the match on, whatever its part) */
    if (sMode == 3 && (same_addr(from, &sPeer) || !serving)) {
        if (!same_addr(from, &sPeer)) {
            return 0; /* (a spectator listens to the host only) */
        }
        if (type == T_SPEC_DATA && sLoss != 0 && (rand() % 100) < sLoss) {
            return 0; /* (testing: BT3_NET_LOSS drops what comes in too) */
        }
        sSpecHeardNs = SDL_GetTicksNS();
        if (type == T_SPEC_SETUP && n >= 44 + 2 * NAME_LEN && !sSpecSetup) {
            uint32_t s[9];
            memcpy(s, pkt + 8, 36);
            if (s[0] != SPEC_VERSION || s[1] != NET_VERSION) {
                sSpecNo = SPEC_NO_VERSION;
                return 1;
            }
            sDelay = (int)s[2] < 0 || (int)s[2] > 30 ? 2 : (int)s[2];
            sRules = s[3];
            sSeed = s[4];
            sOpts[0] = s[5];
            sOpts[1] = s[6];
            sSpecHead = s[8];
            memcpy(sNames[0], pkt + 44, NAME_LEN);
            memcpy(sNames[1], pkt + 44 + NAME_LEN, NAME_LEN);
            sNames[0][NAME_LEN - 1] = sNames[1][NAME_LEN - 1] = '\0';
            sSpecSetup = 1;
            sConnected = 1;
        } else if (type == T_SPEC_DATA && sSpecSetup) {
            spec_take(pkt, n);
        } else if (type == T_SPEC_WAIT) {
            sSpecWaits = 1;
        } else if (type == T_SPEC_NO && n >= 12) {
            memcpy(&sSpecNo, pkt + 8, 4);
            sSpecNo = sSpecNo == 0 ? SPEC_NO_VERSION : sSpecNo;
        } else if (type == T_SPEC_BYE) {
            sSpecEnded = 1;
        }
        return 1;
    }
    if (type == T_SPEC_HELLO && Lobby_Active() && !Lobby_IsMember(from)) {
        Lobby_Stranger(pkt, n, from, type); /* (a lobby's: told it is one, to join it) */
        return 1;
    }
    if (type == T_SPEC_HELLO) {
        spec_hello(pkt, n, from);
        return 1;
    }
    if (type == T_SPEC_LIST && (sMode == 2 || (sMode == 1 && Lobby_Active())) && sConnected && same_addr(from, &sPeer) && n >= 12) {
        uint32_t count;
        int i;
        int was = sWatchCount;
        memcpy(&count, pkt + 8, 4);
        sWatchCount = 0;
        for (i = 0; i < (int)count && i < SPEC_MAX && 12 + (i + 1) * NAME_LEN <= n; i++) {
            int k;
            memcpy(sWatchName[i], pkt + 12 + i * NAME_LEN, NAME_LEN);
            sWatchName[i][NAME_LEN - 1] = '\0';
            for (k = 0; sWatchName[i][k] != '\0'; k++) {
                if ((unsigned char)sWatchName[i][k] < 0x20 || sWatchName[i][k] == 0x7F) {
                    sWatchName[i][k] = '?';
                }
            }
            sWatchCount++;
        }
        if (sWatchCount != was) {
            fprintf(stderr, "bt3: net: %d watching this match%s%s\n", sWatchCount, sWatchCount > 0 ? ", the first " : "", sWatchCount > 0 ? sWatchName[0] : "");
        }
        return 1;
    }
    if (serving && (type == T_SPEC_ACK || type == T_SPEC_BYE)) {
        int i;
        for (i = 0; i < SPEC_MAX; i++) {
            Watcher *w = &sWatch[i];
            if (!w->on || !same_addr(&w->addr, from)) {
                continue;
            }
            w->heardNs = SDL_GetTicksNS();
            if (type == T_SPEC_BYE) {
                spec_drop(i, "left");
            } else if (n >= 16) {
                uint32_t v[2];
                memcpy(v, pkt + 8, 8);
                if (v[0] > w->acked && v[0] <= sLogN) {
                    w->acked = v[0];
                    w->movedNs = w->heardNs;
                }
                if (w->next < w->acked) {
                    w->next = w->acked;
                }
                if (v[1] != 0 && w->next > w->acked && w->heardNs - w->rewoundNs > 150000000ull) {
                    w->next = w->acked; /* it missed a packet: from what it has, again */
                    w->noteNext = w->acked - w->acked % SYNC_EVERY;
                    w->rewoundNs = w->heardNs;
                }
            }
            return 1;
        }
    }
    return 0;
}

/* The spectator's greeting, to `to` (the session's and the lobby's). */
static void spec_hello_send(const struct sockaddr_in *to, int asking) {
    uint32_t hello[8 + NAME_LEN / 4] = {MAGIC, T_SPEC_HELLO, SPEC_VERSION, NET_VERSION, 0, 0, 0};
    unsigned long long fp;
    if (fprint_mine(&fp)) {
        hello[4] = FP_MARK;
        hello[5] = (uint32_t)fp;
        hello[6] = (uint32_t)(fp >> 32);
    }
    memcpy(&hello[7], sMyName, NAME_LEN);
    hello[7 + NAME_LEN / 4] = (uint32_t)asking;
    net_send(hello, sizeof(hello), to);
}

static const char *spec_no_text(int why) {
    switch (why) {
    case SPEC_NO_DATA:
        return "The host's game data are not the same as yours (a modified disc image or mods on one side): you cannot watch this match.";
    case SPEC_NO_FULL:
        return "This match already has as many spectators as it can take (6).";
    case SPEC_NO_OFF:
        return "The host does not let anyone watch its matches.";
    case SPEC_NO_PLAIN:
        return "This match cannot be watched (it was not started from the online menus).";
    case SPEC_NO_PLAYER:
        return "That is the address of the player who joined, not of the host: spectators connect to the host.";
    case SPEC_NO_LOBBY:
        return "This match is a lobby's: join the lobby (its code, or its owner's address) to watch it.";
    default:
        return "The host's game is a different version: watching needs the same release as the host's.";
    }
}

static const char kSpecNoAnswer[] = "No answer from the host. Check the address and port. Watching a match needs a release newer than 0.1.38.7 on "
                                    "the host as well (an older host does not answer spectators).";

static void spec_tick(unsigned tick);

/* Takes in what has arrived. Returns 1 if anything did. */
static int receive(void) {
    uint8_t pkt[2048];
    struct sockaddr_in from;
    socklen_t fromLen = sizeof(from);
    int got = 0, n;

    queue_flush();
    if (sMode != 3) {
        chat_send();
    }
    while ((n = net_recv(pkt, (int)sizeof(pkt), &from)) >= 8) {
        uint32_t magic, type;
        memcpy(&magic, pkt, 4);
        memcpy(&type, pkt + 4, 4);
        if (magic != MAGIC) {
            continue;
        }
        if (type >= T_LOBBY_FIRST && type <= T_LOBBY_LAST) { /* (a lobby's: from its members or its owner, net_lobby.c) */
            Lobby_Packet(pkt, n, &from, type);
            continue;
        }
        if (type >= T_SPEC_HELLO && type <= T_SPEC_READY) { /* (spectators: from any address, see spec_packet) */
            got |= spec_packet(pkt, n, &from, type) && sMode == 3;
            continue;
        }
        if (type == T_HELLO && Lobby_ServesSpectators() && !same_addr(&from, &sPeer) && !Lobby_IsMember(&from)) {
            Lobby_Stranger(pkt, n, &from, type); /* (a lobby's owner in its match: someone knocking as for a match of two) */
            continue;
        }
        if (sMode == 3) {
            continue; /* (a spectator takes nothing else) */
        }
        if (sConnected && (from.sin_addr.s_addr != sPeer.sin_addr.s_addr || from.sin_port != sPeer.sin_port)) {
            continue; /* a match takes packets from the other player's address only: nobody else can end it or put buttons in */
        }
        got = 1;
        if (type == T_PING && n >= 12) { /* setting up: sent back as it came, for the round trip time */
            uint32_t pong[3] = {MAGIC, T_PONG, 0};
            memcpy(&pong[2], pkt + 8, 4);
            send_to_peer(pong, (int)sizeof(pong)); /* (through the test line's delay, like the input) */
        } else if (type == T_PONG && n >= 12) {
            uint32_t ts;
            int rtt;
            memcpy(&ts, pkt + 8, 4);
            rtt = (int)(now_ms() - ts);
            if (rtt >= 0 && rtt < 5000 && (sSetupRtt < 0 || rtt < sSetupRtt)) {
                sSetupRtt = rtt;
            }
        } else if (type == T_CONFIG && sMode == 2 && n >= 16) { /* the host's choices, made after it measured the line */
            uint32_t v[2], ack[2] = {MAGIC, T_CONFIG_ACK};
            memcpy(v, pkt + 8, 8);
            sCfgDelay = (int)v[0];
            sCfgRoll = (int)v[1];
            if (n >= 24) {
                memcpy(&sRules, pkt + 20, 4);
            }
            if (n >= 24 + NAME_LEN) {
                memcpy(sNames[0], pkt + 24, NAME_LEN);
                sNames[0][NAME_LEN - 1] = '\0';
            }
            if (n >= 28 + NAME_LEN) {
                opts_take(0, pkt + 24 + NAME_LEN);
            }
            if (n >= 32 + NAME_LEN) {
                memcpy(&sSeed, pkt + 28 + NAME_LEN, 4);
            }
            sCfgGot = 2;
            net_send(ack, sizeof(ack), &from);
        } else if (type == T_CONFIG_ACK && sMode == 1) {
            sCfgAcked = 1;
        } else if (type == T_CHAT && sConnected && n >= 16) { /* (from the other player's address only: above) */
            uint32_t seq, len;
            memcpy(&seq, pkt + 8, 4);
            memcpy(&len, pkt + 12, 4);
            if (len <= CHAT_TEXT && len <= (uint32_t)(n - 16)) {
                PortChat_Heard(seq, (const char *)pkt + 16, (int)len);
            }
        } else if (type == T_BYE && sConnected) {
            uint32_t why = 0;
            if (n >= 12) {
                memcpy(&why, pkt + 8, 4);
            }
            if (sGone < 3) { /* (a lobby's own end, said first, stays what the screen says) */
                sGone = why == BYE_APART ? 2 : 1;
                sByeHeard = why;
            }
        } else if (type == T_HELLO && sMode == 1 && !(n >= 12 && memcmp(pkt + 8, &kVersion, 4) == 0)) {
            static int said;
            if (!said++) {
                fprintf(stderr, "bt3: net: a copy of another version tried to join; both players need the same release\n");
            }
        } else if (type == T_HELLO && sMode == 1 && sFromLobby && n < 12 + NAME_LEN) {
            /* a greeting of the other side's lobby, still on its way or sent again because this side's answers
               were lost: answered as the lobby did, so that the other side starts its session too */
            uint32_t ack[3] = {MAGIC, T_HELLO_ACK, NET_VERSION};
            net_send(ack, sizeof(ack), &from);
        } else if (type == T_HELLO && sMode == 1) {
            uint32_t ack[8 + NAME_LEN / 4] = {MAGIC, T_HELLO_ACK, (uint32_t)sDelay, (uint32_t)sRollMax, NET_VERSION, sRules};
            ack[7 + NAME_LEN / 4] = sSeed;
            memcpy(&ack[6], sMyName, NAME_LEN);
            ack[6 + NAME_LEN / 4] = sOpts[0];
            if (n >= 12 + NAME_LEN) { /* the other player's name came with the greeting */
                memcpy(sNames[1], pkt + 12, NAME_LEN);
                sNames[1][NAME_LEN - 1] = '\0';
            }
            if (n >= 16 + NAME_LEN) {
                opts_take(1, pkt + 12 + NAME_LEN);
            }
            {   /* (does the other copy know the 120% pace? if not, the match is at the game's own) */
                uint32_t cap = 0;
                if (n >= 20 + NAME_LEN) {
                    memcpy(&cap, pkt + 16 + NAME_LEN, 4);
                }
                if ((cap & 0xFFFF0000u) != CAP_MARK) {
                    cap = 0;
                }
                if (!(cap & 2)) { /* does not know the number: 120% if it knows that and it is that, else 100% */
                    sRules &= ~(0xFFu << RULE_SPEED_SHIFT);
                }
                if (!(cap & 1)) {
                    sRules &= ~RULE_FAST;
                }
                ack[5] = sRules;
            }
            memcpy(sNames[0], sMyName, NAME_LEN);
            sPeer = from; /* the host learns the other side's address from its greeting */
            sConnected = 1;
            net_send(ack, sizeof(ack), &sPeer);
        } else if (type == T_HELLO_ACK && sMode == 2 && sFromLobby && n < 20) {
            /* an answer to the lobby's greeting, still in the socket the session took over: nothing to do */
        } else if (type == T_HELLO_ACK && sMode == 2) {
            if (!(n >= 20 && memcmp(pkt + 16, &kVersion, 4) == 0)) {
                sVersionBad = 1;
            } else if (!sConnected) {
                uint32_t v[2];
                sPeer = from; /* (a lobby's match: the one of the host's two addresses that answered) */
                memcpy(v, pkt + 8, 8);
                sCfgDelay = (int)v[0];
                sCfgRoll = (int)v[1];
                if (n >= 24) {
                    memcpy(&sRules, pkt + 20, 4);
                }
                if (n >= 24 + NAME_LEN) {
                    memcpy(sNames[0], pkt + 24, NAME_LEN);
                    sNames[0][NAME_LEN - 1] = '\0';
                }
                if (n >= 28 + NAME_LEN) {
                    opts_take(0, pkt + 24 + NAME_LEN);
                }
                if (n >= 32 + NAME_LEN) {
                    memcpy(&sSeed, pkt + 28 + NAME_LEN, 4);
                }
                memcpy(sNames[1], sMyName, NAME_LEN);
                sCfgGot = 1;
                sConnected = 1;
            }
        } else if (type == T_FPRINT) {
            sDataBad |= fprint_differs(pkt, n);
        } else if (type == T_ARRIVED && sConnected && n >= 16) {
            uint32_t v[2];
            memcpy(v, pkt + 8, 8);
            sTheirArrival = v[0];
            if (v[1] == 0 && sMyArrival != 0) {
                uint32_t answer[4] = {MAGIC, T_ARRIVED, sMyArrival, 1};
                send_to_peer(answer, (int)sizeof(answer));
            }
        } else if (type == T_INPUT && n >= IN_HEAD && (sConnected || sMode == 1)) { /* (the joining side: not before the host's answer) */
            uint32_t base, count, i, other = (uint32_t)!sMe;
            {
                uint64_t at = SDL_GetTicksNS();
                if (sInLastNs != 0 && at - sInLastNs > sInGapNs) {
                    sInGapNs = at - sInLastNs;
                }
                sInLastNs = at;
                sInPkts++;
            }
            memcpy(&base, pkt + 8, 4);
            memcpy(&count, pkt + 12, 4);
            memcpy(&sTheirAhead, pkt + 16, 4);
            if (sMode == 1 && !sConnected) {
                sPeer = from;
            }
            {
                uint32_t at;
                memcpy(&at, pkt + 32, 4);
                if (at != 0) { /* the other copy's check value for that blank: compared when this copy is sure of it too */
                    SyncNote *o = &sSyncTheirs[at / SYNC_EVERY % SYNC_SLOTS];
                    o->tick = at;
                    memcpy(&o->value, pkt + 36, 8);
                }
            }
            sConnected = 1; /* (an input packet says the greeting got through) */
            {
                uint32_t ts, echo, hold, now = now_ms();
                memcpy(&ts, pkt + 20, 4);
                memcpy(&echo, pkt + 24, 4);
                memcpy(&hold, pkt + 28, 4);
                sEchoTs = ts;
                sEchoAtMs = now;
                if (echo != 0 && now - echo - hold < 5000u) { /* the round trip: there and back, less their holding time */
                    /* The smallest of the last 64: a packet waits in the socket until the next blank looks, on both
                       sides, which adds up to two blanks to a single measurement and nothing to the best one. */
                    static int ring[64], at, filled;
                    int rtt = (int)(now - echo - hold), k, best;
                    ring[at++ & 63] = rtt;
                    filled = filled < 64 ? filled + 1 : 64;
                    best = ring[0];
                    for (k = 1; k < filled; k++) {
                        best = ring[k] < best ? ring[k] : best;
                    }
                    sPingMs = best;
                }
            }
            for (i = 0; i < count && IN_HEAD + (i + 1) * PAD <= (uint32_t)n; i++) {
                if (base + i >= sHave[other]) {
                    if (base + i > sHave[other]) {
                        break; /* a gap: wait for a packet that covers it */
                    }
                    memcpy(sIn[other][(base + i) % RING], pkt + IN_HEAD + i * PAD, PAD);
                    sHave[other] = base + i + 1;
                }
            }
        }
    }
    if (sMode == 1 || Lobby_ServesSpectators()) {
        spec_pump();
    }
    Lobby_Tick();
    return got;
}

/* Testing: this copy behaves like a weak machine (real time only; nothing of the game's state may follow from it).
     BT3_TEST_SLOW_READ=<ms>    every file read of the game takes that long more (what = 0)
     BT3_TEST_SLOW_START=<ms>   that long between the connection and the session's first blank (what = 1)
     BT3_TEST_SLOW_BLANK=<ms>   every blank of a match takes that long more (what = 2) */
void Port_TestSlow(int what, int amount) {
    static int ms[3] = {-1, -1, -1};
    (void)amount;
    if (ms[0] < 0) {
        ms[0] = getenv("BT3_TEST_SLOW_READ") != NULL ? atoi(getenv("BT3_TEST_SLOW_READ")) : 0;
        ms[1] = getenv("BT3_TEST_SLOW_START") != NULL ? atoi(getenv("BT3_TEST_SLOW_START")) : 0;
        ms[2] = getenv("BT3_TEST_SLOW_BLANK") != NULL ? atoi(getenv("BT3_TEST_SLOW_BLANK")) : 0;
    }
    if (what >= 0 && what < 3 && ms[what] > 0) {
        SDL_Delay((Uint32)ms[what]);
    }
}

static int sSession; /* a session started from Dragon Net Battle (below), not a plain connected run */
static int sArrived; /* its start-up has reached the character select */
static uint32_t sStartedMs; /* when the two were connected (for the log) */

/* Before connecting: this game's gameplay fingerprint must be known (it is sent with the greetings, and a copy
   that connected without one was let in unchecked). With its cache it is a matter of seconds after the start;
   meanwhile the session holds its picture with a line. */
static void fp_wait(void) {
    uint64_t t0 = SDL_GetTicksNS();
    int said = 0;
    while (!fp_known()) {
        if (!said) {
            said = 1;
            fprintf(stderr, "bt3: net: this game's gameplay data are still being checked: waiting for the fingerprint before connecting\n");
        }
        if (sSession) {
            Port_UiBanner("Checking your game data...", 0);
            Gs_HoldFrame();
        }
        SDL_Delay(10);
    }
    if (said) {
        fprintf(stderr, "bt3: net: the gameplay fingerprint is known after %u ms: connecting\n", (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull));
    }
}

/* Connects: role 1 hosts on `port`, role 2 joins `join` ("address:port"), role 3 watches the match hosted at `join`
   (a spectator). Waits until the other side is there. */
static void net_start(int role, const char *host, const char *join) {
    struct sockaddr_in local;
    uint64_t t0, last = 0;
    uint32_t i;

    fp_wait();
    sMode = role;
    sConnected = 0;
    sTick = 0;
    memset(sIn, 0, sizeof(sIn));
    memset(sHave, 0, sizeof(sHave)); /* (a second session in one run starts as clean as the first) */
    PortChat_Reset();
    sWaitNs = sWaits = 0;
    {   /* spectators: nothing of the last session's */
        int i;
        for (i = 0; i < SPEC_MAX; i++) {
            sWatch[i].on = 0;
        }
        sWatchCount = sListDirty = 0;
        sLogN = 0;
        for (i = 0; i < 2; i++) {
            NoteLog *l = i == 0 ? &sNotesSure : &sNotesOwn;
            if (l->has != NULL) {
                memset(l->has, 0, l->cap);
            }
        }
        sSpecOpen = sSpecSetup = sSpecWaits = sSpecNo = sSpecEnded = sSpecSkip = sSpecNoticed = sSpecLeaveAsked = sSpecRejoin = 0;
        sSpecLead = SPEC_LEAD_START;
        sSpecLeadSince = sSpecLeadLog = 0;
        sSpecNudge = 0;
        sSpecHead = 0;
        sSpecApartAt = 0;
        sSpecCompared = sSpecDiffered = sSpecSkipped = 0;
        sSpecHeardNs = sSpecAckNs = sSpecGapNs = sSpecDrawNs = 0;
        if (role == 3) {
            snprintf(sSpecTarget, sizeof(sSpecTarget), "%s", join);
        }
    }
    sFromLobby = sHandSock >= 0;
    if (sFromLobby) {
        sSock = sHandSock;
        sHandSock = -1;
    } else {
#ifdef _WIN32
        WSADATA w;
        u_long on = 1;
        WSAStartup(MAKEWORD(2, 2), &w);
        sSock = (int)socket(AF_INET, SOCK_DGRAM, 0);
        ioctlsocket(sSock, FIONBIO, &on);
#else
        sSock = socket(AF_INET, SOCK_DGRAM, 0);
        fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
#endif
    }
    sMe = sMode == 3 ? 0 : sMode - 1; /* (a spectator sees the match as the host does) */
    if (getenv("BT3_NET_LOCALPORT") != NULL && sCodeLocalPort == 0) { /* (across the restart into the session) */
        sCodeLocalPort = atoi(getenv("BT3_NET_LOCALPORT"));
    }
    if (getenv("BT3_NET_PUNCH") != NULL && !sCodePunchSet) {
        char text[64], *colon;
        snprintf(text, sizeof(text), "%s", getenv("BT3_NET_PUNCH"));
        colon = strrchr(text, ':');
        if (colon != NULL) {
            *colon = '\0';
            memset(&sCodePunch, 0, sizeof(sCodePunch));
            sCodePunch.sin_family = AF_INET;
            sCodePunch.sin_port = htons((uint16_t)atoi(colon + 1));
            sCodePunchSet = inet_pton(AF_INET, text, &sCodePunch.sin_addr) == 1;
        }
    }
    if (getenv("BT3_NET_NAME") != NULL) { /* (across the restart into the session) */
        Port_NetNameSet(getenv("BT3_NET_NAME"));
    }
    memset(sNames, 0, sizeof(sNames));
    memcpy(sNames[sMe], sMyName, NAME_LEN);
    memset(sOpts, 0, sizeof(sOpts));
    if (sMode != 3) {
        sOpts[sMe] = own_options();
    } else {
        sNames[0][0] = '\0'; /* (both names are the host's word) */
    }
    if (getenv("BT3_NET_RULES") != NULL) { /* (the host's, across the restart into the session, or for a test) */
        sRules = (uint32_t)strtoul(getenv("BT3_NET_RULES"), NULL, 0);
    }
    if (getenv("BT3_NET_SPEED") != NULL) { /* testing: 120 or 100 */
        Port_NetSpeedSet(atoi(getenv("BT3_NET_SPEED")));
    }
    sAutoDelay = getenv("BT3_NET_DELAY") != NULL ? strcmp(getenv("BT3_NET_DELAY"), "auto") == 0 : sOptAuto;
    sDelay = getenv("BT3_NET_DELAY") != NULL && !sAutoDelay ? atoi(getenv("BT3_NET_DELAY")) : sOptDelay >= 0 ? sOptDelay : 2;
    sSetupRtt = -1;
    sCfgAcked = 0;
    if (sDelay < 0) { sDelay = 0; }
    if (sDelay > 30) { sDelay = 30; }
    sCfgGot = 0;
    sGone = 0;
    sGoneNote[0] = '\0';
    sVersionBad = 0;
    sDataBad = 0;
    sFpHeard = 0;
    sEchoTs = 0;
    sPingMs = -1;
    sSecRoll = sSecRollTicks = sSecWaits = sSecWaitMs = sSecTicks = 0;
    memset(sShown, 0, sizeof(sShown));
    sApartAt = 0;
    sApartCount = 0;
    sInPkts = sWaitNotes = 0;
    sInLastNs = sInGapNs = sSecWaitMaxNs = 0;
    sSecWaitWhy = 0;
    sLoss = getenv("BT3_NET_LOSS") != NULL ? atoi(getenv("BT3_NET_LOSS")) : 0;
    sLagMs = getenv("BT3_NET_LAG") != NULL ? atoi(getenv("BT3_NET_LAG")) : 0;
    sLatencyMs = getenv("BT3_NET_LATENCY") != NULL ? atoi(getenv("BT3_NET_LATENCY")) : 0;
    sQueueHead = sQueueTail = 0; /* (what the test line held back from a session before is not this one's: a lobby's
                                    next match goes on with the same socket, perhaps to another player) */
    /* BT3_NET_ROLLBACK=<n>: the game does not wait for the other player's input; it goes on with a guess (what
       they held last) for up to n blanks and, when the real input differs, goes back and runs those blanks again
       (roll_tick). Needs the roll ring of gs/state.c (the 64-bit programs); 0 or unset: wait, as before. */
    sRollMax = !Port_RollCan() ? 0 : getenv("BT3_NET_ROLLBACK") != NULL ? atoi(getenv("BT3_NET_ROLLBACK")) : sOptRoll >= 0 ? sOptRoll : 0;
    if (sRollMax < 0) { sRollMax = 0; }
    if (sRollMax > 30) { sRollMax = 30; }
    sChecked = sLive = 0;
    sResim = sRollBegun = 0;
    memset(sSyncMine, 0, sizeof(sSyncMine));
    memset(sSyncTheirs, 0, sizeof(sSyncTheirs));
    sSyncOutTick = 0;
    sSyncOutValue = 0;
    sByeWhy = 0;
    sByeHeard = 0;
    sByeSent = 0;
    {
        static int armed;
        if (!armed) {
            armed = 1;
            atexit(bye_at_exit);
        }
    }
    sTheirAhead = 0;
    sBalance = 0;
    sRollbacks = sRollTicks = sStalls = 0;
    if (getenv("BT3_NET_SCRIPT") != NULL) {
        sScript = fopen(getenv("BT3_NET_SCRIPT"), "rb");
    }
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    memset(&sPeer, 0, sizeof(sPeer));
    sPeer.sin_family = AF_INET;
    sSeed = 0;
    if (sMode == 1) {
        seed_draw();
        local.sin_port = htons((uint16_t)atoi(host));
        if (!sFromLobby && bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0) {
            fprintf(stderr, "bt3: net: cannot use port %s\n", host);
            exit(2);
        }
        fprintf(stderr, "bt3: net: hosting on port %s (player 1), waiting for the other player...\n", host);
    } else {
        char addr[128];
        char *colon;
        snprintf(addr, sizeof(addr), "%s", join);
        colon = strrchr(addr, ':');
        if (colon == NULL) {
            fprintf(stderr, "bt3: net: BT3_NET_JOIN wants <address>:<port>\n");
            exit(2);
        }
        *colon = '\0';
        sPeer.sin_port = htons((uint16_t)atoi(colon + 1));
        if (inet_pton(AF_INET, addr, &sPeer.sin_addr) != 1) {
            struct hostent *he = gethostbyname(addr);
            if (he == NULL) {
                fprintf(stderr, "bt3: net: unknown address %s\n", addr);
                if (sSession) {
                    Port_UiNotice("That address is not known.");
                    Port_NetLeave();
                }
                exit(2);
            }
            memcpy(&sPeer.sin_addr, he->h_addr_list[0], sizeof(sPeer.sin_addr));
        }
        if (sCodeLocalPort != 0 && !sFromLobby) {
            /* a match found with a room code: from the port the lobby used, so that the routers on the way keep
               taking this for the same conversation */
            local.sin_port = htons((uint16_t)sCodeLocalPort);
            bind(sSock, (struct sockaddr *)&local, sizeof(local));
        }
        /* The address is only printed when the player typed it. One that came from the matchmaking service (a
           room code, a quick match) is the other player's, and logs get pasted into bug reports. */
        if (sMode == 3 && Lobby_Active()) {
            fprintf(stderr, "bt3: net: watching the lobby's match (a spectator)...\n");
        } else if (sMode == 3) {
            fprintf(stderr, "bt3: net: watching the match of %s (a spectator)...\n", sCodeLocalPort != 0 ? "the host found by the matchmaking service" : join);
        } else if (Lobby_Active()) {
            fprintf(stderr, "bt3: net: joining the lobby's match (player 2)...\n");
        } else if (sCodeLocalPort != 0) {
            fprintf(stderr, "bt3: net: joining the host found by the matchmaking service (player 2)...\n");
        } else {
            fprintf(stderr, "bt3: net: joining %s (player 2)...\n", join);
        }
    }
    t0 = SDL_GetTicksNS();
    while (!sConnected) {
        uint64_t now = SDL_GetTicksNS();
        if (sMode == 1 && sCodePunchSet && now - last > 100000000ull) {
            uint32_t punch[2] = {MAGIC, T_PUNCH}; /* (room codes: keeps this side's router open for the one who joins) */
            net_send(punch, sizeof(punch), &sCodePunch);
            if (sCodePunch2.sin_port != 0) {
                net_send(punch, sizeof(punch), &sCodePunch2);
            }
            last = now;
        }
        if (sMode == 3) {
            if (now - last > 200000000ull) {
                spec_hello_send(&sPeer, 0);
                last = now;
            }
            receive();
            if (sSpecWaits && !sSpecSetup) {
                Port_UiBanner("The host's match has not begun yet. Waiting for it...", 0);
            }
            if (sSession) {
                Gs_HoldFrame();
            }
            if (sGone >= 3 && sSession) {
                gone(0);
            }
            if (sSpecNo != 0 || sSpecEnded || (!sSpecWaits && now - t0 > SPEC_ASK_NS) || now - t0 > 120000000000ull) {
                const char *why = sSpecNo != 0 ? spec_no_text(sSpecNo) : sSpecEnded ? "The match has ended." : sSpecWaits ? "The host's match did not begin in two minutes." : kSpecNoAnswer;
                fprintf(stderr, "bt3: net: spectating: %s\n", why);
                Port_UiBanner(NULL, 0);
                Port_UiNotice(why);
                if (sSession) {
                    Port_NetLeave();
                }
                exit(2);
            }
            SDL_Delay(2);
            continue;
        }
        if (sMode == 2 && now - last > 100000000ull) {
            uint32_t hello[5 + NAME_LEN / 4] = {MAGIC, T_HELLO, NET_VERSION};
            memcpy(&hello[3], sMyName, NAME_LEN);
            hello[3 + NAME_LEN / 4] = sOpts[1];
            hello[4 + NAME_LEN / 4] = CAP_MARK | 3;
            fprint_send(&sPeer);
            net_send(hello, sizeof(hello), &sPeer);
            if (sJoinAlt.sin_port != 0) {
                fprint_send(&sJoinAlt);
                net_send(hello, sizeof(hello), &sJoinAlt);
            }
            last = now;
        }
        receive();
        session_hold();
        if (sGone >= 3 && sSession) {
            gone(0); /* (a lobby's match that ended before it began: back to the lobby) */
        }
        if (sVersionBad) {
            fprintf(stderr, "bt3: net: the other player's game is another version; both need the same release\n");
            Port_UiNotice("The other player's game is a different version.");
            if (sSession) {
                Port_NetLeave();
            }
            exit(2);
        }
        SDL_Delay(2);
        if (now - t0 > 120000000000ull) {
            fprintf(stderr, "bt3: net: nobody answered in two minutes\n");
            if (sSession) {
                Port_UiNotice("Nobody answered in two minutes.");
                Port_NetLeave();
            }
            exit(2);
        }
    }
    /* Setting up. The host measures the round trip (a dozen pings, the smallest counts), chooses the input delay
       from it if that is automatic, and tells the other side its choices until that side has them; the other
       side answers the pings and waits for the choices. */
    if (sMode == 3) {
        Port_UiBanner(NULL, 0);
    } else if (sMode == 1) {
        uint64_t start = SDL_GetTicksNS(), lastPing = 0, lastCfg = 0;
        int pings = 0;
        while (SDL_GetTicksNS() - start < 400000000ull) {
            uint64_t now = SDL_GetTicksNS();
            if (pings < 12 && now - lastPing >= 25000000ull) {
                uint32_t ping[3] = {MAGIC, T_PING, now_ms()};
                send_to_peer(ping, (int)sizeof(ping));
                fprint_send(&sPeer);
                lastPing = now;
                pings++;
            }
            receive();
            session_hold();
            if (sGone >= 3 && sSession) {
                gone(0);
            }
            SDL_Delay(1);
        }
        if (sAutoDelay) {
            sDelay = auto_delay(sSetupRtt);
        }
        fprintf(stderr, "bt3: net: round trip %d ms%s\n", sSetupRtt, sAutoDelay ? " (the input delay is chosen from it)" : "");
        start = SDL_GetTicksNS();
        while (!sCfgAcked && SDL_GetTicksNS() - start < 3000000000ull) {
            uint64_t now = SDL_GetTicksNS();
            if (now - lastCfg >= 50000000ull) {
                uint32_t cfg[8 + NAME_LEN / 4] = {MAGIC, T_CONFIG, (uint32_t)sDelay, (uint32_t)sRollMax, NET_VERSION, sRules};
                cfg[7 + NAME_LEN / 4] = sSeed;
                memcpy(&cfg[6], sMyName, NAME_LEN);
                cfg[6 + NAME_LEN / 4] = sOpts[0];
                net_send(cfg, sizeof(cfg), &sPeer);
                fprint_send(&sPeer); /* (again with each: the other side refuses a match it had none for, FP_PEER_REQUIRED) */
                lastCfg = now;
            }
            receive();
            session_hold();
            if (sGone >= 3 && sSession) {
                gone(0);
            }
            SDL_Delay(1);
        }
    } else {
        uint64_t start = SDL_GetTicksNS(), lastFp = 0;
        while (sCfgGot != 2 && SDL_GetTicksNS() - start < 5000000000ull) {
            if (SDL_GetTicksNS() - lastFp >= 50000000ull) {
                fprint_send(&sPeer);
                lastFp = SDL_GetTicksNS();
            }
            receive();
            session_hold();
            if (sGone >= 3 && sSession) {
                gone(0);
            }
            SDL_Delay(1);
        }
    }
    if (sMode == 2 && sCfgGot) { /* the host's choices, unless this side was started with its own */
        if ((getenv("BT3_NET_DELAY") == NULL || sAutoDelay) && sCfgDelay >= 0 && sCfgDelay <= 30) {
            sDelay = sCfgDelay;
        }
        if (getenv("BT3_NET_ROLLBACK") == NULL && sOptRoll < 0 && sCfgRoll >= 0 && sCfgRoll <= 30) {
            sRollMax = Port_RollCan() ? sCfgRoll : 0;
        }
    }
    if (sMode != 3 && !sDataBad && !sFpHeard && fp_required()) {
        /* none has come: given a second more (it travels with the greetings, the pings and the host's choices, so
           only a copy that sends none at all should get here), then refused */
        uint64_t start = SDL_GetTicksNS(), lastFp = 0;
        while (!sFpHeard && SDL_GetTicksNS() - start < 1000000000ull) {
            if (SDL_GetTicksNS() - lastFp >= 50000000ull) {
                fprint_send(&sPeer);
                lastFp = SDL_GetTicksNS();
            }
            receive();
            session_hold();
            SDL_Delay(1);
        }
        if (!sFpHeard) {
            fprintf(stderr, "bt3: net: the other player's game sent no gameplay fingerprint: no match (an older release)\n");
            Port_UiNotice(kDataUnsaid);
            if (sSession) {
                Port_NetLeave();
            }
            exit(2);
        }
    }
    if (sDataBad) {
        Port_UiNotice(kDataDiffer);
        if (sSession) {
            Port_NetLeave();
        }
        exit(2);
    }
    /* the blanks before any input can have arrived (0 .. delay) are idle for both players */
    for (i = 0; i <= (uint32_t)sDelay; i++) {
        memcpy(sIn[0][i], kIdle, PAD);
        memcpy(sIn[1][i], kIdle, PAD);
    }
    sHave[0] = sHave[1] = (uint32_t)sDelay + 1;
    if (sMode == 3) {
        fprintf(stderr, "bt3: net: spectating \"%s\" vs \"%s\": the host has %u blanks of the match; game speed %d%%\n", sNames[0], sNames[1], (unsigned)sSpecHead,
                rules_speed());
        sRollMax = 0;
        sStartedMs = now_ms();
        spec_ack_send(0);
        sSpecOpen = Lobby_ServesSpectators(); /* (a lobby's owner that watches: it passes the match on from here) */
        return;
    }
    /* (the host: from here its choices are final, and spectators are let in; a lobby's owner that joined passes the
       match on to the lobby's spectators) */
    sSpecOpen = sMode == 1 || Lobby_ServesSpectators();
    fprintf(stderr, "bt3: net: connected%s; input delay %d blanks, %s\n", sFromLobby && Port_LobbyRelayed() ? " through the relay" : sFromLobby ? " directly" : "", sDelay,
            sRollMax > 0 ? "rollback" : "waiting for each other");
    fprintf(stderr, "bt3: net: game speed %d%%\n", rules_speed());
    if (sOpts[0] != 0 && sOpts[1] != 0) {
        fprintf(stderr, "bt3: net: each player's own options: player 1 camera %u shake %u, player 2 camera %u shake %u\n", (unsigned)(sOpts[0] & 0xFF),
                (unsigned)(sOpts[0] >> 8 & 0xFF), (unsigned)(sOpts[1] & 0xFF), (unsigned)(sOpts[1] >> 8 & 0xFF));
    } else {
        fprintf(stderr, "bt3: net: the other copy does not send its player's options (0.1.25 or earlier): both sides use the defaults\n");
    }
    if (sRollMax > 0) {
        fprintf(stderr, "bt3: net: rollback of up to %d blanks\n", sRollMax);
    }
    sStartedMs = now_ms();
    Port_TestSlow(1, 0);
}

int Port_NetActive(void);

/* The voice language the player chose in the game's options, read from their own save (bit 0 of the flags word at
   0x1608: set = the first choice of the menu, which is what a new save has; clear = the second voice set). An
   online match starts from an empty save on both sides, so both compute with the default; this choice is kept
   aside for what this copy plays (BT3_NET_VOICE=alt; snd_adx.c, snd_se.c). 1 = the second set. */
static int own_voice_alt(void) {
    const char *root = (getenv)("BT3_SAVES") != NULL ? (getenv)("BT3_SAVES") : "saves"; /* (part viewfix: the C library's: a session changes it) */
    char path[600];
    unsigned char w[4];
    FILE *fp;
    int alt = 0;

    snprintf(path, sizeof(path), "%s/card1/BASLUS-21678DBZT3/BASLUS-21678DBZT3", root);
    fp = fopen(path, "rb");
    if (fp != NULL) {
        if (fseek(fp, 0x1608, SEEK_SET) == 0 && fread(w, 1, 4, fp) == 4) {
            alt = !(w[0] & 1);
        }
        fclose(fp);
    }
    return alt;
}

/* Whether this copy plays the second voice set in the online match it is in (the player's own choice, above). */
static int sVoiceAlt = -1; /* 1 the second set, 0 the default; -1 not decided (then BT3_NET_VOICE says, once) */

int Port_NetVoiceAlt(void) {
    /* (Not asked of the environment every time: the port's getenv remembers its first answer at each place it is
       called from (gs_internal.h), and a match that begins without the program starting again sets the variable
       after that first look. Found on Windows, 2026-10-09: the choice was never seen. The match's start sets
       sVoiceAlt itself; the variable is for the program that starts again as the session, and for tests.) */
    if (sVoiceAlt < 0) {
        const char *v = getenv("BT3_NET_VOICE");
        sVoiceAlt = v != NULL && strcmp(v, "alt") == 0;
    }
    return Port_NetActive() && sVoiceAlt == 1;
}

/* The players' names (the lobby window's "Player name"), for the line under each side's gauges: this copy's own
   goes out with its greeting (T_HELLO, the one who joins) or its answer and choices (T_HELLO_ACK, T_CONFIG, the
   host), 20 bytes after the words those packets had. */

/* The name of the player of side 0 or 1 in the match this copy is in ("" if it is not known). */
const char *Port_NetName(int player) {
    return Port_NetActive() && (player == 0 || player == 1) ? sNames[player] : "";
}

/* Whether this copy shows the two sides of the fight's HUD in each other's places: the player who joined is side 1,
   and with this their own gauges are on the left, as the host's are for the host. Setting net_hud_own (on by
   default); BT3_HUD_SWAP=1 the same without a connection, for looking at it. Only this copy's picture changes. */
int Port_HudSwap(void) {
    static int forced = -1, pref = -1;
    extern int Port_Setting(const char *name, int def);
    if (forced < 0) {
        forced = getenv("BT3_HUD_SWAP") != NULL ? atoi(getenv("BT3_HUD_SWAP")) != 0 : 0;
        pref = Port_Setting("net_hud_own", 1) != 0;
    }
    /* (integration 10, the owner's report on slot 1's view) A Tag Team fight of 4 fighters already puts each view's
       OWN fighter on the left panel (side 0) and its target on the right (hud_a.c Hud_PortBankFighter, the owner's rule of
       playtest 2026-11-09i): swapping on top of that put slot 1's own gauges on the right and drew his partner's mini
       HUD mirrored towards the middle (slots 0, 2 and 3 never swap). So no swap there; the 2-copy 1 vs 1 keeps it. */
    {
        extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterCount(void);
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
            return 0;
        }
    }
    return forced || (pref && Port_NetActive() && sMe == 1);
}

/* Which player this copy plays in an online match (0 the host, 1 the one who joined; in a session of 4 copies its
   slot 0..3, below). */
int Port_NetMe(void) {
    return sMe;
}

/* ---------------------------------------------------------------------------------------------------------------
 * (part 186) A session of 4 copies on one machine, for the online 2 vs 2 (testing; ONLINE_4COPIES_RECON.md, "parte 186").
 *
 *   BT3_NET_PEERS=4          four copies instead of two (any other value is refused)
 *   BT3_NET_SLOT=<k>         this copy's slot 0..3: 0 / 1 the leaders of team A / B, 2 / 3 their partners (the Tag Team's
 *                            numbering, the parallel select's TS_PAR_M(q)). Its player is ALWAYS the local player 1 (the
 *                            keyboard and the controller of padslot_p1), whatever the slot: the slot is given here (later
 *                            by the lobby), never by choosing controller 2, 3 or 4.
 *   BT3_NET_PORT_BASE=<p>    copy k listens on 127.0.0.1:p+k and talks to 127.0.0.1:p+j. Loopback only: nothing leaves
 *                            the machine; no matchmaking service, no STUN, no relay.
 *   (part 272) BT3_NET_PEER_ADDRS=<ip:port>,<ip:port>,<ip:port>,<ip:port>
 *                            the 4 copies' addresses instead, in slot order (slot 0's first; IPv4 numbers only, no
 *                            names: nothing is looked up), each copy with the same list; BT3_NET_PORT_BASE is then not
 *                            read. This copy listens on its own entry's port, bound to its own entry's address when that
 *                            is an address of this machine (so what it sends leaves from exactly the address the others
 *                            expect: two copies on one machine, 127.0.0.1..127.0.0.4, a LAN address), else to 0.0.0.0
 *                            (all of this machine's addresses: a router's port forwarding). BT3_NET_BIND=<ip> names the
 *                            address to bind to (0.0.0.0 allowed). As before, a packet counts only if it comes from
 *                            exactly one of the 3 other entries (address and port). Unset: all as before (loopback,
 *                            base + slot). No NAT traversal, no relay, no signing (DIRECT_CONNECTION_RECON.md, D1..D6).
 * Each copy sends its player's input to the 3 others (a mesh; 16 blanks in every packet, as the 2 copies) and runs a
 * blank only with the 4 inputs of that blank (lockstep; rollback with 3 others is a later part). Slot 0 is the "host":
 * its input delay (BT3_NET_DELAY, default 2) is the one all four use. As the 2 copies' BT3_NET_HOST / JOIN, the four run
 * in step from the first blank on (logos, title, ...), each with an identical copy of the save folder (BT3_SAVES) and of
 * the settings (BT3_SETTINGS); the Tag Team menu's remembered choices (tt_*) are read as their defaults in such a
 * session (plat_settings.c), so the select opens the same on all four. The game reads its 4 pads from here (plat_stub.c).
 * Test hooks of the 2 copies kept: BT3_NET_SCRIPT (here 4 columns: 72 bytes a blank, the pads of slots 0..3; a copy
 * plays its own slot's column), BT3_NET_LOSS, BT3_NET_LATENCY, BT3_TEST_APART; and BT3_NET_JITTER=<ms> (each packet
 * held back a further random 0..ms: packets overtake each other). The check values (Port_NetDigest, the parallel
 * select's state in it) travel in every input packet and are compared with each of the 3 others; BT3_TRACE_NETSEL=1
 * prints the select's state hash at every blank. Without BT3_NET_PEERS none of this runs: the session of 2 is untouched
 * (its packets, its code paths).
 * ------------------------------------------------------------------------------------------------------------- */
#define MESH_QUIET_NS 6000000000ull /* (QUIET_NS of the 2 copies, defined further down) */
enum { MESH_MAX = 4, T_MESH_HELLO = 13, T_MESH_INPUT = 14, MESH_HEAD = 32, MESH_MODE = 4, MESH_QUEUE = 1024 };
static int sMeshCopies = -1;                 /* BT3_NET_PEERS: 4, or 0 (not asked) */
static struct sockaddr_in sMeshAddr[MESH_MAX];
static uint8_t sMIn[MESH_MAX][RING][PAD];    /* [slot][blank % RING] */
static uint32_t sMHave[MESH_MAX];            /* each slot's inputs known for blanks below this */
static unsigned sMeshHeard, sMeshDone;       /* the slots heard from / known to have heard all the others */
static int sMeshCfg, sMeshJitter, sMeshTrace;
static SyncNote sMSync[MESH_MAX][SYNC_SLOTS]; /* each other copy's check values */
static unsigned sMeshCompared, sMeshDiffer, sMeshPkts;
static uint32_t sMeshApartAt;
static struct { uint64_t due; int to, n; uint8_t data[MESH_HEAD + 4 + REDUNDANT * PAD]; } sMQ[MESH_QUEUE];
static int sMQn;
/* (part 225) rollback in a session of 4 (mesh_roll_tick; ONLINE_4COPIES_RECON.md, "Parte 225"). Slot 0's BT3_NET_ROLLBACK
   (0..30 blanks; unset or 0: lockstep, as before) is the window of all four, told in its greeting as its delay is. Its
   input packets are T_MESH_RINPUT: T_MESH_INPUT's head and, after it, how many blanks the sender is beyond the input it
   has from the receiver (for keeping the copies together in time). None of this runs in lockstep. */
enum { T_MESH_RINPUT = 15, MESH_RHEAD = MESH_HEAD + 4 };
static uint8_t sMUsed[MESH_MAX][RING][PAD];  /* what each other slot's pad read in each blank (real or guessed) */
static uint32_t sMChk[MESH_MAX];             /* each other slot: blanks below this were given its real input */
static int32_t sMTheirAhead[MESH_MAX];       /* each other copy: how far it says it is beyond my input */
static uint32_t sMTheirOwn[MESH_MAX];        /* (part turn4) each other copy: the most of its own input it has sent */
static int sMBalance;                        /* the largest (mine - theirs), smoothed, in 1/16 blank */
static unsigned sMRolls, sMRollTicks, sMRollDeepest, sMStalls, sMSlowed, sMRollWhy[MESH_MAX];
static struct { int frame; unsigned sel; unsigned long long dig, f4; } sMTr[RING]; /* each blank's values at its start */
static uint32_t sMTrOut;                     /* the next blank whose trace line is printed (once it is sure) */
static int sMeshDig;                         /* BT3_TRACE_NETDIG=1: the check value and the 4 fighters' hash, per sure blank */

/* (part 277, D5: DIRECT_CONNECTION_RECON.md "Parte 277") THE SESSION OF 4 BETWEEN DIFFERENT MACHINES. BT3_NET_SESSION=1
   with BT3_NET_PEERS=4: the copies do not need the same save folder and settings copied by hand any more. As the session
   of 2 copies (Port_NetSession is 1): the save folder is the session's own, emptied at the start (BT3_NET_SAVES=<folder>,
   else net_session4_<slot> beside the program: one per slot, so that two copies on one machine never share it); the
   game's start-up is its fixed one whatever the player's settings (no "skip logos", no movie, no extra stages or songs,
   no items, everything unlocked: part 237) and runs without picture, not held to real time and without waiting for the
   others, with nothing pressed for the 4 pads; the 4 meet at the character select (T_MESH_ARRIVED {MAGIC, T, slot,
   blank, asks}: each must have arrived at the same blank, else the games are not the same); the greeting carries the
   gameplay fingerprint and the release (a copy whose data or release differ: said in the log, and no match); slot 0 gives
   the rules, as before. Without BT3_NET_SESSION nothing of this runs: the bytes and the code paths as before. */
enum { T_MESH_ARRIVED = 17, MESH_SESS_MARK = 0x34534553u /* "SES4" */, MESH_HELLO_SESS = 14 * 4 };
static int sMeshSess;            /* this copy runs the session of 4 in session mode */
static unsigned sMeshSessOk;     /* the slots whose greeting's fingerprint and release were found the same */
static uint32_t sMArr[MESH_MAX]; /* each slot's blank of arrival at the character select (0: not known yet) */
static int sMeshMet;             /* the 4 have met at the character select */

/* (part 288) EACH PLAYER'S OWN CAMERA TYPE AND SCREEN SHAKE in the session mode of 4, as the session of 2 copies does
   (sOpts above): the session's save is empty, so the 4 fighters had the game's defaults. Each copy reads its player's
   own two options from his own save before the save folder changes (own_options: BT3_NET_OPTS, else the save's 0x1694 /
   0x1698), and tells the others behind the session mode's words in its greeting (word 14, OPT_MARK | camera |
   shake << 8). The fighter of slot k (the Tag Team's fighter k: Port_NetOwnFighter) then gets slot k's at its reset
   (btl_char_mgr.c BtlChar_Reset: its camera distance and whether shakes are on, part of the game's state), the same on
   every copy. Only when all 4 slots' are known (a copy without this part sends none and reads none): else all four keep
   the game's defaults, as before, on every copy. Without the session mode nothing of this runs (the bytes as before). */
enum { MESH_HELLO_OPTS = 15 * 4 };
static uint32_t sMOpts[MESH_MAX]; /* each slot's options word (0: not known) */

static int mesh_opts_all(void) {
    int k;
    for (k = 0; k < MESH_MAX; k++) {
        if (sMOpts[k] == 0) {
            return 0;
        }
    }
    return 1;
}

/* For the game (BtlChar_Reset): fighter f's camera type and screen shake in a session of 4 in the session mode, its
   player's own; 0 = keep the game's (another kind of match, a fighter beyond the 4 slots, or not all 4 known). */
int Port_NetFighterOptions(int f, int *camera, int *shake) {
    static int said;
    uint32_t o;
    if (!Port_NetActive() || sMode != MESH_MODE || !sMeshSess || f < 0 || f >= MESH_MAX || !mesh_opts_all()) {
        return 0;
    }
    o = sMOpts[f];
    /* (another copy's word is whatever its program sent: only what the options menu can set, else the default) */
    *camera = (int)(o & 0xFF) > 2 ? 0 : (int)(o & 0xFF);
    *shake = (int)(o >> 8 & 0xFF) > 1 ? 0 : (int)(o >> 8 & 0xFF);
    if (!gPortResim && said < 16) {
        said++;
        fprintf(stderr, "bt3: net4: fighter %d gets slot %d's own camera type %d and screen shake %d (blank %u)\n", f, f, *camera, *shake, (unsigned)sTick);
    }
    return 1;
}

/* (part 237) LEAVING THE SESSION. A copy whose player leaves (the end-of-fight menu's "Find Another Match" / "Back to Online
   Menu", src/menu/port_netend.c, or the program ending) tells the 3 others the first blank it will not play any more
   (T_MESH_LEAVE {MAGIC, T, slot, L}); from that blank on the other copies give its slot the "gone" pad (idle, with the
   mark 5A A5 in its last two bytes, which no controller sends), the same on every copy and at the same blank: the game
   sees, as game state, that the player has gone (the end menu takes the choices of rematch and character select away
   from everybody; nobody stays with a bot). A copy leaves only once the blank of its choice is sure (every input of it
   known: no rollback can take the choice back), and it repeats its last inputs and the notice for a moment before it
   ends, past the test line. A copy that vanishes without a notice ends the session as before (6 s without packets). */
enum { T_MESH_LEAVE = 16 };
/* (part 284) The notice carries why the player left, a fifth word (a copy that does not have it reads 0, "not told"):
   1 the end menu's Find Another Match, 2 its Back to Online Menu (also the tests BT3_NET_LEAVE_AT / BT3_NET_LEAVE_FRAME),
   3 Surrender in the player's own pause menu (port/src/spec_menu.c), 4 the program ended (its window closed). A copy cut
   off without a notice is not a leave (the session ends for the others after 6 s, as before). Host memory: it is not the
   game's state; every copy has it once the notice came (the notice is what makes the slot "gone" there). */
enum { LEAVE_SEARCH = 1, LEAVE_BACK = 2, LEAVE_SURRENDER = 3, LEAVE_CLOSED = 4, LEAVE_SELECT_TIME = 5, LEAVE_LOBBY = 6 };
/* (part 294b) 5 = the session closed because the character select's clock ran out (src/menu/menu_e_b.c sTsClk): every copy
   leaves at the same blank (Port_NetSessionClose); with the meeting point, slot 0's leave closes the session there. */
static uint32_t sMGone[MESH_MAX];  /* each slot: the first blank it does not play (0: still here) */
/* (part randsel) the online exit fade (gs/ui.cpp draws it, black over the picture: presentation only, never the game's state,
   so it cannot make the copies differ): out over EXIT_FADE_BLANKS while this copy's leave waits (the leave is told that much
   later: the others see this player leave later, nothing else changes), in after every end of a session (also the sudden
   ones: a link lost, the meeting point closing the room). */
float gPortExitFade;
int gPortExitFadeDir;
#define EXIT_FADE_BLANKS 20
static uint32_t sMGoneWhy[MESH_MAX]; /* (part 284) each slot: why it left (LEAVE_*; 0 still here or not told) */
const char *Port_NetSessionGoneWhyName(int slot);
extern void PortSessPause_Sample(uint8_t *pad); /* (part 284) port/src/spec_menu.c: the player's own pause menu */
static int sLeaveKind;             /* this copy's player leaves: 1 Find Another Match, 2 Back to Online Menu, 3 Surrender */
static uint32_t sLeaveAt;          /* the blank of that choice */
static const uint8_t kGonePad[PAD] = {0xFF, 0xFF, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x5A, 0xA5};

/* (part 289, D3: DIRECT_CONNECTION_RECON.md "Parte 289") THE SESSION OF 4 MET AT THE MEETING POINT (gs/net_relay4.c): with
   BT3_NET_PEERS=4 + BT3_NET_SESSION=1 + BT3_LOBBY=create | join:<code>, mesh_start gets this copy's slot, its socket and the
   3 others' addresses from the Worker's lobby and the NAT punching instead of BT3_NET_SLOT / BT3_NET_PEER_ADDRS; the mesh
   then runs as before on them. mesh_receive hands the signed punch packets (T_MESH_PUNCH, the links' keep-alive) to it;
   the fights' results go to the meeting point from bt3_matchstats.c. Without BT3_LOBBY nothing of this runs. */
static int sRelay4;

/* (part lobbyfull) A CODE LOBBY WITH CPU / EMPTY PLACES (PARTE_lobbyfull.md): the mesh keeps its 4 slots of the game, but a
   slot nobody plays (a CPU, or no fighter at all) has NO copy: every copy gives it the idle pad on every blank, known well
   ahead (never waited for, never guessed, never rolled back), sends it nothing and compares nothing with it. Which slot is
   which comes from the host's room in the meeting point's "start" (gs/net_relay4.c Relay4_GameKinds), the same on every
   copy; the game reads it (Port_NetSlotKind): a CPU slot is the game's CPU with its AI from the fight's first frame, an empty
   one has no fighter (src/menu/port_ttmenu.c, menu_e_b.c). Testing without the meeting point: BT3_NET_KINDS=<4 letters H
   / C / E> on every copy of a loopback session (BT3_NET_PEERS=4 + BT3_NET_PORT_BASE; only the H slots' copies run). Without
   it, and in every other session: "HHHH", nothing of this runs (the bytes and the code paths as before). */
static unsigned sMAbsent;        /* the game slots without a copy (bit k = slot k) */
static char sMKind[5] = "HHHH";  /* each game slot: H a player's copy, C a CPU, E no fighter */
static int sLobbyLv = -1;        /* the code lobby's CPU level 0..4 (-1: not a code lobby with its room) */
static int sLobbyHost;           /* the game's slot of the lobby's host (it chooses the CPUs' characters) */

/* (part espect12b) THE SPECTATOR OF A SESSION OF 4 (ONLINE_DECISIONS.md 2026-11-29 / 11-30): a copy that waits in a code
   lobby's room (a spectator, the watching leader) computes the players' session itself from the meeting point's feed
   (net_relay4.c "THE SPECTATOR'S SIDE OF THE FEED"; the emitter's mesh_feed): the session of 4 of the online menu (the
   game back at its first blank, the same start-up, the same select, the same fights) with NO mesh: no socket, no
   greeting, nothing sent to the players (watching cannot touch their connection), every blank run with the 4 inputs the
   players' copies ran it with (all sure: no rollback), the session's values the copies take from slot 0's greeting from
   the emitter's first message instead. sMe = the emitter's game slot (what the copies show of "this player", the select's
   own screen, the end menu, follow him); the picture follows the fighter the spectator picks (Port_NetDrawFighter, drawing
   only). It keeps ~0.75 s behind the feed's newest blank, runs without picture and not held to real time while it is
   further behind (a late one: the whole session from its start, behind the room's "joining" page), and compares its check
   value with the emitter's (each message's): a difference ends it. Its own ways out (spec_menu.c): back to the room (only
   it: "unwatch"), back to the online menu (the room left; the leader's closes it). Without role 5 nothing of this runs. */
static int sMSpec;                    /* this copy watches the session (role 5) */
static int sMSpecSkip, sMSpecNudge;   /* this blank runs without picture: far behind the feed / a little behind */
static volatile int sMSpecAsk;        /* the player's own choice (any thread): 1 back to the room, 2 back to the online menu */
static int sMSpecEnd;                 /* how the last one ended (the room reads it): SPEC4_END_* */
static volatile int sMSpecFollow;     /* the fighter the picture follows */
static int sMSpecLeader = -1;         /* the session's leader's game slot when he plays (the emitter's word), -1 */
static unsigned sMSpecCompared, sMSpecDiffered, sMSpecSkipped, sMSpecWaits;
static int sMSpecSound;               /* the streams were started again after the start-up (they are not played while it runs ahead) */
static uint32_t sMSpecApartAt;
enum { SPEC4_LEAD = 45, SPEC4_END_ROOM = 1, SPEC4_END_MENU = 2, SPEC4_END_OVER = 3, SPEC4_END_KICKED = 4, SPEC4_END_CLOSED = 5,
       SPEC4_END_NOTSAME = 6, SPEC4_END_LOST = 7, SPEC4_END_APART = 8 };

/* For the game: 1 while this copy watches a session of 4 (no player of it). */
int Port_NetWatching4(void) {
    return sMSpec && sMode == MESH_MODE;
}
/* The fighter whose picture this copy draws full screen in a session of 4 (battle.c, bt3_tagteam.c): the player's own; a
   spectator's, the one it follows. Drawing only: the game's state never reads it. -1 outside a session of 4. */
int Port_NetDrawFighter(void) {
    if (!Port_NetActive() || sMode != MESH_MODE) {
        return -1;
    }
    return sMSpec ? (sMSpecFollow & 3) : sMe;
}
void Port_NetSpec4FollowSet(int f) {
    sMSpecFollow = f & 3;
}
/* The spectator's own choice (spec_menu.c): 1 back to the room, 2 back to the online menu (the room left / closed). */
void Port_NetSpec4Leave(int where) {
    if (sMSpec) {
        sMSpecAsk = where == 2 ? 2 : 1;
    }
}
/* How the last spectator's session ended (the room, src/menu/online_lobby.c): SPEC4_END_*; 0 none / not a spectator. */
int Port_NetSpec4LastEnd(void) {
    return sMSpecEnd;
}

/* For the select: the game's slot of the lobby's host, -1 outside a code lobby with its room. */
int Port_NetLobbyHostSlot(void) {
    return Port_NetMeshCopies() == MESH_MAX && sLobbyLv >= 0 ? sLobbyHost : -1;
}
/* (part espect12) For the select: the game's slot of the lobby's LEADER when he plays, -1 when he watches (or outside a code
   lobby). His Triangle alone takes everybody back to the room. The same on every copy (the "start" cfg). */
int Port_NetLobbyLeaderSlot(void) {
    extern int Relay4_LeaderGameSlot(void);
    if (Port_NetMeshCopies() != MESH_MAX || sLobbyLv < 0) {
        return -1;
    }
    if (sMSpec) {
        return sMSpecLeader; /* (part espect12b) the emitter's word: what the players' copies computed from "start" */
    }
    return sRelay4 ? Relay4_LeaderGameSlot() : sLobbyHost;
}

/* For the game: 0 a player's slot, 1 a CPU slot, 2 no fighter; -1 outside a session of 4. */
int Port_NetSlotKind(int g) {
    if (Port_NetMeshCopies() != MESH_MAX || g < 0 || g >= MESH_MAX) {
        return -1;
    }
    return sMKind[g] == 'C' ? 1 : sMKind[g] == 'E' ? 2 : 0;
}
/* The code lobby's CPU level (0..4, the game's Very Weak .. Very Strong), -1 when it is not a lobby with its room. */
int Port_NetLobbyCpuLevel(void) {
    return Port_NetMeshCopies() == MESH_MAX ? sLobbyLv : -1;
}
/* 1 in a code lobby's session that has its room (the room's rules; a player who leaves = back to the lobby for everyone) */
int Port_NetLobbySession(void) {
    return Port_NetMeshCopies() == MESH_MAX && sLobbyLv >= 0;
}

/* (part 297) THE SESSION OF 4 BEGUN FROM THE ONLINE MENU (src/menu/port_online.c and gs/net_relay4.c's menu lobby), in
   the same run: gs/state.c keeps the menu's state and puts the game back to its first blank (as Tenkaichi Budokai
   Online's session of 2 copies does), and the mesh then runs in the session mode exactly as with the environment (the
   same start-up, the same meeting at the select). Every end of it (the player's Back to Online Menu / Surrender / Find
   Another Match, the main menu, a copy gone, the 4 games not the same, a failure of the connection) goes back to the
   menu as it was, its reason told to the menu (Relay4_MenuNote), instead of ending the program. The environment the
   session reads (BT3_NET_PEERS, BT3_NET_SESSION, the select's BT3_MENU_MODE / BT3_SEL_*, BT3_SAVES...) is put for it
   and taken back after. Without the online menu nothing of this runs. */
static int sMeshMenu;
static void mesh_menu_end(int kind, const char *line, unsigned slots); /* (does not return) */
#define MESH_END(kind, slots, code)                     \
    do {                                                \
        if (sMeshMenu) {                                \
            mesh_menu_end((kind), NULL, (slots));       \
        }                                               \
        exit(code);                                     \
    } while (0)

/* (part 289) the checks against the other copies that differed so far (the result's "desync") */
unsigned Port_NetMeshDiffered(void) {
    return sMeshDiffer;
}

/* 4 while this program is a copy of a session of 4 (only the environment is read: safe from any thread). */
int Port_NetMeshCopies(void) {
    if (sMeshCopies < 0) {
        const char *e = getenv("BT3_NET_PEERS");
        sMeshCopies = e != NULL && atoi(e) == MESH_MAX ? MESH_MAX : 0;
    }
    return sMeshCopies;
}

static void mesh_raw(int to, const void *buf, int n) {
    if (sMAbsent & 1u << to) {
        return; /* (part lobbyfull) a CPU / empty slot: no copy there */
    }
    if (sRelay4 && Relay4_Outbound(to, buf, n)) {
        return; /* (part turn4) that link goes through TURN */
    }
    if (sendto(sSock, (const char *)buf, n, 0, (const struct sockaddr *)&sMeshAddr[to], sizeof(sMeshAddr[to])) != n) {
        sStatErr++;
    }
}

/* What the test line held back and is due now (in due order or not: with BT3_NET_JITTER packets overtake each other). */
static void mesh_flush(void) {
    uint64_t now = SDL_GetTicksNS();
    int i = 0;
    while (i < sMQn) {
        if (sMQ[i].due <= now) {
            mesh_raw(sMQ[i].to, sMQ[i].data, sMQ[i].n);
            sMQ[i] = sMQ[--sMQn];
        } else {
            i++;
        }
    }
}

static void mesh_send(int to, const void *buf, int n) {
    if (sLoss != 0 && (rand() % 100) < sLoss) {
        return;
    }
    if ((sLatencyMs > 0 || sMeshJitter > 0) && n <= (int)sizeof(sMQ[0].data) && sMQn < MESH_QUEUE) {
        uint64_t ms = (uint64_t)sLatencyMs + (sMeshJitter > 0 ? (uint64_t)(rand() % (sMeshJitter + 1)) : 0);
        sMQ[sMQn].due = SDL_GetTicksNS() + ms * 1000000ull;
        sMQ[sMQn].to = to;
        sMQ[sMQn].n = n;
        memcpy(sMQ[sMQn].data, buf, (size_t)n);
        sMQn++;
        return;
    }
    mesh_raw(to, buf, n);
}

/* (part cfg) Testing only: the links' keep-alive of the session met at the meeting point (net_relay4.c punch_send, once the
   mesh runs) is held back by the test line's latency too (BT3_NET_LATENCY only: no jitter, no loss, no rand()), so that
   the round trip it measures, the ping shown to the player, is the simulated line's. 1: held back here; 0 (no latency,
   another address, the queue full): the caller sends it as before. */
int Port_NetMeshTestLine(int to, const void *buf, int n, const struct sockaddr_in *addr) {
    if (sLatencyMs <= 0 || to < 0 || to >= MESH_MAX || to == sMe || addr == NULL || !same_addr(addr, &sMeshAddr[to]) ||
        n > (int)sizeof(sMQ[0].data) || sMQn >= MESH_QUEUE) {
        return 0;
    }
    sMQ[sMQn].due = SDL_GetTicksNS() + (uint64_t)sLatencyMs * 1000000ull;
    sMQ[sMQn].to = to;
    sMQ[sMQn].n = n;
    memcpy(sMQ[sMQn].data, buf, (size_t)n);
    sMQn++;
    return 1;
}

/* (part 237) THE SESSION'S CONFIGURATION: the fight rules of the session of 4, slot 0's word, the same on every copy (the
   others take it from slot 0's greeting, as the delay and the speed); never a copy's own settings (before: new mechanics
   off, revive off and fusion off, because the 2 copies' rules were taken for every online fight: Bt3NewMech_BeginFight's
   "online" branch; the time from each copy's save). Defaults = the online rules the user decided (ONLINE_DECISIONS.md
   2026-11-25): New mechanics on, revive on, fusion on (30 s, buffs on), 2 vs 1 buffs on, 360 s; the speed (114 %) is the
   rules word's. A lobby will set it later (Port_NetSessionCfgSet); BT3_NET_RULES=<hex word> on slot 0 (testing) another,
   BT3_NET_RANKED=1 a ranked series, BT3_NET_SERIES=<n> fights of the series already played (testing the cap).
     bit 0 New mechanics   bit 1 revive   bit 2 fusion   bit 3 CPU assists clashes (part lobbyfull; 0 off as before)
     bits 4..5 fusion time (0: 30 s, 1: 60 s, 2: none)
     bit 6 fusion buffs    bit 7 2 vs 1 buffs            bits 8..11 time (0..4: 180, 240, 360, 480, none)
     bit 12 ranked         bits 16..19 fights of the series played before this session's first   bits 24..31 SESSCFG_MARK
   (part 294b) bits 13..15 the character select's clock (0 OFF, the default; 7 = 45 s, the online rule; 1..6 = 5..30 s,
     testing): BT3_SELECT_CLOCK=1 turns it on (45 s), BT3_SELECT_CLOCK_S=<seconds> a short one (rounded up to 5 s; 45 or more
     = 45); the online menu will switch it on here (one place) once it exists.
     bits 20..23 the cap of fights of the match (0 = none): the matchmaker's "start" mm.maxFights (Relay4_MaxFights: ranked
     only, the field absent in quick = no cap); without a word of the Worker, BT3_MAX_FIGHTS=<n> (testing); else 3 when
     BT3_NET_RANKED=1 (the cap of part 237), else none. All of it slot 0's word: the same on every copy. */
/* (part R4) The 45 s clock in the matchmaker's sessions (the online menu's Quick Match / Ranked): on in quick. (part fix11)
   On in RANKED too (the owner, 2026-11-28: "para ranked no está apareciendo el timer del límite para seleccionar, también
   debe estar"): the same clock and the same end (every copy leaves the select at the same blank, Port_NetSessionClose, and
   goes back to the online menu). NOT done here (part R5, with the -40): the Worker (tools/relay/src/match.js markLeft)
   still takes the FIRST "leave" it gets in the select of fight 1 as that player's "select_back": in ranked -40 to
   whoever's message came first (not to the player who did not choose), and that one is not put back in the queue. R5
   sends "abort {slot: the one who did not choose, reason: select_timeout}" first (the Worker already takes it).
   (part randsel) Done: Port_NetSelectTimeout, 1 s after the time ran out and 3 s before the leaves. */
#define MM_CLOCK_RANKED 1
#define SESSCFG_MARK 0xA7000000u
#define SESSCFG_DEFAULT (SESSCFG_MARK | 1u | 2u | 4u | 0u << 4 | 64u | 128u | 2u << 8)
static uint32_t sSessCfg = SESSCFG_DEFAULT;

/* A field of the session's configuration (above): 1 / 0 for the switches; the fusion's seconds (30 / 60 / 0); the time's
   seconds (0 none); the series' fights played before. -1 outside a session of 4 copies. */
int Port_NetSessionRule(int which) {
    uint32_t c = sSessCfg;
    static const int kTime[5] = {180, 240, 360, 480, 0};
    if (Port_NetMeshCopies() != MESH_MAX) {
        return -1;
    }
    switch (which) {
    case 0: return (int)(c & 1u);
    case 1: return (int)(c >> 1 & 1u);
    case 2: return (int)(c >> 2 & 1u);
    case 3: return (c >> 4 & 3u) == 1 ? 60 : (c >> 4 & 3u) == 2 ? 0 : 30;
    case 4: return (int)(c >> 6 & 1u);
    case 5: return (int)(c >> 7 & 1u);
    case 6: return kTime[(c >> 8 & 15u) < 5 ? (c >> 8 & 15u) : 2];
    case 7: return (int)(c >> 12 & 1u);
    case 8: return (int)(c >> 16 & 15u);
    case 9: return (int)(c >> 20 & 15u); /* (part 294b) the cap of fights, 0 none */
    case 10: return (c >> 13 & 7u) == 7u ? 45 : (int)(c >> 13 & 7u) * 5; /* (part 294b) the select clock's seconds, 0 off */
    case 11: return (int)(c >> 3 & 1u); /* (part lobbyfull) bit 3: "CPU assists clashes" (0 = off, as every session before) */
    default: return -1;
    }
}

static void mesh_hello(void) {
    /* (part 225: bits 8..15 of the heard mask = the rollback window, slot 0's word; 0 in lockstep: the bytes as before)
       (part 237: the session's configuration behind it) */
    uint32_t h[MESH_HELLO_OPTS / 4] = {MAGIC, T_MESH_HELLO, NET_VERSION, (uint32_t)sMe, MESH_MAX, sMeshHeard | 1u << sMe | (uint32_t)sRollMax << 8, (uint32_t)sDelay,
                                       sRules, sSessCfg};
    int k, n = 9 * 4;
    if (sMeshSess) { /* (part 277) the session mode's mark, the gameplay fingerprint (whether known, low, high) and the release */
        unsigned long long fp = 0;
        h[9] = MESH_SESS_MARK;
        h[10] = fprint_mine(&fp) ? 1u : 0u;
        h[11] = (uint32_t)fp;
        h[12] = (uint32_t)(fp >> 32);
        h[13] = PORT_RELEASE;
        h[14] = sMOpts[sMe]; /* (part 288) this player's own camera type and screen shake */
        n = MESH_HELLO_OPTS;
    }
    for (k = 0; k < MESH_MAX; k++) {
        if (k != sMe) {
            mesh_send(k, h, n);
        }
    }
}

/* (part 277) No match: this copy's greeting goes on to the 3 others for 10 s more, straight (past the test line), so that a
   copy that has not heard it yet (one started later) finds the difference too and ends with its own line instead of
   waiting its two minutes; then the end. */
static void mesh_sess_refuse(void) {
    uint8_t drain[2048];
    int r;
    sLoss = 0;
    sLatencyMs = 0;
    sMeshJitter = 0;
    for (r = 0; r < 200; r++) {
        mesh_hello();
        while (recvfrom(sSock, (char *)drain, (int)sizeof(drain), 0, NULL, NULL) > 0) {
        }
        SDL_DelayNS(50000000ull);
    }
    fflush(NULL);
    MESH_END(R4END_NOTSAME, 0, 2);
}

/* (part 277) A greeting of slot j in the session mode: the same mode, the same game data (fingerprint) and release as this
   copy's, else no match (said in the log; the program ends). */
static void mesh_sess_check(int j, const uint8_t *pkt, int n) {
    uint32_t v[5] = {0, 0, 0, 0, 0};
    unsigned long long mine = 0, theirs;
    int have;
    if (n >= MESH_HELLO_SESS) {
        memcpy(v, pkt + 36, sizeof(v));
    }
    if ((v[0] == MESH_SESS_MARK) != (sMeshSess != 0)) {
        fprintf(stderr, "bt3: net4: slot %d's copy is %s the session mode (BT3_NET_SESSION) and this one %s: all 4 need the same; no match\n", j,
                v[0] == MESH_SESS_MARK ? "in" : "not in", sMeshSess ? "is" : "is not");
        mesh_sess_refuse();
    }
    if (!sMeshSess || (sMeshSessOk & 1u << j)) {
        return;
    }
    have = fprint_mine(&mine);
    theirs = (unsigned long long)v[2] | (unsigned long long)v[3] << 32;
    if (v[4] != PORT_RELEASE) {
        fprintf(stderr, "bt3: net4: slot %d's game is another release (%u, this one %u): all 4 need the same; no match\n", j, (unsigned)v[4], (unsigned)PORT_RELEASE);
        mesh_sess_refuse();
    }
    if (!have || v[1] == 0) {
        fprintf(stderr, "bt3: net4: slot %d's gameplay fingerprint is not known (%s): no match\n", j, have ? "that copy sent none" : "this copy has none");
        mesh_sess_refuse();
    }
    if (theirs != mine) {
        fprintf(stderr, "bt3: net4: slot %d's game data are not this game's (gameplay fingerprint %016llx, this one %016llx: another disc image, or mods on one "
                        "side): the 4 copies need the same game data; no match\n", j, theirs, mine);
        mesh_sess_refuse();
    }
    sMeshSessOk |= 1u << j;
    fprintf(stderr, "bt3: net4: slot %d has the same game data (gameplay fingerprint %016llx) and release (%u)\n", j, mine, (unsigned)PORT_RELEASE);
}

/* This copy's input of the last 16 blanks, with its newest sure check value, to each of the 3 others. */
static void mesh_send_inputs(void) {
    uint8_t pkt[MESH_HEAD + REDUNDANT * PAD];
    uint32_t head[6], n = sMHave[sMe] < REDUNDANT ? sMHave[sMe] : REDUNDANT, i;
    int k;

    head[0] = MAGIC;
    head[1] = T_MESH_INPUT;
    head[2] = (uint32_t)sMe;
    head[3] = sMHave[sMe] - n;
    head[4] = n;
    head[5] = sSyncOutTick;
    memcpy(pkt, head, sizeof(head));
    memcpy(pkt + 24, &sSyncOutValue, 8);
    for (i = 0; i < n; i++) {
        memcpy(pkt + MESH_HEAD + i * PAD, sMIn[sMe][(head[3] + i) % RING], PAD);
    }
    for (k = 0; k < MESH_MAX; k++) {
        if (k != sMe) {
            mesh_send(k, pkt, (int)(MESH_HEAD + n * PAD));
        }
    }
}

/* (part 225) The same with rollback (T_MESH_RINPUT): to each other copy also how far this one is beyond its input. */
static void mesh_send_rinputs(void) {
    uint8_t pkt[MESH_RHEAD + REDUNDANT * PAD];
    uint32_t head[6], n = sMHave[sMe] < REDUNDANT ? sMHave[sMe] : REDUNDANT, i;
    int k;

    head[0] = MAGIC;
    head[1] = T_MESH_RINPUT;
    head[2] = (uint32_t)sMe;
    head[3] = sMHave[sMe] - n;
    head[4] = n;
    head[5] = sSyncOutTick;
    memcpy(pkt, head, sizeof(head));
    memcpy(pkt + 24, &sSyncOutValue, 8);
    for (i = 0; i < n; i++) {
        memcpy(pkt + MESH_RHEAD + i * PAD, sMIn[sMe][(head[3] + i) % RING], PAD);
    }
    for (k = 0; k < MESH_MAX; k++) {
        if (k != sMe) {
            int32_t ahead = (int32_t)sTick - (int32_t)sMHave[k];
            /* (part turn4) what copy k has of this copy's input: its own count - 1 - delay = its blank, minus its "ahead" of
               mine. After a gap longer than the last 16 blanks (a direct way that went quiet for a second before its link
               moved to TURN: both copies ran on to the edge of their windows), the 16 alone never reach what it lacks and
               both wait for good; then this packet starts where it stands (48 blanks more at most; the ring holds them).
               Without such a gap (every other time) the packet is the one of before, byte for byte. */
            int32_t theyHave = sMTheirOwn[k] != 0 ? (int32_t)sMTheirOwn[k] - 1 - sDelay - sMTheirAhead[k] : -1;
            static int32_t lastHave[MESH_MAX];
            static uint64_t sinceNs[MESH_MAX];
            uint64_t now = SDL_GetTicksNS();
            if (theyHave != lastHave[k]) { /* (only a copy that stands still on what it has: a line that only lags sends as before) */
                lastHave[k] = theyHave;
                sinceNs[k] = now;
            }
            if (theyHave >= 0 && (uint32_t)theyHave < head[3] && sMHave[sMe] - (uint32_t)theyHave <= RING / 2 && now - sinceNs[k] > 150000000ull) {
                uint8_t big[MESH_RHEAD + (REDUNDANT + 48) * PAD];
                uint32_t h2[6], m2 = sMHave[sMe] - (uint32_t)theyHave;
                if (m2 > REDUNDANT + 48) {
                    m2 = REDUNDANT + 48;
                }
                memcpy(h2, head, sizeof(h2));
                h2[3] = sMHave[sMe] - m2;
                h2[4] = m2;
                memcpy(big, h2, sizeof(h2));
                memcpy(big + 24, &sSyncOutValue, 8);
                memcpy(big + MESH_HEAD, &ahead, 4);
                for (i = 0; i < m2; i++) {
                    memcpy(big + MESH_RHEAD + i * PAD, sMIn[sMe][(h2[3] + i) % RING], PAD);
                }
                mesh_send(k, big, (int)(MESH_RHEAD + m2 * PAD));
                continue;
            }
            memcpy(pkt + MESH_HEAD, &ahead, 4);
            mesh_send(k, pkt, (int)(MESH_RHEAD + n * PAD));
        }
    }
}

/* Takes what came: only from the 3 other copies' addresses, and only packets of a session of 4. 1 if anything did. */
static int mesh_receive(void) {
    uint8_t pkt[2048];
    struct sockaddr_in from;
    int got = 0, n, j;

    mesh_flush();
    if (sRelay4) {
        Relay4_Tick(); /* (part 289) the links' keep-alive */
    }
    for (;;) {
        socklen_t fromLen = sizeof(from);
        uint32_t magic, type;
        n = (int)recvfrom(sSock, (char *)pkt, (int)sizeof(pkt), 0, (struct sockaddr *)&from, &fromLen);
        if (n < 0) {
            break;
        }
        if (sRelay4) { /* (part turn4) TURN unwrapped, punches handled, the copy it came from named by its mesh address */
            int g = Relay4_Inbound(pkt, &n, &from);
            if (g == -2) {
                continue;
            }
            if (g >= 0 && g < MESH_MAX) {
                from = sMeshAddr[g];
            }
        }
        if (n < 8) {
            continue;
        }
        memcpy(&magic, pkt, 4);
        memcpy(&type, pkt + 4, 4);
        if (sRelay4 && magic == MAGIC && type == T_MESH_PUNCH) {
            Relay4_Packet(pkt, n, &from); /* (part 289: signed; answered, measured) */
            continue;
        }
        for (j = 0; j < MESH_MAX && !(j != sMe && same_addr(&from, &sMeshAddr[j])); j++) {
        }
        if (magic != MAGIC || j == MESH_MAX) {
            continue;
        }
        if (type == T_MESH_HELLO && n >= 32) {
            uint32_t v[8];
            memcpy(v, pkt, sizeof(v));
            if (v[2] != NET_VERSION || v[3] != (uint32_t)j || v[4] != MESH_MAX) {
                fprintf(stderr, "bt3: net4: the copy on port %u is another version or another session (version %u, slot %u, %u copies)\n",
                        (unsigned)ntohs(from.sin_port), (unsigned)v[2], (unsigned)v[3], (unsigned)v[4]);
                MESH_END(R4END_NOTSAME, 0, 2);
            }
            mesh_sess_check(j, pkt, n); /* (part 277) */
            if (sMeshSess && n >= MESH_HELLO_OPTS && sMOpts[j] == 0) { /* (part 288) that player's own options */
                uint32_t o;
                memcpy(&o, pkt + MESH_HELLO_SESS, 4);
                if ((o & 0xFFFF0000u) == OPT_MARK) {
                    sMOpts[j] = o;
                }
            }
            got = 1;
            sMeshHeard |= 1u << j;
            if ((v[5] & 0xFu) == 0xFu) {
                sMeshDone |= 1u << j;
            }
            if (j == 0 && sMe != 0 && !sMeshCfg) { /* the host's (slot 0's) choices */
                sDelay = (int)v[6] < 0 ? 0 : (int)v[6] > 30 ? 30 : (int)v[6];
                sRules = v[7];
                if (n >= 36) { /* (part 237) the session's configuration */
                    uint32_t c;
                    memcpy(&c, pkt + 32, 4);
                    if ((c & 0xFF000000u) == SESSCFG_MARK) {
                        sSessCfg = c;
                    }
                }
                sRollMax = Port_RollCan() ? (int)(v[5] >> 8 & 0xFFu) : 0; /* (part 225: its rollback window, 0..30) */
                if (sRollMax > 30) { sRollMax = 30; }
                sMeshCfg = 1;
            }
        } else if (type == T_MESH_LEAVE && n >= 16) { /* (part 237) */
            uint32_t v[4];
            memcpy(v, pkt, sizeof(v));
            if (v[2] == (uint32_t)j && sMGone[j] == 0 && v[3] != 0) {
                sMGone[j] = v[3];
                if (n >= 20) { /* (part 284) why */
                    memcpy(&sMGoneWhy[j], pkt + 16, 4);
                }
                got = 1;
                fprintf(stderr, "bt3: net4: slot %d leaves the session from blank %u (blank now %u), why %u (%s)\n", j, (unsigned)v[3],
                        (unsigned)sTick, (unsigned)sMGoneWhy[j], Port_NetSessionGoneWhyName(j));
            }
        } else if (type == T_MESH_ARRIVED && n >= 20 && sMeshSess) { /* (part 277) the meeting at the character select */
            uint32_t v[5];
            memcpy(v, pkt, sizeof(v));
            if (v[2] == (uint32_t)j && v[3] != 0) {
                got = 1;
                if (sMArr[j] == 0) {
                    sMArr[j] = v[3];
                }
                if (v[4] != 0 && sMArr[sMe] != 0) { /* it asks: this copy's own, once it has arrived */
                    uint32_t a[5] = {MAGIC, T_MESH_ARRIVED, (uint32_t)sMe, sMArr[sMe], 0};
                    mesh_send(j, a, (int)sizeof(a));
                }
            }
        } else if ((type == T_MESH_INPUT && n >= MESH_HEAD) || (type == T_MESH_RINPUT && n >= MESH_RHEAD)) {
            uint32_t head[6], i, at = type == T_MESH_RINPUT ? MESH_RHEAD : MESH_HEAD; /* (where its inputs begin) */
            memcpy(head, pkt, sizeof(head));
            if (head[2] != (uint32_t)j) {
                continue;
            }
            if (sMGone[j] != 0 && head[3] + head[4] > sMGone[j]) { /* (part 237: nothing of a gone slot from its last blank on) */
                head[4] = head[3] < sMGone[j] ? sMGone[j] - head[3] : 0;
            }
            if (type == T_MESH_RINPUT) {
                memcpy(&sMTheirAhead[j], pkt + MESH_HEAD, 4);
                if (head[3] + head[4] > sMTheirOwn[j]) {
                    sMTheirOwn[j] = head[3] + head[4]; /* (part turn4) its own input count: with "ahead", how much of mine it has */
                }
            }
            got = 1;
            sMeshPkts++;
            sInPkts++; /* (part 225: for wait_end's line, as receive() does for the 2 copies) */
            sInLastNs = SDL_GetTicksNS();
            sMeshHeard |= 1u << j;
            sMeshDone |= 1u << j; /* (an input packet says its copy is past the greetings) */
            if (head[5] != 0) { /* its check value for that blank: compared when this copy is sure of it too */
                SyncNote *o = &sMSync[j][head[5] / SYNC_EVERY % SYNC_SLOTS];
                o->tick = head[5];
                memcpy(&o->value, pkt + 24, 8);
            }
            for (i = 0; i < head[4] && at + (i + 1) * PAD <= (uint32_t)n; i++) {
                if (head[3] + i >= sMHave[j]) {
                    if (head[3] + i > sMHave[j]) {
                        break; /* a gap: a later packet covers it */
                    }
                    memcpy(sMIn[j][(head[3] + i) % RING], pkt + at + i * PAD, PAD);
                    sMHave[j] = head[3] + i + 1;
                }
            }
        }
    }
    for (j = 0; j < MESH_MAX; j++) { /* (part 237) a gone slot: its "gone" pad, a good way ahead of the present */
        if (sMAbsent & 1u << j) { /* (part lobbyfull) a CPU / empty slot: the idle pad, as far ahead */
            while (sMHave[j] < sTick + 1024u) {
                memcpy(sMIn[j][sMHave[j] % RING], kIdle, PAD);
                sMHave[j]++;
            }
            continue;
        }
        if (j != sMe && sMGone[j] != 0 && sMHave[j] >= sMGone[j]) {
            while (sMHave[j] < sTick + 1024u) {
                memcpy(sMIn[j][sMHave[j] % RING], kGonePad, PAD);
                sMHave[j]++;
            }
        }
    }
    return got;
}

/* (part 237) The end menu (src/menu/port_netend.c): this copy's player leaves the session (1 Find Another Match, 2 Back to
   Online Menu); the copy goes once that blank is sure (mesh_leave_due). Called every frame while the choice stands. */
void Port_NetSessionLeave(int kind) {
    if (Port_NetMeshCopies() != MESH_MAX || sLeaveKind != 0 || gPortResim) {
        return;
    }
    sLeaveKind = kind == 1 ? 1 : 2;
    sLeaveAt = sTick;
}

/* (part randsel) A code lobby's session ends BACK TO THE LOBBY (the end menu's Back to the Lobby, the host going back from
   the select, a player who left the fight, the fight menu's choice): this copy leaves telling the meeting point why 6 (the
   room stays, tools/relay/src/match.js relobby) and the online menu comes back to the SAME room (online_lobby.c). Outside a
   code lobby it is Back to Online Menu. */
void Port_NetSessionLeaveLobby(void) {
    if (Port_NetMeshCopies() != MESH_MAX || sLeaveKind != 0 || gPortResim) {
        return;
    }
    sLeaveKind = Port_NetLobbySession() ? LEAVE_LOBBY : LEAVE_BACK;
    sLeaveAt = sTick;
}

/* (part randsel) WHO sent everybody somewhere in a code lobby (the owner: "avisa quien fue a todos"): game slot `slot`'s
   player; what: 1 back to the room (the fight menu / the end menu), 2 to the character select (the fight menu), 3 the host
   went back from the select, 4 he left the fight. Noted on the frame it is decided (every copy the same; a frame run again
   does not note), kept in this copy's memory across the session's end, and taken once by the screen that says it (the
   room, online_lobby.c; the select, menu_e_b.c). */
static int sLobbyAskWhat;
static char sLobbyAskName[32];
void Port_NetLobbyAskNote(int slot, int what) {
    extern const char *Bt3HudInfo_Name(int f);
    const char *n;
    if (gPortResim || Port_NetMeshCopies() != MESH_MAX || sLobbyAskWhat != 0) {
        return;
    }
    n = NULL;
    if (sRelay4 && slot >= 0 && slot < MESH_MAX) { /* the room's nick of that player (the meeting point's slot of the fighter) */
        extern int Relay4_CosmSlotOfFighter(int f);
        static Relay4MenuView v;
        int m = Relay4_CosmSlotOfFighter(slot);
        Relay4_MenuView(&v);
        n = m >= 0 && m < 4 && v.nick[m][0] != '\0' ? v.nick[m] : NULL;
    }
    if (n == NULL && slot >= 0 && slot < MESH_MAX) {
        n = Bt3HudInfo_Name(slot);
    }
    if (n != NULL && n[0] != '\0') {
        SDL_strlcpy(sLobbyAskName, n, sizeof(sLobbyAskName));
    } else {
        SDL_snprintf(sLobbyAskName, sizeof(sLobbyAskName), "P%d", slot + 1);
    }
    sLobbyAskWhat = what;
    fprintf(stderr, "bt3: net4: slot %d: noted: %s %s\n", sMe, sLobbyAskName,
            what == 2 ? "takes everybody to the character select" : what == 3 ? "(the host) went back from the select"
            : what == 4 ? "left the fight" : "takes everybody back to the lobby");
}
int Port_NetLobbyAskWhat(void) {
    return sLobbyAskWhat;
}
int Port_NetLobbyAskTake(char *name, int max) {
    int w = sLobbyAskWhat;
    if (w != 0 && name != NULL && max > 0) {
        SDL_strlcpy(name, sLobbyAskName, (size_t)max);
    }
    sLobbyAskWhat = 0;
    return w;
}

/* (part randsel) this copy's leave being told now (gs/net_relay4.c at_exit_core: why 6 to the meeting point) */
int Port_NetLeaveKindNow(void) {
    return sLeaveKind;
}

/* (part 294b) The character select's clock ran out (src/menu/menu_e_b.c, game state: every copy calls this at the same
   blank): the session is closed. This copy goes as with Back to Online Menu, told as why 5 (LEAVE_SELECT_TIME); with every
   copy gone, the meeting point's session is closed by slot 0 (Relay4_AtExit: no fight going on). */
void Port_NetSessionClose(void) {
    if (Port_NetMeshCopies() != MESH_MAX || sLeaveKind != 0 || gPortResim) {
        return;
    }
    sLeaveKind = LEAVE_SELECT_TIME;
    sLeaveAt = sTick;
    fprintf(stderr, "bt3: net4: slot %d: the character select's time ran out at blank %u: the session is closed\n", sMe, (unsigned)sTick);
}

/* (part randsel, R5) The character select's clock ran out and these game slots did not choose (src/menu/menu_e_b.c, game
   state, TS_CLK_REPORT blanks after the time ran out: a sure blank, every copy the same slots, before any of them leaves).
   In a matchmaker's room (Quick Match / Ranked) this copy tells the meeting point, one "abort {slot, select_timeout}" per
   slot, so that the leaves that follow are not taken as "went back" (tools/relay/src/match.js onAbort / markLeft: the
   culprit is the one penalized, -40 in ranked, once; the others go back to the queue). A lobby by code: nothing (no
   penalty there). Port_NetSelectTimeoutMine: whether this copy's own player was one of them (the online menu's words). */
static int sSelTimeoutMask = -1;
void Port_NetSelectTimeout(int gameSlots) {
    extern void Relay4_MmSelectTimeout(unsigned gameSlots); /* net_relay4.c */
    if (Port_NetMeshCopies() != MESH_MAX || gPortResim || sSelTimeoutMask >= 0 || sMSpec) { /* (espect12b: a spectator tells nobody) */
        return;
    }
    sSelTimeoutMask = gameSlots & 15;
    fprintf(stderr, "bt3: net4: slot %d: the select's time ran out for game slots mask %d: told to the meeting point%s\n", sMe,
            sSelTimeoutMask, sMeshMenu ? "" : " (no online menu: nothing sent)");
    if (sMeshMenu) {
        Relay4_MmSelectTimeout((unsigned)sSelTimeoutMask);
    }
}

int Port_NetSelectTimeoutMine(void) {
    return sSelTimeoutMask >= 0 && (sSelTimeoutMask >> sMe & 1);
}

/* (part 284) The player's own pause menu (port/src/spec_menu.c): Surrender. As the end menu's Back to Online Menu (the copy
   goes once this blank is sure; from it on the others give its slot the "gone" pad: the CPU takes the fighter, both of a
   team gone = that team loses), told as a surrender (why 3) for the session's result. */
void Port_NetSessionSurrender(void) {
    if (Port_NetMeshCopies() != MESH_MAX || sLeaveKind != 0 || gPortResim) {
        return;
    }
    sLeaveKind = LEAVE_SURRENDER;
    sLeaveAt = sTick;
    fprintf(stderr, "bt3: net4: slot %d surrenders at blank %u (its own pause menu)\n", sMe, (unsigned)sTick);
}

/* (part 284) Why slot k left (LEAVE_*: 1 Find Another Match, 2 Back to Online Menu, 3 Surrender, 4 its program ended), 0
   while it plays (or a notice without the reason). This copy's own slot: its own choice, once it is told. */
int Port_NetSessionGoneWhy(int slot) {
    if (Port_NetMeshCopies() != MESH_MAX || slot < 0 || slot >= MESH_MAX) {
        return 0;
    }
    return (int)sMGoneWhy[slot];
}

const char *Port_NetSessionGoneWhyName(int slot) {
    static const char *const kWhy[7] = {"not told", "find another match", "back to online menu", "surrender", "program closed",
                                        "select time up: session closed", "back to the lobby"};
    int w = Port_NetSessionGoneWhy(slot);
    return w >= 0 && w <= 6 ? kWhy[w] : "?";
}

/* (part 266) The first blank slot k (0..3) does not play any more in this session of 4 (its "gone" pad from there on;
   this copy's own slot: the blank its leave was told at), 0 while it plays. The same on every copy once known; for the
   session's result the game keeps (src/menu/port_netend.c PortNetEnd_LeftAt) and the future report to the server. */
unsigned Port_NetSessionGoneAt(int slot) {
    if (Port_NetMeshCopies() != MESH_MAX || slot < 0 || slot >= MESH_MAX) {
        return 0;
    }
    return sMGone[slot];
}

/* The leave notice and the last inputs, a few times over half a second, past the test line. */
static void mesh_leave_send(uint32_t from) {
    uint32_t v[5] = {MAGIC, T_MESH_LEAVE, (uint32_t)sMe, from, (uint32_t)sLeaveKind}; /* (part 284: why, the fifth word) */
    uint8_t pkt[MESH_HEAD + REDUNDANT * PAD];
    uint32_t head[6], n = sMHave[sMe] < REDUNDANT ? sMHave[sMe] : REDUNDANT, i;
    int k, r;
    head[0] = MAGIC;
    head[1] = T_MESH_INPUT;
    head[2] = (uint32_t)sMe;
    head[3] = sMHave[sMe] - n;
    head[4] = n;
    head[5] = 0;
    memcpy(pkt, head, sizeof(head));
    memset(pkt + 24, 0, 8);
    for (i = 0; i < n; i++) {
        memcpy(pkt + MESH_HEAD + i * PAD, sMIn[sMe][(head[3] + i) % RING], PAD);
    }
    for (r = 0; r < 10; r++) {
        for (k = 0; k < MESH_MAX; k++) {
            if (k != sMe) {
                mesh_raw(k, pkt, (int)(MESH_HEAD + n * PAD));
                mesh_raw(k, v, (int)sizeof(v));
            }
        }
        SDL_DelayNS(50000000ull);
    }
}

/* (part espect12) THE SPECTATORS' FEED (the owner's option A: one copy sends the fight once to the meeting point, which hands
   it out; tools/relay/PROTOCOL.md 16). Only the copy "start" named (Relay4_FeedOn), only blanks every copy ran with the 4
   real inputs (below `sure`), never while blanks run again. 30 blanks a message (500 ms), each message readable by itself:
   per blank one byte, 0x80 | n = the next n + 1 blanks are the same as the one before, else bits 0..3 = the slots whose pad
   changed (the message's first blank: all 4), then those pads (PAD bytes each, slot order). Host memory only (not the
   game's state); nothing waits for it: Relay4_FeedSend drops what it cannot queue and the feed stops. BT3_FEED=0: off. */
/* A message closes at 30 blanks while the feed is up to date, or at up to 240 blanks / ~4 KB while it catches up (the
   start-up's blanks without picture, a busy line): never more than 2-3 messages a second on average (the meeting point
   allows 40 per 10 s). A closed message the line cannot take yet stays here (pend) and goes a blank later: nothing waits;
   a feed that falls a RING behind the session stops. */
enum { FEED_BLANKS = 30, FEED_BLANKS_MAX = 240, FEED_BYTES_MAX = 4000 };
/* (part espect12b) Each message's "c" (net_relay4.c spec_take_c reads it): byte 0 = 1, byte 1 = bit 0 the session's
   configuration follows (the message of blank 0: what the other copies take from the greetings of the mesh, which a
   spectator never hears: slot 0's delay, rules and session word, each slot's camera / shake word, the kinds of the slots,
   the lobby's CPU level, host and leader, this copy's game slot and the meeting point's slot of each fighter, the release
   and the gameplay fingerprint: 72 bytes), bit 1 this copy's newest sure check value (blank, value: 12 bytes; the spectator
   compares its own). 86 bytes at most (116 base64 characters of the meeting point's 512). */
static int mesh_feed_c(uint32_t first, uint8_t *c) {
    extern int Relay4_CosmSlotOfFighter(int f);
    int n = 2, k;
    c[0] = 1;
    c[1] = 0;
    if (first == 0) {
        uint32_t w[16];
        unsigned long long fp = 0;
        unsigned inv = 0, kinds = 0;
        for (k = 0; k < MESH_MAX; k++) {
            kinds |= (unsigned)(uint8_t)sMKind[k] << (8 * k);
            inv |= (unsigned)(uint8_t)(int8_t)Relay4_CosmSlotOfFighter(k) << (8 * k);
        }
        fprint_mine(&fp);
        w[0] = 0x31435053u; /* "SPC1" */
        w[1] = (uint32_t)sDelay;
        w[2] = sRules;
        w[3] = sSessCfg;
        for (k = 0; k < MESH_MAX; k++) {
            w[4 + k] = sMOpts[k];
        }
        w[8] = kinds;
        w[9] = (uint32_t)sLobbyLv;
        w[10] = (uint32_t)sLobbyHost;
        w[11] = (uint32_t)Port_NetLobbyLeaderSlot();
        w[12] = (uint32_t)sMe;
        w[13] = inv;
        w[14] = (uint32_t)sRollMax;
        w[15] = PORT_RELEASE;
        memcpy(c + n, w, sizeof(w));
        n += (int)sizeof(w);
        memcpy(c + n, &fp, 8);
        n += 8;
        c[1] |= 1;
    }
    if (sSyncOutTick != 0) {
        memcpy(c + n, &sSyncOutTick, 4);
        memcpy(c + n + 4, &sSyncOutValue, 8);
        n += 12;
        c[1] |= 2;
    }
    return n;
}
/* (part rachajuego13, the owner: "si, sumalo") A ROOM NOBODY WATCHES: the meeting point says so (start.feed.live false,
   "feedPace"; net_relay4.c Relay4_FeedLive), and then the closed messages are HELD here and sent in a batch every
   FEED_QUIET_S seconds (BT3_FEED_QUIET=<s>, 0 = always live, testing), each of up to 240 blanks (no 30-blank messages
   while nobody looks), the batch's last one marked "e" (the meeting point keeps it in storage at once): the meeting
   point can sleep between batches. Someone watches again = live: what was held goes at once, then as before. Host memory
   only; the fight never waits for it. An older meeting point never says "quiet": always live, as before. */
enum { FEED_Q = 40, FEED_QUIET_S = 60 };
typedef struct {
    uint32_t first;
    int count, len, clen;
    uint8_t data[FEED_BYTES_MAX + 1 + MESH_MAX * PAD];
    uint8_t c[96];
} FeedHeld;
static FeedHeld sFeedQ[FEED_Q];
static int sFeedQn, sFeedQuietS = -1;
static uint32_t sFeedFlushMs;
static unsigned sFeedBatches, sFeedHeldMsgs;
/* sends what is held, in order; 1 = nothing left, 0 = the line is busy (the rest next blank), -1 = the feed stopped */
static int mesh_feed_flush(int live) {
    int k = 0, r = 1;
    while (k < sFeedQn) {
        FeedHeld *q = &sFeedQ[k];
        extern int Relay4_FeedSendE(unsigned b, int n, const unsigned char *data, int len, const unsigned char *c, int clen, int end);
        r = Relay4_FeedSendE(q->first, q->count, q->data, q->len, q->c, q->clen, !live && k == sFeedQn - 1);
        if (r <= 0) {
            break;
        }
        k++;
    }
    if (k > 0 && !live) {
        sFeedBatches++;
        fprintf(stderr, "bt3: net4: spectators' feed (nobody watching): batch %u, %d message(s), blanks %u..%u, %u ms after the last batch\n", sFeedBatches, k,
                (unsigned)sFeedQ[0].first, (unsigned)(sFeedQ[k - 1].first + (uint32_t)sFeedQ[k - 1].count), (unsigned)(now_ms() - sFeedFlushMs));
    }
    if (k > 0) {
        memmove(sFeedQ, sFeedQ + k, (size_t)(sFeedQn - k) * sizeof(sFeedQ[0]));
        sFeedQn -= k;
    }
    return r < 0 ? -1 : sFeedQn == 0 ? 1 : 0;
}
static void mesh_feed(uint32_t sure) {
    static int gen;
    static uint32_t next, first;
    static uint8_t prev[MESH_MAX][PAD], buf[FEED_BYTES_MAX + 1 + MESH_MAX * PAD];
    static int len, count, run = -1;
    int g, k, live;
    extern int Relay4_FeedLive(void);
    if (!sRelay4 || gPortResim) {
        return;
    }
    g = Relay4_FeedOn();
    if (g == 0) {
        gen = 0;
        return;
    }
    if (sFeedQuietS < 0) {
        const char *e = getenv("BT3_FEED_QUIET");
        sFeedQuietS = e != NULL ? atoi(e) : FEED_QUIET_S;
        sFeedQuietS = sFeedQuietS < 0 ? 0 : sFeedQuietS > 120 ? 120 : sFeedQuietS; /* (the ring holds ~68 s: the messages are made as it goes) */
    }
    if (g != gen) { /* a new session: from its blank 0 */
        gen = g;
        next = first = 0;
        len = count = 0;
        run = -1;
        sFeedQn = 0;
        sFeedFlushMs = now_ms();
        sFeedBatches = sFeedHeldMsgs = 0;
    }
    live = sFeedQuietS == 0 || Relay4_FeedLive();
    if (sFeedQn > 0 && (live || now_ms() - sFeedFlushMs >= (uint32_t)sFeedQuietS * 1000u || sFeedQn >= FEED_Q - 4)) {
        int r = mesh_feed_flush(live);
        if (r < 0) {
            return;
        }
        if (r == 1 && !live) {
            sFeedFlushMs = now_ms();
        }
        if (r == 0) {
            if (sFeedQn >= FEED_Q || sure - next >= RING - 64) {
                Relay4_FeedStop("it fell too far behind the session (the line to the meeting point is too slow)");
            }
            return;
        }
    } else if (sFeedQn >= FEED_Q) {
        Relay4_FeedStop("too much held");
        return;
    }
    if (live && sFeedQn == 0) {
        sFeedFlushMs = now_ms(); /* (going quiet later: its first batch a whole interval after) */
    }
    while (next < sure && sure - next < RING && sFeedQn < FEED_Q) {
        uint8_t mask = 0;
        if (count == 0) {
            first = next;
            mask = 0x0F;
        } else {
            for (k = 0; k < MESH_MAX; k++) {
                if (memcmp(prev[k], sMIn[k][next % RING], PAD) != 0) {
                    mask |= (uint8_t)(1u << k);
                }
            }
        }
        if (mask == 0 && run >= 0 && (buf[run] & 0x7F) < 0x7F) {
            buf[run]++;
        } else if (mask == 0) {
            run = len;
            buf[len++] = 0x80;
        } else {
            run = -1;
            buf[len++] = mask;
            for (k = 0; k < MESH_MAX; k++) {
                if (mask & (1u << k)) {
                    memcpy(buf + len, sMIn[k][next % RING], PAD);
                    len += PAD;
                }
            }
        }
        for (k = 0; k < MESH_MAX; k++) {
            memcpy(prev[k], sMIn[k][next % RING], PAD);
        }
        next++;
        count++;
        if ((live && count >= FEED_BLANKS && sure - next < FEED_BLANKS) || count >= FEED_BLANKS_MAX || len >= FEED_BYTES_MAX) {
            FeedHeld *q = &sFeedQ[sFeedQn++]; /* (closed: held; live = sent at once below, as before) */
            q->first = first;
            q->count = count;
            q->len = len;
            memcpy(q->data, buf, (size_t)len);
            q->clen = mesh_feed_c(first, q->c);
            len = count = 0;
            run = -1;
            if (!live) {
                sFeedHeldMsgs++;
            } else if (mesh_feed_flush(1) < 0) {
                return;
            }
        }
    }
}
/* (part tv15) THE TV'S RECORDING (gs/net_tv.h): a player's copy of the online menu's session keeps every SURE blank's 4 pads
   from blank 0, in the feed's format (above), in records of up to 240 blanks / ~4 KB closed by the blanks alone (never by the
   clock: the 4 copies make the same records). Each record's "c" is mesh_feed_c's (the session's configuration in the first;
   this copy's newest sure check value). Reads sMIn only, never while blanks run again: nothing of the game's state, the
   fight never waits for it (host memory, gs/net_tv.c). BT3_TV_RECORD=0: off (testing). */
static int sTvPlay;              /* (part tv15) the spectator's session plays the TV's replay (a file, no meeting point) */
static volatile int sTvPauseAsk; /* (spec_menu.c, START) */
static volatile int sTvSkipAsk;  /* (part tv15b) START in the intro: Port_NetTvSkipAsk */
static int sTvSkipFrom = -1;    /* (part tv15b) the battle sequence's state being skipped (-1: none) */
void Port_NetTvSkipAsk(void);   /* (part tv15b) below */
static int sTvPaused;
extern void Port_Cosm_RelayReset(void);
static void tv_record(uint32_t sure) {
    static int gen = -1, off = -1;
    static uint32_t next, first;
    static uint8_t prev[MESH_MAX][PAD], buf[FEED_BYTES_MAX + 1 + MESH_MAX * PAD];
    static int len, count, run = -1;
    int k;
    if (off < 0) {
        const char *e = getenv("BT3_TV_RECORD");
        off = e != NULL && strcmp(e, "0") == 0;
    }
    if (off || !sRelay4 || !sMeshMenu || sMSpec || gPortResim || NetTv_RecGen() == 0) {
        return;
    }
    if (NetTv_RecGen() != gen) { /* a new session: from its blank 0 */
        unsigned long long fp = 0;
        gen = NetTv_RecGen();
        next = first = 0;
        len = count = 0;
        run = -1;
        if (fprint_mine(&fp)) {
            NetTv_RecFp(fp);
        }
    }
    while (next < sure && sure - next < RING) {
        uint8_t mask = 0;
        if (count == 0) {
            first = next;
            mask = 0x0F;
        } else {
            for (k = 0; k < MESH_MAX; k++) {
                if (memcmp(prev[k], sMIn[k][next % RING], PAD) != 0) {
                    mask |= (uint8_t)(1u << k);
                }
            }
        }
        if (mask == 0 && run >= 0 && (buf[run] & 0x7F) < 0x7F) {
            buf[run]++;
        } else if (mask == 0) {
            run = len;
            buf[len++] = 0x80;
        } else {
            run = -1;
            buf[len++] = mask;
            for (k = 0; k < MESH_MAX; k++) {
                if (mask & (1u << k)) {
                    memcpy(buf + len, sMIn[k][next % RING], PAD);
                    len += PAD;
                }
            }
        }
        for (k = 0; k < MESH_MAX; k++) {
            memcpy(prev[k], sMIn[k][next % RING], PAD);
        }
        next++;
        count++;
        if (count >= FEED_BLANKS_MAX || len >= FEED_BYTES_MAX || next == NetTv_RecFlushAt()) { /* (a fight's close: its blanks complete) */
            uint8_t c[96];
            int clen = mesh_feed_c(first, c);
            NetTv_RecAppend(first, count, buf, len, c, clen);
            len = count = 0;
            run = -1;
        }
    }
}
/* (part tv15b) 1 while the battle sequence is in its intro (src/battle/btl_seq.h: 0 the stage's fly-through, 1 the fighters'
   entrance; -1 = no battle: the menus, the selects, the stage's loading screen). An opening begins at the first blank of an
   intro: a new battle (right after the stage's loading screen: Battle_Init allocates the sequence after Battle_Load) or a
   battle begun again in the same stage. Reads the game's state only (headless.c Port_BattleSeqState). */
static int tv_intro(void) {
    extern int Port_BattleSeqState(void);
    int s = Port_BattleSeqState();
    return s == 0 || s == 1;
}
/* (part tv15) a fight's start / close blank (Bt3MatchStats_Live / _Ready change): every blank of a player's copy, the ones run
   again too (a guessed close is put right by the blanks run again). Reads the game's summary only. (part tv15b) And the blank
   its opening began (tv_intro), noted with the fight's start: the TV's replay shows the fight from there. */
static void tv_note_blank(unsigned tick) {
    extern int Bt3MatchStats_Live(void);
    extern int Bt3MatchStats_Ready(void);
    /* each blank's values as the blank found them, by blank: after a rollback the blank before is still the right one (blanks
       before the first one run again were never guessed) */
    static struct { unsigned tick; int live, ready, set, intro; } at[256];
    static unsigned openAt; /* (tv15b) the newest blank an opening began (0 = none) */
    int l, r, in;
    if (!sMeshMenu || sMSpec) {
        return;
    }
    if (tick == 0) {
        memset(at, 0, sizeof(at));
        openAt = 0;
    }
    if (openAt >= tick) { /* (blanks run again from here: an opening noted at or after this blank is noted again or was guessed) */
        openAt = 0;
    }
    l = Bt3MatchStats_Live();
    r = Bt3MatchStats_Ready();
    in = tv_intro();
    at[tick % 256].tick = tick;
    at[tick % 256].live = l;
    at[tick % 256].ready = r;
    at[tick % 256].intro = in;
    at[tick % 256].set = 1;
    if (tick > 0 && at[(tick - 1) % 256].set && at[(tick - 1) % 256].tick == tick - 1) {
        if (in && !at[(tick - 1) % 256].intro) {
            openAt = tick;
        }
        if (l != 0 && l != at[(tick - 1) % 256].live) {
            NetTv_NoteLive(l, tick);
            if (openAt != 0 && openAt < tick) {
                NetTv_NoteOpen(l, openAt);
            }
        }
        if (r != 0 && r != at[(tick - 1) % 256].ready) {
            NetTv_NoteClose(r, tick);
        }
    }
}

/* At a blank's start (both ways of a session of 4): the player's leave, once its blank is sure. */
static void mesh_leave_due(uint32_t sure) {
    static const char *const kWhere[7] = {"", "Find Another Match", "Back to Online Menu", "Surrender. Back to Online Menu", "",
                                          "The character select's time ran out: the session is closed. Back to Online Menu", "Back to the Lobby (the same room)"};
    if (sMeshMenu && Relay4_MmClosed()) { /* (part R4) the server closed the matchmaker's room (latency, no_show, select_abort...):
                                             nothing more can be told there, so this copy goes back to the online menu, which says why */
        mesh_menu_end(R4END_NONE, "the meeting point closed the matchmaker's room: back to the online menu", 0);
    }
    if (sMeshMenu && sRelay4 && sLeaveKind == 0 && !gPortResim) { /* (part espect12) the lobby's leader, from the room: */
        extern int Relay4_SessionOrder(void);
        int o = Relay4_SessionOrder();
        if (o == 2) { /* he removed this player: out of the session, back to the online menu (it says so) */
            fprintf(stderr, "bt3: net4: slot %d: the lobby's leader removed this player: leaving the session\n", sMe);
            sLeaveKind = 2;
            sLeaveAt = sTick;
        } else if (o == 1) { /* he removed another fighter / took everybody back: back to the room */
            fprintf(stderr, "bt3: net4: slot %d: the lobby's leader ended the fight: back to the room\n", sMe);
            Port_NetSessionLeaveLobby();
        }
    }
    if (sLeaveKind == 0 || sure <= sLeaveAt) {
        return;
    }
    if (sMeshMenu && sTick < sLeaveAt + EXIT_FADE_BLANKS) { /* (part randsel) the screen fades out first */
        gPortExitFadeDir = 1;
        return;
    }
    if (sMeshMenu) {
        fprintf(stderr, "bt3: net4: slot %d leaves the session at blank %u (its choice at blank %u): %s: back to the online menu (part 297)\n", sMe,
                (unsigned)sMHave[sMe], (unsigned)sLeaveAt, kWhere[sLeaveKind]);
    } else {
        fprintf(stderr, "bt3: net4: slot %d leaves the session at blank %u (its choice at blank %u): %s. PLACEHOLDER: there is no online menu "
                        "yet, so the program ends here; the online menu plugs in at Port_NetSessionLeave (the matchmaking search for \"%s\")\n",
                sMe, (unsigned)sMHave[sMe], (unsigned)sLeaveAt, kWhere[sLeaveKind], kWhere[sLeaveKind == 1 ? 1 : 2]);
    }
    mesh_leave_send(sMHave[sMe]);
    sMGone[sMe] = sMHave[sMe]; /* (mesh_at_exit: no second notice) */
    sMGoneWhy[sMe] = (uint32_t)sLeaveKind;
    fflush(stderr);
    if (sMeshMenu) { /* (part 297) the online menu is there now: back to it */
        mesh_menu_end(R4END_BACK, NULL, 0);
    }
    exit(0);
}

static void mesh_goodbye(void);
static void mesh_at_exit(void) {
    if (sMode != MESH_MODE || sMSpec) { /* (part 297: a session of the online menu that has ended already; espect12b: a spectator has no mesh) */
        return;
    }
    mesh_goodbye();
    if (sRelay4) {
        Relay4_AtExit(sMHave[sMe]); /* (part 289) the last result, then the session closed (slot 0) or left */
    }
}

/* This copy's last inputs and its leave notice (if not given yet) to the 3 others, and its counts in the log. */
static void mesh_goodbye(void) {
    uint8_t pkt[MESH_HEAD + REDUNDANT * PAD];
    uint32_t head[6], n = sMHave[sMe] < REDUNDANT ? sMHave[sMe] : REDUNDANT, i;
    int k, r;

    /* (the program ends, e.g. BT3_STOP_BLANKS: its latest input goes once more straight to each other copy, past the test
       line, so that a copy waiting for this one's last blanks is not left waiting on a packet the test line dropped) */
    head[0] = MAGIC;
    head[1] = T_MESH_INPUT;
    head[2] = (uint32_t)sMe;
    head[3] = sMHave[sMe] - n;
    head[4] = n;
    head[5] = 0;
    memcpy(pkt, head, sizeof(head));
    memset(pkt + 24, 0, 8);
    for (i = 0; i < n; i++) {
        memcpy(pkt + MESH_HEAD + i * PAD, sMIn[sMe][(head[3] + i) % RING], PAD);
    }
    for (r = 0; r < 3; r++) {
        for (k = 0; k < MESH_MAX; k++) {
            if (k != sMe) {
                mesh_raw(k, pkt, (int)(MESH_HEAD + n * PAD));
                if (sMGone[sMe] == 0) { /* (part 237) the program ends (its window closed): the others go on without it */
                    uint32_t v[5] = {MAGIC, T_MESH_LEAVE, (uint32_t)sMe, sMHave[sMe], LEAVE_CLOSED}; /* (part 284: why) */
                    mesh_raw(k, v, (int)sizeof(v));
                }
            }
        }
    }
    fprintf(stderr, "bt3: net4: slot %d: %u checks against the other 3 copies, %u differed%s; %u input packets taken\n", sMe, sMeshCompared,
            sMeshDiffer, sMeshApartAt != 0 ? " (see above)" : "", sMeshPkts);
    if (sRollMax > 0) {
        fprintf(stderr, "bt3: net4: slot %d: %u rollbacks (%u blanks run again, %.1f each, deepest %u; caused by slots %u %u %u %u), %u waits at the window, slowed %u ms\n", sMe,
                sMRolls, sMRollTicks, sMRolls != 0 ? (double)sMRollTicks / sMRolls : 0.0, sMRollDeepest, sMRollWhy[0], sMRollWhy[1], sMRollWhy[2], sMRollWhy[3], sMStalls, sMSlowed);
    }
}

/* (part 277) The session mode's start (mesh_start, before the socket): the session's own save folder, emptied (the game
   then starts from its defaults, as the session of 2 copies); the player's voice language kept from his own save first
   (what this copy plays, as the session of 2: Port_NetVoiceAlt); the select the session opens on (the online 2 vs 2's
   parallel select, unless the environment names one); and this game's fingerprint known before the greetings. */
static void put_env(const char *name, const char *value);
static void fp_wait(void);
static void mesh_sess_begin(void) {
    static const char *const kFiles[] = {"BASLUS-21678DBZT3", "icon.sys", "dbzsm.ico"};
    static char folder[512];
    const char *e = getenv("BT3_NET_SAVES");
    char path[700];
    int i;

    if (sVoiceAlt < 0 && getenv("BT3_NET_VOICE") == NULL) {
        sVoiceAlt = own_voice_alt(); /* (from the player's own save, before the folder changes) */
    }
    sMOpts[sMe] = own_options(); /* (part 288: the same, his camera type and screen shake) */
    if (e != NULL && e[0] != '\0') {
        snprintf(folder, sizeof(folder), "%s%s", e, sMSpec ? "_spec" : ""); /* (part espect12b: a spectator's own) */
    } else if (sMSpec) {
        snprintf(folder, sizeof(folder), "net_session4_spec");
    } else {
        snprintf(folder, sizeof(folder), "net_session4_%d", sMe);
    }
    for (i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/card1/BASLUS-21678DBZT3/%s", folder, kFiles[i]);
        remove(path);
    }
    put_env("BT3_SAVES", folder);
    if (getenv("BT3_MENU_MODE") == NULL) {
        put_env("BT3_MENU_MODE", "40"); /* the team select */
    }
    if (getenv("BT3_SEL_TT_FIGHT") == NULL) {
        put_env("BT3_SEL_TT_FIGHT", "3"); /* the Tag Team's "Players vs Players" 2 vs 2 */
    }
    if (getenv("BT3_SEL_PAR") == NULL) {
        put_env("BT3_SEL_PAR", "1"); /* the parallel select of the 4 */
    }
    fprintf(stderr, "bt3: net4: session mode: the save folder is the session's own, empty (%s); the start-up is the game's own, without picture, "
                    "up to the character select\n", folder);
    fp_wait();
}

/* Connects the 4 copies: greetings to the 3 others until each copy has heard all the others (it says so in its
   greeting, or by sending input). Waits two minutes at most. */
static void mesh_start(void) {
    const char *slot = getenv("BT3_NET_SLOT"), *base = getenv("BT3_NET_PORT_BASE"), *addrs = getenv("BT3_NET_PEER_ADDRS");
    struct sockaddr_in local;
    uint64_t t0, last = 0;
    int k, port = base != NULL ? atoi(base) : 0;
    uint32_t i;

    if (addrs != NULL && addrs[0] == '\0') {
        addrs = NULL;
    }
    sMe = slot != NULL ? atoi(slot) : -1;
    if (Relay4_Wanted()) {
        /* (part 289) the meeting point gives this copy's slot, its socket and the 3 others' addresses (gs/net_relay4.c) */
        /* (part viewfix) the C library's getenv: the online menu sets and takes back BT3_NET_SESSION around each of its sessions
           (mesh_menu_begin / Port_NetSessionEnd); this file's getenv remembers its first answer, a string Windows frees when the
           variable is taken back: the second session of one run read freed memory and ended with "needs the session mode" */
        const char *s = (getenv)("BT3_NET_SESSION");
        unsigned long long fp = 0;
        if (s == NULL || s[0] == '\0' || strcmp(s, "0") == 0) {
            fprintf(stderr, "bt3: relay4: BT3_LOBBY=%s with BT3_NET_PEERS=4 needs the session mode (BT3_NET_SESSION=1): copies on different machines "
                            "start from different saves\n", getenv("BT3_LOBBY"));
            exit(2);
        }
        if (addrs != NULL || slot != NULL || base != NULL) {
            fprintf(stderr, "bt3: relay4: the meeting point gives the slot and the addresses: BT3_NET_SLOT / BT3_NET_PEER_ADDRS / BT3_NET_PORT_BASE are not used\n");
        }
        fp_wait();
        if (!fprint_mine(&fp)) {
            fprintf(stderr, "bt3: relay4: this game's gameplay fingerprint is not known: the meeting point needs it\n");
            exit(2);
        }
        Relay4_Connect(&sSock, sMeshAddr, &sMe, fp);
        sRelay4 = 1;
    } else if (addrs != NULL) {
        /* (part 272) BT3_NET_PEER_ADDRS: 4 entries "a.b.c.d:port" separated by commas, slot order, all different */
        const char *p = addrs;
        for (k = 0; k < MESH_MAX; k++) {
            char one[32];
            const char *end = strchr(p, ',');
            size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
            char *colon;
            long pp;
            int j, bad = len == 0 || len >= sizeof(one) || (k < MESH_MAX - 1 ? end == NULL : end != NULL);
            if (!bad) {
                memcpy(one, p, len);
                one[len] = '\0';
                colon = strrchr(one, ':');
                bad = colon == NULL;
                if (!bad) {
                    *colon = '\0';
                    pp = strtol(colon + 1, NULL, 10);
                    memset(&sMeshAddr[k], 0, sizeof(sMeshAddr[k]));
                    sMeshAddr[k].sin_family = AF_INET;
                    bad = pp < 1024 || pp > 65535 || inet_pton(AF_INET, one, &sMeshAddr[k].sin_addr) != 1 ||
                          sMeshAddr[k].sin_addr.s_addr == htonl(INADDR_ANY);
                    sMeshAddr[k].sin_port = htons((uint16_t)pp);
                    for (j = 0; j < k && !bad; j++) {
                        bad = same_addr(&sMeshAddr[j], &sMeshAddr[k]);
                    }
                }
            }
            if (bad) {
                fprintf(stderr, "bt3: net4: BT3_NET_PEER_ADDRS needs 4 different addresses a.b.c.d:port (port 1024..65535), slot 0's first, "
                                "separated by commas (entry %d is wrong)\n", k);
                exit(2);
            }
            p = end != NULL ? end + 1 : p + len;
        }
        if (sMe < 0 || sMe >= MESH_MAX) {
            fprintf(stderr, "bt3: net4: BT3_NET_PEERS=4 needs BT3_NET_SLOT=0..3\n");
            exit(2);
        }
        if (base != NULL) {
            fprintf(stderr, "bt3: net4: BT3_NET_PEER_ADDRS is set: BT3_NET_PORT_BASE is not used\n");
        }
    } else if (sMe < 0 || sMe >= MESH_MAX || port < 1024 || port > 65535 - MESH_MAX) {
        fprintf(stderr, "bt3: net4: BT3_NET_PEERS=4 needs BT3_NET_SLOT=0..3 and BT3_NET_PORT_BASE=1024..%d\n", 65535 - MESH_MAX);
        exit(2);
    }
    {   /* (part 277) the session mode: before the game reads its save, and before connecting */
        /* (part viewfix: the C library's getenv, as above) */
        const char *s = (getenv)("BT3_NET_SESSION");
        sMeshSess = s != NULL && s[0] != '\0' && strcmp(s, "0") != 0;
        if (sMeshSess) {
            mesh_sess_begin();
        }
    }
    sMode = MESH_MODE;
    sTick = 0;
    memset(sMIn, 0, sizeof(sMIn));
    memset(sMHave, 0, sizeof(sMHave));
    memset(sMSync, 0, sizeof(sMSync));
    memset(sMGone, 0, sizeof(sMGone)); /* (part 237) */
    sLeaveKind = 0;
    sSelTimeoutMask = -1; /* (part randsel) */
    memset(sSyncMine, 0, sizeof(sSyncMine));
    sSyncOutTick = 0;
    sSyncOutValue = 0;
    sMeshHeard = sMeshDone = 0;
    sMeshCfg = 0;
    sMQn = 0;
    sLoss = getenv("BT3_NET_LOSS") != NULL ? atoi(getenv("BT3_NET_LOSS")) : 0;
    sLatencyMs = getenv("BT3_NET_LATENCY") != NULL ? atoi(getenv("BT3_NET_LATENCY")) : 0;
    sMeshJitter = getenv("BT3_NET_JITTER") != NULL ? atoi(getenv("BT3_NET_JITTER")) : 0;
    sMeshTrace = getenv("BT3_TRACE_NETSEL") != NULL && atoi(getenv("BT3_TRACE_NETSEL")) != 0;
    sDelay = getenv("BT3_NET_DELAY") != NULL ? atoi(getenv("BT3_NET_DELAY")) : 2;
    if (sDelay < 0) { sDelay = 0; }
    if (sDelay > 30) { sDelay = 30; }
    /* (part 225) BT3_NET_ROLLBACK=<n> on slot 0: rollback up to n blanks for all four (the others take slot 0's from its
       greeting; theirs is not read); unset or 0: lockstep, as before. Needs gs/state.c's roll ring (the 64-bit programs). */
    sRollMax = sMe == 0 && Port_RollCan() && (getenv)("BT3_NET_ROLLBACK") != NULL ? atoi((getenv)("BT3_NET_ROLLBACK")) : 0; /* (part viewfix: the C library's, as above) */
    if (sRollMax < 0) { sRollMax = 0; }
    if (sRollMax > 30) { sRollMax = 30; }
    sChecked = sLive = 0;
    sResim = sRollBegun = 0;
    memset(sMTheirAhead, 0, sizeof(sMTheirAhead));
    memset(sMTheirOwn, 0, sizeof(sMTheirOwn)); /* (part turn4) */
    sMBalance = 0;
    sMeshDig = getenv("BT3_TRACE_NETDIG") != NULL && atoi(getenv("BT3_TRACE_NETDIG")) != 0;
    /* (part 221) the match's speed: the online standard (NET_SPEED_STANDARD, 114 %, what a quick match of 2 copies runs
       at), slot 0's word like the other rules (the others take it from its greeting). The rules word was left at the
       game's defaults, without a speed, so the session ran at 100 %. BT3_NET_SPEED=<100..200> (testing) another. */
    Port_NetSpeedSet(getenv("BT3_NET_SPEED") != NULL ? atoi(getenv("BT3_NET_SPEED")) : NET_SPEED_STANDARD);
    if (sMe == 0) { /* (part 237) the session's configuration: slot 0's (the others take it from its greeting) */
        sSessCfg = SESSCFG_DEFAULT;
        if (getenv("BT3_NET_RULES") != NULL) {
            sSessCfg = SESSCFG_MARK | ((uint32_t)strtoul(getenv("BT3_NET_RULES"), NULL, 16) & 0x00FFFFFFu);
        }
        if (getenv("BT3_NET_RANKED") != NULL) {
            sSessCfg = (sSessCfg & ~(1u << 12)) | (atoi(getenv("BT3_NET_RANKED")) != 0 ? 1u << 12 : 0u);
        }
        if (getenv("BT3_NET_SERIES") != NULL) {
            sSessCfg = (sSessCfg & ~(15u << 16)) | ((uint32_t)atoi(getenv("BT3_NET_SERIES")) & 15u) << 16;
        }
        {   /* (part R4) a matchmaker's room (the online menu's Quick Match / Ranked): the server's rules (start.mm.rules, the
               same on the 4 copies; a rule it leaves out keeps the default above) and its mode in the session's word, never
               this player's settings; the test variables above are not read for it */
            int mc[8];
            if (Relay4_MmCfg(mc)) {
                static const int kTimeS[5] = {180, 240, 360, 480, 0};
                int k;
                sSessCfg = SESSCFG_DEFAULT;
                if (mc[1] >= 0) { sSessCfg = (sSessCfg & ~1u) | (mc[1] ? 1u : 0u); }
                if (mc[2] >= 0) { sSessCfg = (sSessCfg & ~2u) | (mc[2] ? 2u : 0u); }
                if (mc[3] >= 0) { sSessCfg = (sSessCfg & ~4u) | (mc[3] ? 4u : 0u); }
                if (mc[4] >= 0) { sSessCfg = (sSessCfg & ~(3u << 4)) | (mc[4] == 60 ? 1u : mc[4] == 0 ? 2u : 0u) << 4; }
                if (mc[5] >= 0) { sSessCfg = (sSessCfg & ~64u) | (mc[5] ? 64u : 0u); }
                if (mc[6] >= 0) { sSessCfg = (sSessCfg & ~128u) | (mc[6] ? 128u : 0u); }
                for (k = 0; k < 5 && mc[7] >= 0; k++) {
                    if (kTimeS[k] == mc[7]) {
                        sSessCfg = (sSessCfg & ~(15u << 8)) | (uint32_t)k << 8;
                    }
                }
                sSessCfg = (sSessCfg & ~(1u << 12 | 15u << 16)) | (mc[0] ? 1u << 12 : 0u);
            }
        }
        {   /* (part 294b) the cap of fights and the select clock (above) */
            int mf = Relay4_MaxFights(), clk = 0, mcw[8];
            if (mf < 0) {
                mf = getenv("BT3_MAX_FIGHTS") != NULL ? atoi(getenv("BT3_MAX_FIGHTS")) : (sSessCfg >> 12 & 1u) ? 3 : 0;
            }
            mf = mf < 0 ? 0 : mf > 15 ? 15 : mf;
            if (getenv("BT3_SELECT_CLOCK_S") != NULL && atoi(getenv("BT3_SELECT_CLOCK_S")) > 0) {
                int sec = atoi(getenv("BT3_SELECT_CLOCK_S"));
                clk = sec >= 45 ? 7 : (sec + 4) / 5 > 6 ? 6 : (sec + 4) / 5;
            } else if (getenv("BT3_SELECT_CLOCK") != NULL && atoi(getenv("BT3_SELECT_CLOCK")) != 0) {
                clk = 7;
            } else if (getenv("BT3_SELECT_CLOCK") == NULL && Relay4_MmCfg(mcw) && (mcw[0] ? MM_CLOCK_RANKED : 1)) { /* (BT3_SELECT_CLOCK=0: off, testing) */
                clk = 7; /* (part R4) the online rule, 45 s, in the matchmaker's sessions (ranked: see MM_CLOCK_RANKED) */
            }
            sSessCfg = (sSessCfg & ~(15u << 20 | 7u << 13)) | (uint32_t)mf << 20 | (uint32_t)clk << 13;
        }
    }
    {   /* (part lobbyfull) a code lobby with its room: the slots nobody plays, the room's rules and CPU level (the same on every
           copy: the meeting point's "start"; slot 0's greeting then carries the same word to the others) */
        unsigned rules = 0;
        int lv = -1;
        const char *kinds = sRelay4 ? NULL : (getenv)("BT3_NET_KINDS");
        sMAbsent = 0;
        SDL_strlcpy(sMKind, "HHHH", sizeof(sMKind));
        sLobbyLv = -1;
        sLobbyHost = 0;
        if (sRelay4) {
            Relay4_GameKinds(sMKind);
            sLobbyHost = Relay4_HostGameSlot();
            if (Relay4_LobbyCfg(&rules, &lv)) {
                sLobbyLv = lv;
            }
        } else if (kinds != NULL && strlen(kinds) == 4 && strspn(kinds, "HCE") == 4 && kinds[sMe] == 'H' && kinds[0] == 'H') { /* (testing, loopback) */
            SDL_strlcpy(sMKind, kinds, sizeof(sMKind));
            sLobbyLv = getenv("BT3_NET_CPU_LEVEL") != NULL ? atoi(getenv("BT3_NET_CPU_LEVEL")) : 2;
            sLobbyLv = sLobbyLv < 0 ? 0 : sLobbyLv > 4 ? 4 : sLobbyLv;
            rules = (sSessCfg & 0xFFFFFFu) | 8u; /* (the CPUs' clash assists on, as the offline default) */
            if (getenv("BT3_NET_RULES") != NULL) {
                rules = (uint32_t)strtoul(getenv("BT3_NET_RULES"), NULL, 16) & 0x00FFFFFFu;
            }
        }
        for (k = 0; k < MESH_MAX; k++) {
            if (sMKind[k] != 'H') {
                sMAbsent |= 1u << k;
            }
        }
        if (sLobbyLv >= 0) {
            /* the room's rules (fights cap and select clock off: a lobby has neither), never this player's settings */
            sSessCfg = SESSCFG_MARK | (rules & 0x00FFFFFFu & ~(15u << 20 | 7u << 13 | 1u << 12 | 15u << 16));
        }
        if (sMAbsent != 0) {
            sMeshHeard = sMeshDone = sMeshSessOk = sMAbsent; /* (nobody to greet there) */
            for (k = 0; k < MESH_MAX; k++) {
                if (sMAbsent & 1u << k) {
                    sMOpts[k] = OPT_MARK; /* (the game's camera type / shake: a CPU has nobody's) */
                    for (i = 0; i <= (uint32_t)sDelay; i++) {
                        memcpy(sMIn[k][i], kIdle, PAD);
                    }
                    sMHave[k] = (uint32_t)sDelay + 1;
                }
            }
            fprintf(stderr, "bt3: net4: a lobby with free places: the game's slots %c %c %c %c (H a player, C a CPU, E no fighter), CPU level %d; "
                            "this copy is slot %d; the slots %s%s%s%shave no copy\n", sMKind[0], sMKind[1], sMKind[2], sMKind[3], sLobbyLv, sMe,
                    sMAbsent & 1 ? "0 " : "", sMAbsent & 2 ? "1 " : "", sMAbsent & 4 ? "2 " : "", sMAbsent & 8 ? "3 " : "");
        }
        if (sRelay4) { /* (part randsel; the owner: "que paso con el nombre de cada jugador en el HUD? ... no se ve en las partidas
                          online") the players' nicks for the HUD and the select (bt3_hudinfo.c, host memory: never the game's
                          state): game slot g = the meeting point's slot sInv (Relay4_CosmSlotOfFighter), its nick from the
                          room's roster; a CPU place "CPU", an empty one no name. Set once here for the whole session (rematches, the
                          select again); Port_NetSessionEnd forgets them. */
            extern int Relay4_CosmSlotOfFighter(int f);
            extern void Bt3HudInfo_SetName(int f, const char *name);
            static Relay4MenuView nv;
            Relay4_MenuView(&nv);
            for (k = 0; k < MESH_MAX; k++) {
                int m = Relay4_CosmSlotOfFighter(k);
                const char *n = sMKind[k] == 'H' && m >= 0 && m < 4 ? nv.nick[m] : sMKind[k] == 'C' ? "CPU" : ""; /* (the owner: a CPU place "CPU") */
                Bt3HudInfo_SetName(k, n);
                fprintf(stderr, "bt3: net4: game slot %d's name: \"%s\"\n", k, n);
            }
        }
    }
    if (getenv("BT3_NET_SCRIPT") != NULL) {
        sScript = fopen(getenv("BT3_NET_SCRIPT"), "rb");
    }
    if (!sRelay4) { /* (part 289: the meeting point's socket is the mesh's) */
#ifdef _WIN32
        WSADATA w;
        u_long on = 1;
        WSAStartup(MAKEWORD(2, 2), &w);
        sSock = (int)socket(AF_INET, SOCK_DGRAM, 0);
        ioctlsocket(sSock, FIONBIO, &on);
#else
        sSock = socket(AF_INET, SOCK_DGRAM, 0);
        fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
#endif
    }
    if (sRelay4) {
        local = sMeshAddr[sMe];
    } else if (addrs == NULL) {
        for (k = 0; k < MESH_MAX; k++) {
            memset(&sMeshAddr[k], 0, sizeof(sMeshAddr[k]));
            sMeshAddr[k].sin_family = AF_INET;
            sMeshAddr[k].sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* (127.0.0.1 only: nothing goes out of the machine) */
            sMeshAddr[k].sin_port = htons((uint16_t)(port + k));
        }
        local = sMeshAddr[sMe];
        if (bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0) {
            fprintf(stderr, "bt3: net4: cannot use 127.0.0.1:%d\n", port + sMe);
            exit(2);
        }
    } else {
        /* (part 272) the list (parsed above into sMeshAddr): bound to BT3_NET_BIND, else to its own entry's address,
           else (not an address of this machine) to every address of this machine */
        const char *bindTo = getenv("BT3_NET_BIND");
        char text[INET_ADDRSTRLEN];
        local = sMeshAddr[sMe];
        if (bindTo != NULL && bindTo[0] != '\0') {
            if (inet_pton(AF_INET, bindTo, &local.sin_addr) != 1) {
                fprintf(stderr, "bt3: net4: BT3_NET_BIND=%s is not an IPv4 address\n", bindTo);
                exit(2);
            }
        }
        if (bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0) {
            if (bindTo != NULL && bindTo[0] != '\0') {
                fprintf(stderr, "bt3: net4: cannot use %s:%u (BT3_NET_BIND)\n", bindTo, (unsigned)ntohs(local.sin_port));
                exit(2);
            }
            local.sin_addr.s_addr = htonl(INADDR_ANY);
            if (bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0) {
                fprintf(stderr, "bt3: net4: cannot use port %u (another program has it?)\n", (unsigned)ntohs(local.sin_port));
                exit(2);
            }
        }
        if (inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text)) == NULL) {
            SDL_strlcpy(text, "?", sizeof(text));
        }
        fprintf(stderr, "bt3: net4: the 4 addresses from BT3_NET_PEER_ADDRS; this copy listens on %s:%u\n", text, (unsigned)ntohs(local.sin_port));
    }
    if (getenv("BT3_NET_ROLLBACK") != NULL && sMe != 0) {
        fprintf(stderr, "bt3: net4: BT3_NET_ROLLBACK is slot 0's to give: this copy takes its window\n");
    }
    if (sRelay4) {
        fprintf(stderr, "bt3: net4: slot %d of 4 (the meeting point's), waiting for the other 3 copies' greetings...\n", sMe);
    } else if (addrs == NULL) {
        fprintf(stderr, "bt3: net4: slot %d of 4 on 127.0.0.1:%d, waiting for the other 3 copies (ports %d..%d)...\n", sMe, port + sMe, port, port + MESH_MAX - 1);
    } else {
        fprintf(stderr, "bt3: net4: slot %d of 4, waiting for the other 3 copies (%s)...\n", sMe, addrs);
    }
    t0 = SDL_GetTicksNS();
    for (;;) {
        uint64_t now = SDL_GetTicksNS();
        if (now - last > 50000000ull) {
            mesh_hello();
            last = now;
        }
        mesh_receive();
        if ((sMeshHeard | 1u << sMe) == 0xFu && (sMe == 0 || sMeshCfg) && (sMeshDone | 1u << sMe) == 0xFu &&
            (!sMeshSess || (sMeshSessOk | 1u << sMe) == 0xFu)) { /* (part 277: in the session mode, every greeting checked too) */
            break;
        }
        if (sRelay4) { /* (part 289) the links are open already: 25 s at most, and the meeting point's word (a session it closed) */
            Relay4_Check();
            if (now - t0 > 25000000000ull) {
                char line[160];
                snprintf(line, sizeof(line), "not all 4 copies greeted each other in 25 s after the links opened (heard %x, ready %x)", sMeshHeard, sMeshDone);
                Relay4_Fail(line);
            }
        }
        if (now - t0 > 120000000000ull) {
            fprintf(stderr, "bt3: net4: not all 4 copies answered in two minutes (heard %x, ready %x)\n", sMeshHeard, sMeshDone);
            MESH_END(R4END_GONE, 0xFu & ~(sMeshHeard | 1u << sMe), 2);
        }
        SDL_Delay(2);
    }
    mesh_hello(); /* (once more with every slot heard: a copy that waits for this one's word goes on) */
    if (sMeshSess) {
        sStartedMs = now_ms(); /* (part 277: for the log of the arrival) */
    }
    /* the blanks before any input can have arrived (0 .. delay) are idle for all four */
    for (k = 0; k < MESH_MAX; k++) {
        for (i = 0; i <= (uint32_t)sDelay; i++) {
            memcpy(sMIn[k][i], kIdle, PAD);
        }
        if (k == sMe || sMHave[k] < (uint32_t)sDelay + 1) {
            sMHave[k] = (uint32_t)sDelay + 1;
        }
    }
    {   /* (part 297: once a run; the online menu may begin several sessions) */
        static int registered;
        if (!registered) {
            registered = 1;
            atexit(mesh_at_exit);
        }
    }
    fprintf(stderr, "bt3: net4: the session's rules (slot 0's, word %08x): New mechanics %s, revive %s, fusion %s (%d s, buffs %s), 2 vs 1 buffs %s, "
                    "time %d s, speed %d%%, %s (fights played before: %d)\n",
            (unsigned)sSessCfg, Port_NetSessionRule(0) ? "on" : "off", Port_NetSessionRule(1) ? "on" : "off", Port_NetSessionRule(2) ? "on" : "off",
            Port_NetSessionRule(3), Port_NetSessionRule(4) ? "on" : "off", Port_NetSessionRule(5) ? "on" : "off", Port_NetSessionRule(6), rules_speed(),
            Port_NetSessionRule(7) ? "ranked series" : "not ranked", Port_NetSessionRule(8));
    fprintf(stderr, "bt3: net4: cap of fights of this match: %d (0 = none; from %s); the character select's clock: %d s (0 = off)\n",
            Port_NetSessionRule(9), sMe != 0 ? "slot 0's word" : Relay4_MaxFights() >= 0 ? "the matchmaker's mm.maxFights" : "BT3_MAX_FIGHTS / BT3_NET_RANKED",
            Port_NetSessionRule(10));
    if (sMeshSess) { /* (part 288) */
        if (mesh_opts_all()) {
            fprintf(stderr, "bt3: net4: each player's own camera type / screen shake: slot 0 %u/%u, slot 1 %u/%u, slot 2 %u/%u, slot 3 %u/%u\n",
                    (unsigned)(sMOpts[0] & 0xFF), (unsigned)(sMOpts[0] >> 8 & 0xFF), (unsigned)(sMOpts[1] & 0xFF), (unsigned)(sMOpts[1] >> 8 & 0xFF),
                    (unsigned)(sMOpts[2] & 0xFF), (unsigned)(sMOpts[2] >> 8 & 0xFF), (unsigned)(sMOpts[3] & 0xFF), (unsigned)(sMOpts[3] >> 8 & 0xFF));
        } else {
            fprintf(stderr, "bt3: net4: not every copy sent its player's camera type and screen shake (known %d%d%d%d): the game's defaults for all four\n",
                    sMOpts[0] != 0, sMOpts[1] != 0, sMOpts[2] != 0, sMOpts[3] != 0);
        }
    }
    if (sRollMax > 0) {
        fprintf(stderr, "bt3: net4: the 4 copies are connected (%u ms); slot %d, input delay %d blanks, rollback up to %d blanks (slot 0's)%s\n",
                (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull), sMe, sDelay, sRollMax, sLoss || sLatencyMs || sMeshJitter ? "; test line: loss / latency / jitter" : "");
        return;
    }
    fprintf(stderr, "bt3: net4: the 4 copies are connected (%u ms); slot %d, input delay %d blanks (slot 0's), lockstep%s\n",
            (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull), sMe, sDelay, sLoss || sLatencyMs || sMeshJitter ? "; test line: loss / latency / jitter" : "");
}

/* The local player's input of this blank (the local player 1, whatever the slot), for the blank `delay` later. */
static void mesh_sample(unsigned tick) {
    uint8_t mine[PAD];
    uint32_t at = (uint32_t)tick + (uint32_t)sDelay;

    {   /* (part 266, testing) BT3_NET_LEAVE_AT=<blank>: this copy's player leaves the session at that blank, wherever the
           game is (a fight too), as if he chose "Back to Online Menu" (the copy goes once that blank is sure) */
        static long leaveAt = -2;
        if (leaveAt == -2) {
            leaveAt = getenv("BT3_NET_LEAVE_AT") != NULL ? atol(getenv("BT3_NET_LEAVE_AT")) : -1;
        }
        if (leaveAt >= 0 && tick >= (unsigned long)leaveAt && sLeaveKind == 0) {
            fprintf(stderr, "bt3: net4: slot %d leaves at blank %u (BT3_NET_LEAVE_AT, testing)\n", sMe, tick);
            sLeaveKind = 2;
            sLeaveAt = tick;
        }
    }
    if (at < sMHave[sMe]) {
        return;
    }
    memcpy(mine, kIdle, PAD);
    if (sScript != NULL) {
        uint8_t all[MESH_MAX * PAD];
        if (fseek(sScript, (long)tick * MESH_MAX * PAD, SEEK_SET) == 0 && fread(all, 1, sizeof(all), sScript) == sizeof(all)) {
            memcpy(mine, all + sMe * PAD, PAD);
        }
    } else if (!Port_PadRead(0, mine)) {
        memcpy(mine, kIdle, PAD);
    }
    {   /* (part tv15b, testing) BT3_TEST_READY_MOVE=1: while this copy's battle is in its "Ready?" (the battle sequence's state
           2, the fighters already free) its player moves: the left stick to a side of its own that turns every 20 blanks, and
           Circle held every other turn (the scripts' pads otherwise). As a player who moves before "Fight": what the TV's
           replay has to show. Only the pad this copy sends (an input like any other: the 4 copies and the file get it). */
        static int on = -1;
        if (on < 0) {
            on = getenv("BT3_TEST_READY_MOVE") != NULL && atoi(getenv("BT3_TEST_READY_MOVE")) != 0;
        }
        if (on) {
            extern int Port_BattleSeqState(void);
            if (Port_BattleSeqState() == 2) {
                static const uint8_t kDir[4][2] = {{0x00, 0x80}, {0xFF, 0x80}, {0x80, 0x00}, {0x80, 0xFF}};
                int turn = (int)(tick / 20u + (unsigned)sMe) % 4;
                mine[4] = kDir[turn][0];
                mine[5] = kDir[turn][1];
                if ((tick / 20u) % 2u == 1u) {
                    mine[1] = (uint8_t)(mine[1] & ~0x20); /* (Circle, active low: the second byte's 0x20) */
                }
                if (tick % 20u == 0u) {
                    fprintf(stderr, "bt3: net4: (test) slot %d moves in the Ready at blank %u (for blank %u)\n", sMe, tick, at);
                }
            }
        }
    }
    PortSessPause_Sample(mine); /* (part 284) the player's own pause menu takes these buttons (the game gets an idle pad then) */
    memcpy(sMIn[sMe][at % RING], mine, PAD);
    sMHave[sMe] = at + 1;
}

/* Every blank up to `sure` ran with all four real inputs (lockstep: all of them): the next check value to send, and
   the other copies' that can be compared now. */
static void mesh_sync_check(uint32_t sure, unsigned tick) {
    uint32_t at = sure - sure % SYNC_EVERY;
    int j, k;

    if (at != 0 && sSyncMine[at / SYNC_EVERY % SYNC_SLOTS].tick == at) {
        sSyncOutTick = at;
        sSyncOutValue = sSyncMine[at / SYNC_EVERY % SYNC_SLOTS].value;
    }
    if (getenv("BT3_TEST_APART") != NULL && tick == (unsigned)atoi(getenv("BT3_TEST_APART"))) {
        sSyncOutValue ^= 1; /* testing: from that blank on this copy claims another game than it has, once */
    }
    for (j = 0; j < MESH_MAX; j++) {
        for (k = 0; j != sMe && k < SYNC_SLOTS; k++) {
            SyncNote *o = &sMSync[j][k];
            if (o->tick != 0 && o->tick <= sure) {
                const SyncNote *m = &sSyncMine[k];
                uint32_t was = o->tick;
                o->tick = 0;
                if (m->tick != was) {
                    continue;
                }
                sMeshCompared++;
                if (m->value != o->value) {
                    sMeshDiffer++;
                    if (sMeshApartAt == 0 || sMeshDiffer <= 8) {
                        fprintf(stderr, "bt3: net4: this copy (slot %d) and slot %d's differ at blank %u (%016llx, %016llx)\n", sMe, j, (unsigned)was,
                                (unsigned long long)m->value, (unsigned long long)o->value);
                    }
                    if (sMeshApartAt == 0) {
                        sMeshApartAt = was;
                    }
                }
            }
        }
    }
}

/* (part 225) The test traces of a session of 4 with rollback: what a blank's start is, noted every time the blank runs
   (again too), printed only once the blank is sure (every earlier blank ran with the 4 real inputs), so that the four
   copies' traces can be compared line by line as in lockstep. BT3_TRACE_NETSEL: the select's line, as in lockstep;
   BT3_TRACE_NETDIG: the check value (Port_NetDigest) and the game's three generators (the C library's, the twister's
   draws, VU0 R: they part as soon as anything the game simulates does), on every blank, menus and fight. */
static void mesh_trace_note(unsigned tick) {
    extern unsigned TeamSel_PortParHash(void); /* src/menu/menu_e_b.c */
    extern int TeamSel_PortParFrame(void);
    extern unsigned long long gPortRandNext; /* plat_sys.c */
    extern uint32_t gPortMtDraws, gPortVu0R; /* sys/rand.c, VU0 R */
    uint32_t g[4];
    unsigned i;

    if (!sMeshTrace && !sMeshDig) {
        return;
    }
    sMTr[tick % RING].frame = TeamSel_PortParFrame();
    sMTr[tick % RING].sel = sMTr[tick % RING].frame >= 0 ? TeamSel_PortParHash() : 0;
    if (sMeshDig) {
        unsigned long long h = 0xCBF29CE484222325ull;
        g[0] = (uint32_t)gPortRandNext;
        g[1] = (uint32_t)(gPortRandNext >> 32);
        g[2] = gPortMtDraws;
        g[3] = gPortVu0R;
        for (i = 0; i < sizeof(g); i++) {
            h = (h ^ ((const uint8_t *)g)[i]) * 0x100000001B3ull;
        }
        sMTr[tick % RING].dig = Port_NetDigest();
        sMTr[tick % RING].f4 = h;
    }
}

static void mesh_trace_out(uint32_t sure) {
    for (; sMTrOut < sure; sMTrOut++) {
        if (sMeshTrace && sMTr[sMTrOut % RING].frame >= 0) {
            printf("bt3: net4: blank %u selpar frame %d hash %08x\n", (unsigned)sMTrOut, sMTr[sMTrOut % RING].frame, sMTr[sMTrOut % RING].sel);
        }
        if (sMeshDig) {
            printf("bt3: net4: blank %u digest %016llx gens %016llx\n", (unsigned)sMTrOut, sMTr[sMTrOut % RING].dig, sMTr[sMTrOut % RING].f4);
        }
    }
}

/*
 * (part 225) A blank of a copy of 4 with rollback: roll_tick of the 2 copies for 3 others. Each other slot's pad, in a
 * blank whose input from it has not arrived, reads as its last known input (sMUsed keeps what each blank was given);
 * when the real input of any of the 3 differs from what a past blank was given, the game goes back to the earliest such
 * blank (the earliest of the 3) and runs up to the present again, without picture or sound. It never runs more than
 * the window (sRollMax) beyond the input of the slowest of the 3: there it waits, as lockstep does (6 s without it: the
 * session ends). Keeping together in time: each packet says how far its copy is beyond the receiver's input; the copy
 * furthest ahead of any other (the largest difference, not the average) lets its blanks come a millisecond later.
 */
static void mesh_roll_tick(unsigned tick) {
    uint32_t t, limit, sure, first;
    uint64_t t0, last;
    int k, low, why = -1;

    if (!sRollBegun) {
        sRollBegun = 1;
        for (k = 0; k < MESH_MAX; k++) {
            sMChk[k] = tick; /* nothing was given to an earlier blank */
        }
        sMTrOut = tick;
    }
    sync_note(tick); /* (the game as this blank finds it, whether the blank is new or run again) */
    mesh_trace_note(tick);
    if (sResim && tick >= sLive) {
        extern void PortSe_RunAgainEnds(unsigned first, unsigned live); /* snd_se.c */
        sResim = 0; /* caught up: this blank is the present again */
        PortSe_RunAgainEnds(sResimFrom, sLive);
    }
    if (!sResim) {
        extern void PortSe_BlankBegins(unsigned tick); /* snd_se.c: which effects this blank starts */
        PortSe_BlankBegins(tick);
        mesh_sample(tick);
        mesh_send_rinputs();
        mesh_receive();
        t0 = last = SDL_GetTicksNS();
        for (low = -1, k = 0; k < MESH_MAX; k++) { /* the slowest of the 3 */
            if (k != sMe && (low < 0 || sMHave[k] < sMHave[low])) {
                low = k;
            }
        }
        if (tick >= sMHave[low] + (uint32_t)sRollMax) {
            WaitMark w = wait_begin(t0);
            sMStalls++;
            sSecWaits++;
            for (;;) {
                uint64_t now = SDL_GetTicksNS();
                for (low = -1, k = 0; k < MESH_MAX; k++) {
                    if (k != sMe && (low < 0 || sMHave[k] < sMHave[low])) {
                        low = k;
                    }
                }
                if (tick < sMHave[low] + (uint32_t)sRollMax) {
                    break;
                }
                if (now - last > 4000000ull) {
                    mesh_send_rinputs(); /* (another copy may be waiting for a packet that was lost) */
                    last = now;
                }
                if (!mesh_receive()) {
                    SDL_DelayNS(200000);
                }
                if (now - t0 > MESH_QUIET_NS) {
                    fprintf(stderr, "bt3: net4: nothing from slot %d for %u s at blank %u: the session ends\n", low, (unsigned)(MESH_QUIET_NS / 1000000000ull), tick);
                    MESH_END(R4END_GONE, 1u << low, 2);
                }
            }
            wait_end(w, tick);
        }
        {   /* (see sTheirAhead: the same, against each of the 3; the largest difference counts) */
            int diff = -1000000;
            for (k = 0; k < MESH_MAX; k++) {
                if (k != sMe) {
                    int d = ((int)tick - (int)sMHave[k]) - (int)sMTheirAhead[k];
                    diff = d > diff ? d : diff;
                }
            }
            sMBalance += (diff * 16 - sMBalance) / 16;
            if (sMBalance >= 24 && getenv("BT3_NET_NOBALANCE") == NULL) { /* a blank and a half ahead of one or more */
                gPortPaceShiftNs += 1000000;
                sMSlowed++;
            }
        }
        sSecWaitMs += (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull);
        if (++sSecTicks >= 60) { /* a second of blanks: what the meter shows next */
            sShown[1] = (int)sSecRoll;
            sShown[2] = sSecRoll != 0 ? (int)(sSecRollTicks * 10 / sSecRoll) : 0;
            sShown[3] = (int)sSecWaits;
            sShown[4] = (int)sSecWaitMs;
            sShown[5] = sSecWaitMaxNs >= 30000000ull ? sSecWaitWhy : 0;
            sSecRoll = sSecRollTicks = sSecWaits = sSecWaitMs = sSecTicks = 0;
            sSecWaitMaxNs = 0;
        }
        first = tick;
        for (k = 0; k < MESH_MAX; k++) {
            if (k == sMe) {
                continue;
            }
            limit = sMHave[k] < tick ? sMHave[k] : tick;
            for (t = sMChk[k]; t < limit && memcmp(sMUsed[k][t % RING], sMIn[k][t % RING], PAD) == 0; t++) {
            }
            sMChk[k] = t;
            if (t < limit && t < first) { /* blank t was given something else than what slot k really pressed */
                first = t;
                why = k;
            }
        }
        if (first < tick) {
            sLive = tick;
            sResimFrom = first;
            sResim = 1;
            sMRolls++;
            sMRollTicks += tick - first;
            sMRollWhy[why]++;
            if (tick - first > sMRollDeepest) {
                sMRollDeepest = tick - first;
            }
            sSecRoll++;
            sSecRollTicks += tick - first;
            gPortResim = 1;
            Port_RollBack((int)(tick - first)); /* does not return: goes on after blank first's Port_RollSave below */
        }
        for (sure = tick, k = 0; k < MESH_MAX; k++) {
            if (k != sMe && sMChk[k] < sure) {
                sure = sMChk[k];
            }
        }
        mesh_sync_check(sure, tick); /* (every blank below `sure` was run with the 4 real inputs) */
        mesh_trace_out(sure);
        mesh_feed(sure); /* (part espect12) */
        tv_record(sure); /* (part tv15) */
        mesh_leave_due(sure); /* (part 237) */
        {   /* the log, every 30 s of blanks: how the last ones went (for a session played by hand) */
            static uint64_t lastNs;
            static unsigned lastTick, lastRolls, lastRollTicks, lastStalls, lastSlowed;
            uint64_t now = SDL_GetTicksNS();
            if (lastNs == 0 || tick < lastTick) {
                /* (part sessionfix) the first blank of a session: a new session of the same run starts again from blank 0
                   with its counters at 0 (mesh_menu_begin), so the baselines of the session before do not count (they gave
                   "4294958296 blanks ... 4294967027 rollbacks" in the owner's log, 2026-11-28) */
                lastNs = now;
                lastTick = tick;
                lastRolls = sMRolls;
                lastRollTicks = sMRollTicks;
                lastStalls = sMStalls;
                lastSlowed = sMSlowed;
            } else if (tick - lastTick >= 1800) {
                fprintf(stderr, "bt3: net4: blank %u: %u blanks in %.1f s (%.0f a second); %u rollbacks (%u blanks run again), %u waits at the window, slowed %u ms; sure %u; "
                                "beyond each slot's input %d %d %d %d, they say %d %d %d %d\n",
                        tick, tick - lastTick, (double)(now - lastNs) / 1e9, (double)(tick - lastTick) * 1e9 / (double)(now - lastNs), sMRolls - lastRolls,
                        sMRollTicks - lastRollTicks, sMStalls - lastStalls, sMSlowed - lastSlowed, (unsigned)sure, (int)tick - (int)sMHave[0], (int)tick - (int)sMHave[1],
                        (int)tick - (int)sMHave[2], (int)tick - (int)sMHave[3], (int)sMTheirAhead[0], (int)sMTheirAhead[1], (int)sMTheirAhead[2], (int)sMTheirAhead[3]);
                lastNs = now;
                lastTick = tick;
                lastRolls = sMRolls;
                lastRollTicks = sMRollTicks;
                lastStalls = sMStalls;
                lastSlowed = sMSlowed;
            }
        }
    }
    if (Port_RollSave() != 0) {
        sTick = tick; /* back at this blank, to run from here again */
    }
    gPortResim = sResim;
    for (k = 0; k < MESH_MAX; k++) {
        if (k != sMe) {
            memcpy(sMUsed[k][tick % RING], sMIn[k][(tick < sMHave[k] ? tick : sMHave[k] - 1) % RING], PAD);
        }
    }
}

/* (part 277) A blank of the session mode's start-up (the logos and the card check, up to the character select: Port_NetWarp,
   as warp_tick of the 2 copies). Nobody plays it: the 4 pads are given nothing pressed and the copy goes on without waiting
   for the others, without picture (gPortResim), not held to real time. A greeting a second keeps the line open. */
static void mesh_warp_tick(unsigned tick) {
    static uint64_t last;
    uint64_t now = SDL_GetTicksNS();
    uint32_t at = (uint32_t)tick + (uint32_t)sDelay;
    int k;

    for (k = 0; k < MESH_MAX; k++) {
        while (sMHave[k] <= at) {
            memcpy(sMIn[k][sMHave[k] % RING], kIdle, PAD);
            sMHave[k]++;
        }
    }
    if (now - last > 1000000000ull) {
        mesh_hello();
        last = now;
    }
    mesh_receive();
    gPortResim = 1;
}

/* (part 277) The first blank after the start-up: waits (a minute at most) until the other 3 have arrived too, and all 4 must
   have arrived at the same blank, else the 4 games are not the same. A copy that has arrived answers each copy that asks
   (mesh_receive), also after it has gone on. */
static void mesh_meet(unsigned tick) {
    uint64_t t0 = SDL_GetTicksNS(), last = 0;
    int k, all;

    sMArr[sMe] = tick;
    for (k = 0; k < MESH_MAX; k++) {
        if (sMAbsent & 1u << k) {
            sMArr[k] = tick; /* (part lobbyfull) a CPU / empty slot: nobody to meet */
        }
    }
    for (;;) {
        uint64_t now = SDL_GetTicksNS();
        for (all = 1, k = 0; k < MESH_MAX; k++) {
            all = all && sMArr[k] != 0;
        }
        if (all) {
            break;
        }
        if (last == 0 || now - last > 50000000ull) {
            uint32_t a[5] = {MAGIC, T_MESH_ARRIVED, (uint32_t)sMe, tick, 1};
            for (k = 0; k < MESH_MAX; k++) {
                if (k != sMe && sMArr[k] == 0) {
                    mesh_send(k, a, (int)sizeof(a));
                }
            }
            last = now;
        }
        if (!mesh_receive()) {
            SDL_DelayNS(200000);
        }
        for (k = 0; k < MESH_MAX; k++) {
            if (k != sMe && sMGone[k] != 0 && sMArr[k] == 0) {
                fprintf(stderr, "bt3: net4: slot %d left before the character select: the session ends\n", k);
                MESH_END(R4END_LEFT, 1u << k, 2);
            }
        }
        if (now - t0 > 60000000000ull) {
            fprintf(stderr, "bt3: net4: not all 4 copies reached the character select in a minute (blanks of arrival %u %u %u %u): the session ends\n",
                    (unsigned)sMArr[0], (unsigned)sMArr[1], (unsigned)sMArr[2], (unsigned)sMArr[3]);
            MESH_END(R4END_GONE, (sMArr[0] == 0 ? 1u : 0u) | (sMArr[1] == 0 ? 2u : 0u) | (sMArr[2] == 0 ? 4u : 0u) | (sMArr[3] == 0 ? 8u : 0u), 2);
        }
        Gs_HoldFrame(); /* (the window stays alive meanwhile: its last picture) */
    }
    sMeshMet = 1;
    for (k = 0; k < MESH_MAX; k++) {
        if (sMArr[k] != tick) {
            fprintf(stderr, "bt3: net4: slot %d reached the character select at blank %u, this copy (slot %d) at %u: the 4 games are not the same; "
                            "the session ends\n", k, (unsigned)sMArr[k], sMe, tick);
            MESH_END(R4END_NOTSAME, 0, 2);
        }
    }
    fprintf(stderr, "bt3: net4: all 4 at the character select (blank %u), %u ms after connecting\n", tick, (unsigned)(now_ms() - sStartedMs));
}

static void mesh_spec_tick(unsigned tick); /* (part espect12b, below) */
/* A blank of a copy of 4: its input out, and on only with all 4 inputs of this blank. */
static void mesh_tick(unsigned tick) {
    uint64_t t0, last;
    int k;

    if (sMSpec) { /* (part espect12b) a spectator: the feed's inputs, no mesh */
        mesh_spec_tick(tick);
        return;
    }
    tv_note_blank(tick); /* (part tv15) */
    if (sMeshSess && !sArrived) { /* (part 277) the session mode's start-up, then the meeting */
        mesh_warp_tick(tick);
        return;
    }
    if (sMeshSess && !sMeshMet) {
        mesh_meet(tick);
    }
    if (sRollMax > 0) { /* (part 225) */
        mesh_roll_tick(tick);
        return;
    }
    mesh_sample(tick);
    mesh_send_inputs();
    mesh_receive();
    t0 = last = SDL_GetTicksNS();
    for (;;) {
        uint64_t now = SDL_GetTicksNS();
        for (k = 0; k < MESH_MAX && (k == sMe || sMHave[k] > tick); k++) {
        }
        if (k == MESH_MAX) {
            break;
        }
        if (now - last > 4000000ull) {
            mesh_send_inputs(); /* (another copy may be waiting for a packet that was lost) */
            last = now;
        }
        if (!mesh_receive()) {
            SDL_DelayNS(200000);
        }
        if (now - t0 > MESH_QUIET_NS) {
            fprintf(stderr, "bt3: net4: nothing from slot %d for %u s at blank %u: the session ends\n", k, (unsigned)(MESH_QUIET_NS / 1000000000ull), tick);
            MESH_END(R4END_GONE, 1u << k, 2);
        }
    }
    sync_note(tick); /* (nothing is guessed: every blank is sure when it begins) */
    mesh_sync_check(tick, tick);
    mesh_feed(tick); /* (part espect12) */
    tv_record(tick); /* (part tv15) */
    mesh_leave_due(tick); /* (part 237) */
    if (sMeshTrace) {
        extern unsigned TeamSel_PortParHash(void); /* src/menu/menu_e_b.c: the parallel select's state (BT3_SEL_PAR) */
        extern int TeamSel_PortParFrame(void);
        int frame = TeamSel_PortParFrame();
        if (frame >= 0) {
            printf("bt3: net4: blank %u selpar frame %d hash %08x\n", tick, frame, TeamSel_PortParHash());
        }
    }
    if (sMeshDig) { /* (part 225, BT3_TRACE_NETDIG: the same line as with rollback, to compare the two) */
        mesh_trace_note(tick);
        printf("bt3: net4: blank %u digest %016llx gens %016llx\n", tick, sMTr[tick % RING].dig, sMTr[tick % RING].f4);
    }
}

/* (part espect12b; the owner's bug, 2026-11-30: "un loop intermitente ... entre la captura 2 y 3") While the spectator waits or
   runs ahead without picture, the window's events are taken WITHOUT presenting a picture: Gs_HoldFrame presents again with
   nothing new drawn, and with two buffers that showed the last two pictures in turn (the room, the joining page). The window
   keeps the last picture it presented (the joining page, or the fight's last frame). */
static void spec4_pump(void) {
    extern void PortInput_Fresh(void); /* gs_input.c: the window's events (the render thread's own when it has the window) */
    PortInput_Fresh();
}

/* (part espect12b) The spectator's session ends (does not return): why (SPEC4_END_*) kept for the room, the log, then back
   to the menu as it was (Port_NetSessionEnd tells the meeting point what is needed: "unwatch", or the room left). */
static void mesh_spec_end(int why, const char *line) {
    extern void Port_SessionReturn(void); /* gs/state.c */
    static const char *const kWhy[9] = {"", "back to the room (the spectator's choice)", "back to the online menu (the spectator's choice)",
                                        "the players' session is over", "the lobby's leader removed this spectator", "the room was closed / the line lost",
                                        "another game (release or game data) than the players'", "the fight cannot be followed (its feed stopped or has a hole)",
                                        "this copy's fight came apart from the players'"};
    sMSpecEnd = why;
    if (sTvPlay) { /* (part tv15) the replayed fight's summary hash (the players' result "summary <hash>"): the same fight */
        extern int Bt3MatchStats_Json(char *out, int size);
        extern unsigned long long Bt3MatchStats_Hash(const char *s, int n);
        extern int Bt3MatchStats_Ready(void);
        static char sum[4096];
        int n = Bt3MatchStats_Ready() != 0 ? Bt3MatchStats_Json(sum, (int)sizeof(sum)) : -1;
        if (n > 0) {
            extern void Relay4_SummarySlots(char *summary);
            Relay4_SummarySlots(sum); /* (as the players' result: the meeting point's slots) */
            fprintf(stderr, "bt3: tv: the replay's fight closed: summary %016llx (%d bytes)\n", Bt3MatchStats_Hash(sum, n), n);
        } else {
            fprintf(stderr, "bt3: tv: the replay ended before its fight closed\n");
        }
    }
    fprintf(stderr, "bt3: net4: spectator: the end at blank %u: %s%s%s; %u checks against the emitter, %u differed%s; %u blanks run without picture, "
                    "%u waits for the feed\n", (unsigned)sTick, why >= 1 && why <= 8 ? kWhy[why] : "?", line != NULL ? ": " : "", line != NULL ? line : "",
            sMSpecCompared, sMSpecDiffered, sMSpecApartAt != 0 ? " (see above)" : "", sMSpecSkipped, sMSpecWaits);
    gPortExitFade = 1.0f; /* (the room comes in from black, as after a player's session) */
    gPortExitFadeDir = -1;
    fflush(NULL);
    {
        extern void TeamSel_PortSessionEnds(void);
        TeamSel_PortSessionEnds();
    }
    Port_SessionReturn(); /* (Port_NetSessionEnd, then the menu's state: does not return) */
    exit(2);
}

/* (part espect12b) What can end the spectator's session at any blank: its own choice, the leader's removal, the room gone. */
static void mesh_spec_service(void) {
    extern int Relay4_SpecGone(void);
    int a = sMSpecAsk, g;
    if (a != 0) {
        sMSpecAsk = 0;
        mesh_spec_end(a == 2 ? SPEC4_END_MENU : SPEC4_END_ROOM, NULL);
    }
    g = Relay4_SpecGone();
    if (g != 0) {
        mesh_spec_end(g == 2 ? SPEC4_END_KICKED : SPEC4_END_CLOSED, NULL);
    }
}

/* (part espect12b) The spectator's start (mesh_spec_menu_begin): the emitter's configuration of the session first (its
   first message; 30 s at most), the same game (release, gameplay fingerprint), then the session's start as a copy's,
   without the mesh. */
static void mesh_spec_start(void) {
    Relay4SpecCfg c;
    unsigned long long fp = 0;
    uint64_t t0 = SDL_GetTicksNS(), last = 0;
    uint32_t i;
    int k;

    fprintf(stderr, "bt3: net4: spectator: the session of the room's fight, from its first blank, without the mesh (the meeting point's feed)\n");
    for (;;) {
        int ended, lost;
        unsigned quiet;
        uint64_t now = SDL_GetTicksNS();
        if (Relay4_SpecCfg(&c)) {
            break;
        }
        Relay4_SpecHave(&ended, &lost, &quiet);
        mesh_spec_service();
        if (lost || ended || now - t0 > 30000000000ull) {
            mesh_spec_end(lost ? SPEC4_END_LOST : SPEC4_END_OVER, ended || lost ? "before the session's configuration came" : "the session's configuration did not come in 30 s");
        }
        if (now - last > 16000000ull) {
            last = now;
            spec4_pump(); /* (the room's "joining" page stays: nothing presented) */
        }
        SDL_Delay(2);
    }
    fp_wait();
    if (c.release != PORT_RELEASE || !fprint_mine(&fp) || fp != c.fp) {
        char line[200];
        snprintf(line, sizeof(line), "the players' release %u, gameplay fingerprint %016llx; this copy's %u, %016llx", c.release, c.fp, (unsigned)PORT_RELEASE, fp);
        mesh_spec_end(SPEC4_END_NOTSAME, line);
    }
    sMe = c.me;
    sMeshSess = 1;
    mesh_sess_begin(); /* (the session's own save folder, emptied; the select; this player's voice language) */
    sMode = MESH_MODE;
    sTick = 0;
    memset(sMIn, 0, sizeof(sMIn));
    memset(sMHave, 0, sizeof(sMHave));
    memset(sMSync, 0, sizeof(sMSync));
    memset(sMGone, 0, sizeof(sMGone));
    sLeaveKind = 0;
    sSelTimeoutMask = -1;
    memset(sSyncMine, 0, sizeof(sSyncMine));
    sSyncOutTick = 0;
    sSyncOutValue = 0;
    sMeshHeard = sMeshDone = sMeshSessOk = 0xFu;
    sMeshCfg = 1;
    sMeshMet = 1; /* (no meeting: the feed is the players' own blanks) */
    sMQn = 0;
    sLoss = sLatencyMs = sMeshJitter = 0;
    sMeshTrace = getenv("BT3_TRACE_NETSEL") != NULL && atoi(getenv("BT3_TRACE_NETSEL")) != 0;
    sMeshDig = getenv("BT3_TRACE_NETDIG") != NULL && atoi(getenv("BT3_TRACE_NETDIG")) != 0;
    sScript = NULL;
    sDelay = (int)c.delay > 30 ? 30 : (int)c.delay;
    sRules = c.rules;
    sSessCfg = c.sesscfg;
    for (k = 0; k < MESH_MAX; k++) {
        sMOpts[k] = c.opts[k];
    }
    SDL_strlcpy(sMKind, c.kinds, sizeof(sMKind));
    sMAbsent = 0;
    for (k = 0; k < MESH_MAX; k++) {
        if (sMKind[k] != 'H') {
            sMAbsent |= 1u << k;
        }
    }
    sLobbyLv = c.lv;
    sLobbyHost = c.host;
    sMSpecLeader = c.leader;
    sRollMax = 0;
    sChecked = sLive = 0;
    sResim = sRollBegun = 0;
    sMSpecSkip = sMSpecNudge = 0;
    sMSpecSound = 0;
    sMSpecFollow = sMe;
    for (k = 0; k < MESH_MAX; k++) { /* (the blanks before any input, as the copies: idle; the feed has them too) */
        for (i = 0; i <= (uint32_t)sDelay; i++) {
            memcpy(sMIn[k][i], kIdle, PAD);
        }
    }
    Relay4_SpecSession(1); /* (the fighters' places of the meeting point: the emitter's) */
    {   /* the players' nicks for the HUD and the select, as the copies set them (mesh_start) */
        extern int Relay4_CosmSlotOfFighter(int f);
        extern void Bt3HudInfo_SetName(int f, const char *name);
        static Relay4MenuView nv;
        static char tvNick[4][20];
        Relay4_MenuView(&nv);
        if (sTvPlay) { /* (part tv15) the TV's replay: the players' nicks of the TV's list (their current ones) */
            NetTv_PlayNicks(tvNick);
        }
        for (k = 0; k < MESH_MAX; k++) {
            int m = Relay4_CosmSlotOfFighter(k);
            const char *n = sMKind[k] == 'H' && m >= 0 && m < 4 ? (sTvPlay ? tvNick[m] : nv.nick[m]) : sMKind[k] == 'C' ? "CPU" : "";
            Bt3HudInfo_SetName(k, n);
        }
    }
    sStartedMs = now_ms();
    fprintf(stderr, "bt3: net4: spectator: the session's rules word %08x, slots %s, CPU level %d, input delay %d; the emitter is game slot %d (followed first); "
                    "the configuration came in %u ms\n", (unsigned)sSessCfg, sMKind, sLobbyLv, sDelay, sMe, (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull));
}

/* (part tv15) THE TV'S REPLAY's own text (the online menu's catalog: translations/port/<lang>.json "tbo/..." by its English) */
static const char *tv_text(const char *english) {
    extern const char *MenuTranslation_Line(const char *original);
    const char *t = MenuTranslation_Line(english);
    return t != NULL ? t : english;
}
extern void Port_UiBannerProgress(float fraction); /* ui.cpp (part tv15): a bar under the banner's line, < 0 none */
/* (part tv15) the replay's pause: the picture freezes with its line (the game's own pause is game state: it would make the
   session another one); START goes on, Triangle back to the TV. The window stays alive; nothing of the game runs. */
static void mesh_spec_end(int why, const char *line);
extern void Port_HangQuietFor(unsigned seconds); /* plat_hang.c */
static void tv_pause(unsigned tick) {
    unsigned char d[18];
    unsigned held = 0xFFFFu, now;
    uint64_t t0 = SDL_GetTicksNS(), testMs = 0;
    const char *tp = getenv("BT3_TEST_TV_PAUSE");
    if (tp != NULL && strchr(tp, ':') != NULL) {
        testMs = (uint64_t)strtoul(strchr(tp, ':') + 1, NULL, 10);
    }
    sTvPauseAsk = 0;
    sTvPaused = 1;
    fprintf(stderr, "bt3: tv: paused at blank %u (the picture only)\n", tick);
    Port_UiBannerProgress(-1.0f);
    Port_UiBanner(tv_text("Paused. START: go on. Triangle: back to the TV."), 0);
    for (;;) {
        unsigned pressed;
        Port_HangQuietFor(5); /* (plat_hang.c: no vertical blank while paused is not a hang; a "bt3_hang.txt" was written after
                                 20 s of pause, 2026-12-04) */
        spec4_pump();
        memset(d, 0, sizeof(d));
        d[0] = d[1] = 0xFF;
        Port_PadRead(0, d);
        now = ~((unsigned)d[0] | ((unsigned)d[1] << 8)) & 0xFFFFu;
        pressed = held == 0xFFFFu ? 0u : now & ~held;
        held = now;
        if ((pressed & 0x0008u) || (testMs != 0 && SDL_GetTicksNS() - t0 >= testMs * 1000000ull)) { /* START */
            break;
        }
        if (pressed & 0x1000u) { /* Triangle */
            sTvPaused = 0;
            Port_UiBanner(NULL, 0);
            mesh_spec_end(SPEC4_END_ROOM, "back to the TV (from the pause)");
        }
        Gs_HoldFrame();
        SDL_Delay(16);
    }
    sTvPaused = 0;
    Port_HangQuietFor(0);
    Port_UiBanner(NULL, 0);
    fprintf(stderr, "bt3: tv: going on at blank %u after %u ms\n", tick, (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull));
}
static void tv_spec_pace(unsigned tick) {
    static uint64_t lastHold;
    const uint8_t *pads;
    unsigned blanks = 0, frames = 0, start = 0, from;
    int fight = 1, skip;
    NetTv_PlayData(&pads, &blanks, &frames, &start, &fight);
    /* (part tv15b, the owner: "la repeticion deberia empezar desde el opening de los personajes ... apenas termina la pantalla
       de carga de luego de elegir mapa") the picture from the fight's opening (the file's openFrame: the first blank of its
       intro, right after the stage's loading screen), so the entrances, the "Ready?" (the fighters already move there) and
       the "Fight" are seen; every blank before it runs too, only without picture. A file without it: a second before the
       fight's start, as tv15 did. */
    from = NetTv_PlayOpen();
    if (from == 0) {
        from = start > 60u ? start - 60u : 0u;
    }
    if (tick < from) { /* (a new replay, or still before its opening: no skip of the spectator's) */
        sTvSkipFrom = -1;
        sTvSkipAsk = 0;
    }
    {   /* (testing) BT3_TEST_TV_SKIP=<blank>[,<blank>...]: the spectator's START in the intro at those blanks (Port_NetTvSkipAsk) */
        const char *ts = getenv("BT3_TEST_TV_SKIP");
        while (ts != NULL && *ts != '\0') {
            if ((unsigned)atoi(ts) == tick) {
                fprintf(stderr, "bt3: tv: (test) START of the spectator at blank %u\n", tick);
                Port_NetTvSkipAsk();
            }
            ts = strchr(ts, ',');
            ts = ts != NULL ? ts + 1 : NULL;
        }
    }
    {   /* (part tv15b) the spectator's skip of the part of the intro shown now (Port_NetTvSkipAsk): without picture while the
           battle sequence stays in that state (never past the fight's start) */
        extern int Port_BattleSeqState(void);
        int s = Port_BattleSeqState();
        if (sTvSkipAsk) {
            sTvSkipAsk = 0;
            if (sTvSkipFrom < 0 && tick >= from && (s == 0 || s == 1)) {
                sTvSkipFrom = s;
                fprintf(stderr, "bt3: tv: START of the spectator at blank %u: the %s without picture\n", tick, s == 0 ? "stage's fly-through" : "entrances");
            }
        }
        if (sTvSkipFrom >= 0 && (s != sTvSkipFrom || tick >= start)) {
            fprintf(stderr, "bt3: tv: the skip is over at blank %u (the battle sequence %d)\n", tick, s);
            sTvSkipFrom = -1;
        }
    }
    skip = tick < from || sTvSkipFrom >= 0;
    {   /* the battle sequence's states as the replay passes them (the log: what is seen from where) */
        extern int Port_BattleSeqState(void);
        extern unsigned gPortVBlanks;
        static int last = -2;
        int s = Port_BattleSeqState();
        if (s != last) {
            fprintf(stderr, "bt3: tv: blank %u (vertical blank %u): the battle sequence %d -> %d%s\n", tick, gPortVBlanks, last, s, skip ? " (without picture)" : "");
            last = s;
        }
    }
    if (sMSpecSkip && !skip) {
        extern void Port_AdxResync(void);
        Port_AdxResync();
        Port_UiBannerProgress(-1.0f);
        Port_UiBanner(NULL, 0);
        if (tick > from) {
            fprintf(stderr, "bt3: tv: the picture again at blank %u (%u blanks without picture in all)\n", tick, sMSpecSkipped);
        } else {
            fprintf(stderr, "bt3: tv: fight %d reached at blank %u (%s; the fight at %u; %u blanks without picture, %u ms since the session began)\n", fight, tick,
                    NetTv_PlayOpen() != 0 ? "its opening" : "a second before the fight: the file has no opening", start, sMSpecSkipped, now_ms() - sStartedMs);
        }
    }
    sMSpecSkip = skip;
    sMSpecNudge = 0;
    if (skip) {
        static uint64_t rateNs, holdNs;
        static unsigned rateTick;
        uint64_t now = SDL_GetTicksNS();
        sMSpecSkipped++;
        if (rateNs == 0 || tick < rateTick) {
            rateNs = now;
            rateTick = tick;
            holdNs = 0;
        } else if (tick - rateTick >= 1000u) { /* (measured: the blanks a second without picture, and the banner's share) */
            extern uint64_t gGsResimGifNs, gGsResimListNs; /* gs_core.c */
            fprintf(stderr, "bt3: tv: blanks %u..%u without picture: %.0f a second (%u ms; of it the banner and the window %u ms, the GIF channel %u ms, "
                            "the frames' lists %u ms)\n", rateTick, tick, (double)(tick - rateTick) * 1e9 / (double)(now - rateNs),
                    (unsigned)((now - rateNs) / 1000000ull), (unsigned)(holdNs / 1000000ull), (unsigned)(gGsResimGifNs / 1000000ull),
                    (unsigned)(gGsResimListNs / 1000000ull));
            rateNs = now;
            rateTick = tick;
            holdNs = 0;
            gGsResimGifNs = gGsResimListNs = 0;
        }
        if (now - lastHold > 100000000ull && tick >= from) { /* (the spectator's skip: short; the last picture stays) */
            lastHold = now;
            Gs_HoldFrame();
            spec4_pump();
        } else if (now - lastHold > 100000000ull) {
            char line[160];
            float f = from > 0 ? (float)(int)tick / (float)(int)from : 1.0f; /* (through int: no u64 -> float helper) */
            lastHold = now;
            snprintf(line, sizeof(line), "%s %d", tv_text("Loading the replay. Fight"), fight);
            Port_UiBanner(line, 0);
            Port_UiBannerProgress(f > 1.0f ? 1.0f : f);
            Gs_HoldFrame();
            spec4_pump();
            holdNs += SDL_GetTicksNS() - now;
        }
    }
    {   /* (testing) BT3_TEST_TV_PAUSE=<blank>:<ms>: the pause at that blank, for that long */
        const char *tp = getenv("BT3_TEST_TV_PAUSE");
        if (tp != NULL && (unsigned)atoi(tp) == tick) {
            sTvPauseAsk = 1;
        }
    }
    if (sTvPauseAsk && !skip) {
        tv_pause(tick);
    }
}

/* (part espect12b) A blank of the spectator: its 4 inputs from the feed (waiting for them when they have not come), the
   start-up without picture as the copies', then kept ~SPEC4_LEAD blanks behind the feed's newest. */
static void mesh_spec_tick(unsigned tick) {
    uint8_t in[MESH_MAX][PAD];
    int ended, lost, k;
    unsigned quiet, have = Relay4_SpecHave(&ended, &lost, &quiet);
    uint32_t want = sArrived ? (uint32_t)SPEC4_LEAD : 1u;

    mesh_spec_service();
    if (have <= tick) {
        uint64_t t0 = SDL_GetTicksNS(), last = 0;
        if (sArrived) {
            sMSpecWaits++;
        }
        for (;;) {
            uint64_t now = SDL_GetTicksNS();
            have = Relay4_SpecHave(&ended, &lost, &quiet);
            if (have > tick && (ended || have >= tick + want)) {
                break;
            }
            mesh_spec_service();
            if (ended && have <= tick) {
                mesh_spec_end(lost ? SPEC4_END_LOST : SPEC4_END_OVER, NULL);
            }
            if (quiet > 12000) {
                mesh_spec_end(SPEC4_END_LOST, "nothing of the feed for 12 s");
            }
            if (now - last > 16000000ull) {
                last = now;
                spec4_pump(); /* (the last picture stays, the window alive) */
            }
            SDL_DelayNS(1000000ull);
            (void)t0;
        }
    }
    if (!Relay4_SpecBlank(tick, in)) {
        mesh_spec_end(SPEC4_END_LOST, "a blank of the feed is missing");
    }
    for (k = 0; k < MESH_MAX; k++) {
        memcpy(sMIn[k][tick % RING], in[k], PAD);
        sMHave[k] = tick + 1;
    }
    if (sMeshSess && !sArrived) { /* (the session's start-up, as the copies': no picture, not held to real time) */
        gPortResim = 1;
        return;
    }
    if (tick % SYNC_EVERY == 0) { /* this copy's check value against the emitter's for the same blank (each feed message's) */
        unsigned long long theirs;
        sync_note(tick);
        if (tick != 0 && Relay4_SpecNote(tick, &theirs)) {
            uint64_t mine = sSyncMine[tick / SYNC_EVERY % SYNC_SLOTS].value;
            sMSpecCompared++;
            if (getenv("BT3_TEST_SPEC4_APART") != NULL && tick >= (unsigned)atoi(getenv("BT3_TEST_SPEC4_APART"))) {
                mine ^= 1; /* (testing: this copy claims another fight) */
            }
            if (mine != theirs) {
                char line[120];
                sMSpecDiffered++;
                sMSpecApartAt = tick;
                snprintf(line, sizeof(line), "blank %u: this copy %016llx, the emitter %016llx", tick, (unsigned long long)mine, theirs);
                fprintf(stderr, "bt3: net4: spectator: %s\n", line);
                mesh_spec_end(SPEC4_END_APART, line);
            }
        }
    }
    if (sMeshDig) { /* (BT3_TRACE_NETDIG: the same line as the copies', to compare) */
        mesh_trace_note(tick);
        printf("bt3: net4: blank %u digest %016llx gens %016llx\n", tick, sMTr[tick % RING].dig, sMTr[tick % RING].f4);
    }
    if (sMeshTrace) {
        extern unsigned TeamSel_PortParHash(void);
        extern int TeamSel_PortParFrame(void);
        int frame = TeamSel_PortParFrame();
        if (frame >= 0) {
            printf("bt3: net4: blank %u selpar frame %d hash %08x\n", tick, frame, TeamSel_PortParHash());
        }
    }
    if (sTvPlay) { /* (part tv15) the TV's replay: without picture up to a second before the chosen fight, then at its own pace */
        tv_spec_pace(tick);
    } else {   /* the pace: ~SPEC4_LEAD blanks behind the newest; far behind: without picture until back there; a little: one blank in 16 */
        uint32_t behind = have - tick;
        if (!sMSpecSkip && behind > (uint32_t)SPEC4_LEAD + 90u) {
            sMSpecSkip = 1;
            fprintf(stderr, "bt3: net4: spectator: %u blanks behind the feed at blank %u: catching up without picture\n", behind, tick);
        } else if (sMSpecSkip && behind <= (uint32_t)SPEC4_LEAD) {
            extern void Port_AdxResync(void); /* gs/snd_adx.c */
            sMSpecSkip = 0;
            Port_AdxResync(); /* (the streams the game's state says play now: none was started while it ran ahead) */
            fprintf(stderr, "bt3: net4: spectator: caught up at blank %u (%u blanks without picture so far)\n", tick, sMSpecSkipped);
        }
        sMSpecNudge = !sMSpecSkip && behind > (uint32_t)SPEC4_LEAD + 24u && tick % 16 == 0;
        if (sMSpecSkip) {
            static uint64_t lastHold;
            uint64_t now = SDL_GetTicksNS();
            sMSpecSkipped++;
            if (now - lastHold > 100000000ull) { /* (the window alive while it runs ahead) */
                lastHold = now;
                spec4_pump();
            }
        }
        if (tick % 1800 == 0) {
            static uint64_t lastNs;
            static unsigned lastTick, lastSkipped;
            uint64_t now = SDL_GetTicksNS();
            if (lastNs != 0 && tick > lastTick) {
                fprintf(stderr, "bt3: net4: spectator: blank %u, %u blanks behind the feed's newest; %u checks, %u differed; %.0f blanks a second (%u without picture)\n",
                        tick, behind, sMSpecCompared, sMSpecDiffered, (double)(tick - lastTick) * 1e9 / (double)(now - lastNs), sMSpecSkipped - lastSkipped);
            }
            lastNs = now;
            lastTick = tick;
            lastSkipped = sMSpecSkipped;
        }
    }
    if (!sMSpecSound) { /* (the start-up's streams were not played: once it is over, what plays now; espect12b) */
        extern void Port_AdxResync(void);
        sMSpecSound = 1;
        if (!sMSpecSkip) {
            Port_AdxResync();
        }
    }
    if (sLeaveKind != 0) { /* the session ends for everybody (the same blank on every copy): this copy too, after the fade */
        if (sTick < sLeaveAt + EXIT_FADE_BLANKS) {
            gPortExitFadeDir = 1;
        } else {
            mesh_spec_end(SPEC4_END_OVER, "the players leave the session");
        }
    }
    gPortResim = sMSpecSkip || sMSpecNudge;
}

int Port_NetActive(void) {
    if (sMode < 0) { /* first asked: connected from the start if the environment says so */
        const char *host = getenv("BT3_NET_HOST"), *join = getenv("BT3_NET_JOIN"), *watch = getenv("BT3_NET_SPECTATE");
        sMode = 0;
        if (getenv("BT3_NET_PEERS") != NULL) { /* (part 186) a session of 4 copies by loopback, testing */
            extern void Port_HangQuietFor(unsigned seconds); /* (part pistas) */
            Port_HangQuietFor(180);
            if (Port_NetMeshCopies() != MESH_MAX) {
                fprintf(stderr, "bt3: net4: BT3_NET_PEERS=%s: only 4 is known\n", getenv("BT3_NET_PEERS"));
                exit(2);
            }
            mesh_start();
            return 1;
        }
        if (host != NULL || join != NULL || watch != NULL) {
            sSession = getenv("BT3_NET_SESSION") != NULL;
            net_start(host != NULL ? 1 : join != NULL ? 2 : 3, host, join != NULL ? join : watch);
        }
    }
    return sMode > 0;
}

/* A new vertical blank begins (Port_VBlank): this player's input made now takes effect `delay` blanks on; then
   wait until the other player's input for THIS blank is here. */
/* The local player's input of this blank, entered for the blank `delay` later (once per blank). */
static void sample_local(unsigned tick) {
    uint8_t mine[PAD];
    uint32_t at = (uint32_t)tick + (uint32_t)sDelay;

    if (at < sHave[sMe]) {
        return;
    }
    memcpy(mine, kIdle, PAD);
    if (sScript != NULL) {
        uint8_t both[2 * PAD];
        if (fseek(sScript, (long)tick * 2 * PAD, SEEK_SET) == 0 && fread(both, 1, sizeof(both), sScript) == sizeof(both)) {
            memcpy(mine, both + sMe * PAD, PAD);
        }
    } else if (!Port_PadRead(0, mine)) {
        memcpy(mine, kIdle, PAD);
    }
    memcpy(sIn[sMe][at % RING], mine, PAD);
    sHave[sMe] = at + 1;
}

#define QUIET_NS 6000000000ull /* this long without the input the game is waiting for: the other player is gone */

static void ended(const char *why, unsigned tick) {
    fprintf(stderr, "bt3: net: %s (blank %u)\n", why, tick);
    Port_UiNotice(why);
    sSpecNoticed = 1;
    if (sSession) {
        Port_NetLeave(); /* back to the game as it normally is */
    }
    exit(2);
}

/* The other copy said goodbye. */
static void gone(unsigned tick) {
    if (sGone >= 3) { /* a lobby's: back to the lobby, the lobby closed, or this player left it (net_lobby.c) */
        ended(sGoneNote[0] != '\0' ? sGoneNote : "Back to the lobby.", tick);
    }
    if (sGone == 1 && Lobby_Active()) {
        /* a lobby's match: the other copy left the match on its own, which is the owner's way back (the menus) or
           its leaving the lobby (then the owner's word of it follows) */
        ended("Back to the lobby.", tick);
    }
    if (sByeWhy == 0) {
        sByeWhy = BYE_LEFT; /* (this game leaves because the other one did) */
    }
    ended(sGone == 2 ? "The two games no longer agree (desync): the match has ended." :
          sByeHeard == BYE_QUIT ? "The other player's game was closed: the match has ended." :
          sByeHeard == BYE_LOST ? "The other player's game lost contact with yours (a connection problem on one side or between you): the match has ended." :
          "The other player left the match.", tick);
}

static void gone_quiet(unsigned tick) {
    sByeWhy = BYE_LOST; /* (said to the other side on the way out, in case it still hears this one) */
    ended("The connection to the other player was lost.", tick);
}

/* The program ends (its window closed, the game quit: atexit) in a match: the other game is told so at once, instead
   of finding out from the silence after QUIET_NS. */
static void bye_at_exit(void) {
    uint32_t bye[3] = {MAGIC, T_BYE, sByeWhy != 0 ? sByeWhy : BYE_QUIT}; /* (a match that ended for a reason of its own says that one) */
    int k;
    if (sByeSent || sMode == 3 || sSock < 0 || !sConnected) {
        return;
    }
    sByeSent = 1;
    for (k = 0; k < 3; k++) {
        net_send(bye, sizeof(bye), &sPeer);
    }
    fprintf(stderr, "bt3: net: the program ends: the other player is told\n");
}

/*
 * Rollback. Each blank's state is saved before the blank reads its pads (Port_RollSave). The other player's pad
 * for a blank whose input has not arrived reads as their last known input, and what each blank was given is
 * remembered (sUsed). When input arrives that differs from what a past blank was given, the game goes back to
 * that blank's save and runs up to the present again, without picture or sound (gPortResim), now with the right
 * input. It never runs more than sRollMax blanks ahead of the other player's last known input: there it waits.
 */
static void roll_tick(unsigned tick) {
    uint32_t other = (uint32_t)!sMe, t, limit;
    uint64_t t0, last;

    if (!sRollBegun) {
        sRollBegun = 1;
        sChecked = tick; /* nothing was given to an earlier blank */
    }
    sync_note(tick); /* (the game as this blank finds it, whether the blank is new or run again) */
    if (sResim && tick >= sLive) {
        extern void PortSe_RunAgainEnds(unsigned first, unsigned live); /* snd_se.c */
        sResim = 0; /* caught up: this blank is the present again */
        PortSe_RunAgainEnds(sResimFrom, sLive);
    }
    if (!sResim) {
        extern void PortSe_BlankBegins(unsigned tick); /* snd_se.c: which effects this blank starts */
        PortSe_BlankBegins(tick);
        Port_TestSlow(2, 0);
        sample_local(tick);
        send_inputs();
        receive();
        if (sGone) {
            gone(tick);
        }
        t0 = last = SDL_GetTicksNS();
        if (tick >= sHave[other] + (uint32_t)sRollMax) {
            WaitMark w = wait_begin(t0);
            sStalls++;
            sSecWaits++;
            while (tick >= sHave[other] + (uint32_t)sRollMax) {
                uint64_t now = SDL_GetTicksNS();
                if (now - last > 4000000ull) {
                    send_inputs();
                    last = now;
                }
                if (!receive()) {
                    SDL_DelayNS(200000);
                }
                if (sGone) {
                    gone(tick);
                }
                if (now - t0 > QUIET_NS) {
                    gone_quiet(tick);
                }
            }
            wait_end(w, tick);
        }
        {   /* (see sTheirAhead) */
            int diff = (int)sMyAhead - (int)sTheirAhead; /* (both taken at the same point of a blank: when sending) */
            if (getenv("BT3_NET_SKEW") != NULL && tick == 1500) { /* testing: this copy falls behind by that many ms, once */
                gPortPaceShiftNs = (unsigned)atoi(getenv("BT3_NET_SKEW")) * 1000000u;
            }
            sBalance += (diff * 16 - sBalance) / 16;
            if (sBalance >= 24 && getenv("BT3_NET_NOBALANCE") == NULL) { /* a blank and a half apart or more: a millisecond later */
                gPortPaceShiftNs += 1000000;
                sSlowed++;
            }
        }
        sSecWaitMs += (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull);
        if (++sSecTicks >= 60) { /* a second of blanks: what the meter shows next */
            sShown[1] = (int)sSecRoll;
            sShown[2] = sSecRoll != 0 ? (int)(sSecRollTicks * 10 / sSecRoll) : 0;
            sShown[3] = (int)sSecWaits;
            sShown[4] = (int)sSecWaitMs;
            sShown[5] = sSecWaitMaxNs >= 30000000ull ? sSecWaitWhy : 0;
            sSecRoll = sSecRollTicks = sSecWaits = sSecWaitMs = sSecTicks = 0;
            sSecWaitMaxNs = 0;
        }
        limit = sHave[other] < tick ? sHave[other] : tick;
        for (t = sChecked; t < limit && memcmp(sUsed[t % RING], sIn[other][t % RING], PAD) == 0; t++) {
        }
        sChecked = t;
        if (t < limit) { /* blank t was given something else than what they really pressed */
            sLive = tick;
            sResimFrom = t;
            sResim = 1;
            sRollbacks++;
            sRollTicks += tick - t;
            sSecRoll++;
            sSecRollTicks += tick - t;
            gPortResim = 1;
            Port_RollBack((int)(tick - t)); /* does not return: goes on after blank t's Port_RollSave below */
        }
        sync_check(sChecked, tick); /* (every blank below sChecked was run with their real input) */
        if (tick % 600 == 0 && getenv("BT3_GS_VERBOSE") != NULL) {
            fprintf(stderr, "net: blank %u: %u rollbacks (%.1f blanks each), %u waits in the last 600 blanks; ahead %d, they %d, slowed %u ms; %u checks against the other copy\n", tick, sRollbacks,
                    sRollbacks != 0 ? (double)sRollTicks / sRollbacks : 0.0, sStalls, (int)sMyAhead, (int)sTheirAhead, sSlowed, sSyncCompared);
            sRollbacks = sRollTicks = sStalls = sSlowed = sSyncCompared = 0;
        }
    }
    if (Port_RollSave() != 0) {
        sTick = tick; /* back at this blank, to run from here again */
    }
    gPortResim = sResim || Port_NetWarp();
    memcpy(sUsed[tick % RING], sIn[other][(tick < sHave[other] ? tick : sHave[other] - 1) % RING], PAD);
}

/* A quick match: the other player's region as the matchmaking service placed it ("EU"; "" not known), for the
   lines that say the rival is there; kept from the moment the two are known to the end of their session. */
static char sRivalRegion[4];

/* A region's name in the chosen language (the port catalog's region/XX), "" for none. */
const char *Port_LobbyRegionName(const char *code) {
    static const char *const codes[] = {"NA", "SA", "EU", "ME", "AF", "AS", "OC"};
    static const char *const names[] = {"North America", "South America", "Europe", "the Middle East", "Africa", "Asia", "Oceania"};
    char id[16];
    const char *t;
    int i;

    for (i = 0; i < 7 && (code == NULL || strcmp(code, codes[i]) != 0); i++) {
    }
    if (i == 7) {
        return "";
    }
    snprintf(id, sizeof(id), "region/%s", codes[i]);
    t = MenuTranslation_PortText(id);
    return t != NULL && t[0] != '\0' ? t : names[i];
}

/* The rival's region's name ("" not known: not a quick match, or an older service or game). */
const char *Port_LobbyRivalRegion(void) {
    return Port_LobbyRegionName(sRivalRegion);
}

/* Puts `line` into `text` with {name}, {region} and {ms} replaced. */
static void banner_fill(char *text, size_t size, const char *line, const char *name, const char *region, int ms) {
    size_t i, k, n;
    char num[16];

    snprintf(num, sizeof(num), "%d", ms);
    for (i = n = 0; line[i] != '\0' && n + 1 < size; i++) {
        const char *put = strncmp(line + i, "{name}", 6) == 0 ? name : strncmp(line + i, "{region}", 8) == 0 ? region : strncmp(line + i, "{ms}", 4) == 0 ? num : NULL;
        if (put != NULL) {
            for (k = 0; put[k] != '\0' && n + 1 < size; k++) {
                text[n++] = put[k];
            }
            i += put == name ? 5 : put == region ? 7 : 3;
        } else {
            text[n++] = line[i];
        }
    }
    text[n] = '\0';
}

/* What the screen says while a session starts (the picture stands still meanwhile: Gs_HoldFrame keeps showing it
   with this line on it). Before the other player's name is known: that their game is being reached; then that they
   are there, by name. The lines are the port catalog's (net/connecting, net/rival_here; {name} is replaced). */
static void session_banner(void) {
    const char *other = sNames[!sMe], *line, *region = Port_LobbyRivalRegion();
    char text[256], said[sizeof(sBannerSaid)], name[NAME_LEN];
    size_t i, k;
    int ms = sPingMs >= 0 ? sPingMs : sSetupRtt;

    if (!sSession) {
        return;
    }
    for (i = k = 0; other[i] != '\0' && k + 1 < sizeof(name); i++) { /* (the other side's text: printable only) */
        if ((unsigned char)other[i] >= 0x20 && other[i] != 0x7F) {
            name[k++] = other[i];
        }
    }
    name[k] = '\0';
    /* (said again when the name comes, and once more when the round trip is first known: it then stays as it is) */
    snprintf(said, sizeof(said), "%c%s", k == 0 ? '\x01' : ms < 0 ? '\x02' : '\x03', name);
    if (strcmp(sBannerSaid, said) == 0 || (sBannerSaid[0] == '\x03' && k != 0)) {
        return;
    }
    snprintf(sBannerSaid, sizeof(sBannerSaid), "%s", said);
    if (k == 0) {
        line = MenuTranslation_PortText("net/connecting");
        Port_UiBanner(line != NULL ? line : "Connecting to your rival...", 0);
        return;
    }
    if (region[0] != '\0') { /* a quick match: where the rival is */
        line = MenuTranslation_PortText("net/rival_from");
        if (line == NULL) {
            line = "Your rival \"{name}\" from {region} is here! The match begins.";
        }
    } else {
        line = MenuTranslation_PortText("net/rival_here");
        if (line == NULL) {
            line = "Your rival \"{name}\" is here! The match begins.";
        }
    }
    banner_fill(text, sizeof(text), line, name, region, ms);
    if (ms >= 0) { /* the round trip, as measured once the two are connected */
        char more[96];
        line = MenuTranslation_PortText("net/round_trip");
        banner_fill(more, sizeof(more), line != NULL ? line : "Round trip: ~{ms} ms", name, region, ms);
        k = strlen(text);
        snprintf(text + k, sizeof(text) - k, "\n%s", more);
    }
    Port_UiBanner(text, 0);
}

/* While the game's thread waits for the other side during a session's start: the line, and the picture. */
static void session_hold(void) {
    if (sSession) {
        session_banner();
        Gs_HoldFrame();
    }
}

/* A blank of a session's start-up (the logos and the card check, without picture, up to the character select:
   Port_NetWarp). Nobody plays it, so both copies give it nothing pressed for both players and go on without
   waiting for each other: the two run the same blanks from the same first blank with the same input and arrive at
   the character select in the same state, at their own speed (it was the round trip per blank or two: half a
   minute at 100 ms). The check values still travel (with a packet a tenth of a second, which also keeps the line
   open) and are compared as always. */
static void warp_tick(unsigned tick) {
    static uint64_t last;
    uint64_t now = SDL_GetTicksNS();
    uint32_t at = (uint32_t)tick + (uint32_t)sDelay, k;

    for (k = 0; k < 2; k++) {
        while (sHave[k] <= at) {
            memcpy(sIn[k][sHave[k] % RING], kIdle, PAD);
            sHave[k]++;
        }
    }
    memcpy(sUsed[tick % RING], kIdle, PAD); /* (what the rollback's reading of the other pad gives) */
    sync_note(tick);
    sync_check(tick, tick);
    if (now - last > 100000000ull) {
        send_inputs();
        last = now;
    }
    receive();
    if (sGone) {
        gone(tick);
    }
    session_hold();
    gPortResim = 1;
}

/* The first blank after the start-up: waits for the other copy to have arrived too (a slower machine may take a
   while: a minute is allowed), and both must have arrived at the same blank, or the two games are not the same. */
static void meet(unsigned tick) {
    uint64_t t0 = SDL_GetTicksNS(), last = 0;

    sMet = 1;
    sMyArrival = tick;
    do {
        uint64_t now = SDL_GetTicksNS();
        if (last == 0 || now - last > 50000000ull) {
            uint32_t hello[4] = {MAGIC, T_ARRIVED, tick, 0};
            send_to_peer(hello, (int)sizeof(hello));
            last = now;
        }
        if (sTheirArrival != 0) {
            break;
        }
        if (!receive()) {
            SDL_DelayNS(200000);
        }
        if (sGone) {
            gone(tick);
        }
        if (now - t0 > 60000000000ull) {
            gone_quiet(tick);
        }
        session_hold();
    } while (sTheirArrival == 0);
    session_banner();
    Port_UiBanner(NULL, 2500); /* (the line stays a little over the character select, without the dimming) */
    fprintf(stderr, "bt3: net: both at the character select (blank %u), %u ms after connecting\n", tick, (unsigned)(now_ms() - sStartedMs));
    if (sTheirArrival != tick) {
        fprintf(stderr, "bt3: net: the other copy reached the character select at blank %u\n", (unsigned)sTheirArrival);
        sByeWhy = BYE_APART;
        ended("The two games no longer agree (desync): the match has ended.", tick);
    }
}

/* The spectator: looks at the socket, and tells the host what it has (every 50 ms). */
static void spec_service(void) {
    static uint64_t last;
    uint64_t now = SDL_GetTicksNS();
    if (now - last > 1000000000ull) {
        sSpecHeardNs = now; /* (this copy was away a while, loading: the host's silence meanwhile says nothing) */
    }
    last = now;
    receive();
    if (SDL_GetTicksNS() - sSpecAckNs > 50000000ull) {
        spec_ack_send(0);
    }
}

/* The spectator's line in the middle while it waits or catches up, with the last picture (at most 10 a second). */
static void spec_hold(const char *line) {
    uint64_t now = SDL_GetTicksNS();
    if (now - sSpecDrawNs >= 100000000ull) {
        sSpecDrawNs = now;
        Port_UiBanner(line, 0);
        Gs_HoldFrame();
    }
}

/* 1 while a spectator runs blanks without picture and not held to real time, to catch up (plat_stub.c). */
/* (part espect12b) 1 while a spectator runs far behind without picture (not the one blank in 16 that only paces it): the
   sound streams the game starts meanwhile are not played (gs/snd_adx.c), Port_AdxResync starts what plays once caught up. */
int Port_NetSpecCatchingUp(void) {
    return sMSpec && sMode == MESH_MODE ? (sMSpecSkip || !sArrived) : sMode == 3 && sSpecSkip;
}
/* (part espect12b) 1 while the spectator of a session of 4 runs far behind without picture (not the one blank in 16 that
   only paces it): src/battle/battle.c skips the scene's drawing then. 0 on every player's copy. */
int Port_NetSpec4Ahead(void) {
    return sMSpec && sMode == MESH_MODE && sMSpecSkip;
}
/* (part tv15) 1 while the TV's replay runs ahead without picture (its start-up, the select, the fights before the chosen one):
   gs/gs_core.c does not walk the frames' lists then. BT3_TV_FASTSKIP=0 (testing): walked as before. */
int Port_NetTvFastSkip(void) {
    static int off = -1;
    if (off < 0) {
        off = getenv("BT3_TV_FASTSKIP") != NULL && atoi(getenv("BT3_TV_FASTSKIP")) == 0;
    }
    return !off && sTvPlay && sMSpec && sMode == MESH_MODE && (sMSpecSkip || !sArrived);
}
int Port_NetSpecSkip(void) {
    if (sMSpec && sMode == MESH_MODE) { /* (part espect12b) the spectator of a session of 4 */
        return sMSpecSkip || sMSpecNudge;
    }
    return sMode == 3 && (sSpecSkip || sSpecNudge);
}

/* A blank of the spectator. Its input is the host's (Port_NetInput); the start-up runs as the players' does
   (Port_NetWarp: nothing pressed, no picture). It keeps about SPEC_BUFFER blanks of the host's in hand: with none
   left it waits until it has that many again; with more than SPEC_BUFFER + 60 it runs without picture until it is
   back at SPEC_BUFFER. */
static void spec_tick(unsigned tick) {
    uint64_t now = SDL_GetTicksNS();

    if (tick % SYNC_EVERY == 0 && tick != 0) { /* its own check value, compared with the host's for the same blank */
        uint64_t had;
        if (!note_get(&sNotesOwn, tick, &had)) {
            uint64_t v = Port_NetDigest();
            static int falsed;
            if (getenv("BT3_TEST_SPEC_APART") != NULL && tick >= (unsigned)atoi(getenv("BT3_TEST_SPEC_APART")) && !falsed) {
                falsed = 1; /* testing: this spectator claims another game than it has, once in the run */
                v ^= 1;
            }
            note_put(&sNotesOwn, tick, v);
            spec_compare(tick);
        }
    }
    spec_service();
    if (getenv("BT3_SPEC_VIEWS") != NULL) { /* testing: BT3_SPEC_VIEWS=<blank>:<view>|...: the view changes at those blanks */
        const char *p = getenv("BT3_SPEC_VIEWS");
        char *after;
        while (*p != '\0') {
            unsigned at = (unsigned)strtoul(p, &after, 10);
            if (after == p || *after != ':') {
                break;
            }
            if (at == tick) {
                sSpecView = atoi(after + 1) % 3;
                fprintf(stderr, "bt3: net: spectating: view %d from blank %u\n", sSpecView, tick);
            }
            p = after + 1;
            while (*p >= '0' && *p <= '9') {
                p++;
            }
            while (*p != '\0' && (*p < '0' || *p > '9')) {
                p++;
            }
        }
    }
    if (getenv("BT3_SPEC_LEAVE") != NULL && tick == (unsigned)atoi(getenv("BT3_SPEC_LEAVE"))) { /* testing: leaves at that blank */
        fprintf(stderr, "bt3: net: spectating: leaving at blank %u (BT3_SPEC_LEAVE)\n", tick);
        Port_NetLeave();
    }
    if (sGone >= 3) {
        gone(tick);
    }
    if (sSpecEnded) {
        ended(Lobby_Active() ? "Back to the lobby." : "The players' match has ended.", tick);
    }
    if (sSpecLeaveAsked) {
        sSpecLeaveAsked = 0;
        sSpecNoticed = 1;
        fprintf(stderr, "bt3: net: spectating: stopped watching at blank %u\n", tick);
        Port_NetLeave();
    }
    now = SDL_GetTicksNS(); /* (after the look at the socket: what came meanwhile is later than `now` was) */
    if (now > sSpecHeardNs && now - sSpecHeardNs > SPEC_QUIET_NS) {
        ended("The connection to the host was lost.", tick);
    }
    if (sSpecRejoin) {
        fprintf(stderr, "bt3: net: spectating: following the match again from the start\n");
        Port_NetLeave(); /* (Port_LobbyAuto asks for the session again) */
    }
    if (Port_NetWarp()) {
        spec_hold("Joining the match as a spectator...");
        gPortResim = 1; /* (as warp_tick: the start-up's blanks are not shown) */
        return;
    }
    if (!sMet) {
        sMet = 1;
        Port_UiBanner(NULL, 0); /* (the start-up's line, "Joining the match as a spectator...", is done) */
        fprintf(stderr, "bt3: net: spectating: at the character select (blank %u), %u ms after connecting; the host has %u blanks\n", tick,
                (unsigned)(now_ms() - sStartedMs), (unsigned)sLogN);
    }
    sSpecNudge = 0;
    if (tick >= sLogN) { /* nothing to run this blank with: wait until it has its lead again, a longer one from now */
        uint64_t t0 = now;
        int said = 0;
        if (tick > 1800) { /* (not the first wait, at the character select: the host's blanks were only beginning) */
            sSpecLead = sSpecLead + SPEC_LEAD_STEP < SPEC_BUFFER ? sSpecLead + SPEC_LEAD_STEP : SPEC_BUFFER;
        }
        sSpecLeadSince = tick;
        sSpecSkip = 0;
        while (sLogN < tick + (unsigned)sSpecLead && !(sLogN > tick && sSpecHead <= sLogN && SDL_GetTicksNS() - t0 > 2000000000ull)) {
            uint64_t at = SDL_GetTicksNS();
            spec_service();
            if (sGone >= 3) {
                gone(tick);
            }
            if (sSpecEnded) {
                ended(Lobby_Active() ? "Back to the lobby." : "The players' match has ended.", tick);
            }
            if (at > sSpecHeardNs && at - sSpecHeardNs > SPEC_QUIET_NS) {
                ended("The connection to the host was lost.", tick);
            }
            if (at - t0 > 250000000ull) {
                said = 1;
                spec_hold("Waiting for the match...");
            }
            SDL_DelayNS(500000);
        }
        if (said) {
            Port_UiBanner(NULL, 0);
            fprintf(stderr, "bt3: net: spectating: waited %u ms for the host's blanks at blank %u (running %d blanks behind from now)\n",
                    (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull), tick, sSpecLead);
        }
    }
    if (tick - sSpecLeadSince > SPEC_LEAD_QUIET && sSpecLead > SPEC_LEAD_MIN) { /* a quiet while: a little closer again */
        sSpecLead -= 2;
        sSpecLeadSince = tick;
    }
    if (!sSpecSkip && sLogN > tick + (unsigned)sSpecLead + 60) {
        sSpecSkip = 1;
        sSpecSkipped = 0;
        fprintf(stderr, "bt3: net: spectating: %u blanks behind the host at blank %u: catching up without picture\n", (unsigned)(sLogN - tick), tick);
    } else if (sSpecSkip && sLogN <= tick + (unsigned)sSpecLead) {
        sSpecSkip = 0;
        sSpecDrawNs = 0;
        Port_UiBanner(NULL, 0);
        fprintf(stderr, "bt3: net: spectating: caught up at blank %u (%u blanks run without picture)\n", tick, sSpecSkipped);
    }
    if (tick >= sSpecLeadLog + 1800) { /* (the log: how far behind the host this copy runs) */
        sSpecLeadLog = tick;
        fprintf(stderr, "bt3: net: spectating: blank %u, %u blanks behind the host's latest (lead %d)\n", tick, (unsigned)(sLogN - tick), sSpecLead);
    }
    if (!sSpecSkip && sLogN > tick + (unsigned)sSpecLead + 12 && tick % 16 == 0) {
        sSpecNudge = 1; /* a little behind: one blank in sixteen runs without picture (gently back to the lead) */
    }
    if (sSpecSkip) {
        char line[96];
        sSpecSkipped++;
        snprintf(line, sizeof(line), "Catching up with the match... %u%%", sSpecHead != 0 ? (unsigned)((uint64_t)tick * 100 / sSpecHead) : 0u);
        spec_hold(line);
    }
}

void Port_NetBeginTick(unsigned tick) {
    uint64_t t0, last;

    if (!Port_NetActive()) {
        return;
    }
    sTick = tick;
    if (sMode == MESH_MODE) { /* (part 186) a copy of a session of 4 */
        mesh_tick(tick);
        return;
    }
    if (sMode == 3) {
        spec_tick(tick);
        return;
    }
    if (Port_NetWarp()) {
        warp_tick(tick);
        return;
    }
    if (Port_NetSession() && !sMet) {
        meet(tick);
    }
    if (sRollMax > 0) {
        roll_tick(tick);
        return;
    }
    sample_local(tick);
    if (sLagMs != 0) {
        SDL_Delay((Uint32)sLagMs); /* (a crude stand-in for a slow line: everything this copy sends is late) */
    }
    send_inputs();
    receive();
    if (sGone >= 3) {
        gone(tick);
    }
    t0 = last = SDL_GetTicksNS();
    if (sHave[!sMe] <= tick) {
        WaitMark w = wait_begin(t0);
        while (sHave[!sMe] <= tick) {
            uint64_t now = SDL_GetTicksNS();
            if (now - last > 4000000ull) {
                send_inputs(); /* the other side may be waiting for a packet that was lost */
                last = now;
            }
            if (!receive()) {
                SDL_DelayNS(200000);
            }
            if (sGone) {
                gone(tick);
            }
            if (now - t0 > QUIET_NS) {
                gone_quiet(tick);
            }
        }
        wait_end(w, tick);
    }
    sWaitNs += SDL_GetTicksNS() - t0;
    sWaits++;
    sync_note(tick); /* (nothing is guessed here: every blank is sure when it begins) */
    sync_check(tick, tick);
    {   /* (the meter, when the two copies wait for each other every blank: time waited, and blanks that waited
           more than a millisecond) */
        unsigned ms = (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull);
        sSecWaitMs += ms;
        sSecWaits += ms >= 1;
        if (++sSecTicks >= 60) {
            sShown[1] = sShown[2] = 0;
            sShown[3] = (int)sSecWaits;
            sShown[4] = (int)sSecWaitMs;
            sShown[5] = sSecWaitMaxNs >= 30000000ull ? sSecWaitWhy : 0;
            sSecWaits = sSecWaitMs = sSecTicks = 0;
            sSecWaitMaxNs = 0;
        }
    }
    if (tick % 600 == 0 && getenv("BT3_GS_VERBOSE") != NULL) {
        fprintf(stderr, "net: blank %u: waited for the other player %.2f ms per blank on average; %u checks against the other copy\n", tick, (double)sWaitNs / (double)sWaits / 1e6,
                sSyncCompared);
        sWaitNs = sWaits = 0;
        sSyncCompared = 0;
    }
}

/* What the game reads for a pad during this blank. */
void Port_NetInput(int player, unsigned char *data) {
    if (sMode == MESH_MODE) { /* (part 186) the 4 slots' input: this copy's own and the 3 others' */
        if (sRollMax > 0 && player >= 0 && player < MESH_MAX && player != sMe) {
            memcpy(data, sMUsed[player][sTick % RING], PAD); /* (part 225) their real input, or the guess (mesh_roll_tick) */
            return;
        }
        memcpy(data, player >= 0 && player < MESH_MAX && sTick < sMHave[player] ? sMIn[player][sTick % RING] : kIdle, PAD);
        return;
    }
    if (sMode == 3) { /* a spectator: both players' input as the host has it */
        memcpy(data, player >= 0 && player < 2 && sTick < sLogN ? sLog + ((size_t)sTick * 2 + (size_t)player) * PAD : kIdle, PAD);
        return;
    }
    if (sRollMax > 0 && player == !sMe) {
        memcpy(data, sUsed[sTick % RING], PAD); /* their real input, or the guess (roll_tick) */
        return;
    }
    memcpy(data, player >= 0 && player < 2 && sTick < sHave[player] ? sIn[player][sTick % RING] : kIdle, PAD);
}

int Port_NetResim(void) {
    return sResim;
}

/* The blank the game is in (run for the first time or again). */
unsigned Port_NetTick(void) {
    return sTick;
}

/* Which player's view this copy shows full screen in a two-player battle: the local player's when online; -1
   otherwise (the two views side by side, as always). BT3_VIEW=0|1: the same without a connection, for looking at
   it and for comparing the game's state between the three ways of showing a battle. */
int Port_NetView(void) {
    static int forced = -2;
    if (forced == -2) {
        const char *e = getenv("BT3_VIEW");
        forced = e != NULL ? atoi(e) : -1;
    }
    if (forced >= 0) {
        return forced & 1;
    }
    if (Port_NetActive() && sMode == MESH_MODE) {
        /* (part 221) a session of 4 copies: its Tag Team fight of 4 keeps the game's own four views on every copy (the
           full-screen choice is the same on all four: the AI reads it, BtlScene_IsSingleView), and each copy draws its
           player's own one full screen as drawing only (battle.c Battle_Loop, btl_cam.c BtlCam_PortViewerDraw, with
           Port_NetOwnFighter). Before, view `slot & 1` was forced full screen here: the partners' copies showed their
           leader's view, the views stayed framed for quadrants (1.85 x farther), and a connected sequence of the
           player's fighter fell back to the four quadrants. */
        extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterCount(void);
        if (Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4) {
            return -1;
        }
        return sMe & 1;
    }
    return Port_NetActive() ? (sMode == 3 ? (sSpecView == 2 ? -1 : sSpecView) : sMe) : -1;
}

/* (part 221) In a session of 4 copies: the fighter this copy's player is (his slot 0..3 = the Tag Team's fighter
   numbering), whose own view alone this copy draws, full screen; -1 everywhere else (offline, 2 copies, spectator). */
int Port_NetOwnFighter(void) {
    return Port_NetActive() && sMode == MESH_MODE ? sMe : -1;
}

/* ---------------------------------------------------------------------------------------------------------------
 * The session started from the game's "Dragon Net Battle" entry.
 *
 * Two copies can only stay in step if they start from the same state, and two players coming from their own menus
 * with their own saves are not in the same state. So a session is a fresh start of the program on both sides:
 *   1. the lobby (the window behind the menu entry): one side hosts, the other joins; the two find each other
 *      (Port_Lobby*, a greeting and its answer);
 *   2. each side then starts the program again with BT3_NET_SESSION=1 and its role, an empty save folder of the
 *      session's own (net_session/), and connects again as above. The game boots without picture and sound and
 *      not held to real time, straight into the versus mode's menu (headless.c), with everything unlocked by the
 *      game's own Save_UnlockAll, so both sides have the same roster;
 *   3. from there it is the game's own two-player versus mode, the host's pad also driving the menus;
 *   4. leaving the versus mode for the main menu ends the session: each side starts the program once more, as
 *      it normally is, with its own save.
 * ------------------------------------------------------------------------------------------------------------- */
#ifndef _WIN32
#include <unistd.h>
#endif

/* The session's own save folder: net_session beside the program's data (BT3_NET_SAVES=<folder>, testing: another,
   for several copies started in one folder). */
static const char *session_saves(void) {
    const char *e = getenv("BT3_NET_SAVES");
    return e != NULL && e[0] != '\0' ? e : "net_session";
}

static void session_saves_empty(void) {
    static const char *const kFiles[] = {"BASLUS-21678DBZT3", "icon.sys", "dbzsm.ico"};
    char path[600];
    int i;
    for (i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/card1/BASLUS-21678DBZT3/%s", session_saves(), kFiles[i]);
        remove(path);
    }
}

static void relaunch(int role, const char *join, int port) {
    char value[160];
#ifdef _WIN32
    char exe[1024];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
#define SETENV(n, v) SetEnvironmentVariableA(n, v)
#else
#ifdef __APPLE__
    char exe[1024];
#endif
#define SETENV(n, v) ((v) != NULL ? setenv(n, v, 1) : unsetenv(n))
#endif
    SETENV("BT3_NET_HOST", NULL);
    SETENV("BT3_NET_JOIN", NULL);
    SETENV("BT3_NET_SPECTATE", NULL);
    SETENV("BT3_NET_SESSION", NULL);
    SETENV("BT3_SOUND_TICKS", NULL);
    if (role != 0) {
        if (role == 1) {
            snprintf(value, sizeof(value), "%d", port);
            SETENV("BT3_NET_HOST", value);
        } else {
            snprintf(value, sizeof(value), "%s:%d", join, port);
            SETENV(role == 3 ? "BT3_NET_SPECTATE" : "BT3_NET_JOIN", value);
        }
        SETENV("BT3_NET_SESSION", "1");
        SETENV("BT3_NET_NAME", sMyName);
        {   /* a match found with a room code: the lobby's local port, and for the host where to go on knocking */
            char text[64] = "";
            snprintf(value, sizeof(value), "%d", sCodeLocalPort);
            SETENV("BT3_NET_LOCALPORT", sCodeLocalPort != 0 ? value : NULL);
            if (sCodePunchSet) {
                inet_ntop(AF_INET, &sCodePunch.sin_addr, text, sizeof(text));
                snprintf(value, sizeof(value), "%s:%d", text, ntohs(sCodePunch.sin_port));
            }
            SETENV("BT3_NET_PUNCH", sCodePunchSet ? value : NULL);
        }
        if (role == 1) {
            snprintf(value, sizeof(value), "%u", (unsigned)sRules);
            SETENV("BT3_NET_RULES", value);
        } else {
            SETENV("BT3_NET_RULES", NULL);
        }
        SETENV("BT3_SOUND_TICKS", "1");
        SETENV("BT3_NOMOVIE", "1");
        if (getenv("BT3_NET_VOICE") == NULL) { /* (before the save folder changes: it is read from the player's own) */
            SETENV("BT3_NET_VOICE", own_voice_alt() ? "alt" : "default");
        }
        if (getenv("BT3_NET_OPTS") == NULL) { /* (the same for the player's camera type and screen shake) */
            snprintf(value, sizeof(value), "%u", (unsigned)(own_options() & 0xFFFFu));
            SETENV("BT3_NET_OPTS", value);
        }
        SETENV("BT3_SAVES", session_saves());
        /* the session's own save folder starts empty: both sides begin from the game's defaults */
        session_saves_empty();
    } else {
        SETENV("BT3_SAVES", NULL); /* (a save folder named on the command line is not carried over a session: known) */
        SETENV("BT3_NOMOVIE", "1");
    }
    fflush(NULL);
#ifdef _WIN32
    GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (CreateProcessA(exe, NULL, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        ExitProcess(0);
    }
#elif defined(__APPLE__)
    {
        extern int _NSGetExecutablePath(char *buf, uint32_t *size); /* <mach-o/dyld.h> */
        uint32_t cap = sizeof(exe) - 1;
        if (_NSGetExecutablePath(exe, &cap) == 0) {
            char *argv[2] = {exe, NULL};
            execv(exe, argv);
        }
    }
#else
    {
        char *argv[2] = {(char *)"/proc/self/exe", NULL};
        execv("/proc/self/exe", argv);
    }
#endif
    fprintf(stderr, "bt3: net: could not start the program again\n");
    exit(2);
}

/* Restart after changing the menu language, keeping the player's launch environment. (part idioma102) Called by F1 >
   UI > Language > Restart now (gs/ui.cpp language_restart), only in the menus, never in a session. */
void Port_Restart(const char *language) {
    const char *settings = getenv("BT3_SETTINGS");
    /* With settings disabled, carry this run's choice through the restart. */
    if (settings != NULL && settings[0] == '\0' && language != NULL) {
#ifdef _WIN32
        SetEnvironmentVariableA("BT3_MENU_LANG", language);
        _putenv_s("BT3_MENU_LANG", language);
#else
        setenv("BT3_MENU_LANG", language, 1);
#endif
    }
    fflush(NULL);
#ifdef _WIN32
    char exe[1024];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    /* (part idioma102: F1 > UI > Language > Restart now) exit(0) as closing the window and the update's restart do */
    if (CreateProcessA(exe, NULL, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        exit(0);
    }
#elif defined(__APPLE__)
    char exe[1024];
    uint32_t cap = sizeof(exe) - 1;
    extern int _NSGetExecutablePath(char *buf, uint32_t *size);
    if (_NSGetExecutablePath(exe, &cap) == 0) { char *argv[2] = {exe, NULL}; execv(exe, argv); }
#else
    char *argv[2] = {(char *)"/proc/self/exe", NULL};
    execv("/proc/self/exe", argv);
#endif
    fprintf(stderr, "bt3: language: could not restart the program\n");
    exit(2);
}

/* 1 in a session started from Dragon Net Battle; (part 277) and in a session of 4 copies in the session mode. */
int Port_NetSession(void) {
    return Port_NetActive() && (sSession || sMeshSess);
}

/* For the game's start-up (src/menu/menu_i_c.c, menu_a_c.c): 1 when it has to be the game's own whatever the
   player's settings say, which is in every session. BT3_TEST_OWN_START=1 (testing the check above): this copy
   follows its settings in a session too, as 0.1.32 and 0.1.33 did. */
int Port_NetFixedStart(void) {
    return Port_NetSession() && getenv("BT3_TEST_OWN_START") == NULL;
}

/* The session without starting the program again (gs/state.c exchanges the game's state; 64-bit programs).
   Begin: called on the game's own thread just before the game is put back to its first moment. */
extern int Port_SessionCan(void);                                    /* gs/state.c */
extern void Port_SessionRequest(int role, const char *address, int port);
extern void Port_SessionReturn(void);
extern int Port_SessionAsked(void);
static char sSavesBefore[512];
static int sSavesWasSet;

static void put_env(const char *name, const char *value) {
#ifdef _WIN32
    SetEnvironmentVariableA(name, value);
    _putenv_s(name, value != NULL ? value : "");
#else
    if (value != NULL) { setenv(name, value, 1); } else { unsetenv(name); }
#endif
}

/* (part 297) The session of 4 of the online menu (see sMeshMenu above). */
static const char *const kMenuEnv[7] = {"BT3_NET_PEERS", "BT3_NET_SESSION", "BT3_NET_ROLLBACK", "BT3_MENU_MODE", "BT3_SEL_TT_FIGHT", "BT3_SEL_PAR", "BT3_SAVES"};
static char sMenuEnvWas[7][512];
static int sMenuEnvSet[7];

/* The menu asks for its session (its lobby has begun one: gs/net_relay4.c): at the game's next blank the menu's state is
   kept and the game starts again from its first blank as the session. 0 = this program cannot (no list of the game's
   variables: the 32-bit builds). */
int Port_NetMenuSessionAsk(void) {
    if (!Port_SessionCan()) {
        return 0;
    }
    fprintf(stderr, "bt3: net4: the online menu's lobby begins its session: the menu is kept, the game starts again as the session\n");
    Port_SessionRequest(4, "", 0);
    return 1;
}

/* (part espect12b) The room's spectator watches the fight going on (its feed began: net_relay4.c): at the game's next blank
   the menu's state is kept and the game starts again from its first blank as the players' session, computed from the feed
   (role 5, mesh_spec_menu_begin). 0 = this program cannot. */
/* (part tv15) The online menu's TV plays a replay (gs/net_tv.c checked its file and gave it to net_relay4.c): the spectator's
   session of 4 (role 5) from the file. 0 = this program cannot. */
int Port_NetTvSessionAsk(void) {
    extern int Relay4_TvFile(void);
    if (!Port_SessionCan() || !Relay4_TvFile()) {
        return 0;
    }
    sTvPlay = 1;
    sTvPaused = 0;
    fprintf(stderr, "bt3: net4: the TV plays a replay: the menu is kept, the game starts again as the players' session, from the file\n");
    Port_SessionRequest(5, "", 0);
    return 1;
}
/* (part tv15) the TV's replay runs (spec_menu.c: its own buttons) */
int Port_NetTvPlaying(void) {
    return sTvPlay && sMSpec;
}
/* (part tv15) START in the TV's replay: the picture freezes (the game is NOT paused: its pause would change the session) */
void Port_NetTvPauseAsk(void) {
    extern int Port_BattleSeqState(void);
    if (sTvPlay && Port_BattleSeqState() >= 3) { /* (part tv15b, the owner: in the intro START skips, never pauses; the pause
                                                    from the "Fight!" on, where the game's own pause opens: btl_seq state 3) */
        sTvPauseAsk = 1;
    }
}
/* (part tv15b, the owner: "lo que puede saltear el que ve es los openings, las animaciones de cada personaje y el paseo por el
   mapa, como funciona el juego normal si sos vos el que juega") THE SPECTATOR'S SKIP, the game's own: in a fight the player's
   START skips the part of the intro it is in (src/battle/btl_seq.c: the stage's fly-through, state 0 -> the entrances, state
   1; the entrances, all of them at once -> the "Ready?", state 2; the "Ready?" and the fight are not skipped; the poll is
   hud_e_d.c BtlPause_CheckStart). In the TV's replay START does the same to the PICTURE only: the rest of that part runs
   without picture, as the blanks before the opening do (every blank simulated with the file's inputs, nothing of the inputs
   or of the game's state changed: the session stays the players'), and the picture comes back at the first blank of the
   next part. A skip of the players' own (their START is in the file's inputs) the replay already plays as the game state.
   In the "Ready?" START does nothing (the game's own Ready takes none); from the "Fight!" (state 3) on it is the replay's
   pause (Port_NetTvPauseAsk), as the game's own pause opens there. */
int Port_NetTvCanSkip(void) {
    extern int Port_BattleSeqState(void);
    int s = Port_BattleSeqState();
    return sTvPlay && sMSpec && !sMSpecSkip && sTvSkipFrom < 0 && (s == 0 || s == 1);
}
void Port_NetTvSkipAsk(void) {
    if (Port_NetTvCanSkip()) {
        sTvSkipAsk = 1;
    }
}

int Port_NetSpecSessionAsk(void) {
    if (!Port_SessionCan()) {
        return 0;
    }
    fprintf(stderr, "bt3: net4: the room's spectator watches the fight: the menu is kept, the game starts again as the players' session\n");
    Port_SessionRequest(5, "", 0);
    return 1;
}

/* (part fixc13; the owner, 2026-12-03: "cuando vuelvo a la lobby en medio de la pelea se deja de escuchar los efectos de sonido
   del menu online") The same as the spectator's (part espect12g, below): the sound effects' bank table and sound memory are
   the program's, not the game's. A player's session that ends inside a fight (Back to the Lobby, a player gone, the leader's
   "everybody to the room", removed, the end menu) left the fight's banks there and the menu's state that comes back does not
   give its own again: the menu's cursor / confirm / back effects were looked up in the fight's banks and not played. Kept
   when the player's session begins, put back when it ends (every end goes through Port_NetSessionEnd). Host memory only:
   nothing of the game's state, nothing on the network. */
static void *sMenuSeKept;
extern size_t PortSe_SlotKeep(void **kept);
extern void PortSe_SlotBack(void *kept);

/* (fixb13b, the owner: "en la primera pelea en online, si se elige el mapa aleatorio, siempre toca el mismo mapa") A session
   of 4 of the online menu (a player's or a spectator's) starts the game again from its boot state (gs/state.c sBoot), and the
   boot seeds both generators (src/sys/rand.c Rand_Init: libc srand from func_002BB390, then the twister) with the same
   fixed value every time: every "Random" (map, character, music, a tied vote) came out the same. plat_sys.c
   func_002BB390 asks this: the session's seed (gs/net_relay4.c Relay4_SessionSeed: the meeting point's start.seed /
   feedStart.seed, the same on every copy and spectator); 0 outside such a session (the fixed value, as before). */
unsigned Port_NetBootSeed(void) {
    extern uint32_t Relay4_SessionSeed(void);
    static unsigned told;
    unsigned seed = sMeshMenu ? (unsigned)Relay4_SessionSeed() : 0u;
    if (seed != 0 && seed != told) {
        told = seed;
        fprintf(stderr, "bt3: net4: the boot seeds the game's generators with the session's seed %08x\n", seed);
    }
    return seed;
}

static void mesh_menu_begin(void) {
    int k;
    PortSe_SlotKeep(&sMenuSeKept); /* (part fixc13) */
    {   /* (part botcrash16) the match setup as it is now: the session's fight sets its 2 vs 2 there (bt3_match.c) */
        extern void Bt3Match_SessionKeep(void);
        Bt3Match_SessionKeep();
    }
    for (k = 0; k < 7; k++) { /* (taken back when the session ends) */
        const char *v = (getenv)(kMenuEnv[k]); /* (the C library's: this file's getenv remembers its first answer, gs_internal.h) */
        sMenuEnvSet[k] = v != NULL;
        snprintf(sMenuEnvWas[k], sizeof(sMenuEnvWas[k]), "%s", v != NULL ? v : "");
    }
    put_env("BT3_NET_PEERS", "4");
    put_env("BT3_NET_SESSION", "1");
    put_env("BT3_MENU_MODE", NULL); /* (part R4) the session's own start (the team select), not the program's start-up mode
                                       (BT3_MENU_MODE=80 opened the online menu again inside the session: a test's run
                                       crashed there); taken back when the session ends, as the others */
    if ((getenv)("BT3_NET_ROLLBACK") == NULL) {
        put_env("BT3_NET_ROLLBACK", "8"); /* (what the launchers of parts 289 / 295 gave slot 0: rollback up to 8 blanks) */
    }
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
    sMeshCopies = MESH_MAX;
    sMeshMenu = 1;
    sSession = 0;
    sRelay4 = 0;
    /* what mesh_start does not set again (a run may hold several sessions) */
    memset(sMSync, 0, sizeof(sMSync));
    sMeshCompared = sMeshDiffer = sMeshPkts = 0;
    sMeshApartAt = 0;
    memset(sMUsed, 0, sizeof(sMUsed));
    memset(sMChk, 0, sizeof(sMChk));
    sMRolls = sMRollTicks = sMRollDeepest = sMStalls = sMSlowed = 0;
    memset(sMRollWhy, 0, sizeof(sMRollWhy));
    memset(sMTr, 0, sizeof(sMTr));
    sMTrOut = 0;
    sMeshSessOk = 0;
    memset(sMArr, 0, sizeof(sMArr));
    sMeshMet = 0;
    memset(sMOpts, 0, sizeof(sMOpts));
    memset(sMGoneWhy, 0, sizeof(sMGoneWhy));
    sArrived = 0;
    sGoPending = 0;
    sMet = 0;
    sBannerSaid[0] = 0;
    NetTv_RecBegin(); /* (part tv15) the TV's recording of this session, from its blank 0 */
    mesh_start();
}

/* (part espect12g, the owner's "no menu sounds after leaving a fight I watched, until another fight") the sound effects'
   bank table and sound memory are the program's, not the game's: the menu's state that comes back when the spectator's
   session ends (state.c Port_SessionReturn) found the fight's bank tables there, and the menu does not give its own
   again (traced: after a late entry and Back to the Lobby the lobby's Cross was "bank 0 set, effect not in it").
   Kept when the spectator's session begins, put back when it ends.
   The spectator's only: nothing of a player's copy, nothing on the network. */
static void *sSpecSeKept;

/* (part espect12b) The online menu's room asks for the spectator's session (role 5): as mesh_menu_begin, without the mesh. */
static void mesh_spec_menu_begin(void) {
    int k;
    if ((getenv)("BT3_TEST_SPEC_SE_OLD") == NULL) { /* (testing: the old way, to compare) */
        PortSe_SlotKeep(&sSpecSeKept); /* (part espect12g) */
    }
    {   /* (part botcrash16) the match setup as it is now: the watched fight sets its 2 vs 2 there too (bt3_match.c) */
        extern void Bt3Match_SessionKeep(void);
        Bt3Match_SessionKeep();
    }
    for (k = 0; k < 7; k++) {
        const char *v = (getenv)(kMenuEnv[k]);
        sMenuEnvSet[k] = v != NULL;
        snprintf(sMenuEnvWas[k], sizeof(sMenuEnvWas[k]), "%s", v != NULL ? v : "");
    }
    put_env("BT3_NET_PEERS", "4");
    put_env("BT3_NET_SESSION", "1");
    put_env("BT3_MENU_MODE", NULL);
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
    sMeshCopies = MESH_MAX;
    sMeshMenu = 1;
    sMSpec = 1;
    sSession = 0;
    sRelay4 = 0;
    memset(sMSync, 0, sizeof(sMSync));
    sMeshCompared = sMeshDiffer = sMeshPkts = 0;
    sMeshApartAt = 0;
    memset(sMUsed, 0, sizeof(sMUsed));
    memset(sMChk, 0, sizeof(sMChk));
    sMRolls = sMRollTicks = sMRollDeepest = sMStalls = sMSlowed = 0;
    memset(sMRollWhy, 0, sizeof(sMRollWhy));
    memset(sMTr, 0, sizeof(sMTr));
    sMTrOut = 0;
    memset(sMArr, 0, sizeof(sMArr));
    memset(sMOpts, 0, sizeof(sMOpts));
    memset(sMGoneWhy, 0, sizeof(sMGoneWhy));
    sArrived = 0;
    sGoPending = 0;
    sMet = 0;
    sBannerSaid[0] = 0;
    sMSpecAsk = 0;
    sMSpecEnd = 0;
    sMSpecCompared = sMSpecDiffered = sMSpecSkipped = sMSpecWaits = 0;
    sMSpecApartAt = 0;
    mesh_spec_start();
}

/* (part R4) How this copy's player left the menu's last session (1 Find Another Match, 2 Back to Online Menu, 3 Surrender,
   5 the select's time ran out; 0 another end): host memory, for the online menu once it is back (Find Another Match = a
   new search). */
static int sMenuLastLeave;
int Port_NetMenuLastLeave(void) {
    return sMenuLastLeave;
}

/* Every end of the menu's session: the others told (when the mesh ran), then back to the menu (does not return). */
static void mesh_menu_end(int kind, const char *line, unsigned slots) {
    sMenuLastLeave = sLeaveKind;
    NetTv_RecEnd(); /* (part tv15) its fights may still be asked for by the TV (GET /me/tv/uploads) */
    gPortExitFade = 1.0f; /* (part randsel) the menu comes in from black (after this copy's fade out, or a sudden end) */
    gPortExitFadeDir = -1;
    if (line != NULL) {
        fprintf(stderr, "bt3: net4: %s\n", line);
    }
    fprintf(stderr, "bt3: net4: slot %d: the session of the online menu is over: back to the online menu\n", sMe);
    if (kind != R4END_NONE) {
        Relay4_MenuNote(kind, "", slots);
    }
    if (sMode == MESH_MODE && sMe >= 0 && sMe < MESH_MAX) {
        mesh_goodbye();
    }
    fflush(NULL);
    {   /* (part randsel) View 2's viewer of a select the session ends in: ended now, with the session's state (menu_e_b.c) */
        extern void TeamSel_PortSessionEnds(void);
        TeamSel_PortSessionEnds();
    }
    Port_SessionReturn(); /* (Port_NetSessionEnd below, then the menu's state: does not return) */
    exit(2);
}

/* gs/net_relay4.c: the connection failed (it told the meeting point and noted why): back to the menu. */
void Port_NetMeshFail(int why, const char *line) {
    (void)why;
    (void)line;
    if (!sMeshMenu) {
        fflush(NULL);
        exit(2);
    }
    mesh_menu_end(R4END_NONE, NULL, 0);
}

void Port_NetSessionBegin(int role, const char *address, int port) {
    char host[16], join[160];
    static int known;

    if (role == 4) { /* (part 297) the online menu's session of 4 */
        mesh_menu_begin();
        return;
    }
    if (role == 5) { /* (part espect12b) the room's spectator of that session */
        mesh_spec_menu_begin();
        return;
    }
    if (!known) { /* the player's own save folder, as the program was started */
        const char *saves = getenv("BT3_SAVES");
        known = 1;
        sSavesWasSet = saves != NULL;
        snprintf(sSavesBefore, sizeof(sSavesBefore), "%s", saves != NULL ? saves : "");
    }
    /* the session's own save folder starts empty: both sides begin from the game's defaults */
    session_saves_empty();
    sVoiceAlt = own_voice_alt(); /* (before the save folder changes: it is read from the player's own) */
    put_env("BT3_SAVES", session_saves());
    snprintf(host, sizeof(host), "%d", port);
    snprintf(join, sizeof(join), "%s:%d", address, port);
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
    sSession = 1;
    sGoPending = 0;
    sArrived = 0;
    sMyArrival = sTheirArrival = 0;
    sMet = 0;
    sBannerSaid[0] = 0;
    net_start(role, role == 1 ? host : NULL, role >= 2 ? join : NULL);
}

/* How many sessions have ended in this run. The port's own memory: the game's is put back to the moment the session
   was asked for, so this is how the screens that asked for it (menu/port_tbo.c) know it has been and gone. */
static int sSessionsEnded;

int Port_NetSessionsEnded(void) {
    return sSessionsEnded;
}

/* (part R1, testing) The online menu's lobby and its session of 4 in the same run WITHOUT a menu screen (the real online
   menu comes in parts R2..R4): BT3_TEST_MENU_LOBBY=create | join opens the lobby at blank BT3_TEST_MENU_AT (default 600,
   wherever the game is then: the title or the main menu) with the calls the menu makes (Relay4_MenuOpen / View / Start /
   Leave, Port_NetMenuSessionAsk); the host starts once the 4 are there and ready, with the teams BT3_TEST_MENU_TEAMS
   (default "ABAB" = as without teams); the session runs as from the menu and comes back to where the game was; then the
   next lobby BT3_TEST_MENU_AGAIN blanks later (default 300), BT3_TEST_MENU_ROUNDS sessions (default 1), and the program
   ends ("bt3: menu lobby test: done"). join: the code BT3_P297_AUTO_CODE or the file BT3_P297_AUTO_CODEFILE (as part 297's
   test driver). Refused before any request (exit 3) unless the meeting point is a local one (BT3_RELAY_URL =
   ws://127.0.0.1:<port>), the token a test copy's (BT3_TT_TOKEN) and STUN off (BT3_STUN_SERVERS=none): a test never
   reaches the real meeting point, STUN or sign-in (they cost by use). A lobby that fails is said and tried again at most
   twice; the third failure ends the program (exit 3). Unset: nothing of this runs. On the game's thread, every blank. */
extern int Relay4_MenuTestCode(char *out, int max); /* gs/net_relay4.c (part 297's test driver's code) */
void Port_NetMenuTest(void) {
    static int on = -1, st, rounds, done, fails, waitBlanks, ended;
    static unsigned at, again, blanks, mark;
    static char teams[8];
    static char room[8], rejoin[8]; /* (part randsel) the room's code; rejoin set: the next lobby is the same room again */
    const char *e;
    Relay4MenuView v;

    if (on == 0) {
        return;
    }
    if (on < 0) {
        const char *url = SDL_getenv("BT3_RELAY_URL"), *stun = SDL_getenv("BT3_STUN_SERVERS"), *tok = SDL_getenv("BT3_TT_TOKEN");
        size_t n;
        e = SDL_getenv("BT3_TEST_MENU_LOBBY");
        on = e != NULL && (strcmp(e, "create") == 0 || strcmp(e, "join") == 0) ? (e[0] == 'c' ? 1 : 2) : 0;
        if (on == 0) {
            return;
        }
        n = url != NULL ? strlen(url) : 0;
        if (url == NULL || strncmp(url, "ws://127.0.0.1:", 15) != 0 || n == 15 || n > 21 || strspn(url + 15, "0123456789") != n - 15 ||
            stun == NULL || strcmp(stun, "none") != 0 || tok == NULL || tok[0] == '\0') {
            fprintf(stderr, "bt3: menu lobby test: refused: it needs BT3_RELAY_URL=ws://127.0.0.1:<port> (a local meeting point), "
                            "BT3_STUN_SERVERS=none and BT3_TT_TOKEN (a test copy's): nothing was asked of anyone\n");
            fflush(NULL);
            exit(3);
        }
        e = SDL_getenv("BT3_TEST_MENU_AT");
        at = e != NULL && atoi(e) > 0 ? (unsigned)atoi(e) : 600u;
        e = SDL_getenv("BT3_TEST_MENU_AGAIN");
        again = e != NULL && atoi(e) > 0 ? (unsigned)atoi(e) : 300u;
        e = SDL_getenv("BT3_TEST_MENU_ROUNDS");
        rounds = e != NULL && atoi(e) > 0 ? atoi(e) : 1;
        e = SDL_getenv("BT3_TEST_MENU_TEAMS");
        snprintf(teams, sizeof(teams), "%s", e != NULL && strlen(e) == 4 && strspn(e, "AB") == 4 ? e : "ABAB");
        mark = at;
        fprintf(stderr, "bt3: menu lobby test: %s, %d session(s), the first lobby at blank %u\n", on == 1 ? "create" : "join", rounds, at);
    }
    blanks++;
    switch (st) {
    case 0: /* waiting for the blank of the next lobby */
        if (blanks >= mark) {
            st = 1;
            waitBlanks = 0;
        }
        break;
    case 1: { /* opening it */
        char code[8] = "";
        int r;
        if (rejoin[0] != '\0') { /* (part randsel) back to the same room: every copy (its creator too) joins its code */
            SDL_strlcpy(code, rejoin, sizeof(code));
        } else if (on == 2 && !Relay4_MenuTestCode(code, (int)sizeof(code))) {
            if (++waitBlanks > 60 * 120) {
                fprintf(stderr, "bt3: menu lobby test: no lobby code to join in 2 minutes\n");
                fflush(NULL);
                exit(3);
            }
            break;
        }
        r = Relay4_MenuOpen(on == 1 && rejoin[0] == '\0', code);
        if (r == 0) {
            break; /* (the last lobby is still closing: the next blank) */
        }
        if (r > 0) {
            fprintf(stderr, "bt3: menu lobby test: lobby %s (session %d of %d)%s\n", on == 1 && rejoin[0] == '\0' ? "created" : code, done + 1,
                    rounds, rejoin[0] != '\0' ? ": back in the same room" : "");
            rejoin[0] = '\0';
            st = 2;
            break;
        }
        Relay4_MenuView(&v);
        fprintf(stderr, "bt3: menu lobby test: the lobby was not opened (end %d %s)\n", v.end, v.endWord);
        goto failed;
    }
    case 2: /* in the lobby */
        Relay4_MenuView(&v);
        if (v.code[0] != '\0') {
            SDL_strlcpy(room, v.code, sizeof(room));
        }
        if (v.phase == -1) {
            fprintf(stderr, "bt3: menu lobby test: the lobby ended (end %d %s, slots %x)\n", v.end, v.endWord, v.endSlots);
            Relay4_MenuLeave();
            goto failed;
        }
        {   /* (part lobbyfull, testing) BT3_TEST_MENU_FREE=<4 letters H / C / E>: the host starts once the H places have their
               players and they are ready, the others CPU / empty; BT3_TEST_MENU_RULES=<hex word>, BT3_TEST_MENU_LV=<0..4> the
               room's rules and CPU level (with either, also a lobby of 4 players gets them) */
            const char *fr = SDL_getenv("BT3_TEST_MENU_FREE"), *ru = SDL_getenv("BT3_TEST_MENU_RULES"), *lv = SDL_getenv("BT3_TEST_MENU_LV");
            unsigned want = 0xFu;
            int k, lobby = (fr != NULL && strlen(fr) == 4 && strspn(fr, "HCE") == 4) || ru != NULL || lv != NULL;
            if (fr != NULL && strlen(fr) == 4 && strspn(fr, "HCE") == 4) {
                for (want = 0, k = 0; k < 4; k++) {
                    want |= fr[k] == 'H' ? 1u << k : 0u;
                }
            }
            /* (part fixc13) only the copy that created the lobby starts it: a joiner the leader moved to place 0 is not
               the leader (it asked the start, refused with cfg_host_only, and the test lost that copy) */
            if (on == 1 && v.phase == 2 && v.slot == 0 && !v.started && v.candsOk && v.mask == want && (v.ready & want & 0xEu) == (want & 0xEu)) {
                if (lobby ? Relay4_MenuStartLobby(teams, want == 0xFu ? "HHHH" : fr, ru != NULL ? (unsigned)strtoul(ru, NULL, 16) : 0x2CFu,
                                                  lv != NULL ? atoi(lv) : 2)
                          : Relay4_MenuStart(teams)) {
                    fprintf(stderr, "bt3: menu lobby test: the host starts (teams %s%s%s)\n", teams, lobby ? ", places " : "", lobby ? (want == 0xFu ? "HHHH" : fr) : "");
                }
            }
        }
        if (v.phase == 3) {
            ended = Port_NetSessionsEnded();
            if (!Port_NetMenuSessionAsk()) {
                fprintf(stderr, "bt3: menu lobby test: this program cannot begin a session from a menu\n");
                Relay4_MenuLeave();
                fflush(NULL);
                exit(3);
            }
            st = 3;
        }
        break;
    case 3: /* the session (the game's state put back to where it was asked for when it ends) */
        if (Port_NetSessionsEnded() != ended) {
            Relay4_MenuView(&v);
            done++;
            fprintf(stderr, "bt3: menu lobby test: back from session %d at blank %u of the run (end %d %s)\n", done, blanks, v.end, v.endWord);
            if (done >= rounds) {
                fprintf(stderr, "bt3: menu lobby test: done (%d session(s))\n", done);
                fflush(NULL);
                exit(0);
            }
            mark = blanks + again;
            st = 0;
            if (Port_NetMenuLastLeave() == LEAVE_LOBBY && room[0] != '\0') {
                SDL_strlcpy(rejoin, room, sizeof(rejoin));
                mark = blanks + 30; /* (part randsel) back to the same room at once */
                fprintf(stderr, "bt3: menu lobby test: back to the lobby: the same room %s again\n", rejoin);
            }
        }
        break;
    default:
        break;
    }
    return;
failed:
    if (++fails >= 3) {
        fprintf(stderr, "bt3: menu lobby test: 3 lobbies failed: the test ends\n");
        fflush(NULL);
        exit(3);
    }
    mark = blanks + again;
    st = 0;
}

void Port_NetSessionEnd(void) {
    sSessionsEnded++;
    {   /* (part randsel) the session's nicks forgotten (bt3_hudinfo.c): nothing of them in a later offline fight */
        extern void Bt3HudInfo_SetName(int f, const char *name);
        int g;
        for (g = 0; g < MESH_MAX; g++) {
            Bt3HudInfo_SetName(g, "");
        }
    }
    sRivalRegion[0] = '\0';
    {   /* (part fixa13; the owner, 2026-12-02: "nos tocó juntos en el equipo del lado rojo ... los accesorios se pusieron en ellos
           en lugar de nosotros") The fight's skins / accessories table (port/src/plat_skin.c, its accessories in
           bt3_accessory.c) is frozen at a fight's load and thawed at its unload. A session that ends INSIDE a fight or its end
           menu (Back to the Lobby, the 30 s, a player gone) never unloads that fight: the game's state goes back to the menu's,
           the table (host memory) stayed frozen, and the next session's fight loads saw it frozen and never asked again
           (Port_Cosm_FightBegin did not run): the LAST session's skins and accessories, by fighter number, on whoever has those
           numbers now (another team). Thawed here, as the fight's unload would. Host memory only. */
        extern void Port_Skin_Thaw(void);
        Port_Skin_Thaw();
    }
    if (sMeshMenu) { /* (part botcrash16) the match setup back to the one before the session (bt3_match.c): the session's 2 vs 2
                        stayed set and made the next fight outside the Tag Team screens (the title's attract demo) a Tag Team
                        fight of four slots -- the video launcher's three bots crashed together in its HUD */
        extern void Bt3Match_SessionBack(void);
        Bt3Match_SessionBack();
    }
    if (sMeshMenu && sMSpec) { /* (part espect12b) the spectator's: the room stays (its line to the meeting point too) */
        int k;
        if (sSpecSeKept != NULL) {
            PortSe_SlotBack(sSpecSeKept); /* (part espect12g: the menu's sound effects, above mesh_spec_menu_begin) */
        }
        Relay4_SpecSession(0);
        if (sTvPlay) { /* (part tv15) the TV's replay: no room, no meeting point; back to the TV page */
            extern void Relay4_TvFileEnd(void);
            Relay4_TvFileEnd();
            Port_Cosm_RelayReset();
            NetTv_PlaySetDone(sMSpecEnd);
            sTvPlay = 0;
            sTvPaused = 0;
            Port_UiBanner(NULL, 0);
        } else if (sMSpecEnd == SPEC4_END_MENU) {
            Relay4_MenuLeave(); /* (back to the online menu: the room left; the leader's "close" closes it, without a notice) */
        } else if (sMSpecEnd == SPEC4_END_ROOM || sMSpecEnd == SPEC4_END_NOTSAME || sMSpecEnd == SPEC4_END_LOST || sMSpecEnd == SPEC4_END_APART) {
            Relay4_SpecWatch(0); /* (the fight goes on: this copy stops receiving it) */
        }
        sSock = -1;
        sMode = 0;
        sMeshSess = 0;
        sMeshMenu = 0;
        sMSpec = 0;
        sMSpecSkip = sMSpecNudge = 0;
        sMeshCopies = 0;
        sArrived = 0;
        sMeshMet = 0;
        sLeaveKind = 0;
        sRollMax = 0;
        sMe = 0;
        PortChat_Reset();
        for (k = 0; k < 7; k++) {
            put_env(kMenuEnv[k], sMenuEnvSet[k] ? sMenuEnvWas[k] : NULL);
        }
        return;
    }
    if (sMeshMenu) { /* (part 297) the online menu's session of 4: closed at the meeting point, everything as before it */
        int k;
        if (sMenuSeKept != NULL) { /* (part fixc13: the menu's sound effects, above mesh_menu_begin) */
            extern void PortSe_SlotSay(const void *kept, const char *who);
            PortSe_SlotSay(sMenuSeKept, "the player's session ends"); /* (testing: BT3_SND_VERBOSE) */
            if ((getenv)("BT3_TEST_MENU_SE_OLD") == NULL) { /* (testing: the old way, to compare) */
                PortSe_SlotBack(sMenuSeKept);
            }
        }
        Relay4_MenuSessionEnd(sMe >= 0 && sMe < MESH_MAX ? sMHave[sMe] : 0);
        sSock = -1; /* (the meeting point's socket: closed there) */
        sMode = 0;
        sMeshSess = 0;
        sMeshMenu = 0;
        sRelay4 = 0;
        sMeshCopies = 0;
        sArrived = 0;
        sMeshMet = 0;
        sLeaveKind = 0;
        sRollMax = 0;
        PortChat_Reset();
        for (k = 0; k < 7; k++) {
            put_env(kMenuEnv[k], sMenuEnvSet[k] ? sMenuEnvWas[k] : NULL);
        }
        return;
    }
    if (Lobby_SessionEnded()) { /* a lobby's match: the lobby goes on, with its socket, its relay and its room code */
        sMode = 0;
        sSession = 0;
        sConnected = 0;
        PortChat_Reset();
        put_env("BT3_SAVES", sSavesWasSet ? sSavesBefore : NULL);
        return;
    }
    Match_Cancel(); /* (a host's room kept for spectators is given up) */
    Relay_Close(sSock);
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
    sMode = 0;
    sSession = 0;
    PortChat_Reset();
    put_env("BT3_SAVES", sSavesWasSet ? sSavesBefore : NULL);
}

/* The session's start-up runs without picture and sound and without waiting for real time until the game has
   reached the versus menu (headless.c says when). */
int Port_NetWarp(void) {
    return Port_NetSession() && !sArrived;
}
void Port_NetArrived(void) {
    sArrived = 1;
    fprintf(stderr, "bt3: net: the start-up is over at blank %u, %u ms after connecting: the character select\n", (unsigned)sTick, (unsigned)(now_ms() - sStartedMs));
}

/* The session is over (the game went back to the main menu, or the other side is gone): back to the game as it
   normally is. */
void Port_NetLeave(void) {
    if (sMode == MESH_MODE) { /* (part 277) a session of 4 in the session mode back at the main menu: this copy leaves (mesh_at_exit
                                 tells the others, as closing the window does); there is no online menu yet to go back to */
        if (sMeshMenu) { /* (part 297) there is one now: back to it */
            mesh_menu_end(R4END_BACK, "the game went back to the main menu", 0);
        }
        fprintf(stderr, "bt3: net4: slot %d: the session has ended (the game went back to the main menu)\n", sMe);
        fflush(NULL);
        exit(0);
    }
    fprintf(stderr, "bt3: net: the session has ended\n");
    Lobby_SessionLeaving(); /* (a lobby's owner: everyone back to the lobby, before the goodbyes) */
    if (sApartAt != 0) {
        fprintf(stderr, "bt3: net: the two games differed from blank %u on (%u comparisons differed)\n", (unsigned)sApartAt, sApartCount);
    }
    PortChat_Reset();
    if (sMode == 3) {
        uint32_t bye[2] = {MAGIC, T_SPEC_BYE};
        int k;
        fprintf(stderr, "bt3: net: spectating: %u check values compared with the host's, %u differed\n", sSpecCompared, sSpecDiffered);
        for (k = 0; k < 3 && sSock >= 0; k++) {
            net_send(bye, sizeof(bye), &sPeer); /* (the host lets this spectator go at once) */
        }
        if (!sSpecNoticed && !sSpecRejoin) {
            Port_UiNotice("The players' match has ended.");
        }
        Port_UiBanner(NULL, 0);
    } else if (sSock >= 0 && sConnected) { /* tell the other side, so that it does not wait for input that will not come */
        uint32_t bye[3] = {MAGIC, T_BYE, sByeWhy != 0 ? sByeWhy : BYE_LEFT}, specBye[2] = {MAGIC, T_SPEC_BYE};
        int k, i;
        sByeSent = 1;
        for (k = 0; k < 3; k++) {
            net_send(bye, sizeof(bye), &sPeer);
        }
        for (i = 0; i < SPEC_MAX; i++) { /* (and the spectators: the match is over) */
            for (k = 0; k < 2 && sWatch[i].on; k++) {
                net_send(specBye, sizeof(specBye), &sWatch[i].addr);
            }
            sWatch[i].on = 0;
        }
        sWatchCount = 0;
    }
    if (Port_SessionCan()) {
        if (Port_SessionAsked()) {
            Port_SessionReturn(); /* the game as it was when the session was asked for (does not return) */
        }
        /* (a program started as the session where sessions are begun without a start again: only tests do that,
           and there was no game before it to go back to) */
        fflush(NULL);
        exit(0);
    }
    relaunch(0, NULL, 0);
}

/* ---- the lobby: called from the settings code's window (ui.cpp), once a frame ---- */
static int sLobby; /* 0 idle, 1 waiting, 2 found, -1 failed */
static int sLobbyRole, sLobbyPort;
static char sLobbyAddr[128];
static uint64_t sLobbyLast;

/* Room codes (net_match.c, port/matchmaking): the lobby's states 3 (asking the matchmaking service; the host's code
   is known at some point, Port_LobbyCode) and, once the other player's addresses are known, 1 as with an address:
   greetings go to every one of those addresses, and the host sends its own packets there too, so that both routers
   let the other side in. -3: the service said no (Port_LobbyError); -4: the two could not reach each other. */
static int sCodeMode, sCodeAddrs;
static int sCodeRelay = -1; /* which of sCodeAddr is the host's relay address (the one who joins) */
static int sCodeVia;        /* the match was reached through the relay (for the window) */
static struct sockaddr_in sCodeSeen; /* the address the service saw the other player under (for the relay's permission) */
static char sCodeAsked[16]; /* the code this game asked the service for (a lobby's: its member keeps it, net_lobby.c) */
static int sCodeSeenSet, sCodeGen, sCodeRelayGen; /* ... and which of the search's later news the lobby has taken in */

int Port_LobbyRelayed(void) { return sCodeVia; }
static struct sockaddr_in sCodeAddr[MATCH_ADDRS];
static char sCodeText[8], sCodeError[256];
static uint64_t sCodeSince;

const char *Port_LobbyCode(void) { return sCodeText; }
const char *Port_LobbyError(void) { return sCodeError; }

/* A start asked for before this game's fingerprint was known: kept, and made by Port_LobbyPoll once it is (the
   lobby's state 6 meanwhile, which Port_LobbyPoll gives as 3, "asking"; Port_LobbyCheckingData says why). */
enum { PEND_ADDR = 1, PEND_WATCH, PEND_CODE, PEND_WATCH_CODE, PEND_QUICK };
static struct {
    int kind, host, port;
    char text[128];
} sPend;

static int lobby_hold(int kind, int host, const char *text, int port) {
    if (fp_known()) {
        return 0;
    }
    sPend.kind = kind;
    sPend.host = host;
    sPend.port = port;
    snprintf(sPend.text, sizeof(sPend.text), "%s", text != NULL ? text : "");
    sCodeError[0] = '\0';
    sLobby = 6;
    fprintf(stderr, "bt3: net: this game's gameplay data are still being checked: the %s begins when its fingerprint is known\n",
            kind == PEND_QUICK ? "quick match" : kind == PEND_WATCH || kind == PEND_WATCH_CODE ? "watching" : "connection");
    return 1;
}

/* 1 while a start waits for this game's fingerprint (the windows say "Checking your game data..."). */
int Port_LobbyCheckingData(void) {
    return sLobby == 6;
}

/* Why this game cannot search for a quick match now: NULL it can, "" its data are still being checked, else the
   reason (its data are not the original disc's). For the windows, before the search is asked for. */
const char *Port_LobbyQuickRefusal(void) {
    static char text[400];
    if (!fp_known()) {
        return "";
    }
    return fp_quick_refusal(text, sizeof(text))[0] != '\0' ? text : NULL;
}

/* An update is being downloaded, checked or installed (gs/net_update.c): no new online session meanwhile. (part int102)
   Once it is downloaded and waits for Restart now, online play is on again (that game is still its old version). The
   line that says so, in the chosen language; NULL: online play is on. */
const char *Port_OnlineBlocked(void) {
    const char *t;
    if (!Update_BlocksOnline()) {
        return NULL;
    }
    t = MenuTranslation_PortText("update/online_off"); /* (menu_translation.h: PORT_TEXT_UPDATE_ONLINE_OFF) */
    return t != NULL && t[0] != '\0' ? t : Update_OnlineNote();
}

int Port_LobbyStart(int host, const char *address, int port) {
    struct sockaddr_in local;

    if (Port_OnlineBlocked() != NULL) { /* (said by the screens through Port_LobbyError) */
        snprintf(sCodeError, sizeof(sCodeError), "%s", Port_OnlineBlocked());
        sLobby = -3;
        return sLobby;
    }
    if (lobby_hold(PEND_ADDR, host, address, port)) {
        return sLobby;
    }
    sRivalRegion[0] = '\0';
    if (Lobby_Active()) { /* (the lobby has the socket) */
        sLobby = -1;
        return sLobby;
    }
    if (sHandSock >= 0) { /* (a session that was asked for and never began) */
        closesocket(sHandSock);
        sHandSock = -1;
    }
    if (sSock >= 0) {
        closesocket(sSock);
    }
#ifdef _WIN32
    {
        WSADATA w;
        u_long on = 1;
        WSAStartup(MAKEWORD(2, 2), &w);
        sSock = (int)socket(AF_INET, SOCK_DGRAM, 0);
        ioctlsocket(sSock, FIONBIO, &on);
    }
#else
    sSock = socket(AF_INET, SOCK_DGRAM, 0);
    fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
#endif
    sCodeMode = 0;
    sCodeVia = 0;
    sCodeLocalPort = 0;
    sCodePunchSet = 0;
    sLobbyRole = host ? 1 : 2;
    sLobbyPort = port;
    snprintf(sLobbyAddr, sizeof(sLobbyAddr), "%s", address != NULL ? address : "");
    memset(&sPeer, 0, sizeof(sPeer));
    sPeer.sin_family = AF_INET;
    sLobby = 1;
    sLobbyOther = 0;
    sLobbyLast = 0;
    if (host) {
        memset(&local, 0, sizeof(local));
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = htons((uint16_t)port);
        if (bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0) {
            sLobby = -1;
        }
    } else {
        sPeer.sin_port = htons((uint16_t)port);
        if (inet_pton(AF_INET, sLobbyAddr, &sPeer.sin_addr) != 1) {
            struct hostent *he = gethostbyname(sLobbyAddr);
            if (he == NULL) {
                sLobby = -1;
            } else {
                memcpy(&sPeer.sin_addr, he->h_addr_list[0], sizeof(sPeer.sin_addr));
            }
        }
    }
    return sLobby;
}

/* Watching the match hosted at `address`:`port` (a spectator). The lobby asks the host (T_SPEC_HELLO) until it
   answers with the match's set-up (state 2: the session begins as a spectator's) or says no (-3, Port_LobbyError
   says why); while the host has no match yet it says so (Port_LobbySpectateWaiting) and the lobby goes on asking. */
static uint64_t sSpecAskSince;
static int sLobbySpecWait;

int Port_LobbySpectate(const char *address, int port) {
    if (lobby_hold(PEND_WATCH, 0, address, port)) {
        return sLobby;
    }
    Port_LobbyStart(0, address, port);
    if (sLobby < 0) {
        return sLobby;
    }
    sLobbyRole = 3;
    sLobbySpecWait = 0;
    sCodeError[0] = '\0';
    sSpecAskSince = SDL_GetTicksNS();
    return sLobby;
}

int Port_LobbyStartCode(int host, const char *code);
static int sWatchByCode;

/* Watching the match of a room code: the service gives the host's addresses (Match_Begin role 4), and the lobby
   asks the host from there as by address. */
int Port_LobbySpectateCode(const char *code) {
    if (lobby_hold(PEND_WATCH_CODE, 0, code, 0)) {
        return sLobby;
    }
    sWatchByCode = 1;
    Port_LobbyStartCode(0, code);
    sWatchByCode = 0;
    if (sLobby >= 0) {
        sLobbyRole = 3;
        sLobbySpecWait = 0;
        sSpecAskSince = SDL_GetTicksNS();
    }
    return sLobby;
}

int Port_LobbySpectateWaiting(void) {
    return sLobby == 1 && sLobbyRole == 3 && sLobbySpecWait;
}

/* This PC's address on its own network (what another PC there types to join a match hosted by address): the address a
   socket would send from, found without sending anything (as net_match.c's for the matchmaking service). Asked again
   at most every five seconds; "" when it is not known (no network). */
const char *Port_NetLanAddress(void) {
    static char text[48];
    static uint64_t asked;
    uint64_t now = SDL_GetTicksNS();
    struct sockaddr_in to, me;
    socklen_t len = sizeof(me);
    int s;

    if (asked != 0 && now - asked < 5000000000ull) {
        return text;
    }
    asked = now;
    text[0] = '\0';
#ifdef _WIN32
    {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    }
#endif
    s = (int)socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        return text;
    }
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &to.sin_addr); /* (a documentation address: nothing is sent) */
    if (connect(s, (struct sockaddr *)&to, sizeof(to)) != 0 || getsockname(s, (struct sockaddr *)&me, &len) != 0 ||
        inet_ntop(AF_INET, &me.sin_addr, text, sizeof(text)) == NULL || strcmp(text, "0.0.0.0") == 0) {
        text[0] = '\0';
    }
    closesocket(s);
    return text;
}

static int sQuickQueue = -1; /* Port_LobbyStartQuick: the search that Port_LobbyStartCode starts is a quick match in this queue */

int Port_LobbyStartCode(int host, const char *code) {
    struct sockaddr_in local;
    socklen_t len = sizeof(local);

    if (sQuickQueue < 0 && !sWatchByCode && lobby_hold(PEND_CODE, host, code, 0)) {
        return sLobby;
    }
    Port_LobbyStart(1, "", 0); /* a socket on a port of the system's choosing */
    if (sLobby < 0) {
        return sLobby;
    }
    if (getsockname(sSock, (struct sockaddr *)&local, &len) != 0) {
        sLobby = -1;
        return sLobby;
    }
    sLobbyRole = host ? 1 : 2;
    sCodeMode = 1;
    sCodeAddrs = 0;
    sCodeSeenSet = 0;
    sCodeGen = sCodeRelayGen = 0;
    sCodeText[0] = sCodeError[0] = '\0';
    sCodeLocalPort = ntohs(local.sin_port);
    sLobbyPort = sCodeLocalPort;
    sLobby = 3;
    Relay_Close(-1);
    sCodeVia = 0;
    Match_Watch(sLobbyRole == 1 && sQuickQueue < 0 && spec_allowed()); /* (a room of its own: spectators may come with its code) */
    sKnockGen = -1;
    memset(sKnockUntil, 0, sizeof(sKnockUntil));
    snprintf(sCodeAsked, sizeof(sCodeAsked), "%s", sQuickQueue < 0 && code != NULL ? code : "");
    Match_Begin(sQuickQueue >= 0 ? 3 : sWatchByCode ? 4 : sLobbyRole, sSock, sCodeLocalPort, sQuickQueue >= 0 ? kMatchQueues[sQuickQueue] : code, sMyName, NET_VERSION);
    return sLobby;
}

/* A quick match in one of the queues (net_match.h: kMatchQueues). Whether this player hosts or joins is the
   service's choice, known when it answers (Port_LobbyPoll takes it from there). */
int Port_LobbyStartQuick(int queue) {
    char why[400];
    if (queue < 0 || queue >= MATCH_QUEUES) {
        return -1;
    }
    if (lobby_hold(PEND_QUICK, 0, NULL, queue)) {
        return sLobby;
    }
    /* Quick match is with strangers: the original disc's data only (with friends, the same data on both sides is
       enough). Here, where every quick match begins (Dragon Net Battle, Tenkaichi Budokai Online, BT3_LOBBY=quick). */
    if (fp_quick_refusal(why, sizeof(why))[0] != '\0') {
        unsigned long long fp = 0;
        Port_DataFingerprint(&fp);
        fprintf(stderr, "bt3: net: no quick match: this game's data are not the original disc's (gameplay fingerprint %016llx)\n", fp);
        snprintf(sCodeError, sizeof(sCodeError), "%s", why);
        sLobby = -3;
        return sLobby;
    }
    sQuickQueue = queue;
    Port_LobbyStartCode(1, "");
    sQuickQueue = -1;
    return sLobby;
}

/* What a quick match looks for: "auto" (the nearest first, everywhere after a while), "any", or a region ("EU"). */
void Port_LobbyQuickArea(const char *area) { Match_Area(area); }

/* A quick match that waits: whether the service now looks everywhere (Auto, past its widening): its seconds, 0 not said. */
int Port_LobbyWiden(void) {
    MatchStatus st;
    Match_Poll(&st);
    return st.widen;
}

void Port_LobbyQueuesAsk(void) { Match_QueuesAsk(NET_VERSION); }
void Port_LobbyHelloAsk(void) { Match_HelloAsk(); }
int Port_LobbyRelease(int *min, int *latest) { return Match_Release(min, latest); }
int Port_LobbyQueueWaiting(int queue) { return Match_QueueWaiting(queue); }

void Port_LobbyCancel(void) {
    if (sLobby == 6) { /* (a start that waited for the fingerprint: not made) */
        sPend.kind = 0;
        sLobby = 0;
        return;
    }
    if (sLobby == 5 || Lobby_Active()) { /* (it became a lobby: the lobby has the socket now) */
        sLobby = 0;
        sCodeMode = 0;
        return;
    }
    if (sCodeMode) {
        Match_Cancel();
        sCodeMode = 0;
    }
    Relay_Close(sSock);
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
    sLobby = 0;
}

/* The other player's addresses as the matchmaking service gave them: where to knock, which of them is the host's
   relay address, and whom this side's relay (if it holds one) lets through. Called again when they change. */
static void lobby_take_addrs(const MatchStatus *st) {
    int i;

    sCodeAddrs = 0;
    sCodeRelay = -1;
    for (i = 0; i < st->peerCount && sCodeAddrs < MATCH_ADDRS; i++) {
        char text[64], *colon;
        const char *addr = st->peerAddr[i];
        struct sockaddr_in *a = &sCodeAddr[sCodeAddrs];
        memset(a, 0, sizeof(*a));
        a->sin_family = AF_INET;
        if (strncmp(addr, "seen=", 5) == 0) { /* the address the service saw the other player under: for the relay only */
            if (inet_pton(AF_INET, addr + 5, &a->sin_addr) == 1) {
                Relay_Permit(sSock, a);
                sCodeSeen = *a;
                sCodeSeenSet = 1;
            }
            continue;
        }
        if (strncmp(addr, "relay=", 6) == 0) { /* the host's relay address: tried when the direct ones stay silent */
            addr += 6;
            sCodeRelay = sCodeAddrs;
        }
        snprintf(text, sizeof(text), "%s", addr);
        colon = strrchr(text, ':');
        if (colon != NULL) {
            *colon = '\0';
            a->sin_port = htons((uint16_t)atoi(colon + 1));
            if (inet_pton(AF_INET, text, &a->sin_addr) == 1 && a->sin_port != 0) {
                Relay_Permit(sSock, a); /* (the host, if it holds a relay address: this player may come in through it) */
                sCodeAddrs++;
            } else if (sCodeRelay == sCodeAddrs) {
                sCodeRelay = -1;
            }
        }
    }
}

/* This side has got a relay address after the other player was known: he is let through it now. */
static void lobby_permit_again(void) {
    int i;
    for (i = 0; i < sCodeAddrs; i++) {
        if (i != sCodeRelay) {
            Relay_Permit(sSock, &sCodeAddr[i]);
        }
    }
    if (sCodeSeenSet) {
        Relay_Permit(sSock, &sCodeSeen);
    }
}

/* The host's lobby: someone wants to watch before the match has begun (wait, or no). */
static void lobby_spec_hello(const uint8_t *pkt, int n, const struct sockaddr_in *from) {
    uint32_t why = spec_check(pkt, n);
    if (why != 0) {
        spec_no(from, why);
    } else {
        uint32_t wait[3] = {MAGIC, T_SPEC_WAIT, SPEC_VERSION};
        net_send(wait, sizeof(wait), from);
    }
}

/* 0 idle, 1 still waiting, 2 the other player is there, -1 it cannot work (port in use, unknown address). */
int Port_LobbyPoll(void) {
    uint8_t pkt[256];
    struct sockaddr_in from;
    uint64_t now = SDL_GetTicksNS();
    int n;

    if (sLobby == 6) { /* a start that waits for this game's fingerprint */
        int kind = sPend.kind;
        if (!fp_known()) {
            return 3;
        }
        fprintf(stderr, "bt3: net: the gameplay fingerprint is known: the start goes on\n");
        sLobby = 0;
        sPend.kind = 0;
        if (kind == PEND_ADDR) {
            Port_LobbyStart(sPend.host, sPend.text, sPend.port);
        } else if (kind == PEND_WATCH) {
            Port_LobbySpectate(sPend.text, sPend.port);
        } else if (kind == PEND_CODE) {
            Port_LobbyStartCode(sPend.host, sPend.text);
        } else if (kind == PEND_WATCH_CODE) {
            Port_LobbySpectateCode(sPend.text);
        } else if (kind == PEND_QUICK) {
            Port_LobbyStartQuick(sPend.port);
        }
        return sLobby == 6 ? 3 : sLobby;
    }
    if (sLobby == 3) { /* a room code: what the matchmaking service has said so far */
        MatchStatus st;
        int i;
        Match_Poll(&st);
        if (st.state == 2) {
            Relay_Tick(sSock); /* (the relay address is kept while the room waits; the thread is done with the socket) */
            if (sLobbyRole == 1) { /* spectators who come before the other player: told to wait (the other player's
                                      greetings that are taken here meanwhile come again) */
                watch_service();
                while ((n = net_recv(pkt, (int)sizeof(pkt), &from)) >= 8) {
                    uint32_t magic, type;
                    memcpy(&magic, pkt, 4);
                    memcpy(&type, pkt + 4, 4);
                    if (magic == MAGIC && type == T_SPEC_HELLO) {
                        lobby_spec_hello(pkt, n, &from);
                    }
                }
            }
        }
        snprintf(sCodeText, sizeof(sCodeText), "%s", st.code);
        if (st.role != 0) {
            sLobbyRole = st.role; /* (a quick match: host or joiner, as the service decided) */
        }
        if (st.state == -1) {
            snprintf(sCodeError, sizeof(sCodeError), "%s", st.error);
            sLobby = -3;
        } else if (st.state == 3 && st.lobby) {
            /* the code is a lobby's (the service said so): this game becomes its member (net_lobby.c), with this
               socket; the search's thread goes on asking for the owner's relay address meanwhile */
            Lobby_JoinFound((const char (*)[64])st.peerAddr, st.peerCount, st.code[0] != '\0' ? st.code : sCodeAsked, st.self);
            sCodeMode = 0;
            sLobby = 5;
        } else if (st.state == 3) {
            snprintf(sRivalRegion, sizeof(sRivalRegion), "%s", st.region);
            lobby_take_addrs(&st);
            sCodeGen = st.addrGen;
            sCodeRelayGen = st.relayGen;
            sCodeSince = now;
            sLobby = sCodeAddrs > 0 ? 1 : -4;
        }
        return sLobby;
    }
    if (sLobby != 1) {
        return sLobby;
    }
    if (sCodeMode) {
        MatchStatus st;
        if (Match_SocketBusy()) {
            return sLobby; /* (the search's thread is getting a relay address on this socket: not touched meanwhile) */
        }
        Match_Poll(&st);
        if (st.state == 3 && st.addrGen != sCodeGen) { /* the host's relay address has come: knocked at from now on */
            sCodeGen = st.addrGen;
            lobby_take_addrs(&st);
        }
        if (st.state == 3 && st.relayGen != sCodeRelayGen) { /* this side has a relay address now */
            sCodeRelayGen = st.relayGen;
            lobby_permit_again();
        }
    }
    if (sCodeMode && now - sLobbyLast > 200000000ull) {
        /* to every address the other player may be reached at: the one who joins greets, the host only knocks */
        uint32_t hello[4] = {MAGIC, T_HELLO, NET_VERSION, LOBBY_CAP}, punch[2] = {MAGIC, T_PUNCH};
        int i;
        for (i = 0; i < sCodeAddrs; i++) {
            if (i == sCodeRelay ? now - sCodeSince < 3000000000ull && getenv("BT3_RELAY_ONLY") == NULL : getenv("BT3_RELAY_ONLY") != NULL) {
                continue; /* three seconds for the direct ways first (BT3_RELAY_ONLY, testing: the relay at once, and
                             nothing else, also while there is no relay address yet) */
            }
            if (sLobbyRole == 3) {
                spec_hello_send(&sCodeAddr[i], 1);
            } else if (sLobbyRole == 2) {
                fprint_send(&sCodeAddr[i]);
                net_send(hello, sizeof(hello), &sCodeAddr[i]);
            } else {
                net_send(punch, sizeof(punch), &sCodeAddr[i]);
            }
        }
        sLobbyLast = now;
        if (sLobbyRole == 1) {
            watch_service();
        }
        if (sLobbyRole == 3 && sLobbySpecWait) {
            sCodeSince = now; /* (the host is there and has no match yet: waited for as long as the player does) */
        }
        if (sLobbyRole == 3 && now - sCodeSince > 24000000000ull) {
            snprintf(sCodeError, sizeof(sCodeError), "%s", kSpecNoAnswer);
            sLobby = -3;
            return sLobby;
        }
        if (now - sCodeSince > 24000000000ull) {
            sLobby = -4; /* 24 seconds of knocking (a relay address is asked for after four of them, see net_match.c):
                            the two cannot reach each other */
            return sLobby;
        }
    } else if (!sCodeMode && sLobbyRole == 3 && now - sLobbyLast > 200000000ull) {
        spec_hello_send(&sPeer, 1);
        sLobbyLast = now;
        if (!sLobbySpecWait && now - sSpecAskSince > SPEC_ASK_NS) {
            snprintf(sCodeError, sizeof(sCodeError), "%s", kSpecNoAnswer);
            sLobby = -3;
            return sLobby;
        }
    } else if (!sCodeMode && sLobbyRole == 2 && now - sLobbyLast > 200000000ull) {
        uint32_t hello[4] = {MAGIC, T_HELLO, NET_VERSION, LOBBY_CAP}; /* (the last word: this game knows lobbies) */
        fprint_send(&sPeer);
        net_send(hello, sizeof(hello), &sPeer);
        sLobbyLast = now;
    }
    while ((n = net_recv(pkt, (int)sizeof(pkt), &from)) >= 8) {
        uint32_t magic, type;
        memcpy(&magic, pkt, 4);
        memcpy(&type, pkt + 4, 4);
        if (magic != MAGIC) {
            continue;
        }
        if (type == T_LOBBY_INVITE && sLobbyRole != 1 && !sCodeMode && same_addr(&from, &sPeer)) {
            /* the address is a lobby's owner: this game becomes its member (net_lobby.c), with this socket */
            Lobby_JoinAddress(&from);
            sLobby = 5;
            return sLobby;
        }
        if (sLobbyRole == 3) { /* watching: only the host's answers */
            int k, ours = !sCodeMode && same_addr(&from, &sPeer);
            for (k = 0; sCodeMode && k < sCodeAddrs; k++) {
                ours |= same_addr(&from, &sCodeAddr[k]);
            }
            if (!ours) {
                continue;
            }
            if (type == T_SPEC_SETUP || type == T_SPEC_READY) {
                sLobby = 2;
                if (sCodeMode) { /* the address that answered is the one the session watches */
                    inet_ntop(AF_INET, &from.sin_addr, sLobbyAddr, sizeof(sLobbyAddr));
                    sLobbyPort = ntohs(from.sin_port);
                    sCodeVia = sCodeRelay >= 0 && same_addr(&from, &sCodeAddr[sCodeRelay]);
                }
            } else if (type == T_SPEC_WAIT) {
                sLobbySpecWait = 1;
            } else if (type == T_SPEC_NO && n >= 12) {
                uint32_t why;
                memcpy(&why, pkt + 8, 4);
                snprintf(sCodeError, sizeof(sCodeError), "%s", spec_no_text((int)why));
                sLobby = -3;
                return sLobby;
            }
            continue;
        }
        if (sLobbyRole == 1 && type == T_SPEC_HELLO) { /* someone wants to watch, before the match has begun */
            lobby_spec_hello(pkt, n, &from);
            continue;
        }
        if (type == T_FPRINT && fprint_differs(pkt, n)) {
            /* not the same game data: no match (the host answers with its own, so that the other side knows too) */
            if (sLobbyRole == 1) {
                fprint_send(&from);
            }
            snprintf(sCodeError, sizeof(sCodeError), "%s", kDataDiffer);
            sLobby = -3;
            return sLobby;
        } else if (sLobbyRole == 1 && type == T_HELLO && !(n >= 12 && memcmp(pkt + 8, &kVersion, 4) == 0)) {
            sLobbyOther = 1; /* someone with another release is trying: the window says so, and goes on waiting */
        } else if (sLobbyRole == 1 && type == T_HELLO) {
            uint32_t ack[3] = {MAGIC, T_HELLO_ACK, NET_VERSION};
            int k;
            fprint_send(&from);
            for (k = 0; k < 3; k++) {
                net_send(ack, sizeof(ack), &from);
            }
            if (sCodeMode) { /* where the session goes on knocking, so that the greeting of the session gets in */
                sCodePunch = from;
                sCodePunchSet = 1;
                sCodeVia = Relay_IsPeer(&from);
            }
            sLobby = 2;
        } else if (sLobbyRole == 2 && type == T_HELLO_ACK) {
            sLobby = n >= 12 && memcmp(pkt + 8, &kVersion, 4) == 0 ? 2 : -2; /* -2: the host is another release */
            if (sCodeMode && sLobby == 2) { /* the address that answered is the one the session joins */
                inet_ntop(AF_INET, &from.sin_addr, sLobbyAddr, sizeof(sLobbyAddr));
                sLobbyPort = ntohs(from.sin_port);
                sCodeVia = sCodeRelay >= 0 && from.sin_addr.s_addr == sCodeAddr[sCodeRelay].sin_addr.s_addr && from.sin_port == sCodeAddr[sCodeRelay].sin_port;
            }
        }
    }
    return sLobby;
}

void Port_LobbyLaunch(void);

/* BT3_LOBBY=host or BT3_LOBBY=join:CODE: the room-code lobby driven without its window, once a blank (tests; the
   code and each change of state are written to the log). BT3_RELAY_ONLY=1: the one who joins tries nothing but the
   host's relay address. */
static void lobby_background(void);
void Port_LobbyAuto(void) {
    static int state = -99, begun, coded;
    const char *what = getenv("BT3_LOBBY");
    int now;

    lobby_background();
    if (!Port_NetSession()) {
        Lobby_Pump(); /* (the eight-place lobby, outside its matches: net_lobby.c) */
    }
    if (sSpecRejoin && !Port_NetSession() && Lobby_Active()) {
        sSpecRejoin = 0; /* (a lobby's spectator is sent to the match again by the owner) */
    }
    if (sSpecRejoin && !Port_NetSession()) { /* a spectator whose game came apart from the host's: from the start again */
        char addr[160], *colon;
        sSpecRejoin = 0;
        snprintf(addr, sizeof(addr), "%s", sSpecTarget);
        colon = strrchr(addr, ':');
        if (colon != NULL) {
            *colon = '\0';
            Port_SessionRequest(3, addr, atoi(colon + 1));
        }
        return;
    }
    if (what == NULL || begun == 2 || Port_NetSession() || strncmp(what, "lobby", 5) == 0 || Relay4_Wanted()) {
        return; /* (BT3_LOBBY=lobby...: net_lobby.c; part 289: with BT3_NET_PEERS=4 the meeting point's lobby, gs/net_relay4.c) */
    }
    if (!begun) {
        static unsigned blanks;
        if (getenv("BT3_LOBBY_AT") != NULL && ++blanks < (unsigned)atoi(getenv("BT3_LOBBY_AT"))) {
            return; /* (BT3_LOBBY_AT=<n>: the lobby begins at the program's n-th blank, as a player would from the menus) */
        }
        begun = 1;
        if (getenv("BT3_NET_NAME") != NULL) {
            Port_NetNameSet(getenv("BT3_NET_NAME")); /* (the name for the matchmaking service too) */
        }
        if (strncmp(what, "quick:", 6) == 0) { /* BT3_LOBBY=quick:<queue>: a quick match (S, T, D10, D15, D20) */
            int q, type, dp;
            for (q = 0; q < MATCH_QUEUES && strcmp(what + 6, kMatchQueues[q]) != 0; q++) {
            }
            type = q == 0 ? 0 : q == 1 ? 1 : 2;
            dp = q >= 2 ? q - 2 : 0;
            Port_NetSpeedSet(NET_SPEED_STANDARD);
            Port_NetRulesSet(type, dp, 4); /* (a queue's rules: its battle type, no time limit, 120%) */
            if (getenv("BT3_NET_ROLLBACK") == NULL && getenv("BT3_NET_DELAY") == NULL) {
                Port_NetOptions(Port_RollCan() ? 8 : 0, -2); /* (and a quick match's fixed rollback and delay, as the window sets them) */
            }
            Port_LobbyQuickArea(getenv("BT3_QUICK_AREA")); /* (testing: "auto", "any", or a region such as "EU") */
            Port_LobbyStartQuick(q);
        } else if (strncmp(what, "spectate:", 9) == 0) { /* BT3_LOBBY=spectate:<address>:<port> or spectate:CODE: watches that match */
            char addr[128];
            int port;
            if (sscanf(what + 9, "%127[^:]:%d", addr, &port) == 2) {
                Port_LobbySpectate(addr, port);
            } else {
                Port_LobbySpectateCode(what + 9);
            }
        } else if (strncmp(what, "direct:", 7) == 0) { /* BT3_LOBBY=direct:<port> hosts, direct:<address>:<port> joins */
            char addr[128];
            int port;
            if (sscanf(what + 7, "%127[^:]:%d", addr, &port) == 2) {
                Port_LobbyStart(0, addr, port);
            } else {
                Port_LobbyStart(1, NULL, atoi(what + 7));
            }
        } else {
            Port_LobbyStartCode(strncmp(what, "join:", 5) != 0, strncmp(what, "join:", 5) == 0 ? what + 5 : "");
        }
    }
    now = Port_LobbyPoll();
    if (now != state || (!coded && Port_LobbyCode()[0] != '\0')) {
        state = now;
        coded = Port_LobbyCode()[0] != '\0';
        fprintf(stderr, "bt3: lobby: state %d, code '%s'%s%s\n", now, Port_LobbyCode(), now == -3 ? ", " : "", now == -3 ? Port_LobbyError() : "");
    }
    if (now == 5) {
        begun = 2; /* (a lobby's: net_lobby.c goes on) */
    } else if (now == 2) {
        fprintf(stderr, "bt3: lobby: the other player is there (%s)\n", Port_LobbyRelayed() ? "through the relay" : "directly");
        begun = 2;
        Port_LobbyLaunch();
    } else if (now < 0) {
        begun = 2;
    }
}

/* The other player is there: start the session. */
void Port_LobbyLaunch(void) {
    if (sCodeMode && Port_SessionCan()) {
        sHandSock = sSock; /* the session goes on with this socket (see sHandSock) */
    } else {
        closesocket(sSock);
    }
    sSock = -1;
    sLobby = 0;
    if (sCodeMode) {
        if (!(sLobbyRole == 1 && Port_SessionCan() && spec_allowed())) {
            Match_Cancel(); /* (a host that lets spectators in keeps its room while the match is on: Port_NetSessionEnd) */
        }
        sCodeMode = 0;
        if (sLobbyRole == 1) {
            sLobbyPort = sCodeLocalPort; /* the host's session listens where the lobby did */
        }
    }
    if (Port_SessionCan()) {
        Port_SessionRequest(sLobbyRole, sLobbyAddr, sLobbyPort); /* the game's thread makes the change at its next blank */
        return;
    }
    relaunch(sLobbyRole, sLobbyAddr, sLobbyPort);
}

/* For the meter (ui.cpp). 0 when no match is on; else out = ping in ms (-1 not known yet), going back per second,
   blanks per going back x 10, waits per second, ms waited per second, the rollback limit (0: waiting for each
   other), the input delay, whether it is chosen from the ping, why the waits of the last second were (1: the other
   game behind, 2: nothing came), the blank the two games came apart at (0: they agree). */
int Port_NetStats(int *out) {
    if (sMode <= 0 || sMode == 3 || !sConnected) {
        return 0;
    }
    out[0] = sPingMs;
    out[1] = sShown[1];
    out[2] = sShown[2];
    out[3] = sShown[3];
    out[4] = sShown[4];
    out[5] = sRollMax;
    out[6] = sDelay;
    out[7] = sAutoDelay;
    out[8] = sShown[5];        /* why this copy waited in the last second (WHY_*), 0 for no wait worth naming */
    out[9] = (int)sApartAt;    /* the blank at which the two games came apart, 0 for not */
    return 1;
}

/* 1 while a copy of another release is trying to join the lobby this copy hosts. */
int Port_LobbyOther(void) {
    return sLobbyOther;
}

/* ---- Tenkaichi Budokai Online (menu/port_tbo.c), the game's own screens for the room-code lobby ----
   The player's name is kept in online_name.txt beside the program. "Train While Waiting": the screens are left with
   the room still open; from then on Port_LobbyAuto (each blank) polls it, and when the other player comes the
   session begins wherever the game is (it starts from the game's first moment anyway). */
static int sLobbyBg;

/* The player's name: the setting net_name (the settings file's, which Dragon Net Battle's window and Tenkaichi
   Budokai Online's Profile both write), else online_name.txt beside the program (where Profile alone wrote it
   before: a game started with its own settings file, BT3_SETTINGS, kept the shared file's name). */
extern void Port_SettingText(const char *name, const char *def, char *out, int size);
extern void Port_SettingTextSave(const char *name, const char *value);
extern void Port_SettingsWrite(void);
const char *Port_NetNameGet(void) {
    static int loaded;
    if (!loaded) {
        char set[64];
        FILE *f;
        loaded = 1;
        if (strcmp(sMyName, "Player") != 0) {
            return sMyName; /* (a name given before it was first asked for: BT3_NET_NAME, tests) */
        }
        Port_SettingText("net_name", "", set, sizeof(set));
        if (set[0] != 0) {
            Port_NetNameSet(set);
            return sMyName;
        }
        f = fopen("online_name.txt", "rb");
        if (f != NULL) {
            char line[64] = "";
            size_t n = fread(line, 1, sizeof(line) - 1, f);
            fclose(f);
            line[n] = 0;
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] != 0) {
                Port_NetNameSet(line);
            }
        }
    }
    return sMyName;
}

void Port_NetNameSave(const char *name) {
    FILE *f;
    Port_NetNameSet(name);
    Port_SettingTextSave("net_name", sMyName);
    Port_SettingsWrite();
    f = fopen("online_name.txt", "wb");
    if (f != NULL) {
        fputs(sMyName, f);
        fclose(f);
    }
}

void Port_LobbyBackground(int on) {
    sLobbyBg = on;
}

int Port_LobbyInBackground(void) {
    return sLobbyBg;
}

static void lobby_background(void) {
    int now;
    if (!sLobbyBg || Port_NetSession()) {
        return;
    }
    now = Port_LobbyPoll();
    if (now == 5) { /* (the code was a lobby's: its window takes over) */
        sLobbyBg = 0;
    } else if (now == 2) {
        sLobbyBg = 0;
        Port_UiNotice("Tenkaichi Budokai Online: your opponent is here! The match begins.");
        Port_LobbyLaunch();
    } else if (now <= 0) {
        sLobbyBg = 0;
        Port_UiNotice(now == -3 ? Port_LobbyError() : "Tenkaichi Budokai Online: the room was closed.");
    }
}

/* ---- for the eight-place lobby (net_lobby.c, net_lobby.h) ---- */
int NetIo_Sock(void) {
    return sSock;
}

int NetIo_Version(void) {
    return NET_VERSION;
}

int NetIo_Open(int port) {
    struct sockaddr_in local;
    socklen_t len = sizeof(local);
    sLobby = 0;
    sCodeMode = 0;
    if (sHandSock >= 0) {
        closesocket(sHandSock);
        sHandSock = -1;
    }
    if (sSock >= 0) {
        closesocket(sSock);
    }
#ifdef _WIN32
    {
        WSADATA w;
        u_long on = 1;
        WSAStartup(MAKEWORD(2, 2), &w);
        sSock = (int)socket(AF_INET, SOCK_DGRAM, 0);
        ioctlsocket(sSock, FIONBIO, &on);
    }
#else
    sSock = socket(AF_INET, SOCK_DGRAM, 0);
    fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
#endif
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons((uint16_t)port);
    if (sSock < 0 || bind(sSock, (struct sockaddr *)&local, sizeof(local)) != 0 || getsockname(sSock, (struct sockaddr *)&local, &len) != 0) {
        if (sSock >= 0) {
            closesocket(sSock);
        }
        sSock = -1;
        return -1;
    }
    Relay_Close(-1);
    sCodeVia = 0;
    sCodeLocalPort = 0;
    sCodePunchSet = 0;
    return ntohs(local.sin_port);
}

void NetIo_Close(void) {
    Relay_Close(sSock);
    if (sSock >= 0) {
        closesocket(sSock);
        sSock = -1;
    }
}

void NetIo_Send(const void *buf, int n, const struct sockaddr_in *to) {
    net_send(buf, n, to);
}

int NetIo_Recv(uint8_t *pkt, int size, struct sockaddr_in *from) {
    return net_recv(pkt, size, from);
}

int NetIo_Fingerprint(unsigned long long *fp) {
    return fprint_mine(fp);
}

int NetIo_FingerprintKnown(void) {
    return fp_known();
}

int NetIo_FingerprintRequired(void) {
    return fp_required();
}

const char *NetIo_MyName(void) {
    return sMyName;
}

void NetIo_WatchService(void) {
    watch_service();
}

uint32_t NetIo_Rules(int type, int dp, int time, int speed) {
    int percent = speed < 100 ? 100 : speed > 200 ? 200 : speed;
    return (uint32_t)(type < 0 || type > 2 ? 0 : type) | (uint32_t)(dp < 0 || dp > 2 ? 0 : dp) << 4 | (uint32_t)(time < 0 || time > 4 ? 3 : time) << 8 |
           speed_bits(percent);
}

void NetIo_Go(int role, const struct sockaddr_in *target, const struct sockaddr_in *alt, const struct sockaddr_in *knock,
              const struct sockaddr_in *knock2, uint32_t rules, int rollback, int delay) {
    char text[64] = "";
    struct sockaddr_in local;
    socklen_t len = sizeof(local);
    if (sSock < 0) {
        return;
    }
    if (role == 1) {
        Port_NetOptions(rollback, delay); /* (the lobby's choices: the host's are the match's) */
        sRules = rules;
    } else {
        Port_NetOptions(-1, -1); /* (the host's choices come with its answer) */
        sRules = rules;
    }
    memset(&sCodePunch2, 0, sizeof(sCodePunch2));
    memset(&sJoinAlt, 0, sizeof(sJoinAlt));
    sCodePunchSet = knock != NULL && knock->sin_port != 0;
    if (sCodePunchSet) {
        sCodePunch = *knock;
    }
    if (knock2 != NULL && knock2->sin_port != 0) {
        sCodePunch2 = *knock2;
    }
    if (alt != NULL && alt->sin_port != 0 && !(target != NULL && same_addr(alt, target))) {
        sJoinAlt = *alt;
    }
    if (target != NULL && target->sin_port != 0) {
        inet_ntop(AF_INET, &target->sin_addr, text, sizeof(text));
    }
    sCodeLocalPort = getsockname(sSock, (struct sockaddr *)&local, &len) == 0 ? ntohs(local.sin_port) : 0;
    sCodeVia = target != NULL && Relay_IsPeer(target);
    sHandSock = sSock; /* (the session goes on with the lobby's socket, and gives it back when it ends) */
    sSock = -1;
    sGoPending = 1;
    Port_SessionRequest(role, text, role == 1 ? sCodeLocalPort : target != NULL ? ntohs(target->sin_port) : 0);
}

void NetIo_End(int why, const char *note) {
    if (sGone < 3) {
        sGone = why;
        snprintf(sGoneNote, sizeof(sGoneNote), "%s", note != NULL ? note : "");
    }
}

int NetIo_SessionMode(void) {
    return sSession && sMode > 0 ? sMode : 0;
}

int NetIo_SessionStarting(void) {
    return sGoPending;
}

int NetIo_Connected(void) {
    return NetIo_SessionMode() != 0 && (sMode == 3 ? sSpecSetup : sConnected && sMet);
}

int Port_NetLobbyOwnerSide(void) {
    uint32_t v = sRules >> 24 & 15;
    return Port_NetSession() && v >= 1 && v <= 3 ? (int)v - 1 : -1;
}

/* The session of 4 met at the Tag Team's meeting point (part 289, D3): net_relay4.c. */
#ifndef NET_RELAY4_H
#define NET_RELAY4_H

#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#endif

enum { T_MESH_PUNCH = 18 }; /* (the mesh's packet types: 13..17 are net.c's) */

/* 1 when this program meets the other 3 at the meeting point: BT3_NET_PEERS=4 and BT3_LOBBY=create or join:<code>.
   Only the environment is read (safe from any thread, any time). */
int Relay4_Wanted(void);
/* 1 once Relay4_Connect has connected this copy (the session of 4 runs through the meeting point). */
int Relay4_On(void);
/* (part T4) the meeting point's slot of fighter f in this online session (-1 none: gs/net_cosm.c); this player's last Zeni
   ("zeni": 0 none yet; balance -1 when nothing moved). */
int Relay4_CosmSlotOfFighter(int f);
int Relay4_LastZeni(int *n, int *applied, int *delta, int *capLost, int *balance);
/* (part cfg) Read only, any thread: the worst round trip in ms of this copy's links to the slots still in the session
   (each link's last keep-alive echo, one a second); -1 when not connected or nothing measured yet. For the ping shown. */
int Relay4_PingMs(void);
/* (part 294b) The matchmaker's cap of fights for this match, from "start"'s mm.maxFights: N (>= 1) the cap (ranked);
   0 an "mm" object without the field (quick: no cap); -1 no "mm" object or not connected (the Worker said nothing). */
int Relay4_MaxFights(void);
/* (part menus12, L) the session's awards rules from "start" (the compact form), NUL-ended into out: its length, 0 none */
int Relay4_TagsJson(char *out, int size);
/* (part R4) A session of a matchmaker's room: 1 with out[0] = ranked, out[1..7] = the server's rules (newMechanics, revive,
   fusion, fusionSec, fusionBuffs, twoVsOneBuffs, timeSec; -1 = absent); 0 for any other session. */
int Relay4_MmCfg(int out[8]);
/* (part R4) A session of a matchmaker's room that the server closed (its reason noted for the menu): 1; else 0. */
int Relay4_MmClosed(void);
/* (part lobbyfull) A code lobby with its room: the kind of each of the game's 4 slots ('H' a player's copy, 'C' a CPU, 'E'
   no fighter; "HHHH" in every other session), and the room's rules word / CPU level (0 = no room: before this part). */
void Relay4_GameKinds(char out[5]);
int Relay4_LobbyCfg(unsigned *rules, int *lv);
int Relay4_HostGameSlot(void); /* the game's slot of the lobby's host (the meeting point's slot 0) */
/* The connection (mesh_start, the game's thread, blocking): the lobby, the punching, the 3 links. Fills this copy's UDP
   socket (bound, non-blocking: the mesh's own from then on), the 4 slots' addresses (this copy's own: its local one)
   and this copy's slot. `fp` = the gameplay fingerprint (T_FPRINT's). Never returns on a failure: a clear line in the
   log, the meeting point told, exit(2). */
void Relay4_Connect(int *sock, struct sockaddr_in addr[4], int *slot, unsigned long long fp);
/* mesh_receive: a T_MESH_PUNCH datagram (MAGIC and type already seen) from `from`: checked (session, MAC) and answered. */
void Relay4_Packet(const uint8_t *pkt, int n, const struct sockaddr_in *from);
/* mesh_receive, each call: the links' keep-alive (a signed packet a second each way, its echo = the round trip); (part
   turn4) the TURN reservation kept, and a link moved from direct to TURN when its direct way goes quiet. */
void Relay4_Tick(void);
/* (part turn4) mesh_receive, each datagram before anything else, once connected: a packet of the TURN server is
   unwrapped in place (*n its new length) and *from becomes the other copy's; punches are handled here. Returns the
   game's slot of the copy it came from (the caller then names it by its mesh address), -1 = not known here (the caller
   goes on as before), -2 = handled / nothing more to do. */
int Relay4_Inbound(uint8_t *pkt, int *n, struct sockaddr_in *from);
/* (part turn4) mesh_raw: 1 = this packet to the game's slot `to` went through TURN (or was dropped by a test hook); 0 =
   the caller sends it directly as before. */
int Relay4_Outbound(int to, const void *buf, int n);
/* The mesh's waits (its greeting loop): ends the program with the meeting point's reason when the session was closed
   there (another pair's link failed, the host left...). */
void Relay4_Check(void);
/* The session cannot begin: `line` in the log, the meeting point told (slot 0 closes, another copy leaves), exit(2). */
void Relay4_Fail(const char *line);
/* Port_VBlank (bt3_matchstats.c Bt3MatchStats_HostBlank, host side): a fight's start (slot 0 tells the meeting point)
   and its result (every copy), each once the game has stood on it 60 live blanks. */
void Relay4_FightBlank(void);
/* The program ends (mesh_at_exit): the last result out, then slot 0 closes the session, another copy leaves it.
   `blank` = the blank it leaves at. */
void Relay4_AtExit(unsigned blank);

/* (part R3) The meeting point's WebSocket for another client (gs/net_hub.c), any one thread at a time per connection.
   Open: `origin` = ws:// wss:// http:// https:// host[:port] (its own path ignored), `path` = "/v1/..."; NULL = failed
   (`why`). Recv: > 0 a whole text message (its length + 1, NUL-ended, cut to `size`), 0 nothing within `ms`, -1 the
   connection is gone. Send: 1 sent. CloseCode: the other side's close code once it is gone (0 none / not known).
   Close: closes and forgets it. GameVersion: what the session's hello says (BT3_RELAY_VERSION or the release). */
void *Relay4_WsOpen(const char *origin, const char *path, char *why, size_t whySize);
int Relay4_WsRecv(void *w, char *out, size_t size, int ms);
int Relay4_WsSend(void *w, const char *text);
int Relay4_WsCloseCode(void *w);
void Relay4_WsClose(void *w);
void Relay4_GameVersion(char *out, size_t size);
const char *Relay4_DefaultUrl(void); /* the owner's meeting point (BT3_RELAY_URL unset) */
/* (part espect12, contract "pc") this copy's random id (32 hex, <BT3_SAVES or saves>/tagteam_pc.txt), for the hellos */
int Port_PcId(char out[33]);
/* (part antitrampas14, A7) the hellos' ,"pch":"<sha256 of the machine's id>" ("" when the machine has none) */
void Port_PcHashField(char *out, size_t size);
/* (part espect12) for gs/net.c each blank of a session: 2 removed by the leader, 1 the leader ended the fight, 0 */
int Relay4_SessionOrder(void);
int Relay4_LeaderGameSlot(void);
/* (part espect12) the spectators' feed: on (the session's number) / one message (never waited for) */
int Relay4_FeedOn(void);
int Relay4_FeedSend(unsigned b, int n, const unsigned char *data, int len, const unsigned char *c, int clen); /* 1 queued, 0 busy (again later), -1 off */
void Relay4_FeedStop(const char *why);
/* (part espect12b) the spectator's side of the feed (net_relay4.c "THE SPECTATOR'S SIDE OF THE FEED"): what the emitter's
   first message says of the session (the values the other copies take from the greetings), the inputs by blank, the
   emitter's check values, watch / unwatch. */
typedef struct {
    unsigned delay, rules, sesscfg, opts[4];
    char kinds[5];
    int lv, host, leader, me, inv[4], rollMax;
    unsigned release;
    unsigned long long fp;
} Relay4SpecCfg;
int Relay4_SpecGen(void);
int Relay4_SpecCfg(Relay4SpecCfg *c);
unsigned Relay4_SpecHave(int *ended, int *lost, unsigned *quietMs);
int Relay4_SpecBlank(unsigned b, unsigned char out[4][18]);
int Relay4_SpecNote(unsigned tick, unsigned long long *v);
void Relay4_SpecSession(int on);

#include "net_relay4_menu.h"

#endif

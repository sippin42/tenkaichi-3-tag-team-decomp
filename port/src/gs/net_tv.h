/* (part tv15) THE TV OF REPLAYS, the program's side (gs/net_tv.c; TV_ESPECIFICACION.md, bto-back TAGTEAM_API.md section 14,
 * tools/relay/PROTOCOL.md section 23).
 *
 * Recording: every player's copy of a session of 4 of the online menu keeps the 4 pads of every SURE blank of the session from
 * its blank 0 (gs/net.c tv_record: the spectators' feed format, records of up to 240 blanks), in host memory only (nothing of
 * the game's state; the fight never waits for it). Each fight's close (the blank the game's summary closed it, the same on
 * the 4 copies) gives the TV's inputs hash: sha256 of the 4 pads of blanks 0..close-1, sent with the result OUTSIDE its `r`
 * (gs/net_relay4.c fight_result: it can never change a result). When the backend picks the fight, ONE copy builds the file
 * (".bt3tv": zlib of a header + the records) and PUTs it to the signed address it got ("tvUpload", or GET /me/tv/uploads
 * once back in the menu), then tells the backend (POST /me/tv/:id/uploaded), which checks the hash.
 *
 * Watching: the online menu's TV page lists the TV (GET /me/tv, kept 5 min), and a row is played: GET /me/tv/:id/play,
 * the file downloaded (its sha256 checked), unpacked and checked (its inputs hash), the 4 players' cosmetics asked
 * (gs/net_cosm.c, the meeting point's own manifests' format), then the spectator's session of 4 (gs/net.c role 5) runs from
 * the file instead of the meeting point's feed (gs/net_relay4.c Relay4_SpecFromFile): without picture up to the chosen
 * fight's opening (part tv15b: the header's openFrame, the blank its battle began right after the stage's loading screen;
 * a file without it: a second before the fight's start), then at its own pace to the fight's close, and back to the TV page.
 * Never logged: tokens, signed addresses, keys. */
#ifndef NET_TV_H
#define NET_TV_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* ---- recording (gs/net.c, the game's thread) ---- */
void NetTv_RecBegin(void);   /* a player's session of 4 of the online menu begins (blank 0) */
int NetTv_RecGen(void);      /* that session's number (a new one = from blank 0 again) */
void NetTv_RecEnd(void);     /* the session is over (back to the menu): its fights wait for GET /me/tv/uploads a while */
void NetTv_RecFp(unsigned long long fp);
/* one record: blanks first..first+count-1 (data in the feed's format, c = mesh_feed_c's); records come in order */
void NetTv_RecAppend(uint32_t first, int count, const uint8_t *data, int len, const uint8_t *c, int clen);
/* the game's summary serial of a fight began / closed at that blank (called at every blank, also the ones run again) */
void NetTv_NoteLive(int serial, unsigned blank);
void NetTv_NoteClose(int serial, unsigned blank);
/* (tv15b) the blank the opening of the fight with that serial began (the battle sequence entered its intro: right after the
   stage's loading screen); noted when the fight begins (its start), from the newest opening before it */
void NetTv_NoteOpen(int serial, unsigned blank);
uint32_t NetTv_RecFlushAt(void); /* the newest fight close noted: the recorder closes its record at that blank */

/* ---- gs/net_relay4.c ---- */
/* fight n (the game's number) with that summary serial closed: its inputs hash (1 = known: hex + frames) */
int NetTv_FightHash(int n, int serial, uint32_t seed, const int looks[4][4], int looksSet, char hex[65], unsigned *frames);
void NetTv_FightMid(int n, const char *mid); /* fightDone.mid (WebSocket thread) */
void NetTv_UploadAsk(int n, const char *id, const char *url, long maxBytes); /* "tvUpload" (WebSocket thread) */

/* ---- the online menu (game's thread) ---- */
void NetTv_MenuTick(void); /* once a frame: the uploads after a session (GET /me/tv/uploads), the play's steps */

enum { NETTV_ROWS = 6 };
enum { NETTV_NONE = 0, NETTV_LOADING, NETTV_READY, NETTV_ERROR };
typedef struct {
    char id[28];
    int fight, durationSec, score, stars, map, winnerTeam;
    unsigned frames, startFrame, bytes;
    int playedAt;              /* unix seconds (an int: the game's code reads this struct) */
    int slot[4], team[4], chara[4];
    char nick[4][20], rank[4];  /* rank 'Z'..'D' or 0 */
} NetTvRow;
typedef struct {
    int state, waking, enabled;
    int n, hidden;
    int serverNow;              /* unix seconds of the answer (for "2 days ago") */
    NetTvRow rows[NETTV_ROWS];
} NetTvList;
void NetTv_ListAsk(int force);          /* GET /me/tv unless kept (5 min) */
void NetTv_List(NetTvList *out);
void NetTv_ListForget(void);

/* playing a row: GET .../play, the file, the cosmetics; then gs/net.c Port_NetTvSessionAsk */
enum { NETTV_PLAY_NONE = 0, NETTV_PLAY_ASKING, NETTV_PLAY_DOWNLOADING, NETTV_PLAY_CHECKING, NETTV_PLAY_SKINS, NETTV_PLAY_READY, NETTV_PLAY_FAILED };
typedef struct {
    int state, percent, waking;
    char why[64];            /* FAILED: a code ("other_version", "bad_file", "network", "not_found"...) */
} NetTvPlay;
int NetTv_PlayStart(const char *id);  /* 0 = refused (one under way) */
void NetTv_PlayGet(NetTvPlay *out);
void NetTv_PlayCancel(void);
/* the decoded replay of the last READY play (net.c / net_relay4.c, the TV's session) */
int NetTv_PlayData(const uint8_t **pads, unsigned *blanks, unsigned *frames, unsigned *startFrame, int *fight);
unsigned NetTv_PlayOpen(void); /* (tv15b) the blank the chosen fight's opening began (the file's openFrame), 0 = not known */
void NetTv_PlayNicks(char nick[4][20]); /* by the meeting point's slot */
int NetTv_PlayDone(void);   /* 1 once after a TV session ended (the menu opens the TV page again) */
void NetTv_PlaySetDone(int why);
int NetTv_PlayLastEnd(void);

/* ---- tests ---- */
/* the decoder: records -> pads [blank][4][18]; 0 bad. notes (blank, value) out of the records' "c" (may be NULL) */
int NetTv_Decode(const uint8_t *rec, size_t len, uint8_t **pads, unsigned *blanks, uint32_t **noteTick, uint64_t **noteVal,
                 unsigned *notes, uint8_t *conf, int *confLen);
void NetTv_HashPads(const uint8_t *pads, unsigned frames, char hex[65]);

#ifdef __cplusplus
}
#endif
#endif

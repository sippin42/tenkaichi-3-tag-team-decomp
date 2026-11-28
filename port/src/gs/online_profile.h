/* (part R2) The signed-in player's own numbers for the online menu (src/menu/online_menu.c): online_profile.c.
 *
 * Two of the backend's routes, with the player's access token (gs/net_http.c, gs/net_login.c; bto-back TAGTEAM_API.md
 * sections 4 and 6): GET /tagteam/auth/me (nick, points, rank, favourite character and map) and GET
 * /tagteam/me/wallet (the online Zeni). Asked for when the menu opens with a session and when a sign-in ends; the
 * answers are taken on the game's thread (Port_OnlineProfile_Step, once a frame while the menu is up). Nothing here is
 * the game's state: it is only drawn. Only plain numbers and letters cross to the game's code (its pointers are 4
 * bytes). Never logged: tokens, bodies. */
#ifndef ONLINE_PROFILE_H
#define ONLINE_PROFILE_H

enum { PORT_OPROF_NONE, PORT_OPROF_LOADING, PORT_OPROF_READY, PORT_OPROF_ERROR };

typedef struct {
    int state;           /* PORT_OPROF_*: of /me (the wallet comes on its own: hasZeni) */
    int waking;          /* > 0: the service did not answer yet (it may be asleep) */
    char nick[20];       /* the account's nick ("" if it has none yet) */
    int points;          /* the ranked points */
    char rank;           /* 'Z' 'S' 'A' 'B' 'C' 'D', or 0 = not ranked yet (under 5 ranked fights this season) */
    int favChara;        /* the favourite character 0..160, -1 none */
    int favMap;          /* the favourite map 0..34, -1 none */
    int hasZeni, zeni;   /* the wallet came: its balance */
} PortOnlineProfile;

/* Asks for both routes again (the earlier answers stay shown until the new ones come). */
void Port_OnlineProfile_Ask(void);
/* Takes the answers that came (the game's thread, once a frame). */
void Port_OnlineProfile_Step(void);
/* What is known now (copy). */
void Port_OnlineProfile_Get(PortOnlineProfile *out);
/* Forgets everything (signed out) and drops the calls under way. */
void Port_OnlineProfile_Forget(void);
/* (part R6b) The group partner's favourite character, for his model on the first page: the backend's PUBLIC profile by
   nick (GET /tagteam/public/players/<nick>, no token; only favoriteCharacter.id is read and kept). Call it once a frame
   with the partner's nick ("" = no partner): it returns his favourite 0..160, or -1 (none, not known yet, or the
   service did not answer). Asked once per nick and kept (10 min; a nick seen again within that time is not asked
   again); one call at a time, at most 6 calls in 10 minutes, a nick that got no answer tried again at most twice (20 s
   apart). The calls themselves wait for a sleeping service and back off as every call of gs/net_http.c does. */
int Port_OnlineProfile_MateFav(const char *nick);
/* (testing) 1 when BT3_BACKEND_URL is a local test backend (http://127.0.0.1:<port>) and (part R6) BT3_RELAY_URL a
   local meeting point (ws://127.0.0.1:<port>), so a test of the menu never reaches the real service or Worker;
   Port_OnlineProfile_TestScript copies BT3_OM_SCRIPT (the menu's test driver) into out. */
int Port_OnlineProfile_TestLocal(void);
int Port_OnlineProfile_TestScript(char *out, int max);
void Port_OnlineProfile_TestEnd(int code);
/* (testing) "bt3: online menu: <what> <n>" on stderr, flushed (the test reads it at once; the game code has no fprintf) */
void Port_OnlineProfile_TestSay(const char *what, int n);

#endif

/* (part 297) The online menu's lobby (gs/net_relay4.c): what the menu (src/menu/port_online.c, the game's code) sees and asks.
   No system headers here: the game's code includes it. */
#ifndef NET_RELAY4_MENU_H
#define NET_RELAY4_MENU_H

/* ---- (part 297) the online menu's lobby (src/menu/port_online.c): no environment, the session in the same run ---- */
enum { /* why the menu's last lobby / session ended (Relay4MenuView.end) */
    R4END_NONE,
    R4END_CONNECT, /* the meeting point could not be reached (no internet, the service is down) */
    R4END_LOST,    /* the line to the meeting point was lost */
    R4END_REFUSED, /* the meeting point said no: endWord = its code (no_lobby, full, started, version_mismatch, disc_mismatch...) */
    R4END_CLOSED,  /* the meeting point closed it: endWord = its reason (host_left, host_closed, lobby_expired, link_failed...) */
    R4END_LINKS,   /* no way (direct or TURN) to the players of endSlots */
    R4END_LEFT,    /* a player left before the session began (endSlots) */
    R4END_TOKEN,   /* no Tag Team session (sign in again) */
    R4END_BACK,    /* this player went back to the menu (the normal end) */
    R4END_GONE,    /* the players of endSlots stopped answering */
    R4END_NOTSAME, /* the 4 games are not the same (version or game data) */
    R4END_OTHER    /* anything else (endWord, the log says more) */
};
typedef struct { /* (no pointers: the game's code reads it) */
    int phase;        /* 0 none, 1 connecting, 2 in the lobby, 3 the session begins, -1 ended (end says why) */
    int waking;       /* the meeting point is waiting for BTLeague's server to wake (attempts) */
    int slot;         /* this copy's slot of the meeting point (0 = the lobby's creator, the host), -1 not yet */
    char code[8];     /* the lobby's code */
    unsigned mask, ready, conn; /* the slots present / ready (their addresses known) / connected */
    char nick[8][48];  /* (part randsel: 8 places in a code lobby: 0..3 play, 4..7 watch) */
    unsigned watch;    /* (part randsel) the places that watch (4..7, and 0 when the host watches) */
    unsigned playing;  /* (part randsel) the places in the session going on (the others wait in the room) */
    int candsOk;      /* this copy's addresses are known (the host can start) */
    int started;      /* the host asked to start */
    int end;          /* R4END_* */
    char endWord[48];
    unsigned endSlots;
    /* (part lobbyfull) the host's room as the others see it (its "room" message): rules word, places ('-' a player's, 'C',
       'E') and teams per slot of the meeting point, CPU level; roomOn 0 = none told yet */
    int roomOn, roomGen, roomLv;
    int roomWatchAt;   /* (part randsel) the spectator's place (4..7) the watching leader is shown in, -1 none */
    unsigned roomRules;
    char roomFree[8], roomTeams[8];
    int lead;          /* (part espect12) the leader's place 0..7 (4..7: he watches from there) */
    char rank[8];      /* (part espect12) each place's ranked rank letter (Z S A B C D), 0 none (guest, CPU, not ranked yet) */
} Relay4MenuView;
/* (part espect12) The leader removes (ban 0) / bans (ban 1) the person at place `slot` (also while the players fight). */
int Relay4_MenuKick(int slot, int ban);
/* (part espect12) The watching leader's "Everybody back to the room": the players' fight ends. */
int Relay4_MenuToLobby(void);
/* (part espect12b) The room's spectator: "watch" (1, the fight going on, its history first) / "unwatch" (0). 1 = sent. */
int Relay4_SpecWatch(int on);
/* (part espect12b) 1 while this copy follows a fight's feed (*gen its number); *none: nothing to watch (said once);
   *waitMs: the meeting point asks to try again after that long (said once). */
int Relay4_SpecRoom(int *gen, int *none, int *waitMs);
/* (part espect12) 1 removed / 2 banned by the lobby's leader (taken once), else 0. */
int Relay4_MenuKickedTake(void);
/* (part espect12) The fight ended by the leader from the room: 1 he removed a fighter, 2 everybody back (taken once). */
int Relay4_MenuLeaderEndedTake(void);
/* Opens a lobby: create (1) or join `code` (0). 1 opened (Relay4_MenuView follows it), 0 busy (the last one is still
   closing: ask again in a moment), -1 refused (the view says why). The token is the player's own sign-in (or a test
   copy's BT3_TT_TOKEN); the meeting point BT3_RELAY_URL or the default. */
int Relay4_MenuOpen(int create, const char *code);
/* (part menus12) The next lobbies as a guest (1: hello with token "guest", the Worker's guest-<number>; no account, nothing
   of it goes to the backend) or with the player's sign-in (0, the default). Set by the menu when the Lobby page opens. */
void Relay4_MenuGuest(int on);
/* (part R4) Enters the matchmaker's room of the Hub's last "matched" (its url and one-use pass go from gs/net_hub.c to
   here, never through the game's memory): as a lobby joined, every copy ready at once, the server's teams and rules.
   Then the same as a lobby: Relay4_MenuView follows it, phase 3 = ask the session (Port_NetMenuSessionAsk), Leave.
   1 opened, 0 busy (ask again in a moment), -1 refused (no room from the Hub, or it was entered already; the view says why). */
int Relay4_MenuOpenMatch(void);
void Relay4_MenuView(Relay4MenuView *v);
/* The host starts: `teams` = 4 letters "A" / "B", the team of each slot of the meeting point (two and two). 1 = asked. */
int Relay4_MenuStart(const char *teams);
/* Leaves the lobby (the host closes it). */
void Relay4_MenuLeave(void);
/* gs/net.c, the menu's session ending: the last result told, the session left / closed, everything closed. */
void Relay4_MenuSessionEnd(unsigned blank);
/* gs/net.c: why the menu's session ended (`gameSlots` in the game's slots). */
void Relay4_MenuNote(int kind, const char *word, unsigned gameSlots);
/* (part Lobby) As Relay4_MenuOpen, but a player who joins holds his "ready" until Relay4_MenuReady (1 = taken). */
int Relay4_MenuOpenHeld(int create, const char *code);
int Relay4_MenuReady(void);
/* (part lobbyfull) The host starts with its room: free = 4 letters H (a player) / C (a CPU) / E (empty) per slot of the
   meeting point, the rules word (gs/net.c's session configuration, low 24 bits), the CPUs' level 0..4. */
int Relay4_MenuStartLobby(const char *teams, const char *free, unsigned rules, int lv);
/* (part lobbyfull) The host shows the others its room (free: '-' for a player's place, C, E). */
void Relay4_MenuRoom(unsigned rules, const char *free, const char *teams, int lv, int watchAt);
/* (part randsel) The host moves a person between places (1..3 play, 4..7 watch). 1 = sent. */
int Relay4_MenuSeat(int from, int to);
int Relay4_MenuTestLocal(void); /* (testing) the meeting point local and STUN off */
int Relay4_MenuTestCode(char *out, int max); /* (part 297, testing) a code to join from BT3_P297_AUTO_CODE / _CODEFILE */


#endif

/* (part R3) The client of the matchmaker's Hub (the Worker's /v1/hub, tools/relay/PROTOCOL.md section 10): net_hub.c.
 *
 * One WebSocket to the Hub, on a thread of its own (the meeting point's WebSocket of gs/net_relay4.c, its own
 * connection): hello with the player's token and caps ["mm","qc"] (presence: the connection stays open while the online
 * menu is up; "qc", part buscando102: the Hub may tell how many are searching, queueCounts / searchFill), "ping" after 60 s without any message (as PROTOCOL.md 1 / 10 ask), welcome, search / cancel, queued, suggest,
 * found, accept / decline, foundStatus, requeued, dropped, matched (the room's url + its one-use pass) and the Hub's
 * errors. A lost connection is tried again with an exponential wait (1, 2, 4 ... 30 s, a little random added) and a cap
 * (PORT_HUB_TRIES attempts in a row without a connection that was welcomed and lasted 60 s, PORT_HUB_CONNECTS
 * connections in all per Port_Hub_Connect), never
 * after a refusal that would only repeat (bad token, banned, old version, maintenance, replaced by another copy...).
 * What is sent is capped too: PORT_HUB_OUT_N messages in 10 s (the Hub's own limit is 20), each up to PORT_HUB_OUT_MAX
 * bytes; what comes is read with at most 768 JSON tokens a message (as net_relay4.c's JTOKS), anything bigger than
 * PORT_HUB_IN_MAX bytes, not JSON, without "t" or of a type this client does not know is never acted on.
 *
 * The game's code calls it (the online menu, part R4): no system headers here, no pointers in the structures; every call
 * returns at once (the game's thread); what the Hub said comes as a state (Port_Hub_View) and as events, in order
 * (Port_Hub_NextEvent). Groups and invitations by nick (part R6): see the end of this file. Messages this client does not interpret come as
 * PORT_HUB_EV_OTHER with their text, or to a host hook (Port_Hub_SetOtherHook, net_hub.c's thread), and
 * Port_Hub_SendJson sends one more message of any type (checked, capped). Never logged: the token, the pass.
 * Nothing here is the game's state (host memory only). */
#ifndef NET_HUB_H
#define NET_HUB_H

enum { /* Port_Hub_View.state */
    PORT_HUB_OFF,        /* not connected (never asked, or Port_Hub_Disconnect) */
    PORT_HUB_CONNECTING, /* connecting / hello sent, the welcome not here yet (`waking`: the backend is waking up) */
    PORT_HUB_IDLE,       /* welcomed: connected, not searching (presence) */
    PORT_HUB_ASKED,      /* a search was sent: its "queued" (or an error) not here yet */
    PORT_HUB_SEARCHING,  /* in the queue (mode, waitS, window) */
    PORT_HUB_FOUND,      /* "Match found": accept / decline within acceptLeftMs */
    PORT_HUB_MATCHED,    /* the 4 accepted: url + pass of the room (Relay4 joins it: part R4) */
    PORT_HUB_RETRY,      /* the connection was lost / failed: the next attempt in retryInMs */
    PORT_HUB_FAILED      /* given up: failWord says why (no more attempts until Port_Hub_Connect again) */
};
enum { PORT_HUB_MODE_NONE, PORT_HUB_MODE_RANKED, PORT_HUB_MODE_QUICK };
enum { PORT_HUB_RANK_SIMILAR, PORT_HUB_RANK_HIGHER, PORT_HUB_RANK_ANY };           /* search prefs.rank */
enum { PORT_HUB_CONN_BEST, PORT_HUB_CONN_GOOD, PORT_HUB_CONN_ANY };               /* prefs.conn */
enum { PORT_HUB_NM_ANY, PORT_HUB_NM_ON, PORT_HUB_NM_OFF };                        /* prefs.nm (quick only) */
enum { PORT_HUB_TRIES = 6, PORT_HUB_CONNECTS = 20, PORT_HUB_OUT_N = 12, PORT_HUB_OUT_MAX = 4096, PORT_HUB_IN_MAX = 16384 };

enum { /* PortHubEvent.kind */
    PORT_HUB_EV_NONE,
    PORT_HUB_EV_WAIT,        /* the Hub waits for BTLeague's server: attempt, retryInMs */
    PORT_HUB_EV_WELCOME,     /* hello accepted (the view has the account's numbers) */
    PORT_HUB_EV_QUEUED,      /* in the queue / a ranked window step: mode, nm, waitS, window, group */
    PORT_HUB_EV_SUGGEST,     /* ranked, 5 min: quick is suggested (the search goes on): waitS */
    PORT_HUB_EV_FOUND,       /* Match found: mode, nm, acceptInS, accepted, of (the teams in the view) */
    PORT_HUB_EV_FOUNDSTATUS, /* someone accepted: accepted, of */
    PORT_HUB_EV_REQUEUED,    /* back in the queue with its time: word = reason, waitS */
    PORT_HUB_EV_DROPPED,     /* the search ended: word = reason (local = 1: the search was not there after a reconnection) */
    PORT_HUB_EV_MATCHED,     /* the 4 accepted: mode, nm, slot, team, maxFights (url + pass + rules in the view) */
    PORT_HUB_EV_ERROR,       /* word = the Hub's code (fatal, retryInMs, untilS, detail); local = 1: refused HERE, nothing sent */
    PORT_HUB_EV_LOST,        /* the connection was lost or could not be made: word = why, attempt, retryInMs */
    PORT_HUB_EV_FAILED,      /* no more attempts: word = why */
    PORT_HUB_EV_OTHER        /* a message this client does not interpret: word = its "t", text = it (n = its length) */
};

typedef struct { /* (no pointers: the game's code reads it) */
    int kind;
    int mode, nm;            /* PORT_HUB_MODE_*, PORT_HUB_NM_* (NONE / ANY when the message has none) */
    int waitS, window, group;
    int acceptInS, accepted, of;
    int slot, team, maxFights;
    int attempt, retryInMs, untilS, fatal, local;
    char word[32];           /* reason / error code / why / the other message's type */
    char detail[48];         /* error: detail, or who ("self" / "partner"), or the type an unknown_type was about */
    int n;                   /* OTHER: the message's length (text = "" when it did not fit) */
    char text[1536];
} PortHubEvent;

typedef struct { /* (no pointers: the game's code reads it) */
    int state;               /* PORT_HUB_* */
    int attempt;             /* connection attempts in a row (0 while welcomed) */
    int retryInMs;           /* RETRY: the next attempt in */
    int waking;              /* CONNECTING: the Hub waits for BTLeague's server (its attempt), 0 not */
    char failWord[32];       /* FAILED: bad_session, banned, version_too_old, maintenance, tagteam_off, replaced,
                                gave_up, no_token, bad_token, url, fingerprint ... */
    int pingMs;              /* the line's round trip (ping -> pong), -1 not measured */
    /* welcome */
    char nick[48];
    int points;              /* -1: none (no profile: guest, backend away) */
    char rank[4];            /* the backend's rank letter ("" none) */
    char letter[4];          /* the letter by points (what the Hub shows the others) */
    int rankedPlayed, dev, cooldownS; /* cooldownS: ranked locked for that many more seconds (0 none) */
    int rankedOn, quickOn;
    char rankedWhy[24];      /* ranked_off, backend_unavailable, guest ("" when on) */
    int acceptS, suggestQuickS, maxFightsRanked, connBestMs, connGoodMs;
    /* the search (ASKED / SEARCHING / FOUND / MATCHED) */
    int mode, nm, group;
    int waitS;               /* seconds in the queue now (the Hub's since, kept across a "Match found" not accepted) */
    int window;              /* ranked: the points allowed between the teams now, -1 no limit */
    int suggested;
    /* FOUND */
    int acceptLeftMs, accepted, of, iAccepted;
    char teamNick[2][2][48];
    char teamLetter[2][2][4];
    /* MATCHED */
    char url[80];            /* "/v1/match/<32 hex>" */
    char pass[40];           /* 32 hex, one use (never logged) */
    int slot, team, maxFights; /* maxFights: N (ranked), 0 = the Hub left it out (quick: no cap) */
    char rules[512];         /* the room's rules as the Hub sent them (a JSON object; "" if it did not fit) */
    /* (part rachajuego13) the welcome's ranked win streak (me.winStreak, me.winStreakMult in hundredths: 0 = not said, 100 = no
       fire) and the table of Ranked > Rules (cfg.winStreak: wsOn -1 not said, 0 off, 1 on; wsN steps "from" -> multiplier) */
    int streak, streakMult;
    int wsOn, wsN, wsFrom[20], wsMult[20];
    /* (part buscando102) how many are searching (the Hub's queueCounts / searchFill, PROTOCOL.md 10 "Cuántos buscan"; hello
       caps "qc"): qc = this connection's welcome said they will come (0: an older Hub: nothing of this is shown); qRanked /
       qQuick = the players searching in this copy's queues, for the pages where a search is set up (part int102: Quick
       Match's, Ranked Search's; not the first page) (-1 = not said yet); fill = the search
       page's boxes taken (1..3: this player's own and who could play with him; 0 = not said yet). Presentation only. */
    int qc, qRanked, qQuick, fill;
} PortHubView;

/* Connects to the Hub (and stays connected, trying again as above, until Port_Hub_Disconnect). `origin` = the meeting
   point (ws://, wss://, http://, https:// host[:port]; NULL = BT3_RELAY_URL, else the owner's Worker). `token` = an
   access token to use as it is (a test copy's; copied, wiped when done); NULL = the player's sign-in (gs/net_login.c),
   renewed at each attempt. 1 = started, 0 = busy (already connected, or the last connection is still closing: ask
   again in a moment), -1 refused (the address; a FAILED event says why). */
int Port_Hub_Connect(const char *origin, const char *token);
/* Closes the connection (an open search is NOT cancelled first: the Hub keeps it 20 s, then drops it). */
void Port_Hub_Disconnect(void);
/* search (IDLE or MATCHED). 1 = sent; 0 = refused here (a PORT_HUB_EV_ERROR local event says why: not_connected,
   searching, ranked_off (the welcome said so), quick_off, out_rate). */
int Port_Hub_Search(int mode, int rank, int conn, int nm);
/* cancel (ASKED / SEARCHING / FOUND: in a Match found it counts as not accepting). 1 = sent. */
int Port_Hub_Cancel(void);
/* accept / decline the open Match found (its key is kept here). 1 = sent. */
int Port_Hub_Accept(void);
int Port_Hub_Decline(void);
/* What is known now (copy). */
void Port_Hub_View(PortHubView *v);
/* The next event that came (in order): 1 = `e` filled, 0 = none. At most 64 wait; when more come the oldest go. */
int Port_Hub_NextEvent(PortHubEvent *e);
/* (for later parts: party, invite...) sends one JSON object with a string "t" as it is: at most PORT_HUB_OUT_MAX bytes,
   checked as JSON (768 tokens at most), only once welcomed, within the send cap; "hello" is refused (this client
   says it). 1 = queued for sending, 0 = refused (a local error event says why). */
int Port_Hub_SendJson(const char *json);
/* (host code only: a later part's own module) a hook for the messages this client does not interpret, called on
   net_hub.c's thread (never the game's) with the message (NUL-ended, at most PORT_HUB_IN_MAX bytes, already checked as
   JSON with a string "t") and that "t": 1 = taken (no OTHER event), 0 = queued as PORT_HUB_EV_OTHER. NULL = none. */
typedef int (*PortHubOtherHook)(const char *type, const char *json, int len);
void Port_Hub_SetOtherHook(PortHubOtherHook hook);

/* ================================================================================================================
 * (part R6) Groups of 2 and the invitation by nick (PROTOCOL.md section 10 "Grupos de 2 amigos" and section 11): the
 * messages party, inviteSent, invited, inviteResult and inviteExpired are this client's now (no longer OTHER events);
 * invite, inviteReply, inviteCancel and party leave are sent with the same send cap as everything else.
 * The one who invites leads the group; a group is 2 at most (only one invitation of ours open at a time). On top of the
 * Hub's own rules (an invitation lasts 60 s; 5 a minute, 3 open, 5 min without reaching the same player after his "no",
 * in silence), this client refuses here, without sending anything:
 *   - a second invitation while one is open (PORT_HUB_INVITE_OPEN = 1: a group is 2),
 *   - more than PORT_HUB_INVITES_PER_MIN (3) in 60 s ("invite_rate", retryInMs),
 *   - the same nick for PORT_HUB_INVITE_AGAIN_S (300 s) after he said no ("invite_again", retryInMs: the Hub would
 *     not deliver it anyway and answer "no_answer" after 60 s; here the player is told why),
 *   - a nick that is not 3 to 16 letters, digits, _ or - ("bad_invite"), his own ("invite_self"), without an account
 *     ("invite_needs_account"), while searching ("already_searching"), not leading the group ("not_leader") or with the
 *     group full ("party_full").
 * At most PORT_HUB_INVITES_IN invitations received are kept (the first is the notice; the others wait behind it).
 * A reconnection: the Hub keeps the group 20 s and says it again after the welcome (party); if it does not within 3 s
 * the group is gone (PARTY event, word "gone", local). An invitation of ours does not survive it (the Hub cancels the
 * invitations of one who leaves: INVITE_RESULT "cancelled", local, detail "reconnected"); one received does (the Hub
 * keeps it until it expires), with its own clock. Port_Hub_Connect starts with no group: the Hub says it.
 * ================================================================================================================ */
enum { /* PortHubEvent.kind, after the ones above */
    PORT_HUB_EV_PARTY = PORT_HUB_EV_OTHER + 1, /* the group changed: word = why ("", partner_left, partner_gone, gone (local)),
                                                  detail = the partner's nick ("" none), group = members (0 = no group) */
    PORT_HUB_EV_INVITE_SENT,    /* ours was taken: detail = the nick, acceptInS = seconds it waits */
    PORT_HUB_EV_INVITED,        /* an invitation for us (the notice): detail = who invites, acceptInS = seconds left */
    PORT_HUB_EV_INVITE_RESULT,  /* ours ended: word = accepted / declined / no_answer / cancelled, detail = the nick */
    PORT_HUB_EV_INVITE_EXPIRED, /* one we got ended without our answer: word = timeout / cancelled / unavailable, detail = who */
    PORT_HUB_EV_LAST = PORT_HUB_EV_INVITE_EXPIRED
};
enum { /* PortHubParty.outState: our invitation */
    PORT_HUB_OUT_NONE,
    PORT_HUB_OUT_ASKED,     /* sent, inviteSent not here yet */
    PORT_HUB_OUT_PENDING,   /* waiting for the answer (outLeftS) */
    PORT_HUB_OUT_ACCEPTED,  /* he joined: the group follows (party) */
    PORT_HUB_OUT_DECLINED,  /* he said no */
    PORT_HUB_OUT_NO_ANSWER, /* 60 s without an answer: unknown nick, not in the online menu, busy, or no answer (never told apart) */
    PORT_HUB_OUT_CANCELLED, /* cancelled (by us, or a reconnection: outWord "reconnected") */
    PORT_HUB_OUT_REFUSED    /* refused (here or by the Hub): outWord = the code, outRetryS when it says */
};
enum { PORT_HUB_INVITES_IN = 3, PORT_HUB_INVITE_OPEN = 1, PORT_HUB_INVITES_PER_MIN = 3, PORT_HUB_INVITE_AGAIN_S = 300,
       PORT_HUB_NICK_MIN = 3, PORT_HUB_NICK_MAX = 16 };

typedef struct { /* an invitation we got (no pointers) */
    char nick[48];   /* who invites */
    char letter[4];  /* his rank letter (by points) */
    int leftS;       /* seconds before it expires */
    int replied;     /* 1 = our "yes" was sent (the group follows) */
} PortHubInvite;

typedef struct { /* (no pointers: the game's code reads it) */
    int members;         /* 0 = no group, 1 = a group with only us, 2 = with a partner */
    int leader;          /* 1 = we lead it */
    char code[8];        /* the group's code ("" none) */
    char mateNick[48];   /* the partner ("" none) */
    int mateLeader;      /* 1 = the partner leads */
    char why[24];        /* why it last changed: "", partner_left, partner_gone, gone, left */
    int outState;        /* PORT_HUB_OUT_*: our invitation */
    char outNick[48];
    int outLeftS;        /* PENDING: seconds left */
    char outWord[32];    /* REFUSED: the code; CANCELLED: "reconnected" or "" */
    int outRetryS;       /* REFUSED: the Hub's / this client's wait before trying again (0 none) */
    int nextInviteS;     /* seconds before this client lets another invitation go (the per-minute cap; 0 = now) */
    int inN;             /* invitations we got (the first one = the notice) */
    PortHubInvite in[PORT_HUB_INVITES_IN];
} PortHubParty;

/* The group and the invitations now (copy). */
void Port_Hub_Party(PortHubParty *p);
/* invite {nick}: 1 = sent; 0 = refused here (a local PORT_HUB_EV_ERROR says why: see above; not_connected, invite_busy
   (ours is still open)). */
int Port_Hub_Invite(const char *nick);
/* inviteCancel of ours (PENDING). 1 = sent (INVITE_RESULT "cancelled" follows). */
int Port_Hub_InviteCancel(void);
/* inviteReply to the first invitation we got (the notice): accept 1 = yes (the group follows), 0 = no (the one who
   invited is told; it is gone from the list at once). 1 = sent. */
int Port_Hub_InviteReply(int accept);
/* party {op:"leave"}: out of the group (the leader leaving ends it for both). 1 = sent. */
int Port_Hub_PartyLeave(void);
/* (part menus12, B) look {c, cos, dmg}: this player's saved favourite (-1 none), costume 0..3, battle-damaged, for the
   group partner's menu (PROTOCOL.md 17); sent once a connection and when it changes. 1 = sent now. */
int Port_Hub_Look(int c, int cos, int dmg);

/* (part R4, host code only: gs/net_relay4.c Relay4_MenuOpenMatch) the last "matched" room's url and one-use pass, copied
   out and the pass wiped here (url >= 44 bytes, pass >= 33). 1 = given; 0 = none (not MATCHED, or taken already). */
int Port_Hub_MatchTicket(char *url, int urlSize, char *pass, int passSize);

/* (testing, gs/net.c-style hook, plat_stub.c Port_VBlank every blank) BT3_TEST_HUB=<script>: see net_hub.c. Unset: it
   returns at once. */
void Port_HubTest(void);

#endif

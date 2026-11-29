/* (part friends) The signed-in player's friends for the online menu and the end-of-fight menu: online_friends.c.
 *
 * The list, the requests and every limit are the backend's (bto-back TAGTEAM_API.md 9.5, with the player's token,
 * gs/net_http.c): GET /tagteam/me/friends, POST /tagteam/me/friends/request {nick}, POST /tagteam/me/friends/<id>/accept,
 * POST /tagteam/me/friends/<id>/decline, DELETE /tagteam/me/friends/requests/<id> (cancel a sent one), DELETE
 * /tagteam/me/friends/<id> (remove a friend). The presence (online / in a match) comes from the Hub (gs/net_hub.c, the
 * messages "friends" / "friendStatus" / "friendsDirty", PROTOCOL.md section 15), handed here by the menu
 * (Port_Friends_HubText). After each action that worked the Hub is told "friendPing" (the other one's list is looked at
 * again at once) and the list is asked for again. Nothing on a timer: the list is asked for when the menu opens, on the
 * Friends page, after an action, and when the Hub says friendsDirty (at most one every 3 s).
 * Only plain numbers and letters cross to the game's code (its pointers are 4 bytes). Never logged: tokens, bodies. */
#ifndef ONLINE_FRIENDS_H
#define ONLINE_FRIENDS_H

enum { PORT_FR_NONE, PORT_FR_LOADING, PORT_FR_READY, PORT_FR_ERROR };
enum { PORT_FR_OFF, PORT_FR_ON, PORT_FR_MATCH, PORT_FR_UNKNOWN }; /* presence */
enum { PORT_FR_ACT_NONE, PORT_FR_ACT_BUSY, PORT_FR_ACT_DONE, PORT_FR_ACT_FAILED }; /* the last action */
enum { PORT_FR_MAX = 10 };

typedef struct {
    char id[28];   /* the friendship's / request's id (24 hex) */
    char nick[20];
    char rank;     /* 'Z' 'S' 'A' 'B' 'C' 'D', 0 none */
    int fav;       /* favourite character 0..160, -1 none */
    int presence;  /* PORT_FR_* (friends only) */
} PortFriend;

typedef struct {
    int state, waking;
    int nFriends, nIn, nOut;
    PortFriend friends[PORT_FR_MAX], in[PORT_FR_MAX], out[PORT_FR_MAX];
    int maxFriends, maxPending;
    int hubKnown;           /* the Hub sent the presence of the friends (else every presence is UNKNOWN) */
    int act;                /* PORT_FR_ACT_* */
    char actWhat[12];       /* "request" "accept" "decline" "cancel" "remove" */
    char actNick[20];
    char actCode[32];       /* the backend's error code of a failed action ("friends_full", "already_requested"...) */
    int actStatus;          /* "accepted" (a request that met the other one's) = 2, pending = 1 */
} PortFriends;

void Port_Friends_Refresh(void);                 /* asks for the list (coalesced: at most one every 3 s) */
void Port_Friends_Step(void);                    /* takes the answers (the game's thread, once a frame) */
void Port_Friends_Get(PortFriends *out);
void Port_Friends_Forget(void);                  /* signed out */
int Port_Friends_Request(const char *nick);      /* 1 = asked (one action at a time) */
int Port_Friends_Accept(int i);                  /* incoming[i] */
int Port_Friends_Decline(int i);
int Port_Friends_Cancel(int i);                  /* outgoing[i] */
int Port_Friends_Remove(int i);                  /* friends[i] */
/* The Hub's messages for the friends (the menu hands them on: word = the type, text = the JSON). 1 = taken. */
int Port_Friends_HubText(const char *word, const char *text);
/* A notice for the menu's bottom left: the oldest incoming request not shown yet (its index in `in`), -1 none; Seen = shown. */
int Port_Friends_NoticeNext(void);
void Port_Friends_NoticeSeen(int i);
/* A short line for the menu after a list came: a sent request that became a friend ("<nick>"), "" none. */
int Port_Friends_TakeAccepted(char *nick, int size);
/* (the end-of-fight menu, part friends) May a friend request go to this nick now (signed in, a real nick, not a friend
   yet, not sent yet, my list and my pending not full, the list known)? 1 yes. */
int Port_Friends_CanAdd(const char *nick);
/* The state of a request to this nick made from the end menu: 0 none, 1 under way, 2 sent / pending, 3 refused. */
int Port_Friends_SentState(const char *nick);
/* The status the Hub is told (presence): 1 in a match, 0 in the menu; sent only when it changes (and after a reconnect). */
void Port_Friends_HubStatus(int inMatch);

#endif

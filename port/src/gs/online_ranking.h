/* (part menus12) Ranked > Ranking's data for the online menu (src/menu/online_rank.c): online_ranking.c.
 *
 * Two of the backend's routes (bto-back TAGTEAM_API.md): GET /tagteam/public/ranking?page=P&pageSize=10 (the top 100, 10
 * a page; public, no token) and GET /tagteam/me/ranking/around?span=10 ("your top": 10 above and 10 below your place,
 * with the player's token). The backend decides who is in the ranking (at least its minimum of ranked fights this season,
 * no developer or banned accounts) and each row's place and rank letter. Asked only when the page needs a part it does
 * not have: a part is kept 60 s; one call at a time; at most 20 calls in 5 minutes (each call waits for a sleeping
 * service and backs off as every call of gs/net_http.c). Only plain numbers and letters cross to the game's code.
 * Never logged: tokens, bodies. */
#ifndef ONLINE_RANKING_H
#define ONLINE_RANKING_H

enum { PORT_RK_NONE, PORT_RK_LOADING, PORT_RK_READY, PORT_RK_ERROR };

#define PORT_RK_PAGE 10   /* rows of a page of the top 100 */
#define PORT_RK_AROUND 21 /* rows of "your top" at most (10 + you + 10) */

typedef struct {
    int pos;        /* the place (ties share it) */
    int points;
    char rank;      /* 'Z' 'S' 'A' 'B' 'C' 'D' (0 none) */
    int fav;        /* the favourite character 0..160, -1 none */
    int me;         /* 1: the player's own row */
    char nick[20];
} PortRankRow;

typedef struct {
    int state;      /* PORT_RK_*: of the part asked for last */
    int waking;     /* > 0: the service did not answer yet (it may be asleep) */
    int total;      /* how many are in the ranking (the backend's count; -1 not known) */
    /* the top 100's page asked for (Port_Ranking_Top) */
    int page, n;
    PortRankRow rows[PORT_RK_PAGE];
    /* "your top" (Port_Ranking_Around) */
    int aState;     /* PORT_RK_* */
    int eligible;   /* 1: the player is in the ranking */
    int myPos;      /* the player's place (0 none) */
    int mySeason;   /* ranked fights this season */
    int minMatches; /* the backend's minimum to be in the ranking */
    int an;
    PortRankRow around[PORT_RK_AROUND];
} PortRanking;

/* The top 100's page p (0..9): asked unless kept (keepS seconds, at least 60; the first page's Top 10 keeps it 300). */
void Port_Ranking_Top(int page, int keepS);
/* (the first page's Top 10) shown or hidden, kept between runs in <saves>/online_top10.txt: set < 0 reads it
   (1 shown, the default; 0 hidden), set 0 / 1 writes it. */
int Port_Ranking_Top10Pref(int set);
/* "Your top": asked unless kept (60 s). */
void Port_Ranking_Around(void);
/* Takes the answers (the game's thread, once a frame while the page is up). */
void Port_Ranking_Step(void);
/* What is known now (copy). `myNick`: the player's nick, to mark his row in the top 100 too (case not counted). */
void Port_Ranking_Get(PortRanking *out, const char *myNick);
/* Forgets everything (signed out / the menu closed) and drops the call under way. */
void Port_Ranking_Forget(void);
/* (part rachajuego13) the player asked again (the Top 10 shown again, Ranking opened): a failed call may be asked at once */
void Port_Ranking_Retry(void);

#endif

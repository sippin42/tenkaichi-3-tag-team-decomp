/* (part sorteo15) The weekly draw for the online menu (src/menu/online_raffle.c): online_raffle.c.
 *
 * The backend's GET /tagteam/me/raffle (bto-back TAGTEAM_API.md section 15) with the player's access token: this week's
 * draw number (or how many of the season's valid Ranked wins are still missing), when the draw is, and the notice of the
 * last draw the player had a number in and has not seen yet ("you won" / "you did not win"), its text already written by
 * the backend in Spanish and English. POST /tagteam/me/raffle/seen marks that notice read (once per draw, on the server,
 * so it does not come back on another PC). Asked when the menu opens with a session, when a sign-in ends and a few seconds
 * after a ranked session (twice: the fight's result reaches the backend a little after). At most 8 calls in 10 minutes.
 * An old backend (404) or the draw turned off: nothing is shown. Nothing here is the game's state; only plain numbers and
 * letters cross to the game's code. Never logged: tokens, bodies. */
#ifndef ONLINE_RAFFLE_H
#define ONLINE_RAFFLE_H

enum { PORT_RAFFLE_NONE, PORT_RAFFLE_LOADING, PORT_RAFFLE_READY, PORT_RAFFLE_OFF, PORT_RAFFLE_ERROR };

typedef struct {
    int state;           /* PORT_RAFFLE_*: OFF = the draw is turned off or the backend has no draw (404) */
    int number;          /* this week's draw number, 0 = none yet */
    int wins, need;      /* the season's valid Ranked wins and the minimum for a number (5) */
    int drawIn;          /* seconds to the draw (Sunday 20:00 Argentina) when it was asked, -1 unknown */
    int newNumber;       /* a number appeared since the last answer of this run: the menu says so once (TakeNew) */
    int hasNotice;       /* the last draw's notice, not seen yet */
    int noticeWon;       /* 1 the player won it */
    char notice[420];    /* its text in the menus' language (the font's letters; "N.º" as "Nro.") */
} PortRaffleView;

/* Asks again (the answer before stays shown until the new one comes). */
void Port_Raffle_Ask(void);
/* A ranked session ended: asked again 8 s and 30 s later. */
void Port_Raffle_Stale(void);
/* Takes the answers (once a frame while the menu is up). */
void Port_Raffle_Step(void);
void Port_Raffle_Get(PortRaffleView *out);
/* The notice was read (START): hidden at once, POST /me/raffle/seen once. */
void Port_Raffle_Seen(void);
/* The menu said "you got your number": newNumber back to 0. */
void Port_Raffle_TakeNew(void);
/* Signed out: everything forgotten, the calls dropped. */
void Port_Raffle_Forget(void);

#endif

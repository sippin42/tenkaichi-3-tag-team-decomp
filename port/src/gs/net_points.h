/* (part puntos15; the owner 2026-12-04) The ranked points of a set (a matchmaker Ranked session: the first fight and its
 * rematches) for two screens: the end menu (src/menu/port_netend.c: what THIS fight gave, with its sign, and the total) and
 * the online menu's top right corner (src/menu/online_menu.c Om_DrawTop: the number counts from the points before the set
 * to the points after it when the player comes back, about 1.2 s, never skipped, no sound).
 *
 * Where the numbers come from (tools/relay/PROTOCOL.md section 9, "points"): the meeting point sends each copy its own
 * pointsDelta / pointsAfter when the backend took the fight's result, and the copy that surrenders the backend's preview
 * of what it loses (before its socket closes). The real result rules: back in the online menu the profile (GET
 * /tagteam/auth/me) is asked again until it shows the set's result (a surrender's real result comes up to a few minutes
 * later); when it differs from what was shown, the number goes to the profile's. Nothing here is the game's state.
 * Thread: the relay's reader thread calls SetStart / Took; the game's thread the rest (a spin lock between them). */
#ifndef NET_POINTS_H
#define NET_POINTS_H

/* (the relay's thread) a Ranked session of the matchmaker began: a new set. */
void Port_Points_SetStart(void);
/* (the relay's thread) a "points" message: fight n; applied 0 = the fight gives no points (reason); preview 1 = the
   surrender's preview (before = the points before it). */
void Port_Points_Took(int n, int applied, int delta, int after, int preview, int before, const char *reason);
/* (the session's end, gs/net_relay4.c at_exit_core) the set's session is over: the online menu may take it. */
void Port_Points_SetOver(void);
/* (the relay's thread) fight n's points are coming: it closed with a result at the meeting point, or this copy left it. */
void Port_Points_Expect(int n);
/* (the end menu) this set's last fight with points: 0 = none yet; else *n its number, *applied, *delta, *after. */
int Port_Points_Last(int *n, int *applied, int *delta, int *after);
/* (the online menu, every frame its points are drawn: the profile is READY) what to draw instead of the profile's points
   and rank letter: *points / *rank come in as the profile's and go out as the ones to show. */
void Port_Points_Shown(int *points, char *rank);

/* (part zeni15b; the owner 2026-12-05: "los zeni tienen que tener la misma animación de aumentar o bajar en la pantalla del
   inicio luego de volver de un set de peleas a la pantalla del menú online, es decir, exactamente el mismo comportamiento
   que los puntos de ranked") The corner's Zeni (the wallet) counts from the balance before the set to the one after it
   with the very same code, times and rules as the points (the profile's wallet answers instead of /me's). */
/* (the relay's thread, gs/net_zeni.c) a "zeni" message: fight n; balance = the balance after it (-1: null, nothing moved). */
void Port_Points_ZeniTook(int n, int applied, int delta, int balance);
/* (the online menu, every frame its Zeni are drawn) what to draw instead of the wallet's balance: *zeni comes in as the
   wallet's and goes out as the one to show. */
void Port_Points_ZeniShown(int *zeni);

#endif

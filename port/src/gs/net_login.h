/* The player's Tag Team sign-in from the game (part 295, L1): net_login.c.
 *
 * The device flow of the backend (bto-back TAGTEAM_API.md section 4, RFC 8628): the game asks for a code, opens the
 * player's browser on BTLeague's page /tagteam/link?code=XXXX-XXXX, the player approves it there with his Google account,
 * the game receives the session. The session (the rotating refresh token and the nick) is kept between runs next to the
 * saves (<BT3_SAVES or saves>/tagteam_session.dat; Windows: encrypted for the Windows user with DPAPI; elsewhere:
 * permissions 0600); the access token (10 minutes) lives only in memory and is renewed by itself.
 *
 * Everything here is the host's: no game state is read or written (safe with the rollback). The network runs in a
 * thread of its own: every call below returns at once, except Port_Login_GetAccessToken (a network thread's) and
 * Port_Login_Tool (the BT3_LOGIN mode of the program).
 *
 * Environment: BT3_BACKEND_URL (default https://bto-back.onrender.com), BT3_WEB_URL (the page's site, default
 * https://btleague.org; http:// only for localhost / 127.0.0.1), BT3_LOGIN_NOBROWSER=1 (do not open the browser: the
 * address is only shown). Never logged: the tokens, the device code. The short code the player types is. */
#ifndef NET_LOGIN_H
#define NET_LOGIN_H

#include <stddef.h>

enum {
    PORT_LOGIN_NONE,      /* no session (none saved, or signed out) */
    PORT_LOGIN_CHECKING,  /* a saved session is being renewed (first renewal of the run) */
    PORT_LOGIN_STARTING,  /* asking the service for a code (it may be waking up: `waking`) */
    PORT_LOGIN_WAITING,   /* the code is shown: waiting for the player's approval on the page */
    PORT_LOGIN_SIGNED_IN, /* a session: `nick` */
    PORT_LOGIN_ERROR      /* `error` (machine word) + `message` (explained) */
};

typedef struct {
    int state;          /* PORT_LOGIN_* */
    int busy;           /* a network job of this module is running */
    char userCode[12];  /* WAITING: "ABCD-EFGH", what the player types or checks on the page */
    char url[320];      /* WAITING: the page (built here from the checked code: never the service's text as such) */
    int secondsLeft;    /* WAITING: until the code expires */
    int browserOpened;  /* WAITING: 1 = the browser was asked to open the page */
    char nick[20];      /* SIGNED_IN (also kept while renewing, and on a network ERROR of a saved session) */
    int waking;         /* > 0: the service did not answer yet (Render's free plan sleeps: 30-60 s): attempt number */
    char error[24];     /* ERROR: network, server, config, denied, expired, banned, revoked, reused, too_many_codes,
                           rate_limited, bad_answer, storage, cancelled, headless */
    char message[320];  /* ERROR (or the last note): a sentence for the log / the menu, English */
} PortLoginStatus;

/* The state now (copy; any thread). */
void Port_Login_Status(PortLoginStatus *out);
/* The saved session, if any: read it and renew it (CHECKING -> SIGNED_IN, or NONE when there is none, or ERROR).
   0 = refused (a job of this module runs already, or a copy without a window). */
int Port_Login_Resume(void);
/* Signs in with the device flow (STARTING -> WAITING -> SIGNED_IN / ERROR). 0 = refused (busy, or no window). */
int Port_Login_Start(void);
/* Gives up the device flow under way (-> NONE). The request in flight finishes in its thread and is ignored. */
void Port_Login_Cancel(void);
/* Signs out: the saved session is deleted and forgotten at once (-> NONE); the service is told in the thread. */
int Port_Login_Logout(void);
/* Non-blocking (the game's thread): 1 = `out` holds an access token valid for 60 s more at least. 0 = none now; when
   a session is there and the token is old, its renewal is started (call again later). */
int Port_Login_TryAccessToken(char *out, size_t size);
/* Blocking (a network thread only, never the game's): a valid access token, renewed if needed, within `timeoutMs`.
   0 = none: `why` says why. */
int Port_Login_GetAccessToken(char *out, size_t size, int timeoutMs, char *why, size_t whySize);
/* 1 when this copy may sign in: it has a window (BT3_GS is not "none"). Copies without a window (test copies) use
   BT3_TT_TOKEN, so two copies on one PC never share (and rotate) one saved session. */
int Port_Login_Allowed(void);
/* The meeting point (gs/net_relay4.c) without BT3_TT_TOKEN, on the game's thread: the saved session, or else the device
   flow (the code in the log and in `wait`'s banner), until an access token valid for 60 s more is in `out`. `wait` is
   called between looks (it keeps the window alive). 0 = no session (the reason is in the log). */
int Port_Login_ForRelay(char *out, size_t size, void (*wait)(const char *banner));
/* BT3_LOGIN=login|status|logout: the program only signs in / checks / signs out on the console and ends (exit code:
   0 done, 2 refused or failed, 3 the service did not answer). */
int Port_Login_Tool(void);
/* (part 297) Opens the Tag Team's site (<the configured site>/tagteam, built here) in the system's browser, on a thread
   of its own. 0 = not (the site's address is not acceptable). */
int Port_Login_OpenSite(void);
/* Wipes a secret from memory (the compiler may not drop it). */
void Port_Login_Wipe(void *p, size_t n);

#endif

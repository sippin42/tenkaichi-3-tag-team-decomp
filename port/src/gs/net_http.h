/* The shop client's HTTPS (part T1, SHOP_CLIENT_RECON.md 3.2): net_http.c.
 *
 * Two kinds of call:
 *  - NET_HTTP_API: the backend's routes (BT3_BACKEND_URL, default https://bto-back.onrender.com, + a path such as
 *    "/tagteam/me/shop"), GET / POST / PUT / DELETE, a JSON body, "Authorization: Bearer" with the player's access token
 *    (Port_Login_GetAccessToken, gs/net_login.h) when `auth` is set. The service may be asleep (Render's free plan): no
 *    answer, or 502 / 503 / 504 that is not the backend's own JSON, is tried again every 5 s for up to 150 s (`waking`
 *    counts the attempts, for the menu's "Waking up the online service..."), as gs/net_login.c does. 401 with a token:
 *    the token is renewed and the call made again ONCE. 429: Retry-After (at most 30 s) is waited twice at most, then
 *    the 429 is the answer. A request that went out and got no answer is sent again only when `idempotent` (GET, PUT,
 *    DELETE always; a POST only when the caller says so: a purchase with its idemKey).
 *  - NET_HTTP_DOWNLOAD: a file of the shop by its presigned address (R2's https://<account>.r2.cloudflarestorage.com/...,
 *    or the backend's own "/tagteam/files/..." in its local mode, put after BT3_BACKEND_URL's origin). NEVER with the
 *    token (the address authorises itself; the token must not reach R2). Only https:// to the backend's host or an R2
 *    host (http:// only when the backend itself is localhost / 127.0.0.1: tests). At most `expectBytes` when given (a
 *    server that sends more is cut), 3 more tries (1 s, 3 s, 9 s) on no answer / 5xx / 429.
 * Never followed: redirects (a 3xx is an error). No cookies. Never in a log: tokens, keys, URLs' queries (presigned
 * signatures) or bodies; the log names a call by its method + path without the query, or by its `label`.
 *
 * Windows: WinHTTP (the system's; the program already links it for gs/net_login.c: nothing new); elsewhere the
 * system's libcurl, loaded at run time as gs/net_login.c / net_update.c do (no new library).
 *
 * Non-blocking use (the game's thread): NetHttp_Submit queues a call for the module's own threads (2) and returns its
 * number at once; NetHttp_Poll tells its state, NetHttp_Take hands over the finished answer. Or a `done` callback, run
 * on the network thread. Blocking use (a network thread of another module only, never the game's): NetHttp_Sync.
 * Nothing here is the game's state. */
#ifndef NET_HTTP_H
#define NET_HTTP_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { NET_HTTP_API = 0, NET_HTTP_DOWNLOAD = 1 };
enum { NET_HTTP_UNKNOWN = 0, NET_HTTP_QUEUED = 1, NET_HTTP_RUNNING = 2, NET_HTTP_DONE = 3 };

/* NetHttpResult.error. NETHTTP_OK = an answer came: look at `status` (any status, 4xx / 5xx included). */
enum {
    NETHTTP_OK = 0,
    NETHTTP_ERR_CONFIG,     /* the address / path / method / backend address is not acceptable (nothing was sent) */
    NETHTTP_ERR_NO_LIBRARY, /* no libcurl on this system */
    NETHTTP_ERR_CONNECT,    /* the server could not be reached (nothing was sent) */
    NETHTTP_ERR_NO_ANSWER,  /* sent, but no (whole) answer: cut, or too slow */
    NETHTTP_ERR_TOO_BIG,    /* the answer is larger than allowed: cut */
    NETHTTP_ERR_SIZE,       /* a download that is not `expectBytes` long */
    NETHTTP_ERR_ASLEEP,     /* the service did not wake up within the waiting time */
    NETHTTP_ERR_NO_TOKEN,   /* `auth` without a session (or it could not be renewed) */
    NETHTTP_ERR_REDIRECT,   /* a 3xx: never followed */
    NETHTTP_ERR_CANCELLED,
    NETHTTP_ERR_MEMORY,
    NETHTTP_ERR_BUSY        /* the queue is full (NetHttp_Submit) */
};

typedef struct NetHttpResult {
    int state;         /* NET_HTTP_* */
    int error;         /* NETHTTP_* (meaningful when DONE) */
    int status;        /* the HTTP status of the last answer (0 = none) */
    int attempts;      /* requests made */
    int waking;        /* > 0 while the service has not answered yet: the attempt number */
    int retryAfterSec; /* of the last 429 / 503 that had one */
    size_t got, total; /* bytes of the answer so far / expected (expectBytes or Content-Length; 0 = unknown) */
    char *body;        /* DONE: the answer, NUL-terminated (also for 4xx / 5xx); NetHttp_FreeBody */
    size_t len;
    char code[32];     /* the "code" of a JSON error answer ("price_changed", "banned"...), else "" */
    char why[96];      /* when error != OK: a sentence for the log, English, never a secret */
} NetHttpResult;

typedef struct NetHttpCall {
    int kind;              /* NET_HTTP_API / NET_HTTP_DOWNLOAD */
    const char *method;    /* "GET" (NULL = GET), "POST", "PUT", "DELETE" */
    const char *target;    /* API: the path (+ query), "/tagteam/me/shop"; DOWNLOAD: the address as the backend gave it */
    const char *body;      /* JSON, or NULL; sent with Content-Type: application/json */
    size_t bodyLen;        /* 0 = strlen(body) */
    int auth;              /* API: 1 = with the player's access token */
    int idempotent;        /* 1 = may be sent again after "sent, no answer" (GET / PUT / DELETE are anyway) */
    size_t maxBytes;       /* the largest answer taken (0 = 4 MB for API, expectBytes or 2 MB for DOWNLOAD) */
    size_t expectBytes;    /* DOWNLOAD: its exact size (sizeCipher / the PNG's size), 0 = unknown */
    int timeoutMs;         /* one request at most (0 = 90 s API, 120 s DOWNLOAD) */
    int wakeBudgetMs;      /* API: how long a sleeping service is waited for (0 = 150 s; < 0 = not at all) */
    int priority;          /* queue: higher first, then in order */
    const char *label;     /* the log's name for it (no secret), e.g. "c/1a2b3c4d"; NULL = method + path */
    /* optional: called on the network thread when the call ends, instead of NetHttp_Take. It may keep r->body
       (set r->body = NULL then, and free it later with NetHttp_FreeBody). */
    void (*done)(void *user, NetHttpResult *r);
    void *user;
    int binary;            /* (part tv15) the body is a file: Content-Type: application/octet-stream (a PUT to a signed address) */
} NetHttpCall;

/* Queues a call (everything in it is copied). The call's number (> 0), or 0 = refused (`why` gets the reason; may be
   NULL): a wrong call, or 64 calls waiting already. Any thread; returns at once. */
int NetHttp_Submit(const NetHttpCall *call, char *why, size_t whySize);
/* The state of call `id` (body not given: out->body = NULL). 0 = no such call (finished and taken, or cancelled). */
int NetHttp_Poll(int id, NetHttpResult *out);
/* A finished call: its result with the body (yours now: NetHttp_FreeBody) and the call forgotten. 0 = not finished
   (or no such call). */
int NetHttp_Take(int id, NetHttpResult *out);
/* Forgets a call: a waiting one is dropped, a running one ends at its next chance and its answer is thrown away. */
void NetHttp_Cancel(int id);
/* The same call, made now on this thread (blocking: a network thread's only, NEVER the game's). 1 = an answer came
   (error OK), 0 = none (`error` says why). out->body is yours (NetHttp_FreeBody). */
int NetHttp_Sync(const NetHttpCall *call, NetHttpResult *out);
/* Wipes and frees an answer (answers may hold keys: /me/cosmetics). NULL is fine. */
void NetHttp_FreeBody(char *body, size_t len);
/* Wipes and frees out->body. */
void NetHttp_ResultFree(NetHttpResult *r);
/* Stops the threads after the calls running now, drops the waiting ones (tests; the game does not need it). */
void NetHttp_Shutdown(void);

/* Where the access token comes from. Default: Port_Login_GetAccessToken (gs/net_login.c) and no invalidation.
   `invalidate`, when given, is called after a 401 so the next `get` renews the token (net_login has no such call
   yet: SHOP_CLIENT_RECON.md "Partes T1, T2 y G4"); without it the call is made again only if `get` returns another
   token. NULL / NULL = back to the default. */
typedef int (*NetHttpTokenGet)(char *out, size_t size, int timeoutMs, char *why, size_t whySize);
void NetHttp_SetTokenSource(NetHttpTokenGet get, void (*invalidate)(void));

/* The backend's origin as configured ("https://host[:port]"), for the cache's / log's needs. "" if not acceptable. */
void NetHttp_BackendOrigin(char *out, size_t size);

#ifdef __cplusplus
}
#endif
#endif

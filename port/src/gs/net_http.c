/* net_http.c - part T1 of the shop client: HTTPS calls to the backend and downloads of the shop's files, for the network
 * threads (SHOP_CLIENT_RECON.md 3.2; contract: bto-back TAGTEAM_API.md sections 5, 6, 8). See net_http.h.
 *
 * The transport is the technique of gs/net_login.c (http_post) and gs/net_update.c (http_native), copied here and
 * widened (any method, extra headers, an answer of any size up to a limit, Retry-After, progress, cancelling) so that
 * neither of those files is touched while other parts edit them; they can move onto this module later.
 * Nothing here is the game's state. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#endif
#include "net_http.h"
#include "json_lite.h"
#include "net_login.h" /* Port_Login_GetAccessToken (read only) */

#define BACKEND_DEFAULT "https://bto-back.onrender.com"
#define MAX_JOBS 64
#define WORKERS 2
#define API_MAX_DEFAULT ((size_t)4 << 20)
#define DL_MAX_DEFAULT ((size_t)2 << 20)
#define WAKE_BUDGET_MS 150000
#define WAKE_STEP_MS 5000
#define RETRY_AFTER_CAP_S 30
#define TOKEN_MAX 4200
#define URL_MAX 4096
#define CONNECT_MS 15000

/* ---- the module's lock, threads and calls ---- */

typedef struct {
    int id;      /* 0 = free slot */
    int state;   /* NET_HTTP_QUEUED / RUNNING / DONE */
    int cancel;
    int seq;     /* order of arrival */
    NetHttpCall call;
    char method[8], label[72];
    char *target, *body;
    NetHttpResult res;
} Job;

static SDL_SpinLock sInitLock;
static SDL_Mutex *sM;
static SDL_Condition *sCv;
static SDL_Thread *sThr[WORKERS];
static int sStarted, sStop, sNextId = 1, sSeq;
static Job sJobs[MAX_JOBS];
static NetHttpTokenGet sTokGet;
static void (*sTokInvalidate)(void);

static void lk(void) {
    if (sM == NULL) {
        SDL_LockSpinlock(&sInitLock);
        if (sM == NULL) {
            sCv = SDL_CreateCondition();
            sM = SDL_CreateMutex();
        }
        SDL_UnlockSpinlock(&sInitLock);
    }
    SDL_LockMutex(sM);
}
static void ulk(void) {
    SDL_UnlockMutex(sM);
}

static void wipe(void *p, size_t n) {
    volatile unsigned char *q = (volatile unsigned char *)p;
    while (n-- > 0) {
        *q++ = 0;
    }
}

static void setwhy(char *why, size_t size, const char *fmt, ...) {
    va_list ap;
    if (why == NULL || size == 0) {
        return;
    }
    va_start(ap, fmt);
    SDL_vsnprintf(why, size, fmt, ap);
    va_end(ap);
}

void NetHttp_FreeBody(char *body, size_t len) {
    if (body != NULL) {
        wipe(body, len);
        free(body);
    }
}

void NetHttp_ResultFree(NetHttpResult *r) {
    if (r != NULL) {
        NetHttp_FreeBody(r->body, r->len);
        r->body = NULL;
        r->len = 0;
    }
}

void NetHttp_SetTokenSource(NetHttpTokenGet get, void (*invalidate)(void)) {
    lk();
    sTokGet = get;
    sTokInvalidate = get != NULL ? invalidate : NULL;
    ulk();
}

/* ---- addresses ---- */

static int sConfigured, sConfigOk, sBackendLocal;
static char sOrigin[300], sBase[600], sHost[260];
static int sPort;

/* "scheme://host[:port]" + rest: host in lower case ([a-z0-9.-]), port, the rest (from the first '/', may be "").
   0 = not that shape. */
static int split_url(const char *u, int *secure, char *host, size_t hsz, int *port, const char **rest) {
    const char *p = u;
    size_t n = 0;
    int k;
    if (SDL_strncasecmp(p, "https://", 8) == 0) {
        *secure = 1;
        p += 8;
    } else if (SDL_strncasecmp(p, "http://", 7) == 0) {
        *secure = 0;
        p += 7;
    } else {
        return 0;
    }
    for (; *p != '\0' && *p != ':' && *p != '/'; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-') || n + 1 >= hsz) {
            return 0;
        }
        host[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    host[n] = '\0';
    if (n == 0 || host[0] == '.' || host[0] == '-' || strstr(host, "..") != NULL) {
        return 0;
    }
    *port = 0;
    if (*p == ':') {
        for (p++, k = 0; *p >= '0' && *p <= '9' && k < 6; p++, k++) {
            *port = *port * 10 + (*p - '0');
        }
        if (k == 0 || *port < 1 || *port > 65535) {
            return 0;
        }
    }
    if (*p != '\0' && *p != '/') {
        return 0;
    }
    *rest = p;
    return 1;
}

static int is_local(const char *host) {
    return strcmp(host, "localhost") == 0 || strcmp(host, "127.0.0.1") == 0;
}

/* the characters a path / query may hold here (no spaces, quotes, CR / LF, '#', backslash) */
static int safe_target(const char *s, int allowQuery) {
    const char *q = strchr(s, '?');
    size_t pathLen = q != NULL ? (size_t)(q - s) : strlen(s);
    const char *c;
    if (s[0] != '/' || (q != NULL && !allowQuery) || strlen(s) >= URL_MAX - 700) {
        return 0;
    }
    for (c = s; *c != '\0'; c++) {
        char x = *c;
        if (!((x >= 'a' && x <= 'z') || (x >= 'A' && x <= 'Z') || (x >= '0' && x <= '9') || strchr("-._~/?&=%+,:", x) != NULL)) {
            return 0;
        }
    }
    for (c = s; (size_t)(c - s) + 1 < pathLen; c++) {
        if (c[0] == '.' && c[1] == '.') {
            return 0;
        }
        if (c[0] == '/' && c[1] == '/') {
            return 0;
        }
    }
    return 1;
}

/* (under the lock, once) BT3_BACKEND_URL: "https://host[:port][/path]", http:// only for localhost / 127.0.0.1 */
static int config(void) {
    if (!sConfigured) {
        const char *b = SDL_getenv("BT3_BACKEND_URL"), *rest;
        int secure;
        char path[300];
        sConfigured = 1;
        if (b == NULL || b[0] == '\0') {
            b = BACKEND_DEFAULT;
        }
        sConfigOk = split_url(b, &secure, sHost, sizeof(sHost), &sPort, &rest) && (secure || is_local(sHost)) &&
                    (rest[0] == '\0' || safe_target(rest, 0));
        if (sConfigOk) {
            size_t len;
            SDL_strlcpy(path, rest, sizeof(path));
            len = strlen(path);
            while (len > 0 && path[len - 1] == '/') {
                path[--len] = '\0';
            }
            if (sPort != 0) {
                SDL_snprintf(sOrigin, sizeof(sOrigin), "%s://%s:%d", secure ? "https" : "http", sHost, sPort);
            } else {
                SDL_snprintf(sOrigin, sizeof(sOrigin), "%s://%s", secure ? "https" : "http", sHost);
            }
            SDL_snprintf(sBase, sizeof(sBase), "%s%s", sOrigin, path);
            sBackendLocal = !secure;
        } else {
            sOrigin[0] = sBase[0] = '\0';
            fprintf(stderr, "bt3: shop-net: BT3_BACKEND_URL is not an https:// address (http:// only to localhost / 127.0.0.1)\n");
        }
    }
    return sConfigOk;
}

void NetHttp_BackendOrigin(char *out, size_t size) {
    lk();
    config();
    SDL_strlcpy(out, sOrigin, size);
    ulk();
}

/* The whole address of a call into url. 0 = refused (why). */
static int build_url(const NetHttpCall *c, char *url, size_t size, char *why, size_t wsz) {
    int ok;
    lk();
    ok = config();
    ulk();
    if (!ok) {
        setwhy(why, wsz, "the backend's address (BT3_BACKEND_URL) is not acceptable");
        return 0;
    }
    if (c->target == NULL || c->target[0] == '\0') {
        setwhy(why, wsz, "no address");
        return 0;
    }
    if (c->kind == NET_HTTP_API) {
        if (!safe_target(c->target, 1)) {
            setwhy(why, wsz, "the path is not acceptable");
            return 0;
        }
        SDL_snprintf(url, size, "%s%s", sBase, c->target);
        return 1;
    }
    if (c->target[0] == '/') { /* the backend's local file route (TAGTEAM_API.md section 8, "Modo local") */
        if (strncmp(c->target, "/tagteam/", 9) != 0 || !safe_target(c->target, 1)) {
            setwhy(why, wsz, "the file's address is not acceptable");
            return 0;
        }
        SDL_snprintf(url, size, "%s%s", sOrigin, c->target);
        return 1;
    } else {
        char host[260];
        int secure, port;
        const char *rest;
        size_t hl;
        const char *r2 = ".r2.cloudflarestorage.com";
        if (strlen(c->target) >= size || !split_url(c->target, &secure, host, sizeof(host), &port, &rest) || rest[0] != '/' ||
            !safe_target(rest, 1)) {
            setwhy(why, wsz, "the file's address is not acceptable");
            return 0;
        }
        hl = strlen(host);
        if (strcmp(host, sHost) == 0 && port == sPort && (secure || sBackendLocal)) {
            ok = 1; /* the backend itself */
        } else if (sBackendLocal && is_local(host)) {
            ok = 1; /* (part tv15, tests only) a local S3 emulator next to a local backend: http://127.0.0.1:<port>/... */
        } else {
            ok = secure && hl > strlen(r2) && strcmp(host + hl - strlen(r2), r2) == 0;
        }
        if (!ok) {
            setwhy(why, wsz, "the file's host is not the backend's nor R2's");
            return 0;
        }
        SDL_strlcpy(url, c->target, size);
        return 1;
    }
}

/* ---- the transport: one request ---- */

typedef struct {
    int jobId; /* 0: NetHttp_Sync */
    uint64_t deadlineNs;
} Ctx;

static Job *job_find(int id) {
    int i;
    for (i = 0; id > 0 && i < MAX_JOBS; i++) {
        if (sJobs[i].id == id) {
            return &sJobs[i];
        }
    }
    return NULL;
}

static int cancelled(const Ctx *x) {
    int c = 0;
    if (x->jobId != 0) {
        Job *j;
        lk();
        j = job_find(x->jobId);
        c = j == NULL || j->cancel || sStop;
        ulk();
    }
    return c;
}

static void progress(const Ctx *x, size_t got, size_t total) {
    if (x->jobId != 0) {
        Job *j;
        lk();
        if ((j = job_find(x->jobId)) != NULL) {
            j->res.got = got;
            j->res.total = total;
        }
        ulk();
    }
}

static void note(const Ctx *x, int attempts, int waking) {
    if (x->jobId != 0) {
        Job *j;
        lk();
        if ((j = job_find(x->jobId)) != NULL) {
            j->res.attempts = attempts;
            j->res.waking = waking;
        }
        ulk();
    }
}

/* waits ms; 0 = the call was cancelled meanwhile */
static int nap(const Ctx *x, int ms) {
    while (ms > 0) {
        int step = ms > 100 ? 100 : ms;
        if (cancelled(x)) {
            return 0;
        }
        SDL_Delay((Uint32)step);
        ms -= step;
    }
    return !cancelled(x);
}

typedef struct {
    char *p;
    size_t n, cap, max, expect;
    int over;
    const Ctx *ctx;
} Buf;

/* grows without realloc: the old block is wiped before it is freed (answers may hold keys) */
static int buf_put(Buf *b, const void *data, size_t k) {
    if (b->over) {
        return 0;
    }
    if (k > b->max - b->n) {
        b->over = 1;
        return 0;
    }
    if (b->n + k + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 16384;
        char *q;
        while (cap < b->n + k + 1) {
            cap *= 2;
        }
        if (cap > b->max + 1) {
            cap = b->max + 1;
        }
        q = (char *)malloc(cap);
        if (q == NULL) {
            b->over = 2;
            return 0;
        }
        if (b->p != NULL) {
            memcpy(q, b->p, b->n);
            wipe(b->p, b->cap);
            free(b->p);
        }
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->n, data, k);
    b->n += k;
    b->p[b->n] = '\0';
    progress(b->ctx, b->n, b->expect);
    return 1;
}

static void buf_free(Buf *b) {
    if (b->p != NULL) {
        wipe(b->p, b->cap);
        free(b->p);
    }
    b->p = NULL;
    b->n = b->cap = 0;
}

enum { X_ANSWER = 1, X_NOTSENT = 0, X_NOANSWER = -1, X_TOOBIG = -2, X_CANCEL = -3, X_NOLIB = -4, X_MEMORY = -5, X_SIZE = -6 };

typedef struct {
    int status, retryAfter;
    long long contentLength; /* -1 unknown */
} Head;

static int parse_retry_after(const char *v) {
    int n = 0, k = 0;
    while (*v == ' ' || *v == '\t') {
        v++;
    }
    for (; *v >= '0' && *v <= '9' && k < 7; v++, k++) {
        n = n * 10 + (*v - '0');
    }
    return k > 0 ? n : 5; /* (an HTTP date: 5 s) */
}

#ifdef _WIN32
static wchar_t *widen(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w;
    if (n <= 0 || (w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)n)) == NULL) {
        return NULL;
    }
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static int xfer(const Ctx *x, const char *method, const char *url, const char *headers, const char *body, size_t blen, Buf *b,
                int timeoutMs, Head *h) {
    wchar_t *wurl = widen(url), *wh = headers != NULL && headers[0] != '\0' ? widen(headers) : NULL, wm[8];
    wchar_t host[260], path[URL_MAX], extra[URL_MAX], *full = NULL;
    URL_COMPONENTS uc;
    HINTERNET ses = NULL, con = NULL, req = NULL;
    DWORD st = 0, len = sizeof(st), got = 0, opt;
    int rc = X_NOTSENT, i;
    char chunk[16384];

    h->status = 0;
    h->retryAfter = -1;
    h->contentLength = -1;
    for (i = 0; method[i] != '\0' && i < 7; i++) {
        wm[i] = (wchar_t)method[i];
    }
    wm[i] = 0;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 260;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = URL_MAX;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = URL_MAX;
    if (wurl == NULL || (headers != NULL && headers[0] != '\0' && wh == NULL)) {
        rc = X_MEMORY;
        goto out;
    }
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || (full = (wchar_t *)malloc(sizeof(wchar_t) * 2 * URL_MAX)) == NULL) {
        goto out;
    }
    _snwprintf(full, 2 * URL_MAX, L"%ls%ls", path, extra);
    full[2 * URL_MAX - 1] = 0;
    ses = WinHttpOpen(L"Tenkaichi3Decomp", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (ses == NULL) {
        goto out;
    }
    WinHttpSetTimeouts(ses, CONNECT_MS, CONNECT_MS, 30000, timeoutMs);
    opt = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(ses, WINHTTP_OPTION_REDIRECT_POLICY, &opt, sizeof(opt));
    if ((con = WinHttpConnect(ses, host, uc.nPort, 0)) == NULL ||
        (req = WinHttpOpenRequest(con, wm, full, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)) == NULL) {
        goto out;
    }
    opt = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &opt, sizeof(opt));
    if (!WinHttpSendRequest(req, wh != NULL ? wh : WINHTTP_NO_ADDITIONAL_HEADERS, wh != NULL ? (DWORD)-1 : 0, (LPVOID)body,
                            (DWORD)blen, (DWORD)blen, 0)) {
        goto out; /* (not sent: the connection or TLS failed) */
    }
    rc = X_NOANSWER;
    if (!WinHttpReceiveResponse(req, NULL)) {
        goto out;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &len, WINHTTP_NO_HEADER_INDEX);
    h->status = (int)st;
    {
        wchar_t ra[32];
        DWORD rl = sizeof(ra), cl = 0, cls = sizeof(cl);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, ra, &rl, WINHTTP_NO_HEADER_INDEX)) {
            char a[32];
            int k;
            for (k = 0; k < 31 && ra[k] != 0; k++) {
                a[k] = (char)ra[k];
            }
            a[k] = '\0';
            h->retryAfter = parse_retry_after(a);
        }
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &cl, &cls,
                                WINHTTP_NO_HEADER_INDEX)) {
            h->contentLength = (long long)cl;
        }
    }
    if (h->contentLength > (long long)b->max) {
        b->over = 1;
        rc = X_TOOBIG;
        goto out;
    }
    if (b->expect != 0 && st == 200 && h->contentLength >= 0 && h->contentLength != (long long)b->expect) {
        rc = X_SIZE;
        goto out;
    }
    for (;;) {
        if (cancelled(x)) {
            rc = X_CANCEL;
            goto out;
        }
        if (SDL_GetTicksNS() > x->deadlineNs) {
            rc = X_NOANSWER;
            goto out;
        }
        if (!WinHttpReadData(req, chunk, sizeof(chunk), &got)) {
            rc = X_NOANSWER; /* (cut off) */
            goto out;
        }
        if (got == 0) {
            break;
        }
        if (!buf_put(b, chunk, got)) {
            rc = b->over == 2 ? X_MEMORY : X_TOOBIG;
            goto out;
        }
    }
    /* (WinHTTP ends a body cut short without an error: fewer bytes than its Content-Length is a cut answer) */
    rc = st != 0 && (h->contentLength < 0 || h->contentLength == (long long)b->n) ? X_ANSWER : X_NOANSWER;
out:
    wipe(chunk, sizeof(chunk));
    if (req != NULL) { WinHttpCloseHandle(req); }
    if (con != NULL) { WinHttpCloseHandle(con); }
    if (ses != NULL) { WinHttpCloseHandle(ses); }
    if (wh != NULL) {
        wipe(wh, wcslen(wh) * sizeof(wchar_t));
        free(wh);
    }
    if (full != NULL) {
        wipe(full, sizeof(wchar_t) * 2 * URL_MAX);
        free(full);
    }
    if (wurl != NULL) {
        wipe(wurl, wcslen(wurl) * sizeof(wchar_t));
        free(wurl);
    }
    wipe(extra, sizeof(extra));
    return rc;
}
#else
/* Linux / macOS: the system's curl library, loaded when first needed (as gs/net_login.c does); answers into memory. */
typedef void *(*curl_init_fn)(void);
typedef void *(*curl_append_fn)(void *, const char *);
typedef void (*curl_freeall_fn)(void *);
typedef int (*curl_setopt_fn)(void *, int, ...);
typedef int (*curl_perform_fn)(void *);
typedef void (*curl_cleanup_fn)(void *);
typedef int (*curl_getinfo_fn)(void *, int, ...);
typedef int (*curl_global_fn)(long);
static struct {
    int tried;
    SDL_SharedObject *lib;
    curl_init_fn init;
    curl_append_fn append;
    curl_freeall_fn freeall;
    curl_setopt_fn setopt;
    curl_perform_fn perform;
    curl_cleanup_fn cleanup;
    curl_getinfo_fn getinfo;
} C;

static int curl_ready(void) {
    int ok;
    lk();
    if (!C.tried) {
        static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so", "libcurl.4.dylib", "libcurl.dylib"};
        size_t i;
        C.tried = 1;
        for (i = 0; C.lib == NULL && i < sizeof(names) / sizeof(names[0]); i++) {
            C.lib = SDL_LoadObject(names[i]);
        }
        if (C.lib != NULL) {
            curl_global_fn global = (curl_global_fn)SDL_LoadFunction(C.lib, "curl_global_init");
            C.init = (curl_init_fn)SDL_LoadFunction(C.lib, "curl_easy_init");
            C.setopt = (curl_setopt_fn)SDL_LoadFunction(C.lib, "curl_easy_setopt");
            C.perform = (curl_perform_fn)SDL_LoadFunction(C.lib, "curl_easy_perform");
            C.cleanup = (curl_cleanup_fn)SDL_LoadFunction(C.lib, "curl_easy_cleanup");
            C.append = (curl_append_fn)SDL_LoadFunction(C.lib, "curl_slist_append");
            C.freeall = (curl_freeall_fn)SDL_LoadFunction(C.lib, "curl_slist_free_all");
            C.getinfo = (curl_getinfo_fn)SDL_LoadFunction(C.lib, "curl_easy_getinfo");
            if (global != NULL) {
                global(3L); /* CURL_GLOBAL_DEFAULT, once, before any thread of ours uses it */
            }
        }
        if (C.init == NULL || C.setopt == NULL || C.perform == NULL || C.cleanup == NULL || C.append == NULL || C.freeall == NULL ||
            C.getinfo == NULL) {
            C.init = NULL;
            fprintf(stderr, "bt3: shop-net: the system's curl library (libcurl) is not there: the online shop cannot be reached\n");
        }
    }
    ok = C.init != NULL;
    ulk();
    return ok;
}

typedef struct {
    Buf *b;
    Head *h;
    const Ctx *x;
} CurlUser;

static size_t cb_write(char *p, size_t s, size_t n, void *u) {
    CurlUser *cu = (CurlUser *)u;
    return buf_put(cu->b, p, s * n) ? s * n : 0;
}

static size_t cb_header(char *p, size_t s, size_t n, void *u) {
    CurlUser *cu = (CurlUser *)u;
    size_t k = s * n;
    char line[96];
    if (k >= 5 && SDL_strncasecmp(p, "HTTP/", 5) == 0) { /* a new answer (after a 100 Continue): forget the last */
        cu->h->retryAfter = -1;
        cu->h->contentLength = -1;
        return k;
    }
    if (k >= sizeof(line)) {
        return k;
    }
    memcpy(line, p, k);
    line[k] = '\0';
    if (SDL_strncasecmp(line, "retry-after:", 12) == 0) {
        cu->h->retryAfter = parse_retry_after(line + 12);
    } else if (SDL_strncasecmp(line, "content-length:", 15) == 0) {
        long long v = 0;
        const char *q = line + 15;
        int d = 0;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        for (; *q >= '0' && *q <= '9' && d < 15; q++, d++) {
            v = v * 10 + (*q - '0');
        }
        if (d > 0) {
            cu->h->contentLength = v;
            if (v > (long long)cu->b->max) { /* too big: stop before it comes */
                cu->b->over = 1;
                return 0;
            }
        }
    }
    return k;
}

static int cb_progress(void *u, long long dt, long long dn, long long ut, long long un) {
    CurlUser *cu = (CurlUser *)u;
    (void)dt, (void)dn, (void)ut, (void)un;
    return cancelled(cu->x) ? 1 : 0;
}

static int xfer(const Ctx *x, const char *method, const char *url, const char *headers, const char *body, size_t blen, Buf *b,
                int timeoutMs, Head *h) {
    void *e, *list = NULL;
    long code = 0, reqSize = 0;
    int rc;
    CurlUser cu;
    char line[TOKEN_MAX + 64];
    const char *p = headers;

    h->status = 0;
    h->retryAfter = -1;
    h->contentLength = -1;
    if (!curl_ready()) {
        return X_NOLIB;
    }
    if ((e = C.init()) == NULL) {
        return X_MEMORY;
    }
    while (p != NULL && *p != '\0') { /* "Name: value\r\n" lines */
        const char *q = strstr(p, "\r\n");
        size_t k = q != NULL ? (size_t)(q - p) : strlen(p);
        if (k > 0 && k < sizeof(line)) {
            memcpy(line, p, k);
            line[k] = '\0';
            list = C.append(list, line);
        }
        p = q != NULL ? q + 2 : NULL;
    }
    wipe(line, sizeof(line));
    list = C.append(list, "Expect:"); /* (no 100-continue round trip) */
    cu.b = b;
    cu.h = h;
    cu.x = x;
    C.setopt(e, 10002 /* CURLOPT_URL */, url);
    C.setopt(e, 10018 /* CURLOPT_USERAGENT */, "Tenkaichi3Decomp");
    C.setopt(e, 10023 /* CURLOPT_HTTPHEADER */, list);
    C.setopt(e, 52 /* CURLOPT_FOLLOWLOCATION */, 0L);
    C.setopt(e, 99 /* CURLOPT_NOSIGNAL */, 1L);
    C.setopt(e, 156 /* CURLOPT_CONNECTTIMEOUT_MS */, (long)CONNECT_MS);
    C.setopt(e, 155 /* CURLOPT_TIMEOUT_MS */, (long)timeoutMs);
    C.setopt(e, 19 /* CURLOPT_LOW_SPEED_LIMIT */, 64L); /* (a stalled answer ends; a slow one does not) */
    C.setopt(e, 20 /* CURLOPT_LOW_SPEED_TIME */, 45L);
    C.setopt(e, 20011 /* CURLOPT_WRITEFUNCTION */, cb_write);
    C.setopt(e, 10001 /* CURLOPT_WRITEDATA */, &cu);
    C.setopt(e, 20079 /* CURLOPT_HEADERFUNCTION */, cb_header);
    C.setopt(e, 10029 /* CURLOPT_HEADERDATA */, &cu);
    C.setopt(e, 43 /* CURLOPT_NOPROGRESS */, 0L);
    C.setopt(e, 20219 /* CURLOPT_XFERINFOFUNCTION */, cb_progress);
    C.setopt(e, 10057 /* CURLOPT_XFERINFODATA */, &cu);
    if (strcmp(method, "GET") == 0) {
        C.setopt(e, 80 /* CURLOPT_HTTPGET */, 1L);
    } else {
        if (strcmp(method, "POST") != 0) {
            C.setopt(e, 10036 /* CURLOPT_CUSTOMREQUEST */, method);
        }
        if (body != NULL || strcmp(method, "DELETE") != 0) {
            C.setopt(e, 60 /* CURLOPT_POSTFIELDSIZE */, (long)blen);
            C.setopt(e, 10015 /* CURLOPT_POSTFIELDS */, body != NULL ? body : "");
        }
    }
    rc = C.perform(e);
    C.getinfo(e, 0x200002 /* CURLINFO_RESPONSE_CODE */, &code);
    C.getinfo(e, 0x20000C /* CURLINFO_REQUEST_SIZE */, &reqSize);
    C.cleanup(e);
    C.freeall(list);
    h->status = (int)code;
    if (rc == 0) {
        if (b->expect != 0 && code == 200 && h->contentLength >= 0 && h->contentLength != (long long)b->expect) {
            return X_SIZE;
        }
        return code != 0 ? X_ANSWER : X_NOANSWER;
    }
    if (b->over == 2) {
        return X_MEMORY;
    }
    if (b->over) {
        return X_TOOBIG;
    }
    if (rc == 42 /* CURLE_ABORTED_BY_CALLBACK */) {
        return X_CANCEL;
    }
    return reqSize > 0 ? X_NOANSWER : X_NOTSENT;
}
#endif

/* ---- one call: the attempts ---- */

/* (the answer of a 5xx) the backend's own JSON error, not a sleeping service's / a proxy's page */
static int backend_json(const Buf *b, char *code, size_t csz) {
    JsonDoc d;
    int own = 0;
    code[0] = '\0';
    if (b->n == 0 || b->n > 65536 || Json_Parse(&d, b->p, b->n, 4096, 8) != JSON_OK) {
        return 0;
    }
    if (Json_Type(&d, 0) == JSON_OBJECT) {
        own = Json_Get(&d, 0, "statusCode") >= 0 || Json_Get(&d, 0, "code") >= 0;
        Json_String(&d, Json_Get(&d, 0, "code"), code, csz);
    }
    Json_Free(&d);
    return own;
}

static const char *err_name(int e) {
    static const char *const n[] = {"ok", "config", "no_library", "connect", "no_answer", "too_big", "size", "asleep",
                                    "no_token", "redirect", "cancelled", "memory", "busy"};
    return e >= 0 && e < (int)(sizeof(n) / sizeof(n[0])) ? n[e] : "?";
}

static int run(const Ctx *x0, const NetHttpCall *c, NetHttpResult *r) {
    Ctx x = *x0;
    char url[URL_MAX], *headers = NULL, tok[TOKEN_MAX], why[96], logName[96];
    const char *method = c->method != NULL ? c->method : "GET";
    int api = c->kind == NET_HTTP_API, idem, wake = 0, tries429 = 0, tried401 = 0, dlRetries = 0, step;
    int timeoutMs = c->timeoutMs > 0 ? c->timeoutMs : api ? 90000 : 120000;
    int budget = !api ? 0 : c->wakeBudgetMs < 0 ? 0 : c->wakeBudgetMs > 0 ? c->wakeBudgetMs : WAKE_BUDGET_MS;
    size_t blen = c->body != NULL ? (c->bodyLen != 0 ? c->bodyLen : strlen(c->body)) : 0, hsz;
    uint64_t t0 = SDL_GetTicksNS();
    Buf b;
    Head h;
    int xr = X_NOTSENT;
    static const int kDlWait[3] = {1000, 3000, 9000};

    memset(r, 0, sizeof(*r));
    memset(&b, 0, sizeof(b));
    r->state = NET_HTTP_RUNNING;
    tok[0] = '\0';
    why[0] = '\0';
    idem = c->idempotent || strcmp(method, "GET") == 0 || strcmp(method, "PUT") == 0 || strcmp(method, "DELETE") == 0;
    if (strcmp(method, "GET") != 0 && strcmp(method, "POST") != 0 && strcmp(method, "PUT") != 0 && strcmp(method, "DELETE") != 0 &&
        strcmp(method, "PATCH") != 0) { /* (part menus12: PATCH /tagteam/me/profile) */
        r->error = NETHTTP_ERR_CONFIG;
        SDL_strlcpy(r->why, "method not allowed", sizeof(r->why));
        goto end;
    }
    if (c->kind != NET_HTTP_API && c->kind != NET_HTTP_DOWNLOAD) {
        r->error = NETHTTP_ERR_CONFIG;
        SDL_strlcpy(r->why, "unknown kind of call", sizeof(r->why));
        goto end;
    }
    if (!build_url(c, url, sizeof(url), r->why, sizeof(r->why))) {
        r->error = NETHTTP_ERR_CONFIG;
        goto end;
    }
    /* the log's name: the label, or the method and the path without its query (a query may hold a signature) */
    if (c->label != NULL && c->label[0] != '\0') {
        SDL_snprintf(logName, sizeof(logName), "%s %s", method, c->label);
    } else {
        const char *q = api ? strchr(c->target, '?') : NULL;
        SDL_snprintf(logName, sizeof(logName), "%s %.*s", method, (int)(q != NULL ? (size_t)(q - c->target) : api ? strlen(c->target) : 4),
                     api ? c->target : "file");
    }
    b.max = c->maxBytes != 0 ? c->maxBytes : api ? API_MAX_DEFAULT : (c->expectBytes != 0 ? c->expectBytes : DL_MAX_DEFAULT);
    b.expect = api ? 0 : c->expectBytes;
    if (b.expect != 0 && b.max < b.expect) {
        b.max = b.expect;
    }
    if (!api && c->maxBytes == 0 && b.max < 4096) {
        b.max = 4096; /* (room for an error's JSON when the file itself is tiny; a 200 must still be expectBytes long) */
    }
    b.ctx = &x;
    hsz = TOKEN_MAX + 200;
    if ((headers = (char *)malloc(hsz)) == NULL) {
        r->error = NETHTTP_ERR_MEMORY;
        goto end;
    }
    for (;;) {
        int wait = 0;
        headers[0] = '\0';
        if (api) {
            SDL_strlcat(headers, "Accept: application/json\r\n", hsz);
        }
        if (c->body != NULL) {
            SDL_strlcat(headers, c->binary ? "Content-Type: application/octet-stream\r\n" : "Content-Type: application/json\r\n", hsz);
        }
        if (api && c->auth) {
            NetHttpTokenGet get;
            const char *k;
            lk();
            get = sTokGet != NULL ? sTokGet : Port_Login_GetAccessToken;
            ulk();
            if (!get(tok, sizeof(tok), 30000, why, sizeof(why)) || tok[0] == '\0') {
                r->error = NETHTTP_ERR_NO_TOKEN;
                SDL_snprintf(r->why, sizeof(r->why), "no session: %s", why);
                goto end;
            }
            for (k = tok; *k != '\0'; k++) { /* (a token is printable ASCII without spaces: nothing else gets into a header) */
                if (*k <= ' ' || *k > '~') {
                    r->error = NETHTTP_ERR_NO_TOKEN;
                    SDL_strlcpy(r->why, "the access token is not well formed", sizeof(r->why));
                    goto end;
                }
            }
            SDL_strlcat(headers, "Authorization: Bearer ", hsz);
            SDL_strlcat(headers, tok, hsz);
            SDL_strlcat(headers, "\r\n", hsz);
        }
        buf_free(&b);
        b.over = 0;
        x.deadlineNs = SDL_GetTicksNS() + (uint64_t)timeoutMs * 1000000ull + 5000000000ull;
        xr = xfer(&x, method, url, headers, c->body, blen, &b, timeoutMs, &h);
        wipe(headers, hsz);
        r->attempts++;
        r->status = h.status;
        if (h.retryAfter >= 0) {
            r->retryAfterSec = h.retryAfter;
        }
        note(&x, r->attempts, wake);
        if (xr == X_CANCEL || cancelled(&x)) {
            r->error = NETHTTP_ERR_CANCELLED;
            SDL_strlcpy(r->why, "cancelled", sizeof(r->why));
            goto end;
        }
        if (xr == X_NOLIB || xr == X_MEMORY) {
            r->error = xr == X_NOLIB ? NETHTTP_ERR_NO_LIBRARY : NETHTTP_ERR_MEMORY;
            SDL_strlcpy(r->why, xr == X_NOLIB ? "no libcurl on this system" : "out of memory", sizeof(r->why));
            goto end;
        }
        if (xr == X_TOOBIG) {
            r->error = NETHTTP_ERR_TOO_BIG;
            SDL_snprintf(r->why, sizeof(r->why), "the answer is larger than %u bytes: cut", (unsigned)b.max);
            goto end;
        }
        if (xr == X_SIZE) {
            r->error = NETHTTP_ERR_SIZE;
            SDL_snprintf(r->why, sizeof(r->why), "the file is not %u bytes long", (unsigned)b.expect);
            goto end;
        }
        if (api) {
            int asleep = xr == X_NOTSENT || (xr == X_NOANSWER && idem) ||
                         (xr == X_ANSWER && (h.status == 502 || h.status == 503 || h.status == 504) && !backend_json(&b, r->code, sizeof(r->code)));
            if (xr == X_NOANSWER && !idem) {
                r->error = NETHTTP_ERR_NO_ANSWER;
                SDL_strlcpy(r->why, "the service took the request but its answer never came: not sent again", sizeof(r->why));
                goto end;
            }
            if (asleep) {
                uint64_t spent = (SDL_GetTicksNS() - t0) / 1000000ull;
                if (budget == 0 || spent + WAKE_STEP_MS > (uint64_t)budget) {
                    if (budget == 0 && xr == X_ANSWER) {
                        break; /* (no waiting asked for: the 5xx is the answer) */
                    }
                    r->error = budget > 0 ? NETHTTP_ERR_ASLEEP : xr == X_NOTSENT ? NETHTTP_ERR_CONNECT : NETHTTP_ERR_NO_ANSWER;
                    if (budget > 0) {
                        SDL_snprintf(r->why, sizeof(r->why), "the online service did not wake up in %d s", budget / 1000);
                    } else {
                        SDL_strlcpy(r->why, xr == X_NOTSENT ? "the online service could not be reached" : "the online service did not answer",
                                    sizeof(r->why));
                    }
                    goto end;
                }
                wake++;
                note(&x, r->attempts, wake);
                if (wake == 1 || wake % 4 == 0) {
                    fprintf(stderr, "bt3: shop-net: %s: the online service does not answer yet (%s; it sleeps when nobody uses it): "
                                    "trying again (attempt %d)\n", logName, xr == X_ANSWER ? "it is starting" : "no answer", wake);
                    fflush(stderr);
                }
                wait = WAKE_STEP_MS;
            } else if (xr == X_ANSWER && h.status == 429 && tries429 < 2) {
                uint64_t spent = (SDL_GetTicksNS() - t0) / 1000000ull;
                int s = h.retryAfter >= 0 ? h.retryAfter : 5;
                s = s < 1 ? 1 : s > RETRY_AFTER_CAP_S ? RETRY_AFTER_CAP_S : s;
                if (spent + (uint64_t)s * 1000u > (uint64_t)(budget > 0 ? budget : 60000)) {
                    break; /* the 429 is the answer */
                }
                tries429++;
                wait = s * 1000;
            } else if (xr == X_ANSWER && h.status == 401 && c->auth && !tried401) {
                char old[TOKEN_MAX];
                NetHttpTokenGet get;
                void (*inv)(void);
                tried401 = 1;
                lk();
                get = sTokGet != NULL ? sTokGet : Port_Login_GetAccessToken;
                inv = sTokInvalidate;
                ulk();
                SDL_strlcpy(old, tok, sizeof(old));
                if (inv != NULL) {
                    inv();
                }
                if (!get(tok, sizeof(tok), 30000, why, sizeof(why)) || (inv == NULL && strcmp(old, tok) == 0)) {
                    wipe(old, sizeof(old));
                    break; /* the 401 is the answer (no other token to try) */
                }
                wipe(old, sizeof(old));
                fprintf(stderr, "bt3: shop-net: %s: 401 with an old access token: renewed, once more\n", logName);
            } else if (xr == X_ANSWER) {
                break;
            } else {
                break;
            }
        } else {
            int again = xr == X_NOTSENT || xr == X_NOANSWER || (xr == X_ANSWER && (h.status >= 500 || h.status == 429));
            if (!again) {
                break;
            }
            if (dlRetries >= 3) {
                if (xr != X_ANSWER) {
                    r->error = xr == X_NOTSENT ? NETHTTP_ERR_CONNECT : NETHTTP_ERR_NO_ANSWER;
                    SDL_strlcpy(r->why, xr == X_NOTSENT ? "the file's server could not be reached" : "the download was cut", sizeof(r->why));
                    goto end;
                }
                break;
            }
            wait = kDlWait[dlRetries++];
            if (xr == X_ANSWER && h.status == 429 && h.retryAfter >= 0) {
                int s = h.retryAfter < 1 ? 1 : h.retryAfter > RETRY_AFTER_CAP_S ? RETRY_AFTER_CAP_S : h.retryAfter;
                wait = s * 1000;
            }
        }
        step = wait;
        if (!nap(&x, step)) {
            r->error = NETHTTP_ERR_CANCELLED;
            SDL_strlcpy(r->why, "cancelled", sizeof(r->why));
            goto end;
        }
    }
    /* an answer */
    r->error = NETHTTP_OK;
    if (h.status >= 300 && h.status < 400) {
        r->error = NETHTTP_ERR_REDIRECT;
        SDL_snprintf(r->why, sizeof(r->why), "a redirect (%d): not followed", h.status);
    } else if (!api && h.status == 200 && b.expect != 0 && b.n != b.expect) {
        r->error = NETHTTP_ERR_SIZE;
        SDL_snprintf(r->why, sizeof(r->why), "the file is %u bytes, not %u", (unsigned)b.n, (unsigned)b.expect);
    }
    if (h.status >= 400 && r->code[0] == '\0') {
        backend_json(&b, r->code, sizeof(r->code));
    }
    if (b.p == NULL) {
        b.p = (char *)calloc(1, 1);
        b.cap = b.p != NULL ? 1 : 0;
    }
    r->body = b.p;
    r->len = b.n;
    b.p = NULL;
end:
    buf_free(&b);
    wipe(tok, sizeof(tok));
    if (headers != NULL) {
        wipe(headers, hsz);
        free(headers);
    }
    r->state = NET_HTTP_DONE;
    r->waking = 0;
    {
        unsigned ms = (unsigned)((SDL_GetTicksNS() - t0) / 1000000ull);
        if (r->error == NETHTTP_OK) {
            fprintf(stderr, "bt3: shop-net: %s -> %d (%llu B, %u ms, %d attempt%s)\n", url[0] != '\0' ? logName : "?", r->status,
                    (unsigned long long)r->len, ms, r->attempts, r->attempts == 1 ? "" : "s");
        } else {
            fprintf(stderr, "bt3: shop-net: %s -> FAILED (%s, status %d, %u ms, %d attempt%s): %s\n", url[0] != '\0' ? logName : "?",
                    err_name(r->error), r->status, ms, r->attempts, r->attempts == 1 ? "" : "s", r->why);
        }
        fflush(stderr);
    }
    wipe(url, sizeof(url));
    return r->error == NETHTTP_OK;
}

/* ---- the queue ---- */

static void job_clear(Job *j) {
    if (j->target != NULL) {
        wipe(j->target, strlen(j->target));
        free(j->target);
    }
    if (j->body != NULL) {
        wipe(j->body, j->call.bodyLen);
        free(j->body);
    }
    NetHttp_ResultFree(&j->res);
    memset(j, 0, sizeof(*j));
}

static int worker(void *arg) {
    (void)arg;
    for (;;) {
        Job *pick = NULL;
        NetHttpCall call;
        NetHttpResult res;
        Ctx x;
        int i, id;
        lk();
        while (!sStop) {
            for (i = 0; i < MAX_JOBS; i++) {
                Job *j = &sJobs[i];
                if (j->id != 0 && j->state == NET_HTTP_QUEUED && !j->cancel &&
                    (pick == NULL || j->call.priority > pick->call.priority || (j->call.priority == pick->call.priority && j->seq < pick->seq))) {
                    pick = j;
                }
            }
            if (pick != NULL) {
                break;
            }
            SDL_WaitCondition(sCv, sM);
        }
        if (sStop) {
            ulk();
            return 0;
        }
        pick->state = NET_HTTP_RUNNING;
        pick->res.state = NET_HTTP_RUNNING;
        call = pick->call;
        id = pick->id;
        ulk();
        x.jobId = id;
        x.deadlineNs = 0;
        run(&x, &call, &res);
        lk();
        pick = job_find(id);
        if (pick == NULL || pick->cancel) {
            NetHttp_ResultFree(&res);
            if (pick != NULL) {
                job_clear(pick);
            }
            ulk();
            continue;
        }
        if (pick->call.done != NULL) {
            void (*done)(void *, NetHttpResult *) = pick->call.done;
            void *user = pick->call.user;
            pick->state = NET_HTTP_DONE;
            ulk();
            done(user, &res); /* (outside the lock: it may submit more) */
            NetHttp_ResultFree(&res);
            lk();
            if ((pick = job_find(id)) != NULL) {
                job_clear(pick);
            }
            ulk();
            continue;
        }
        res.attempts = res.attempts > pick->res.attempts ? res.attempts : pick->res.attempts;
        pick->res = res;
        pick->state = NET_HTTP_DONE;
        ulk();
    }
}

static int start_locked(void) {
    int i;
    if (sStarted) {
        return 1;
    }
    for (i = 0; i < WORKERS; i++) {
        sThr[i] = SDL_CreateThread(worker, "bt3-shopnet", NULL);
        if (sThr[i] == NULL) {
            break;
        }
    }
    sStarted = i > 0;
    return sStarted;
}

int NetHttp_Submit(const NetHttpCall *call, char *why, size_t whySize) {
    Job *j = NULL;
    int i, id = 0;
    size_t blen;
    if (call == NULL || call->target == NULL || (call->kind != NET_HTTP_API && call->kind != NET_HTTP_DOWNLOAD) ||
        (call->method != NULL && strlen(call->method) > 6) || strlen(call->target) >= URL_MAX) {
        setwhy(why, whySize, "not a call");
        return 0;
    }
    blen = call->body != NULL ? (call->bodyLen != 0 ? call->bodyLen : strlen(call->body)) : 0;
    lk();
    if (sStop) {
        ulk();
        setwhy(why, whySize, "stopped");
        return 0;
    }
    for (i = 0; i < MAX_JOBS && j == NULL; i++) {
        if (sJobs[i].id == 0) {
            j = &sJobs[i];
        }
    }
    if (j == NULL || !start_locked()) {
        ulk();
        setwhy(why, whySize, j == NULL ? "64 calls are waiting already" : "no network thread");
        return 0;
    }
    memset(j, 0, sizeof(*j));
    j->call = *call;
    SDL_strlcpy(j->method, call->method != NULL ? call->method : "GET", sizeof(j->method));
    j->call.method = j->method;
    j->target = (char *)malloc(strlen(call->target) + 1);
    if (j->target != NULL) {
        memcpy(j->target, call->target, strlen(call->target) + 1);
    }
    j->call.target = j->target;
    if (call->body != NULL) {
        j->body = (char *)malloc(blen + 1);
        if (j->body != NULL) {
            memcpy(j->body, call->body, blen);
            j->body[blen] = '\0';
        }
    }
    j->call.body = j->body;
    j->call.bodyLen = blen;
    if (call->label != NULL) {
        SDL_strlcpy(j->label, call->label, sizeof(j->label));
        j->call.label = j->label;
    }
    if (j->target == NULL || (call->body != NULL && j->body == NULL)) {
        job_clear(j);
        ulk();
        setwhy(why, whySize, "out of memory");
        return 0;
    }
    id = sNextId++;
    if (sNextId <= 0) {
        sNextId = 1;
    }
    j->id = id;
    j->seq = ++sSeq;
    j->state = NET_HTTP_QUEUED;
    j->res.state = NET_HTTP_QUEUED;
    SDL_BroadcastCondition(sCv);
    ulk();
    return id;
}

int NetHttp_Poll(int id, NetHttpResult *out) {
    Job *j;
    lk();
    j = job_find(id);
    if (j == NULL || j->cancel) {
        ulk();
        if (out != NULL) {
            memset(out, 0, sizeof(*out));
        }
        return 0;
    }
    if (out != NULL) {
        *out = j->res;
        out->state = j->state;
        out->body = NULL;
        out->len = j->state == NET_HTTP_DONE ? j->res.len : 0;
    }
    ulk();
    return 1;
}

int NetHttp_Take(int id, NetHttpResult *out) {
    Job *j;
    lk();
    j = job_find(id);
    if (j == NULL || j->cancel || j->state != NET_HTTP_DONE || j->call.done != NULL) {
        ulk();
        return 0;
    }
    if (out != NULL) {
        *out = j->res;
    } else {
        NetHttp_ResultFree(&j->res);
    }
    j->res.body = NULL;
    j->res.len = 0;
    job_clear(j);
    ulk();
    return 1;
}

void NetHttp_Cancel(int id) {
    Job *j;
    lk();
    j = job_find(id);
    if (j != NULL) {
        if (j->state == NET_HTTP_RUNNING) {
            j->cancel = 1; /* (the thread drops it when it comes back) */
        } else {
            job_clear(j);
        }
    }
    ulk();
}

int NetHttp_Sync(const NetHttpCall *call, NetHttpResult *out) {
    Ctx x;
    if (call == NULL || out == NULL) {
        return 0;
    }
    x.jobId = 0;
    x.deadlineNs = 0;
    return run(&x, call, out);
}

void NetHttp_Shutdown(void) {
    int i;
    lk();
    sStop = 1;
    SDL_BroadcastCondition(sCv);
    ulk();
    for (i = 0; i < WORKERS; i++) {
        if (sThr[i] != NULL) {
            SDL_WaitThread(sThr[i], NULL);
            sThr[i] = NULL;
        }
    }
    lk();
    for (i = 0; i < MAX_JOBS; i++) {
        if (sJobs[i].id != 0) {
            job_clear(&sJobs[i]);
        }
    }
    sStarted = 0;
    sStop = 0;
    ulk();
}

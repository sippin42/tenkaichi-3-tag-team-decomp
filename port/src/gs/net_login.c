/* net_login.c - part 295 (L1 of the online roadmap): THE PLAYER SIGNS IN TO THE TAG TEAM FROM THE GAME, WITHOUT PASTING
 * TOKENS. See net_login.h for the calls; bto-back TAGTEAM_API.md section 4 for the contract (decomp/wt_p273/tools/relay/
 * client/token.mjs is the same flow in Node).
 *
 *  1. POST /tagteam/auth/device/start -> deviceCode (secret, never logged), userCode XXXX-XXXX, verificationUrlBase,
 *     expiresIn, interval. The page's address is BUILT here: the configured site (BT3_WEB_URL, https only but localhost)
 *     + /tagteam/link?code= + the checked code. The service's own origin is used only when it is that site (or its
 *     www. twin). The browser opens it with the system's call (Windows ShellExecuteW; elsewhere xdg-open, started with
 *     its arguments, no shell). Nothing the service sends goes to a shell.
 *  2. POST /tagteam/auth/device/poll every `interval` s (slow_down: the new interval; 429: 5 s more): pending, slow_down,
 *     denied, expired, approved {accountId, nick, accessToken, refreshToken, accessTokenExpiresIn} (given once).
 *  3. The session is saved: <BT3_SAVES or saves>/tagteam_session.dat, written to a temporary file and moved over the old
 *     one (the old one stays until the new one is complete). Windows: DPAPI (CryptProtectData, the Windows user's key,
 *     crypt32.dll loaded at run time); elsewhere: mode 0600. Its contents: the backend's address, the account, the nick,
 *     the refresh token. The access token is kept only in memory.
 *  4. Renewal: POST /tagteam/auth/refresh {refreshToken} when the access token has less than 60 s left. The refresh token
 *     rotates: the new one is saved BEFORE the old one is forgotten. Two copies of the program with windows on one save
 *     folder take turns through a lock file (tagteam_session.lock) and each re-reads the saved session first (the
 *     other may have rotated it), so neither presents a used refresh token (that would revoke the session).
 *  5. POST /tagteam/auth/logout {refreshToken}: the saved session is deleted first, then the service told.
 * The service may be asleep (Render's free plan: 30-60 s to wake up): a request that gets no answer (or a 502/503/504) is
 * tried again every 5 s for up to 150 s, and the state says so (`waking`), in a thread of its own: nothing waits for it
 * but who asks.
 *
 * HTTPS: the system's (WinHTTP on Windows, its certificate checks, no redirects followed, no cookies; elsewhere the
 * system's curl library loaded at run time, as gs/net_match.c and gs/net_relay4.c do). No new library.
 * Never in a log, a file name or the console: the tokens and the device code. Buffers that held them are wiped.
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
#include <wincrypt.h>
#include <direct.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "net_login.h"

#define BACKEND_DEFAULT "https://bto-back.onrender.com" /* (the owner's backend, deployed) */
#define WEB_DEFAULT "https://btleague.org"              /* (BTLeague's site: the page /tagteam/link) */
#define LINK_PATH "/tagteam/link"
#define RETRY_BUDGET_MS 150000 /* the service asleep: tries for this long (one request may wait 90 s itself) */
#define RENEW_MARGIN_NS 60000000000ull
#define USER_ALPHABET "ABCDEFGHJKMNPQRSTUVWXYZ23456789"

static SDL_SpinLock sInitLock;
static SDL_Mutex *sM;
static struct {
    int state, gen, jobRunning, jobGen, waking, browserOpened;
    char userCode[12], url[320], nick[20], account[28];
    uint64_t codeUntilNs, accessUntilNs, renewFailNs;
    char refresh[256];  /* secret */
    char access[4200];  /* secret */
    char error[24], message[320];
    int configured, configOk;
    char base[300], baseOrigin[300], web[300], webHost[260];
    char path[700], lockPath[700];
    SDL_AtomicInt logoutDone;
} L;

void Port_Login_Wipe(void *p, size_t n) {
    volatile unsigned char *q = (volatile unsigned char *)p;
    while (n-- > 0) {
        *q++ = 0;
    }
}

static void lk(void) {
    if (sM == NULL) {
        SDL_LockSpinlock(&sInitLock);
        if (sM == NULL) {
            sM = SDL_CreateMutex();
        }
        SDL_UnlockSpinlock(&sInitLock);
    }
    SDL_LockMutex(sM);
}
static void ulk(void) {
    SDL_UnlockMutex(sM);
}
static uint64_t now_ns(void) {
    return SDL_GetTicksNS();
}
static const char *envs(const char *n) {
    const char *v = getenv(n);
    return v != NULL && v[0] != '\0' ? v : NULL;
}

/* ---- addresses ---- */

/* "https://host[:port][/path]" (http:// only for localhost / 127.0.0.1). origin = scheme://host[:port] (host in lower
   case), path = "" or "/..." without a trailing '/'. 0 = not acceptable. */
static int parse_site(const char *u, int allowPath, char *origin, size_t osz, char *host, size_t hsz, char *path, size_t psz) {
    const char *p = u, *h;
    char hb[260];
    int secure, n = 0, port = 0, k;
    if (u == NULL) {
        return 0;
    }
    if (SDL_strncasecmp(p, "https://", 8) == 0) {
        secure = 1;
        p += 8;
    } else if (SDL_strncasecmp(p, "http://", 7) == 0) {
        secure = 0;
        p += 7;
    } else {
        return 0;
    }
    for (h = p; *p != '\0' && *p != ':' && *p != '/'; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-') || n >= 253) {
            return 0;
        }
        hb[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    hb[n] = '\0';
    if (n == 0 || hb[0] == '.' || hb[0] == '-' || strstr(hb, "..") != NULL) {
        return 0;
    }
    if (*p == ':') {
        for (p++, k = 0; *p >= '0' && *p <= '9' && k < 6; p++, k++) {
            port = port * 10 + (*p - '0');
        }
        if (k == 0 || port < 1 || port > 65535) {
            return 0;
        }
    }
    if (!secure && strcmp(hb, "localhost") != 0 && strcmp(hb, "127.0.0.1") != 0) {
        return 0; /* (plain http only to this machine, for tests) */
    }
    if (*p != '\0') {
        const char *q;
        size_t len;
        if (!allowPath || *p != '/') {
            return 0;
        }
        for (q = p; *q != '\0'; q++) {
            char c = *q;
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '_' || c == '.' || c == '-')) {
                return 0;
            }
        }
        len = strlen(p);
        while (len > 0 && p[len - 1] == '/') {
            len--;
        }
        if (path != NULL) {
            SDL_snprintf(path, psz, "%.*s", (int)len, p);
        }
    } else if (path != NULL) {
        path[0] = '\0';
    }
    if (port != 0) {
        SDL_snprintf(origin, osz, "%s://%s:%d", secure ? "https" : "http", hb, port);
    } else {
        SDL_snprintf(origin, osz, "%s://%s", secure ? "https" : "http", hb);
    }
    if (host != NULL) {
        SDL_strlcpy(host, hb, hsz);
    }
    return 1;
}

static void session_paths(void) {
    const char *root = getenv("BT3_SAVES") != NULL ? getenv("BT3_SAVES") : "saves";
    SDL_snprintf(L.path, sizeof(L.path), "%s/tagteam_session.dat", root);
    SDL_snprintf(L.lockPath, sizeof(L.lockPath), "%s/tagteam_session.lock", root);
#ifdef _WIN32
    _mkdir(root);
#else
    mkdir(root, 0700);
#endif
}

/* (once; under the lock) the addresses and the session file's place: the save folder AS IT IS NOW (the first call),
   so a session's own save folder later (gs/net.c) does not move it. */
static int config(void) {
    if (!L.configured) {
        const char *b = envs("BT3_BACKEND_URL"), *w = envs("BT3_WEB_URL");
        char origin[300], path[300];
        L.configured = 1;
        session_paths();
        L.configOk = 1;
        if (!parse_site(b != NULL ? b : BACKEND_DEFAULT, 1, origin, sizeof(origin), NULL, 0, path, sizeof(path))) {
            fprintf(stderr, "bt3: login: BT3_BACKEND_URL=%s is not an https:// address (http:// only to localhost / 127.0.0.1)\n", b);
            L.configOk = 0;
        } else {
            SDL_strlcpy(L.baseOrigin, origin, sizeof(L.baseOrigin));
            SDL_snprintf(L.base, sizeof(L.base), "%s%s", origin, path);
        }
        if (!parse_site(w != NULL ? w : WEB_DEFAULT, 0, L.web, sizeof(L.web), L.webHost, sizeof(L.webHost), NULL, 0)) {
            fprintf(stderr, "bt3: login: BT3_WEB_URL=%s is not an https:// site without a path (http:// only to localhost / 127.0.0.1)\n", w);
            L.configOk = 0;
        }
    }
    return L.configOk;
}

/* ---- state ---- */

static int busy_now(void) {
    return L.jobRunning && L.jobGen == L.gen;
}

/* (under the lock) an error of job `gen`: kept and logged once. */
static void set_error(int gen, const char *code, const char *fmt, ...) {
    va_list ap;
    if (gen != L.gen) {
        return;
    }
    L.state = PORT_LOGIN_ERROR;
    SDL_strlcpy(L.error, code, sizeof(L.error));
    va_start(ap, fmt);
    SDL_vsnprintf(L.message, sizeof(L.message), fmt, ap);
    va_end(ap);
    L.userCode[0] = L.url[0] = '\0';
    fprintf(stderr, "bt3: login: FAILED (%s): %s\n", L.error, L.message);
    fflush(stderr);
}

static int still(int gen) {
    int ok;
    lk();
    ok = gen == L.gen;
    ulk();
    return ok;
}

/* waits `ms`, back at once when job `gen` is no longer the current one. 0 = given up. */
static int nap(int gen, int ms) {
    while (ms > 0) {
        int step = ms > 100 ? 100 : ms;
        if (!still(gen)) {
            return 0;
        }
        SDL_Delay((Uint32)step);
        ms -= step;
    }
    return still(gen);
}

/* ---- HTTPS ---- */

#ifdef _WIN32
/* One POST of `body` (JSON) to L.base + path. 1 = an answer (its status in *status, its text in out); 0 = none, the
   request never left (no connection); -1 = none, but the request was sent (the service may have acted on it). */
static int http_post(const char *path, const char *body, char *out, size_t size, int *status) {
    char url[700];
    wchar_t wurl[700], host[300], upath[400];
    URL_COMPONENTS uc;
    HINTERNET ses = NULL, con = NULL, req = NULL;
    DWORD got = 0, used = 0, st = 0, len = sizeof(st), opt;
    int ok = 0, sent = 0;

    out[0] = '\0';
    *status = 0;
    SDL_snprintf(url, sizeof(url), "%s%s", L.base, path);
    if (MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 700) == 0) {
        return 0;
    }
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = 300;
    uc.lpszUrlPath = upath;
    uc.dwUrlPathLength = 400;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        return 0;
    }
    ses = WinHttpOpen(L"Tenkaichi3Decomp", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (ses != NULL) {
        WinHttpSetTimeouts(ses, 15000, 20000, 20000, 90000); /* (a sleeping Render holds the request until it is up) */
        opt = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(ses, WINHTTP_OPTION_REDIRECT_POLICY, &opt, sizeof(opt));
        con = WinHttpConnect(ses, host, uc.nPort, 0);
    }
    if (con != NULL) {
        req = WinHttpOpenRequest(con, L"POST", upath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    }
    if (req != NULL) {
        opt = WINHTTP_DISABLE_COOKIES;
        WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &opt, sizeof(opt));
    }
    if (req != NULL &&
        WinHttpSendRequest(req, L"Content-Type: application/json\r\nAccept: application/json\r\n", (DWORD)-1, (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0) &&
        (sent = 1) != 0 && WinHttpReceiveResponse(req, NULL)) {
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &len, WINHTTP_NO_HEADER_INDEX);
        while (used + 1 < size && WinHttpReadData(req, out + used, (DWORD)(size - 1 - used), &got) && got != 0) {
            used += got;
        }
        out[used] = '\0';
        *status = (int)st;
        ok = st != 0;
    }
    if (req != NULL) { WinHttpCloseHandle(req); }
    if (con != NULL) { WinHttpCloseHandle(con); }
    if (ses != NULL) { WinHttpCloseHandle(ses); }
    return ok ? 1 : sent ? -1 : 0;
}
#else
typedef struct {
    char *p;
    size_t n, cap;
} CBuf;
static size_t cb_write(char *p, size_t s, size_t n, void *u) {
    CBuf *b = (CBuf *)u;
    size_t k = s * n, room = b->cap - 1 - b->n;
    memcpy(b->p + b->n, p, k < room ? k : room);
    b->n += k < room ? k : room;
    b->p[b->n] = '\0';
    return k;
}
/* Linux / macOS: the system's curl library (loaded when first needed); the answer into memory (never a file). */
static int http_post(const char *path, const char *body, char *out, size_t size, int *status) {
    typedef void *(*init_fn)(void);
    typedef void *(*append_fn)(void *, const char *);
    typedef void (*freeall_fn)(void *);
    typedef int (*setopt_fn)(void *, int, ...);
    typedef int (*perform_fn)(void *);
    typedef void (*cleanup_fn)(void *);
    typedef int (*getinfo_fn)(void *, int, ...);
    static SDL_SharedObject *lib;
    static int tried;
    static init_fn init;
    static setopt_fn setopt;
    static perform_fn perform;
    static cleanup_fn cleanup;
    static append_fn append;
    static freeall_fn freeall;
    static getinfo_fn getinfo;
    char url[700];
    void *h, *list = NULL;
    CBuf b;
    long code = 0;
    int rc;

    out[0] = '\0';
    *status = 0;
    lk();
    if (!tried) {
        static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so", "libcurl.4.dylib", "libcurl.dylib"};
        size_t i;
        tried = 1;
        for (i = 0; lib == NULL && i < sizeof(names) / sizeof(names[0]); i++) {
            lib = SDL_LoadObject(names[i]);
        }
        if (lib != NULL) {
            init = (init_fn)SDL_LoadFunction(lib, "curl_easy_init");
            setopt = (setopt_fn)SDL_LoadFunction(lib, "curl_easy_setopt");
            perform = (perform_fn)SDL_LoadFunction(lib, "curl_easy_perform");
            cleanup = (cleanup_fn)SDL_LoadFunction(lib, "curl_easy_cleanup");
            append = (append_fn)SDL_LoadFunction(lib, "curl_slist_append");
            freeall = (freeall_fn)SDL_LoadFunction(lib, "curl_slist_free_all");
            getinfo = (getinfo_fn)SDL_LoadFunction(lib, "curl_easy_getinfo");
        }
        if (init == NULL || setopt == NULL || perform == NULL || cleanup == NULL || append == NULL || freeall == NULL || getinfo == NULL) {
            fprintf(stderr, "bt3: login: the system's curl library (libcurl) is not there: the online service cannot be reached\n");
            init = NULL;
        }
    }
    ulk();
    if (init == NULL || (h = init()) == NULL) {
        return 0;
    }
    SDL_snprintf(url, sizeof(url), "%s%s", L.base, path);
    b.p = out;
    b.n = 0;
    b.cap = size;
    setopt(h, 10002 /* CURLOPT_URL */, url);
    setopt(h, 10015 /* CURLOPT_POSTFIELDS */, body);
    list = append(list, "Content-Type: application/json");
    list = append(list, "Accept: application/json");
    setopt(h, 10023 /* CURLOPT_HTTPHEADER */, list);
    setopt(h, 10018 /* CURLOPT_USERAGENT */, "Tenkaichi3Decomp");
    setopt(h, 20011 /* CURLOPT_WRITEFUNCTION */, cb_write);
    setopt(h, 10001 /* CURLOPT_WRITEDATA */, &b);
    setopt(h, 78 /* CURLOPT_CONNECTTIMEOUT */, 20L);
    setopt(h, 13 /* CURLOPT_TIMEOUT */, 90L);
    setopt(h, 99 /* CURLOPT_NOSIGNAL */, 1L);
    rc = perform(h);
    if (rc == 0) {
        getinfo(h, 0x200002 /* CURLINFO_RESPONSE_CODE */, &code);
    }
    cleanup(h);
    freeall(list);
    *status = (int)code;
    if (rc == 0 && code != 0) {
        return 1;
    }
    return rc == 5 || rc == 6 || rc == 7 ? 0 : -1; /* (CURLE_COULDNT_RESOLVE_PROXY / _HOST / _CONNECT: never sent) */
}
#endif

/* POST with the service perhaps asleep: no answer, or 502 / 503 / 504, is tried again every 5 s within RETRY_BUDGET_MS.
   1 = an answer (another status: the caller's); 0 = none in time, or job `gen` given up. `notTwice`: a request that
   went out and got no answer is NOT sent again (-1): the refresh, which the service may have rotated already (sending
   the old refresh token again after 10 s would make it revoke the whole session as a stolen copy). */
static int http_retry2(int gen, const char *path, const char *body, char *out, size_t size, int *status, int notTwice) {
    uint64_t t0 = now_ns();
    int attempt = 0;
    for (;;) {
        int got = http_post(path, body, out, size, status);
        if (got < 0 && notTwice) {
            fprintf(stderr, "bt3: login: the online service took the request but its answer never came (cut, or more than 90 s): not sent again\n");
            return -1;
        }
        got = got > 0;
        if (got && *status != 502 && *status != 503 && *status != 504) {
            lk();
            if (gen == L.gen && L.waking) {
                L.waking = 0;
                fprintf(stderr, "bt3: login: the online service answered\n");
            }
            ulk();
            return 1;
        }
        attempt++;
        lk();
        if (gen == L.gen) {
            L.waking = attempt;
        }
        ulk();
        if (attempt == 1 || attempt % 4 == 0) {
            fprintf(stderr, "bt3: login: the online service does not answer yet (%s; it sleeps when nobody uses it and takes up to a minute to wake "
                            "up): trying again (attempt %d)\n", got ? "it is starting" : "no answer", attempt);
            fflush(stderr);
        }
        if ((now_ns() - t0) / 1000000ull + 5000ull > RETRY_BUDGET_MS || !nap(gen, 5000)) {
            return 0;
        }
    }
}
static int http_retry(int gen, const char *path, const char *body, char *out, size_t size, int *status) {
    return http_retry2(gen, path, body, out, size, status, 0);
}

/* ---- the answers (flat JSON) ---- */

static int jstr(const char *json, const char *key, char *out, size_t size) {
    char pat[48];
    const char *p, *e;
    SDL_snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    p = strstr(json, pat);
    out[0] = '\0';
    if (p == NULL) {
        return 0;
    }
    p += strlen(pat);
    e = strchr(p, '"');
    if (e == NULL || (size_t)(e - p) >= size) {
        return 0;
    }
    memcpy(out, p, (size_t)(e - p));
    out[e - p] = '\0';
    return 1;
}
static long jint(const char *json, const char *key, long def) {
    char pat[48];
    const char *p;
    SDL_snprintf(pat, sizeof(pat), "\"%s\":", key);
    p = strstr(json, pat);
    return p != NULL && p[strlen(pat)] >= '0' && p[strlen(pat)] <= '9' ? strtol(p + strlen(pat), NULL, 10) : def;
}
static int chars_ok(const char *s, const char *extra, size_t lo, size_t hi) {
    size_t n = 0;
    for (; s[n] != '\0'; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(extra, c) != NULL) || c == '\0') {
            return 0;
        }
    }
    return n >= lo && n <= hi;
}
static int hex24(const char *s) {
    int i;
    for (i = 0; i < 24; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) {
            return 0;
        }
    }
    return 1;
}
static int refresh_ok(const char *s) {
    return strlen(s) > 25 && hex24(s) && s[24] == '.' && chars_ok(s + 25, "_-", 20, 200);
}
static int access_ok(const char *s) {
    return chars_ok(s, "._-", 16, 4096);
}
static int nick_ok(const char *s) {
    return chars_ok(s, "_-", 3, 16);
}
/* "abcd efgh", "ABCDEFGH", "ABCD-EFGH" -> "ABCD-EFGH" (8 of the alphabet). 0 = not a code. */
static int user_code(const char *in, char out[12]) {
    int n = 0;
    for (; *in != '\0'; in++) {
        char c = (char)(*in >= 'a' && *in <= 'z' ? *in - 32 : *in);
        if (c == '-' || c == ' ') {
            continue;
        }
        if (n >= 8 || strchr(USER_ALPHABET, c) == NULL) {
            return 0;
        }
        out[n < 4 ? n : n + 1] = c;
        n++;
    }
    if (n != 8) {
        return 0;
    }
    out[4] = '-';
    out[9] = '\0';
    return 1;
}

/* ---- the saved session ---- */

#ifdef _WIN32
typedef BOOL(WINAPI *Protect_fn)(DATA_BLOB *, LPCWSTR, DATA_BLOB *, PVOID, PVOID, DWORD, DATA_BLOB *);
typedef BOOL(WINAPI *Unprotect_fn)(DATA_BLOB *, LPWSTR *, DATA_BLOB *, PVOID, PVOID, DWORD, DATA_BLOB *);
static Protect_fn sProtect;
static Unprotect_fn sUnprotect;
static int dpapi(void) {
    static int tried;
    if (!tried) {
        HMODULE m = LoadLibraryA("crypt32.dll");
        tried = 1;
        if (m != NULL) {
            sProtect = (Protect_fn)(void *)GetProcAddress(m, "CryptProtectData");
            sUnprotect = (Unprotect_fn)(void *)GetProcAddress(m, "CryptUnprotectData");
        }
    }
    return sProtect != NULL && sUnprotect != NULL;
}
static char sEntropy[] = "BT3 Tag Team session v1";
#define FILE_MAGIC "BT3TTSW1"
#else
#define FILE_MAGIC "BT3TTSL1"
#endif

/* (file lock held) writes the session: a temporary file, then moved over the old one. 1 = done. */
static int save_session(const char *account, const char *nick, const char *refresh) {
    char plain[700], tmp[720];
    int ok = 0, n;
    n = SDL_snprintf(plain, sizeof(plain), "backend=%s\naccount=%s\nnick=%s\nrefresh=%s\n", L.base, account, nick, refresh);
    SDL_snprintf(tmp, sizeof(tmp), "%s.new", L.path);
    if (n > 0 && n < (int)sizeof(plain)) {
#ifdef _WIN32
        DATA_BLOB in, ent, outb;
        FILE *fp;
        in.pbData = (BYTE *)plain;
        in.cbData = (DWORD)n;
        ent.pbData = (BYTE *)sEntropy;
        ent.cbData = (DWORD)strlen(sEntropy);
        memset(&outb, 0, sizeof(outb));
        if (dpapi() && sProtect(&in, L"Tenkaichi3Decomp Tag Team session", &ent, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &outb)) {
            fp = fopen(tmp, "wb");
            if (fp != NULL) {
                ok = fwrite(FILE_MAGIC, 1, 8, fp) == 8 && fwrite(outb.pbData, 1, outb.cbData, fp) == outb.cbData;
                ok = fflush(fp) == 0 && ok;
                ok = fclose(fp) == 0 && ok;
            }
            LocalFree(outb.pbData);
            ok = ok && MoveFileExA(tmp, L.path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        } else if (!dpapi()) {
            fprintf(stderr, "bt3: login: Windows' data protection (crypt32.dll) is not there: the session cannot be saved\n");
        }
#else
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) {
            fchmod(fd, 0600);
            ok = write(fd, FILE_MAGIC "\n", 9) == 9 && write(fd, plain, (size_t)n) == n;
            ok = fsync(fd) == 0 && ok;
            ok = close(fd) == 0 && ok;
            ok = ok && rename(tmp, L.path) == 0;
        }
#endif
    }
    if (!ok) {
        remove(tmp);
    }
    Port_Login_Wipe(plain, sizeof(plain));
    return ok;
}

/* (file lock held) reads the session. 1 = read (fields filled, for this backend); 0 = none; -1 = there but unreadable
   (another Windows user's, damaged); -2 = another backend's (left alone). */
static int load_session(char *account, char *nick, char *refresh) {
    unsigned char raw[2048];
    char plain[800], *p, *line, *next;
    size_t n;
    int got = 0, rc = -1;
    FILE *fp = fopen(L.path, "rb");
    char backend[300] = "";

    account[0] = nick[0] = refresh[0] = '\0';
    if (fp == NULL) {
        return 0;
    }
    n = fread(raw, 1, sizeof(raw), fp);
    fclose(fp);
    plain[0] = '\0';
    if (n > 8 && n < sizeof(raw) && memcmp(raw, FILE_MAGIC, 8) == 0) {
#ifdef _WIN32
        DATA_BLOB in, ent, outb;
        in.pbData = raw + 8;
        in.cbData = (DWORD)(n - 8);
        ent.pbData = (BYTE *)sEntropy;
        ent.cbData = (DWORD)strlen(sEntropy);
        memset(&outb, 0, sizeof(outb));
        if (dpapi() && sUnprotect(&in, NULL, &ent, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &outb)) {
            if (outb.cbData < sizeof(plain)) {
                memcpy(plain, outb.pbData, outb.cbData);
                plain[outb.cbData] = '\0';
                got = 1;
            }
            Port_Login_Wipe(outb.pbData, outb.cbData);
            LocalFree(outb.pbData);
        }
#else
        struct stat sb;
        if (n - 9 < sizeof(plain) && raw[8] == '\n') {
            memcpy(plain, raw + 9, n - 9);
            plain[n - 9] = '\0';
            got = 1;
        }
        if (stat(L.path, &sb) == 0 && (sb.st_mode & 077) != 0) {
            chmod(L.path, 0600);
            fprintf(stderr, "bt3: login: the saved session's file could be read by other users: set back to owner only (0600)\n");
        }
#endif
    }
    Port_Login_Wipe(raw, sizeof(raw));
    if (got) {
        for (line = plain; line != NULL && *line != '\0'; line = next) {
            next = strchr(line, '\n');
            if (next != NULL) {
                *next++ = '\0';
            }
            p = strchr(line, '=');
            if (p == NULL) {
                continue;
            }
            *p++ = '\0';
            if (strcmp(line, "backend") == 0) { SDL_strlcpy(backend, p, sizeof(backend)); }
            if (strcmp(line, "account") == 0) { SDL_strlcpy(account, p, 28); }
            if (strcmp(line, "nick") == 0) { SDL_strlcpy(nick, p, 20); }
            if (strcmp(line, "refresh") == 0) { SDL_strlcpy(refresh, p, 256); }
        }
        if (!refresh_ok(refresh) || !nick_ok(nick)) {
            rc = -1;
        } else if (strcmp(backend, L.base) != 0) {
            rc = -2;
        } else {
            rc = 1;
        }
    }
    Port_Login_Wipe(plain, sizeof(plain));
    if (rc != 1) {
        Port_Login_Wipe(refresh, 256);
        if (rc != -2) {
            account[0] = nick[0] = '\0';
        }
    }
    return rc;
}

/* The lock file: two copies of the program (or two jobs) never renew / save / delete at once. */
typedef struct {
#ifdef _WIN32
    HANDLE h;
#else
    int fd;
#endif
} FLock;
static int flock_take(FLock *f, int ms) {
    uint64_t t0 = now_ns();
    for (;;) {
#ifdef _WIN32
        f->h = CreateFileA(L.lockPath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f->h != INVALID_HANDLE_VALUE) {
            return 1;
        }
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED) {
            return 0;
        }
#else
        f->fd = open(L.lockPath, O_RDWR | O_CREAT, 0600);
        if (f->fd < 0) {
            return 0;
        }
        if (flock(f->fd, LOCK_EX | LOCK_NB) == 0) {
            return 1;
        }
        close(f->fd);
#endif
        if ((now_ns() - t0) / 1000000ull > (uint64_t)ms) {
            return 0;
        }
        SDL_Delay(50);
    }
}
static void flock_drop(FLock *f) {
#ifdef _WIN32
    CloseHandle(f->h);
#else
    flock(f->fd, LOCK_UN);
    close(f->fd);
#endif
}

/* ---- the jobs (threads) ---- */

/* (no lock held) takes the tokens of a successful approval / refresh answer into memory, after saving the refresh token.
   1 = in memory (saved or not: *saved). 0 = the answer is not what the contract says. */
static int take_tokens(int gen, const char *answer, int *saved) {
    char access[4200], refresh[256], nick[24], account[32];
    long exp = jint(answer, "accessTokenExpiresIn", 600);
    int ok;
    jstr(answer, "accessToken", access, sizeof(access));
    jstr(answer, "refreshToken", refresh, sizeof(refresh));
    jstr(answer, "nick", nick, sizeof(nick));
    jstr(answer, "accountId", account, sizeof(account));
    ok = access_ok(access) && refresh_ok(refresh) && nick_ok(nick) && strlen(account) == 24 && hex24(account);
    *saved = 0;
    if (ok) {
        *saved = save_session(account, nick, refresh);
        if (!*saved) {
            remove(L.path); /* (an old refresh token left there would be a used one: presenting it revokes the session) */
            fprintf(stderr, "bt3: login: the session could not be saved (%s): it lasts only while the game runs\n", L.path);
        }
        lk();
        if (gen == L.gen) {
            SDL_strlcpy(L.access, access, sizeof(L.access));
            Port_Login_Wipe(L.refresh, sizeof(L.refresh));
            SDL_strlcpy(L.refresh, refresh, sizeof(L.refresh));
            SDL_strlcpy(L.nick, nick, sizeof(L.nick));
            SDL_strlcpy(L.account, account, sizeof(L.account));
            if (exp < 60 || exp > 86400) {
                exp = 600;
            }
            L.accessUntilNs = now_ns() + (uint64_t)exp * 1000000000ull;
            L.state = PORT_LOGIN_SIGNED_IN;
            L.error[0] = L.userCode[0] = L.url[0] = '\0';
            L.waking = 0;
            SDL_snprintf(L.message, sizeof(L.message), "signed in as %s", nick);
        }
        ulk();
    }
    Port_Login_Wipe(access, sizeof(access));
    Port_Login_Wipe(refresh, sizeof(refresh));
    return ok;
}

/* Tells the service to end the session of `refresh` (one try, with the waking retries). */
static void tell_logout(int gen, const char *refresh, int quiet) {
    char body[400], ans[2048];
    int st = 0, got;
    SDL_snprintf(body, sizeof(body), "{\"refreshToken\":\"%s\"}", refresh);
    got = http_retry(gen, "/tagteam/auth/logout", body, ans, sizeof(ans), &st);
    Port_Login_Wipe(body, sizeof(body));
    if (!quiet) {
        if (got && st == 200) {
            fprintf(stderr, "bt3: login: the online service ended the session (%s)\n", strstr(ans, "\"revoked\":0") != NULL ? "it was over already" : "revoked");
        } else {
            fprintf(stderr, "bt3: login: the online service could not be told (%s): the session ends by itself after 7 days unused\n",
                    got ? "it refused" : "no answer");
        }
    }
    Port_Login_Wipe(ans, sizeof(ans));
}

/* (file lock held) one renewal with the saved / known refresh token. 1 = renewed; 0 = no answer (session kept);
   -1 = the session is over (deleted; error set). */
static int renew_locked(int gen) {
    char account[32], nick[24], fileRt[256], rt[256], body[400], ans[8192], code[40];
    int rc, st = 0, saved;

    rc = load_session(account, nick, fileRt);
    lk();
    SDL_strlcpy(rt, L.refresh, sizeof(rt));
    if (rc == 1 && strcmp(fileRt, rt) != 0) {
        SDL_strlcpy(rt, fileRt, sizeof(rt)); /* (another copy of the program renewed it: its newer one) */
        SDL_strlcpy(L.nick, nick, sizeof(L.nick));
    }
    ulk();
    Port_Login_Wipe(fileRt, sizeof(fileRt));
    if (rt[0] == '\0') {
        lk();
        set_error(gen, "revoked", "the session is gone (signed out, maybe by another copy of the game): sign in again");
        ulk();
        return -1;
    }
    SDL_snprintf(body, sizeof(body), "{\"refreshToken\":\"%s\"}", rt);
    rc = http_retry2(gen, "/tagteam/auth/refresh", body, ans, sizeof(ans), &st, 1);
    if (rc != 1) {
        Port_Login_Wipe(body, sizeof(body));
        Port_Login_Wipe(rt, sizeof(rt));
        Port_Login_Wipe(ans, sizeof(ans));
        lk();
        L.renewFailNs = now_ns();
        if (rc < 0) {
            set_error(gen, "network", "the renewal's answer was lost on the way: the saved session is kept, but the service may have renewed it "
                                      "already (then the next start has to sign in again)");
        } else {
            set_error(gen, "network", "the online service did not answer (no internet, or it is down): the session is kept, try again later");
        }
        ulk();
        return 0;
    }
    Port_Login_Wipe(body, sizeof(body));
    jstr(ans, "code", code, sizeof(code));
    if (st == 200) {
        if (!take_tokens(gen, ans, &saved)) {
            lk();
            set_error(gen, "bad_answer", "the online service's answer to the renewal is not as expected (the session is kept)");
            ulk();
            rc = 0;
        } else {
            if (!still(gen)) {
                /* signed out meanwhile: the new session ends too */
                char rt2[256];
                jstr(ans, "refreshToken", rt2, sizeof(rt2));
                remove(L.path);
                tell_logout(gen, rt2, 1);
                Port_Login_Wipe(rt2, sizeof(rt2));
            }
            rc = 1;
        }
    } else if (st == 401 || st == 403 || st == 400) {
        remove(L.path);
        lk();
        Port_Login_Wipe(L.refresh, sizeof(L.refresh));
        Port_Login_Wipe(L.access, sizeof(L.access));
        if (strcmp(code, "refresh_reused") == 0) {
            set_error(gen, "reused", "the session was ended by the service because an old copy of it was used (refresh_reused): sign in again");
        } else if (strcmp(code, "banned") == 0) {
            set_error(gen, "banned", "this Tag Team account is suspended (banned)");
        } else {
            set_error(gen, "revoked", "the session is no longer valid (expired, revoked from the admin panel, or the account was suspended): sign in again");
        }
        ulk();
        rc = -1;
    } else if (st == 429) {
        lk();
        L.renewFailNs = now_ns();
        set_error(gen, "rate_limited", "too many requests to the online service from this address: wait a minute");
        ulk();
        rc = 0;
    } else {
        lk();
        L.renewFailNs = now_ns();
        set_error(gen, st == 404 ? "config" : "server", st == 404 ? "the online service has no Tag Team (HTTP 404: BT3_BACKEND_URL?)" : "the online service failed (HTTP %d): the session is kept", st);
        ulk();
        rc = 0;
    }
    Port_Login_Wipe(ans, sizeof(ans));
    Port_Login_Wipe(rt, sizeof(rt));
    return rc;
}

static void job_end(int gen) {
    lk();
    if (L.jobGen == gen) {
        L.jobRunning = 0;
    }
    ulk();
}

/* The saved session (Resume) or a renewal (TryAccessToken): read it, renew it. */
static int SDLCALL job_renew(void *arg) {
    int gen = (int)(intptr_t)arg;
    FLock f;
    if (!flock_take(&f, 20000)) {
        lk();
        set_error(gen, "storage", "the session's lock file cannot be taken (%s)", L.lockPath);
        ulk();
    } else {
        char account[32], nick[24], rt[256];
        int have, rc;
        lk();
        have = L.refresh[0] != '\0';
        ulk();
        if (!have) { /* the first time: the saved session */
            rc = load_session(account, nick, rt);
            if (rc == 1) {
                lk();
                if (gen == L.gen) {
                    SDL_strlcpy(L.refresh, rt, sizeof(L.refresh));
                    SDL_strlcpy(L.nick, nick, sizeof(L.nick));
                    SDL_strlcpy(L.account, account, sizeof(L.account));
                    L.state = PORT_LOGIN_CHECKING;
                }
                ulk();
                fprintf(stderr, "bt3: login: a saved session of %s: renewing it\n", nick);
            } else {
                lk();
                if (gen == L.gen) {
                    L.state = PORT_LOGIN_NONE;
                    SDL_snprintf(L.message, sizeof(L.message), "%s",
                                 rc == 0    ? "no saved session"
                                 : rc == -2 ? "the saved session is of another online service (BT3_BACKEND_URL): not used"
                                            : "the saved session cannot be read (made by another Windows user, or damaged): sign in again");
                    fprintf(stderr, "bt3: login: %s\n", L.message);
                }
                ulk();
            }
            Port_Login_Wipe(rt, sizeof(rt));
        }
        lk();
        have = L.refresh[0] != '\0' && gen == L.gen;
        ulk();
        if (have && renew_locked(gen) == 1) {
            lk();
            if (gen == L.gen) {
                fprintf(stderr, "bt3: login: signed in as %s (session renewed)\n", L.nick);
            }
            ulk();
        }
        flock_drop(&f);
    }
    fflush(stderr);
    job_end(gen);
    return 0;
}

static void open_browser(int gen, const char *url) {
    const char *hook = envs("BT3_TEST_LOGIN_URLFILE");
    int opened = 0;
    if (hook != NULL) { /* testing: the address is written there, nothing is opened */
        FILE *fp = fopen(hook, "w");
        if (fp != NULL) {
            fprintf(fp, "%s\n", url);
            fclose(fp);
        }
        fprintf(stderr, "bt3: login: (test) the browser is not opened: the address went to BT3_TEST_LOGIN_URLFILE\n");
    } else if (envs("BT3_LOGIN_NOBROWSER") != NULL) {
        fprintf(stderr, "bt3: login: BT3_LOGIN_NOBROWSER: open the address above yourself\n");
    } else {
#ifdef _WIN32
        typedef HINSTANCE(WINAPI * ShellExec_fn)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
        HMODULE m = LoadLibraryA("shell32.dll");
        ShellExec_fn ex = m != NULL ? (ShellExec_fn)(void *)GetProcAddress(m, "ShellExecuteW") : NULL;
        wchar_t w[400];
        if (ex != NULL && MultiByteToWideChar(CP_UTF8, 0, url, -1, w, 400) != 0) {
            opened = (INT_PTR)ex(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL) > 32;
        }
#else
        const char *args[3];
        SDL_Process *p;
#ifdef __APPLE__
        args[0] = "open";
#else
        args[0] = "xdg-open";
#endif
        args[1] = url;
        args[2] = NULL;
        p = SDL_CreateProcess(args, false);
        if (p != NULL) {
            int code = 1;
            SDL_WaitProcess(p, true, &code);
            SDL_DestroyProcess(p);
            opened = code == 0;
        }
#endif
        fprintf(stderr, "bt3: login: %s\n", opened ? "the browser was asked to open the page" : "the browser could not be opened: open the address above yourself");
    }
    lk();
    if (gen == L.gen) {
        L.browserOpened = opened;
    }
    ulk();
}

/* The device flow. */
static int SDLCALL job_device(void *arg) {
    int gen = (int)(intptr_t)arg;
    char ans[8192], deviceCode[160], code[12], raw[40], base[400], origin[300], host[260], body[300], word[40];
    long interval, expires;
    uint64_t until;
    int st = 0;

    deviceCode[0] = '\0';
    fprintf(stderr, "bt3: login: asking the online service (%s) for a sign-in code\n", L.baseOrigin);
    fflush(stderr);
    if (!http_retry(gen, "/tagteam/auth/device/start", "{}", ans, sizeof(ans), &st)) {
        lk();
        set_error(gen, "network", "the online service did not answer in %d s (no internet, or it is down): try again later", RETRY_BUDGET_MS / 1000);
        ulk();
        goto done;
    }
    jstr(ans, "code", word, sizeof(word));
    if (st != 200) {
        lk();
        if (st == 429 && strcmp(word, "too_many_codes") == 0) {
            set_error(gen, "too_many_codes", "there are 5 sign-in codes waiting from this address already: wait 10 minutes (or approve one)");
        } else if (st == 429) {
            set_error(gen, "rate_limited", "too many requests to the online service from this address: wait a minute");
        } else if (st == 404) {
            set_error(gen, "config", "the online service has no Tag Team (HTTP 404: BT3_BACKEND_URL?)");
        } else {
            set_error(gen, "server", "the online service refused the sign-in (HTTP %d)", st);
        }
        ulk();
        goto done;
    }
    jstr(ans, "deviceCode", deviceCode, sizeof(deviceCode));
    jstr(ans, "userCode", raw, sizeof(raw));
    jstr(ans, "verificationUrlBase", base, sizeof(base));
    interval = jint(ans, "interval", 5);
    expires = jint(ans, "expiresIn", 600);
    Port_Login_Wipe(ans, sizeof(ans));
    if (!chars_ok(deviceCode, "_-", 16, 128) || !user_code(raw, code)) {
        lk();
        set_error(gen, "bad_answer", "the online service's answer has no valid code");
        ulk();
        goto done;
    }
    interval = interval < 1 ? 5 : interval > 60 ? 60 : interval;
    expires = expires < 30 ? 30 : expires > 1800 ? 1800 : expires;
    /* the page: the configured site's, or the service's when it is that same site (or its www. twin) */
    {
        const char *use = L.web;
        size_t bl = strlen(base), ll = strlen(LINK_PATH);
        if (bl > ll && strcmp(base + bl - ll, LINK_PATH) == 0) {
            base[bl - ll] = '\0';
            if (parse_site(base, 0, origin, sizeof(origin), host, sizeof(host), NULL, 0)) {
                if (strcmp(origin, L.web) == 0 ||
                    (strncmp(origin, L.web, 8) == 0 && ((strncmp(host, "www.", 4) == 0 && strcmp(host + 4, L.webHost) == 0) ||
                                                        (strncmp(L.webHost, "www.", 4) == 0 && strcmp(L.webHost + 4, host) == 0)))) {
                    use = origin;
                } else {
                    fprintf(stderr, "bt3: login: the online service names another site for the page (%s): the configured one is used (%s; BT3_WEB_URL)\n", origin, L.web);
                }
            }
        }
        lk();
        if (gen == L.gen) {
            SDL_strlcpy(L.userCode, code, sizeof(L.userCode));
            SDL_snprintf(L.url, sizeof(L.url), "%s%s?code=%s", use, LINK_PATH, code);
            L.codeUntilNs = now_ns() + (uint64_t)expires * 1000000000ull;
            L.state = PORT_LOGIN_WAITING;
            L.browserOpened = 0;
            fprintf(stderr, "bt3: login: ==============================================================\n");
            fprintf(stderr, "bt3: login: CODE: %s   (valid %ld minutes)\n", code, expires / 60);
            fprintf(stderr, "bt3: login: open %s and approve it with your Tag Team (Google) account\n", L.url);
            fprintf(stderr, "bt3: login: ==============================================================\n");
            fflush(stderr);
            SDL_strlcpy(base, L.url, sizeof(base));
        }
        ulk();
    }
    if (!still(gen)) {
        goto done;
    }
    open_browser(gen, base);
    until = now_ns() + (uint64_t)expires * 1000000000ull;
    SDL_snprintf(body, sizeof(body), "{\"deviceCode\":\"%s\"}", deviceCode);
    for (;;) {
        if (!nap(gen, (int)interval * 1000)) {
            goto done;
        }
        if (now_ns() > until) {
            lk();
            set_error(gen, "expired", "the code %s expired before it was approved: ask for a new one", code);
            ulk();
            goto done;
        }
        if (!http_retry(gen, "/tagteam/auth/device/poll", body, ans, sizeof(ans), &st)) {
            if (!still(gen)) {
                goto done;
            }
            continue; /* (no answer for a long while: keep asking until the code expires) */
        }
        jstr(ans, "status", word, sizeof(word));
        if (st == 429) {
            interval += 5;
        } else if (st != 200) {
            lk();
            set_error(gen, st == 404 ? "config" : "server", "the online service failed while waiting for the approval (HTTP %d)", st);
            ulk();
            goto done;
        } else if (strcmp(word, "pending") == 0) {
            long i = jint(ans, "interval", interval);
            interval = i > interval && i <= 60 ? i : interval;
        } else if (strcmp(word, "slow_down") == 0) {
            long i = jint(ans, "interval", interval + 5);
            interval = i > interval && i <= 60 ? i : interval + 5;
        } else if (strcmp(word, "denied") == 0) {
            lk();
            set_error(gen, "denied", "the sign-in was refused on the page (or the account is suspended)");
            ulk();
            goto done;
        } else if (strcmp(word, "expired") == 0) {
            lk();
            set_error(gen, "expired", "the code %s is no longer valid (expired, or its approval was already taken): ask for a new one", code);
            ulk();
            goto done;
        } else if (strcmp(word, "approved") == 0) {
            int saved = 0;
            if (!still(gen)) {
                goto done; /* (cancelled at the last moment: the session is not taken) */
            }
            {
                FLock f;
                int locked = flock_take(&f, 20000);
                int ok = take_tokens(gen, ans, &saved);
                if (locked) {
                    flock_drop(&f);
                }
                lk();
                if (!ok) {
                    set_error(gen, "bad_answer", "the online service's approval is not as expected");
                } else if (gen == L.gen) {
                    fprintf(stderr, "bt3: login: signed in as %s%s\n", L.nick, saved ? " (session saved for the next start)" : "");
                }
                ulk();
            }
            goto done;
        } else {
            lk();
            set_error(gen, "bad_answer", "the online service's answer while waiting is not as expected (HTTP %d)", st);
            ulk();
            goto done;
        }
    }
done:
    Port_Login_Wipe(ans, sizeof(ans));
    Port_Login_Wipe(deviceCode, sizeof(deviceCode));
    Port_Login_Wipe(body, sizeof(body));
    fflush(stderr);
    job_end(gen);
    return 0;
}

static int SDLCALL job_logout(void *arg) {
    char *rt = (char *)arg;
    FLock f;
    int locked = flock_take(&f, 90000);
    remove(L.path);
    if (locked) {
        flock_drop(&f);
    }
    fprintf(stderr, "bt3: login: signed out on this PC (the saved session was deleted)\n");
    if (rt[0] != '\0') {
        tell_logout(-1, rt, 0);
    }
    Port_Login_Wipe(rt, 256);
    SDL_free(rt);
    fflush(stderr);
    SDL_SetAtomicInt(&L.logoutDone, 1);
    return 0;
}

/* ---- the calls ---- */

static int spawn(SDL_ThreadFunction fn, int gen) {
    SDL_Thread *t;
    L.jobRunning = 1;
    L.jobGen = gen;
    t = SDL_CreateThread(fn, "login", (void *)(intptr_t)gen);
    if (t == NULL) {
        L.jobRunning = 0;
        return 0;
    }
    SDL_DetachThread(t);
    return 1;
}

/* (part 297, the owner: "alguna forma de poder ir a https://www.btleague.org/tagteam ... usando cuadrado") the Tag Team's site:
   the configured site (the same one the sign-in page is built from: BT3_WEB_URL, default https://btleague.org; https only,
   http only to localhost / 127.0.0.1 for tests) + "/tagteam", fixed here: nothing from a server goes into it. Opened as the
   sign-in's page is (ShellExecuteW / xdg-open with its arguments, no shell; BT3_TEST_LOGIN_URLFILE / BT3_LOGIN_NOBROWSER as
   there), on a thread of its own: the menu never waits. */
static char sSiteUrl[360];
static int SDLCALL job_site(void *arg) {
    (void)arg;
    open_browser(-1, sSiteUrl); /* (gen -1: not the sign-in's) */
    return 0;
}

int Port_Login_OpenSite(void) {
    SDL_Thread *t;
    int ok;
    lk();
    ok = config();
    if (ok) {
        SDL_snprintf(sSiteUrl, sizeof(sSiteUrl), "%s/tagteam", L.web);
    }
    ulk();
    if (!ok) {
        fprintf(stderr, "bt3: login: the Tag Team's site cannot be opened: BT3_WEB_URL is not an acceptable site\n");
        return 0;
    }
    fprintf(stderr, "bt3: login: opening the Tag Team's site: %s\n", sSiteUrl);
    t = SDL_CreateThread(job_site, "ttsite", NULL);
    if (t == NULL) {
        return 0;
    }
    SDL_DetachThread(t);
    return 1;
}

int Port_Login_Allowed(void) {
    const char *g = getenv("BT3_GS");
    return g == NULL || strcmp(g, "none") != 0;
}

void Port_Login_Status(PortLoginStatus *out) {
    lk();
    memset(out, 0, sizeof(*out));
    out->state = L.state;
    out->busy = busy_now();
    SDL_strlcpy(out->userCode, L.userCode, sizeof(out->userCode));
    SDL_strlcpy(out->url, L.url, sizeof(out->url));
    if (L.state == PORT_LOGIN_WAITING) {
        uint64_t n = now_ns();
        out->secondsLeft = L.codeUntilNs > n ? (int)((L.codeUntilNs - n) / 1000000000ull) : 0;
    }
    out->browserOpened = L.browserOpened;
    SDL_strlcpy(out->nick, L.nick, sizeof(out->nick));
    out->waking = L.waking;
    SDL_strlcpy(out->error, L.error, sizeof(out->error));
    SDL_strlcpy(out->message, L.message, sizeof(out->message));
    ulk();
}

static int begin(int device) {
    int ok = 0;
    lk();
    if (!config()) {
        L.state = PORT_LOGIN_ERROR;
        SDL_strlcpy(L.error, "config", sizeof(L.error));
        SDL_strlcpy(L.message, "BT3_BACKEND_URL / BT3_WEB_URL are not acceptable addresses", sizeof(L.message));
    } else if (!Port_Login_Allowed()) {
        L.state = PORT_LOGIN_ERROR;
        SDL_strlcpy(L.error, "headless", sizeof(L.error));
        SDL_strlcpy(L.message, "a copy without a window does not sign in (BT3_TT_TOKEN gives it a token)", sizeof(L.message));
        fprintf(stderr, "bt3: login: %s\n", L.message);
    } else if (!busy_now()) {
        L.gen++;
        L.waking = 0;
        L.error[0] = L.message[0] = L.userCode[0] = L.url[0] = '\0';
        if (device) {
            L.state = PORT_LOGIN_STARTING;
            ok = spawn(job_device, L.gen);
        } else {
            L.state = L.refresh[0] != '\0' ? L.state : PORT_LOGIN_CHECKING;
            ok = spawn(job_renew, L.gen);
        }
    }
    ulk();
    return ok;
}

int Port_Login_Resume(void) {
    return begin(0);
}

int Port_Login_Start(void) {
    return begin(1);
}

void Port_Login_Cancel(void) {
    lk();
    if (L.state == PORT_LOGIN_STARTING || L.state == PORT_LOGIN_WAITING) {
        L.gen++;
        L.state = PORT_LOGIN_NONE;
        L.userCode[0] = L.url[0] = '\0';
        L.waking = 0;
        SDL_strlcpy(L.message, "sign-in cancelled", sizeof(L.message));
        fprintf(stderr, "bt3: login: sign-in cancelled\n");
    }
    ulk();
}

int Port_Login_Logout(void) {
    char *rt = (char *)SDL_calloc(1, 256);
    SDL_Thread *t;
    if (rt == NULL) {
        return 0;
    }
    lk();
    config();
    L.gen++; /* (any job under way is ignored from now on) */
    SDL_strlcpy(rt, L.refresh, 256);
    if (rt[0] == '\0') { /* (not loaded in this run: the saved one) */
        char account[32], nick[24];
        if (load_session(account, nick, rt) != 1) {
            rt[0] = '\0';
        }
    }
    Port_Login_Wipe(L.refresh, sizeof(L.refresh));
    Port_Login_Wipe(L.access, sizeof(L.access));
    L.accessUntilNs = 0;
    L.nick[0] = L.account[0] = L.userCode[0] = L.url[0] = L.error[0] = '\0';
    L.state = PORT_LOGIN_NONE;
    SDL_strlcpy(L.message, "signed out", sizeof(L.message));
    SDL_SetAtomicInt(&L.logoutDone, 0);
    ulk();
    t = SDL_CreateThread(job_logout, "logout", rt);
    if (t == NULL) {
        Port_Login_Wipe(rt, 256);
        SDL_free(rt);
        return 0;
    }
    SDL_DetachThread(t);
    return 1;
}

int Port_Login_TryAccessToken(char *out, size_t size) {
    int ok = 0, kick = 0;
    lk();
    if (L.state == PORT_LOGIN_SIGNED_IN && L.access[0] != '\0' && L.accessUntilNs > now_ns() + RENEW_MARGIN_NS && strlen(L.access) < size) {
        SDL_strlcpy(out, L.access, size);
        ok = 1;
    } else if (L.refresh[0] != '\0' && !busy_now() && (L.renewFailNs == 0 || now_ns() - L.renewFailNs > 15000000000ull)) {
        kick = 1;
    }
    ulk();
    if (kick) {
        Port_Login_Resume();
    }
    return ok;
}

int Port_Login_GetAccessToken(char *out, size_t size, int timeoutMs, char *why, size_t whySize) {
    uint64_t t0 = now_ns();
    if (why != NULL && whySize > 0) {
        why[0] = '\0';
    }
    for (;;) {
        PortLoginStatus st;
        if (Port_Login_TryAccessToken(out, size)) {
            return 1;
        }
        Port_Login_Status(&st);
        if (!st.busy && st.state != PORT_LOGIN_SIGNED_IN && st.state != PORT_LOGIN_CHECKING) {
            if (why != NULL) {
                SDL_strlcpy(why, st.state == PORT_LOGIN_NONE ? "not signed in" : st.message, whySize);
            }
            return 0;
        }
        if ((now_ns() - t0) / 1000000ull > (uint64_t)timeoutMs) {
            if (why != NULL) {
                SDL_strlcpy(why, "the online service did not answer in time", whySize);
            }
            return 0;
        }
        SDL_Delay(50);
    }
}

/* ---- the meeting point (gs/net_relay4.c, part 289 D3) without BT3_TT_TOKEN ---- */

int Port_Login_ForRelay(char *out, size_t size, void (*wait)(const char *banner)) {
    PortLoginStatus st;
    char banner[200];
    int started = 0;
    if (!Port_Login_Allowed()) {
        fprintf(stderr, "bt3: login: this copy has no window (BT3_GS=none): it does not sign in (it would use and renew the window copy's saved "
                        "session); give it BT3_TT_TOKEN\n");
        return 0;
    }
    Port_Login_Resume();
    for (;;) {
        Port_Login_Status(&st);
        if (st.state == PORT_LOGIN_SIGNED_IN && Port_Login_TryAccessToken(out, size)) {
            fprintf(stderr, "bt3: login: the meeting point gets the Tag Team session of %s (a fresh access token; it is not logged)\n", st.nick);
            fflush(stderr);
            return 1;
        }
        if (!st.busy) {
            if (st.state == PORT_LOGIN_NONE || (st.state == PORT_LOGIN_ERROR && (strcmp(st.error, "revoked") == 0 || strcmp(st.error, "reused") == 0))) {
                if (started) {
                    return 0; /* (cancelled) */
                }
                fprintf(stderr, "bt3: login: no Tag Team session on this PC yet: signing in (the browser opens the page; approve the code there)\n");
                Port_Login_Start();
                started = 1;
                continue;
            }
            if (st.state == PORT_LOGIN_ERROR) {
                return 0; /* (logged by the job) */
            }
        }
        if (st.state == PORT_LOGIN_WAITING) {
            SDL_snprintf(banner, sizeof(banner), "Tag Team sign-in: approve the code %s on the page that opened (%d:%02d left)", st.userCode, st.secondsLeft / 60,
                         st.secondsLeft % 60);
        } else if (st.waking > 0) {
            SDL_snprintf(banner, sizeof(banner), "Waking up the online service... (attempt %d)", st.waking);
        } else {
            SDL_snprintf(banner, sizeof(banner), "Signing in to the online service...");
        }
        wait(banner);
    }
}

/* ---- BT3_LOGIN: the program only signs in / checks / signs out ---- */

static int wait_job(int printCode) {
    PortLoginStatus st;
    int said = 0, lastTold = -1;
    for (;;) {
        Port_Login_Status(&st);
        if (!st.busy) {
            return st.state;
        }
        if (printCode && st.state == PORT_LOGIN_WAITING) {
            if (!said) {
                said = 1;
                lastTold = st.secondsLeft;
            } else if (lastTold - st.secondsLeft >= 30) {
                lastTold = st.secondsLeft;
                fprintf(stderr, "bt3: login: waiting for the approval of %s (%d:%02d left)\n", st.userCode, st.secondsLeft / 60, st.secondsLeft % 60);
                fflush(stderr);
            }
        }
        SDL_Delay(100);
    }
}

int Port_Login_Tool(void) {
    const char *what = getenv("BT3_LOGIN") != NULL ? getenv("BT3_LOGIN") : "login";
    PortLoginStatus st;
    int state;
    lk();
    if (!config()) {
        ulk();
        return 2;
    }
    ulk();
    fprintf(stderr, "bt3: login: online service %s, sign-in page %s%s, session file %s\n", L.baseOrigin, L.web, LINK_PATH, L.path);
    if (strcmp(what, "logout") == 0) {
        Port_Login_Logout();
        while (!SDL_GetAtomicInt(&L.logoutDone)) {
            SDL_Delay(50);
        }
        fprintf(stderr, "bt3: login: signed out\n");
        return 0;
    }
    Port_Login_Resume();
    state = wait_job(0);
    Port_Login_Status(&st);
    if (state == PORT_LOGIN_SIGNED_IN) {
        fprintf(stderr, "bt3: login: SIGNED IN AS %s (the saved session: nothing to approve)\n", st.nick);
        return 0;
    }
    if (strcmp(what, "status") == 0) {
        fprintf(stderr, "bt3: login: %s\n", state == PORT_LOGIN_NONE ? "NOT SIGNED IN" : "THE SAVED SESSION COULD NOT BE USED");
        return state == PORT_LOGIN_ERROR && strcmp(st.error, "network") == 0 ? 3 : 2;
    }
    if (state == PORT_LOGIN_ERROR && strcmp(st.error, "revoked") != 0 && strcmp(st.error, "reused") != 0) {
        return strcmp(st.error, "network") == 0 ? 3 : 2; /* (no answer, banned...: a new sign-in would not help) */
    }
    if (!Port_Login_Start()) {
        return 2;
    }
    state = wait_job(1);
    Port_Login_Status(&st);
    if (state == PORT_LOGIN_SIGNED_IN) {
        fprintf(stderr, "bt3: login: SIGNED IN AS %s\n", st.nick);
        return 0;
    }
    return strcmp(st.error, "network") == 0 ? 3 : 2;
}

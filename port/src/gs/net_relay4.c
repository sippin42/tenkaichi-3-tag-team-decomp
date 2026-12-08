/* net_relay4.c - part 289 (D3 of decomp/tagteam_pc_port/DIRECT_CONNECTION_RECON.md, its "Parte 289"): THE SESSION OF 4
 * BETWEEN PCS OVER THE INTERNET, MET AT THE TAG TEAM'S OWN MEETING POINT, WITH NAT PUNCHING.
 *
 * The meeting point is the Cloudflare Worker "tagteam-relay" (decomp/wt_p273/tools/relay: PROTOCOL.md, protocol p:1). It
 * carries no game traffic: it gives the 4 copies a 5-character lobby code, their slots (the creator is slot 0), a session
 * key, each other's addresses and a common instant to punch; the copies then talk straight to each other by UDP (the mesh
 * of parts 186 / 272 / 277, unchanged), and at the end of each fight every copy tells it the result, which it checks and
 * passes on to BTLeague.
 *
 * Asked for with BT3_NET_PEERS=4 + BT3_NET_SESSION=1 + BT3_LOBBY=create | join:<code> (+ BT3_TT_TOKEN, the player's Tag
 * Team session token, for test copies; without it, part 295: the game's own sign-in, gs/net_login.c; BT3_RELAY_URL another meeting point, default below; BT3_STUN_SERVERS=host:port[,host:port] the STUN
 * servers to ask, by default Cloudflare's (stun.cloudflare.com:3478 and :53; set and empty: none); BT3_NET_PORT this copy's UDP port, default any). Without them nothing here runs.
 *
 *  1. The control channel: a WebSocket (text JSON, one message a frame) to the Worker. Windows: the system's WinHTTP
 *     (its WebSocket calls, Windows 8 on, loaded at run time; TLS and its certificate checked by Windows). Linux: the
 *     system's curl library (as gs/net_match.c: loaded at run time; CONNECT_ONLY does the TCP / TLS connection, checked
 *     certificate) with the WebSocket handshake and frames (RFC 6455) written here. No new library.
 *  2. hello (game version, gameplay fingerprint = T_FPRINT's, token) -> welcome (code, slot) -> ready (candidates: this
 *     machine's local-network address, and the public one the STUN servers saw; with two servers a symmetric NAT is
 *     found: their two answers differ) -> start (slot, session key, sid32, the others' candidates, T0 in t0In ms) ->
 *     punching from T0 (signed packets, T_MESH_PUNCH, every 50 ms to every candidate of the 3 others) -> each link's
 *     address = the one its packets came from (the lower slot chooses, the higher follows: both ends keep the same pair)
 *     -> links (direct ok / RTT p50 / loss, or failed; part turn4: the TURN way too) -> route -> the mesh runs on those addresses.
 *  3. Each link's packets are signed: sid32 + an 8-byte keyed BLAKE2b (Monocypher, already in the game) of the packet with
 *     the session's key, so a packet of another session or a forged one is never taken as a peer's. The mesh's own
 *     packets stay as they were (signing them is D1).
 *  4. A second each way per link (Relay4_Tick, during the whole session): a signed punch packet that the other copy echoes
 *     (keeps the NAT's mapping open, and gives the round trip and the loss of each link for the result).
 *  5. At the end of each fight (60 live blanks after the game closed it, as the summary of part 276): slot 0 tells the
 *     fight's start ("fight"), every copy its result ("result": the same `r` on the 4, its links apart); when the program
 *     ends slot 0 closes the session, another copy leaves it.
 *
 * Never in a log: the token, the session key, the rejoin secret. Addresses are logged as the mesh's (D6 will hide them).
 * Nothing here is the game's state (host memory only; the game's state is read, never written). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
#endif
#include "../../third_party/monocypher/monocypher.h"
#include "../port_release.h"
#include "net_relay4.h"
#include "net_relay.h" /* (part turn4: the TURN client) */
#include "net_login.h"
#include "net_cosm.h"
#include "net_chat.h" /* (part chat13) */
#include "net_sign.h" /* (part antitrampas14: Sign_Sha256 for the hashed PC id) */
#include "net_tv.h" /* (part tv15) */
extern void NetTv_TestSave(int n);

#define RELAY_URL_DEFAULT "https://tagteam-relay.stunninvvs42.workers.dev" /* (the owner's Worker, ONLINE_DECISIONS 2026-11-26) */
#define STUN_DEFAULT "stun.cloudflare.com:3478,stun.cloudflare.com:53" /* (the code lobby's default, the owner's decision of 2026-11-26) */
#define MAGIC4 0x4E335442u /* "BT3N", the mesh's */
enum { PUNCH_LEN = 36, PUNCH_SIGNED = 28, MAX_CANDS = 8, RTT_RING = 256 };
enum { F_REQ = 1, F_ECHO = 2, F_HEARD = 4, F_NOM = 8, F_NOMOK = 16 };
#define CONNECT_LIMIT_NS 25000000000ull /* from "start" to the 3 links decided (the recon's ~25 s) */
#define ROUND_NS 5000000000ull          /* a punching round: ~5 s of packets every 50 ms */
#define LOBBY_LIMIT_NS 960000000000ull   /* the lobby (the Worker closes it at 15 min) */

extern void Port_UiBanner(const char *text, int ms); /* ui.cpp */
extern void Gs_HoldFrame(void);                      /* gs_draw.c */
extern int gPortResim;                               /* gs/state.c */
extern unsigned Port_NetSessionGoneAt(int slot);     /* gs/net.c (part 266): the blank slot k left at, 0 still here */

static uint64_t now_ns(void) {
    return SDL_GetTicksNS();
}
static uint32_t now_ms32(void) {
    return (uint32_t)(SDL_GetTicksNS() / 1000000ull);
}
static const char *envs(const char *name) {
    const char *v = getenv(name);
    return v != NULL && v[0] != '\0' ? v : NULL;
}
static void addr_text(const struct sockaddr_in *a, char *out, size_t size) {
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, (void *)&a->sin_addr, ip, sizeof(ip));
    SDL_snprintf(out, size, "%s:%u", ip, (unsigned)ntohs(a->sin_port));
}
static int same_addr4(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}
/* RFC 1918 + link-local + carrier-grade NAT (what the Worker calls private); loopback and 0.x are neither */
static int ip_private(uint32_t hostOrder) {
    uint32_t a = hostOrder >> 24, b = hostOrder >> 16 & 0xFF;
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254) || (a == 100 && b >= 64 && b <= 127);
}
static int ip_public(uint32_t hostOrder) {
    uint32_t a = hostOrder >> 24;
    return !ip_private(hostOrder) && a != 0 && a != 127 && a < 224;
}

/* (part 297) 1 while a lobby opened by the online menu (Relay4_MenuOpen) is up or its session runs: the meeting point
   is the menu's, not the environment's (BT3_LOBBY) */
static volatile int sMenu;
/* (part R4) 1 while the menu's lobby is a matchmaker's room (Relay4_MenuOpenMatch): its url and one-use pass came from
   the Hub (gs/net_hub.c Port_Hub_MatchTicket); the pass is wiped once the hello is made */
static volatile int sMenuMm;
static char sMenuMmPath[80];
static char sMenuMmPass[40];

int Relay4_Wanted(void) {
    static int wanted = -1;
    if (wanted < 0) {
        const char *p = getenv("BT3_NET_PEERS"), *l = getenv("BT3_LOBBY");
        wanted = p != NULL && atoi(p) == 4 && l != NULL && (strcmp(l, "create") == 0 || strncmp(l, "join:", 5) == 0);
    }
    return sMenu || wanted;
}

/* ================================================================================================================
 * A small JSON reader (the Worker's messages): tokens in order, each container followed by its contents.
 * ================================================================================================================ */
enum { J_OBJ = 1, J_ARR, J_STR, J_NUM, J_LIT };
typedef struct { int type, start, end, next; } JTok;
typedef struct { const char *s; int n, at, count, max; JTok *t; } JParse;
/* (part T4) 4096 tokens (64 KB, the WebSocket thread's one array): a "cosmetics" message of the Worker is < 32 KB and has up
   to ~3 600 tokens (64 items with short local addresses and their character lists; measured by tools/relay
   test/c1b.test.mjs); a "start" with the awards' rules (part C-T) < 768. A "cosmetics" message beyond it still goes to the
   cosmetics manager (its own reader: 8192 tokens, 40 KB); anything else is logged as not understood (as before). */
enum { JTOKS = 4096 };

static void j_ws(JParse *p) {
    while (p->at < p->n && (p->s[p->at] == ' ' || p->s[p->at] == '\t' || p->s[p->at] == '\n' || p->s[p->at] == '\r')) {
        p->at++;
    }
}
static int j_val(JParse *p, int depth) {
    int i;
    char c;
    j_ws(p);
    if (p->at >= p->n || p->count >= p->max || depth > 12) {
        return -1;
    }
    i = p->count++;
    c = p->s[p->at];
    p->t[i].start = p->at;
    if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        p->t[i].type = c == '{' ? J_OBJ : J_ARR;
        p->at++;
        j_ws(p);
        if (p->at < p->n && p->s[p->at] == close) {
            p->at++;
        } else {
            for (;;) {
                if (c == '{') {
                    j_ws(p);
                    if (p->at >= p->n || p->s[p->at] != '"' || j_val(p, depth + 1) < 0) {
                        return -1;
                    }
                    j_ws(p);
                    if (p->at >= p->n || p->s[p->at] != ':') {
                        return -1;
                    }
                    p->at++;
                }
                if (j_val(p, depth + 1) < 0) {
                    return -1;
                }
                j_ws(p);
                if (p->at < p->n && p->s[p->at] == ',') {
                    p->at++;
                    continue;
                }
                if (p->at < p->n && p->s[p->at] == close) {
                    p->at++;
                    break;
                }
                return -1;
            }
        }
    } else if (c == '"') {
        p->t[i].type = J_STR;
        p->at++;
        p->t[i].start = p->at;
        while (p->at < p->n && p->s[p->at] != '"') {
            p->at += p->s[p->at] == '\\' ? 2 : 1;
        }
        if (p->at >= p->n) {
            return -1;
        }
        p->t[i].end = p->at++;
        p->t[i].next = p->count;
        return i;
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        p->t[i].type = J_NUM;
        while (p->at < p->n && strchr("+-.eE0123456789", p->s[p->at]) != NULL) {
            p->at++;
        }
    } else if (c == 't' || c == 'f' || c == 'n') {
        p->t[i].type = J_LIT;
        while (p->at < p->n && p->s[p->at] >= 'a' && p->s[p->at] <= 'z') {
            p->at++;
        }
    } else {
        return -1;
    }
    p->t[i].end = p->at;
    p->t[i].next = p->count;
    return i;
}
static int j_parse(const char *s, int n, JTok *t, int max) {
    JParse p = {s, n, 0, 0, max, t};
    return j_val(&p, 0) == 0 ? p.count : -1;
}
/* The value of `key` in object `obj`, -1 if none. */
static int j_get(const char *s, const JTok *t, int obj, const char *key) {
    int i, kl = (int)strlen(key);
    if (obj < 0 || t[obj].type != J_OBJ) {
        return -1;
    }
    for (i = obj + 1; i < t[obj].next;) {
        int v = i + 1;
        if (t[i].type == J_STR && t[i].end - t[i].start == kl && memcmp(s + t[i].start, key, (size_t)kl) == 0) {
            return v;
        }
        i = t[v].next;
    }
    return -1;
}
static int j_len(const JTok *t, int arr) {
    int i, n = 0;
    if (arr < 0 || t[arr].type != J_ARR) {
        return 0;
    }
    for (i = arr + 1; i < t[arr].next; i = t[i].next) {
        n++;
    }
    return n;
}
static int j_at(const JTok *t, int arr, int k) {
    int i;
    if (arr < 0 || t[arr].type != J_ARR) {
        return -1;
    }
    for (i = arr + 1; i < t[arr].next && k > 0; i = t[i].next) {
        k--;
    }
    return i < t[arr].next ? i : -1;
}
/* A string's text (escapes undone; a \u beyond ASCII becomes '?'), 1 if it is a string. */
static int j_str(const char *s, const JTok *t, int i, char *out, size_t size) {
    size_t o = 0;
    int k;
    if (size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (i < 0 || t[i].type != J_STR) {
        return 0;
    }
    for (k = t[i].start; k < t[i].end && o + 1 < size; k++) {
        char c = s[k];
        if (c == '\\' && k + 1 < t[i].end) {
            char e = s[++k];
            c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
            if (e == 'u') {
                unsigned v = 0;
                int d;
                for (d = 0; d < 4 && k + 1 < t[i].end; d++) {
                    char h = s[++k];
                    v = v * 16 + (unsigned)(h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
                }
                c = v < 128 && v >= 32 ? (char)v : '?';
            }
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return 1;
}
static long long j_int(const char *s, const JTok *t, int i, long long def) {
    char tmp[40];
    int n;
    if (i < 0 || t[i].type != J_NUM) {
        return def;
    }
    n = t[i].end - t[i].start;
    if (n <= 0 || n >= (int)sizeof(tmp)) {
        return def;
    }
    memcpy(tmp, s + t[i].start, (size_t)n);
    tmp[n] = '\0';
    return (long long)SDL_strtod(tmp, NULL);
}
static int j_bool(const char *s, const JTok *t, int i) {
    return i >= 0 && t[i].type == J_LIT && s[t[i].start] == 't';
}

/* ================================================================================================================
 * The WebSocket (text frames). ws_open: 1 = open; ws_recv: >0 a whole message (NUL-ended), 0 nothing within the time,
 * -1 the connection is gone; ws_send: 1 sent.
 * ================================================================================================================ */
typedef struct {
    int secure, port;
    char host[256], path[320];
} WsUrl;

#ifdef _WIN32
typedef HINTERNET(WINAPI *WsComplete_fn)(HINTERNET, DWORD_PTR);
typedef DWORD(WINAPI *WsSend_fn)(HINTERNET, int, PVOID, DWORD);
typedef DWORD(WINAPI *WsRecv_fn)(HINTERNET, PVOID, DWORD, DWORD *, int *);
typedef DWORD(WINAPI *WsCloseStatus_fn)(HINTERNET, USHORT *, PVOID, DWORD, DWORD *);
enum { WS_UTF8_MSG = 2, WS_UTF8_FRAG = 3, WS_CLOSE_T = 4, WS_UPGRADE_OPT = 114 };
static WsComplete_fn pWsComplete;
static WsSend_fn pWsSend;
static WsRecv_fn pWsRecv;
static WsCloseStatus_fn pWsCloseStatus; /* (part R3: the close code, for gs/net_hub.c; may be missing) */

/* (part espect12b) a late spectator's backlog comes as a burst of messages (feedStart + feedBulk, up to ~50 KB each): the
   reader's queue holds 256 (it held 32, the rest dropped) */
enum { WS_QMAX = 256 };
typedef struct {
    HINTERNET ses, con, ws;
    SDL_Mutex *m;
    SDL_Condition *c;
    char *q[WS_QMAX];
    int qn, gone;
    int closeCode; /* (part R3) the other side's close code, 0 none */
    SDL_Thread *reader;
} Ws;

static int SDLCALL ws_reader(void *arg) {
    Ws *w = (Ws *)arg;
    size_t cap = 65536, used = 0;
    char *buf = (char *)SDL_malloc(cap);
    for (;;) {
        DWORD got = 0;
        int type = 0;
        DWORD rc;
        if (used + 1 >= cap) {
            used = 0; /* (a message beyond 64 KB: dropped; the Worker sends nothing near that) */
        }
        rc = pWsRecv(w->ws, buf + used, (DWORD)(cap - 1 - used), &got, &type);
        if (rc == 0 && type == WS_CLOSE_T && pWsCloseStatus != NULL) {
            USHORT code = 0;
            DWORD rl = 0;
            char reason[124];
            if (pWsCloseStatus(w->ws, &code, reason, sizeof(reason), &rl) == 0) {
                SDL_LockMutex(w->m);
                w->closeCode = code;
                SDL_UnlockMutex(w->m);
            }
        }
        if (rc != 0 || type == WS_CLOSE_T) {
            break;
        }
        used += got;
        if (type == WS_UTF8_MSG) {
            buf[used] = '\0';
            SDL_LockMutex(w->m);
            if (w->qn < WS_QMAX) {
                w->q[w->qn++] = SDL_strdup(buf);
            }
            SDL_SignalCondition(w->c);
            SDL_UnlockMutex(w->m);
            used = 0;
        } else if (type != WS_UTF8_FRAG) {
            used = 0; /* (binary: not the protocol's) */
        }
    }
    SDL_free(buf);
    SDL_LockMutex(w->m);
    w->gone = 1;
    SDL_SignalCondition(w->c);
    SDL_UnlockMutex(w->m);
    return 0;
}

static Ws *ws_open(const WsUrl *u, char *why, size_t whySize) {
    wchar_t whost[256], wpath[320];
    HINTERNET req = NULL;
    DWORD status = 0, len = sizeof(status);
    Ws *w;
    if (pWsComplete == NULL) {
        HMODULE lib = LoadLibraryA("winhttp.dll");
        if (lib != NULL) {
            pWsComplete = (WsComplete_fn)(void *)GetProcAddress(lib, "WinHttpWebSocketCompleteUpgrade");
            pWsSend = (WsSend_fn)(void *)GetProcAddress(lib, "WinHttpWebSocketSend");
            pWsRecv = (WsRecv_fn)(void *)GetProcAddress(lib, "WinHttpWebSocketReceive");
            pWsCloseStatus = (WsCloseStatus_fn)(void *)GetProcAddress(lib, "WinHttpWebSocketQueryCloseStatus");
        }
        if (pWsComplete == NULL || pWsSend == NULL || pWsRecv == NULL) {
            SDL_snprintf(why, whySize, "this Windows has no WebSocket in WinHTTP (Windows 8 or newer is needed)");
            pWsComplete = NULL;
            return NULL;
        }
    }
    if (MultiByteToWideChar(CP_UTF8, 0, u->host, -1, whost, 256) == 0 || MultiByteToWideChar(CP_UTF8, 0, u->path, -1, wpath, 320) == 0) {
        SDL_snprintf(why, whySize, "bad address");
        return NULL;
    }
    w = (Ws *)SDL_calloc(1, sizeof(Ws));
    w->ses = WinHttpOpen(L"Tenkaichi3Decomp", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (w->ses != NULL) {
        WinHttpSetTimeouts(w->ses, 10000, 10000, 10000, 15000);
        w->con = WinHttpConnect(w->ses, whost, (INTERNET_PORT)u->port, 0);
    }
    if (w->con != NULL) {
        req = WinHttpOpenRequest(w->con, L"GET", wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u->secure ? WINHTTP_FLAG_SECURE : 0);
    }
    if (req == NULL || !WinHttpSetOption(req, WS_UPGRADE_OPT, NULL, 0) ||
        !WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req, NULL)) {
        DWORD e = GetLastError();
        SDL_snprintf(why, whySize, e == 12175 ? "the secure connection failed (WinHTTP error 12175: the certificate was not accepted)"
                                              : e == 12029 || e == 12007 ? "cannot connect (WinHTTP error %lu: no network, or the address is wrong)"
                                                                          : "the connection failed (WinHTTP error %lu)", (unsigned long)e);
        goto fail;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (status != 101) {
        char body[256];
        DWORD got = 0, used = 0;
        while (used + 1 < sizeof(body) && WinHttpReadData(req, body + used, (DWORD)(sizeof(body) - 1 - used), &got) && got != 0) {
            used += got;
        }
        body[used] = '\0';
        SDL_snprintf(why, whySize, "the meeting point answered HTTP %lu %s", (unsigned long)status, body);
        goto fail;
    }
    w->ws = pWsComplete(req, 0);
    WinHttpCloseHandle(req);
    req = NULL;
    if (w->ws == NULL) {
        SDL_snprintf(why, whySize, "the WebSocket upgrade failed (WinHTTP error %lu)", (unsigned long)GetLastError());
        goto fail;
    }
    w->m = SDL_CreateMutex();
    w->c = SDL_CreateCondition();
    w->reader = SDL_CreateThread(ws_reader, "relay4ws", w);
    return w;
fail:
    if (req != NULL) { WinHttpCloseHandle(req); }
    if (w->con != NULL) { WinHttpCloseHandle(w->con); }
    if (w->ses != NULL) { WinHttpCloseHandle(w->ses); }
    SDL_free(w);
    return NULL;
}

static int ws_recv(Ws *w, char *out, size_t size, int ms) {
    int r = 0;
    SDL_LockMutex(w->m);
    if (w->qn == 0 && !w->gone && ms > 0) {
        SDL_WaitConditionTimeout(w->c, w->m, ms);
    }
    if (w->qn > 0) {
        char *m = w->q[0];
        memmove(w->q, w->q + 1, sizeof(w->q[0]) * (size_t)(w->qn - 1));
        w->qn--;
        SDL_strlcpy(out, m, size);
        SDL_free(m);
        r = (int)strlen(out) + 1;
    } else if (w->gone) {
        r = -1;
    }
    SDL_UnlockMutex(w->m);
    return r;
}

static int ws_send(Ws *w, const char *text) {
    return pWsSend(w->ws, WS_UTF8_MSG, (PVOID)text, (DWORD)strlen(text)) == 0;
}

static void ws_close(Ws *w) {
    /* (closing the handle cancels the reader's pending receive; the reader is left to end on its own) */
    WinHttpCloseHandle(w->ws);
    WinHttpCloseHandle(w->con);
    WinHttpCloseHandle(w->ses);
    if (w->reader != NULL) {
        SDL_DetachThread(w->reader);
    }
}
#else
/* Linux: the system's curl library (loaded at run time, as gs/net_match.c) gives the TCP / TLS connection (CONNECT_ONLY,
   the certificate checked as curl always does); the WebSocket's handshake and frames are written here. */
typedef void *(*cinit_fn)(void);
typedef int (*csetopt_fn)(void *, int, ...);
typedef int (*cperform_fn)(void *);
typedef void (*ccleanup_fn)(void *);
typedef int (*cgetinfo_fn)(void *, int, ...);
typedef int (*csend_fn)(void *, const void *, size_t, size_t *);
typedef int (*crecv_fn)(void *, void *, size_t, size_t *);
static cinit_fn cInit;
static csetopt_fn cSetopt;
static cperform_fn cPerform;
static ccleanup_fn cCleanup;
static cgetinfo_fn cGetinfo;
static csend_fn cSend;
static crecv_fn cRecv;
enum { CURLE_AGAIN_ = 81 };

typedef struct {
    void *h;
    int fd, gone;
    uint8_t in[65536];
    size_t inN;
    char msg[65536];
    size_t msgN;
    int msgOn;
    int closeCode; /* (part R3) the other side's close code, 0 none */
} Ws;

static int curl_load(void) {
    static int tried;
    if (!tried) {
        static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
        SDL_SharedObject *lib = NULL;
        size_t i;
        tried = 1;
        for (i = 0; lib == NULL && i < sizeof(names) / sizeof(names[0]); i++) {
            lib = SDL_LoadObject(names[i]);
        }
        if (lib != NULL) {
            cInit = (cinit_fn)SDL_LoadFunction(lib, "curl_easy_init");
            cSetopt = (csetopt_fn)SDL_LoadFunction(lib, "curl_easy_setopt");
            cPerform = (cperform_fn)SDL_LoadFunction(lib, "curl_easy_perform");
            cCleanup = (ccleanup_fn)SDL_LoadFunction(lib, "curl_easy_cleanup");
            cGetinfo = (cgetinfo_fn)SDL_LoadFunction(lib, "curl_easy_getinfo");
            cSend = (csend_fn)SDL_LoadFunction(lib, "curl_easy_send");
            cRecv = (crecv_fn)SDL_LoadFunction(lib, "curl_easy_recv");
        }
    }
    return cInit != NULL && cSetopt != NULL && cPerform != NULL && cCleanup != NULL && cGetinfo != NULL && cSend != NULL && cRecv != NULL;
}

static int raw_send(Ws *w, const uint8_t *b, size_t n) {
    uint64_t t0 = now_ns();
    while (n > 0) {
        size_t sent = 0;
        int rc = cSend(w->h, b, n, &sent);
        if (rc == CURLE_AGAIN_) {
            struct pollfd p = {w->fd, POLLOUT, 0};
            if (now_ns() - t0 > 10000000000ull) {
                return 0;
            }
            poll(&p, 1, 100);
            continue;
        }
        if (rc != 0) {
            return 0;
        }
        b += sent;
        n -= sent;
    }
    return 1;
}

/* More bytes into w->in, waiting `ms` at most. 1 got some, 0 none, -1 gone. */
static int raw_more(Ws *w, int ms) {
    for (;;) {
        size_t got = 0;
        int rc;
        if (w->inN >= sizeof(w->in)) {
            return -1;
        }
        rc = cRecv(w->h, w->in + w->inN, sizeof(w->in) - w->inN, &got);
        if (rc == 0) {
            if (got == 0) {
                return -1; /* (the other side closed) */
            }
            w->inN += got;
            return 1;
        }
        if (rc != CURLE_AGAIN_) {
            return -1;
        }
        if (ms <= 0) {
            return 0;
        }
        {
            struct pollfd p = {w->fd, POLLIN, 0};
            int r = poll(&p, 1, ms);
            if (r <= 0) {
                return 0;
            }
            ms = 0; /* (one more read after the wait) */
        }
    }
}

static int frame_send(Ws *w, int op, const uint8_t *data, size_t n) {
    uint8_t head[14], mask[4], *buf;
    size_t h = 0, i;
    int ok;
    head[h++] = (uint8_t)(0x80 | op);
    if (n < 126) {
        head[h++] = (uint8_t)(0x80 | n);
    } else if (n < 65536) {
        head[h++] = 0x80 | 126;
        head[h++] = (uint8_t)(n >> 8);
        head[h++] = (uint8_t)n;
    } else {
        head[h++] = 0x80 | 127;
        for (i = 0; i < 8; i++) {
            head[h++] = (uint8_t)((uint64_t)n >> (56 - 8 * i));
        }
    }
    for (i = 0; i < 4; i++) {
        mask[i] = (uint8_t)SDL_rand(256);
        head[h++] = mask[i];
    }
    buf = (uint8_t *)SDL_malloc(h + n + 1);
    memcpy(buf, head, h);
    for (i = 0; i < n; i++) {
        buf[h + i] = data[i] ^ mask[i & 3];
    }
    ok = raw_send(w, buf, h + n);
    SDL_free(buf);
    return ok;
}

static Ws *ws_open(const WsUrl *u, char *why, size_t whySize) {
    char url[700], req[900], key[32];
    uint8_t rnd[16];
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    long sock = -1;
    uint64_t t0;
    Ws *w;
    int i, k, rc;
    if (!curl_load()) {
        SDL_snprintf(why, whySize, "the curl library (libcurl.so.4) is not installed");
        return NULL;
    }
    w = (Ws *)SDL_calloc(1, sizeof(Ws));
    w->h = cInit();
    if (w->h == NULL) {
        SDL_free(w);
        SDL_snprintf(why, whySize, "curl did not start");
        return NULL;
    }
    SDL_snprintf(url, sizeof(url), "%s://%s:%d%s", u->secure ? "https" : "http", u->host, u->port, u->path);
    cSetopt(w->h, 10002 /* CURLOPT_URL */, url);
    cSetopt(w->h, 141 /* CURLOPT_CONNECT_ONLY */, 1L);
    cSetopt(w->h, 78 /* CURLOPT_CONNECTTIMEOUT */, 10L);
    cSetopt(w->h, 99 /* CURLOPT_NOSIGNAL */, 1L);
    rc = cPerform(w->h);
    if (rc != 0) {
        SDL_snprintf(why, whySize, rc == 60 || rc == 51 || rc == 35 ? "the secure connection failed (curl error %d: the certificate was not accepted)"
                                                                    : "cannot connect (curl error %d)", rc);
        goto fail;
    }
    cGetinfo(w->h, 0x500000 + 44 /* CURLINFO_ACTIVESOCKET */, &sock);
    w->fd = (int)sock;
    for (i = 0; i < 16; i++) {
        rnd[i] = (uint8_t)SDL_rand(256);
    }
    for (i = 0, k = 0; i < 16; i += 3) { /* base64 of the 16 bytes (24 characters) */
        uint32_t v = (uint32_t)rnd[i] << 16 | (i + 1 < 16 ? (uint32_t)rnd[i + 1] << 8 : 0) | (i + 2 < 16 ? rnd[i + 2] : 0);
        key[k++] = b64[v >> 18 & 63];
        key[k++] = b64[v >> 12 & 63];
        key[k++] = i + 1 < 16 ? b64[v >> 6 & 63] : '=';
        key[k++] = i + 2 < 16 ? b64[v & 63] : '=';
    }
    key[k] = '\0';
    {
        char portText[12] = "";
        if (!((u->secure && u->port == 443) || (!u->secure && u->port == 80))) {
            SDL_snprintf(portText, sizeof(portText), ":%d", u->port);
        }
        SDL_snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s%s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
                                       "Sec-WebSocket-Version: 13\r\nUser-Agent: Tenkaichi3Decomp\r\n\r\n",
                     u->path, u->host, portText, key);
    }
    if (!raw_send(w, (const uint8_t *)req, strlen(req))) {
        SDL_snprintf(why, whySize, "the handshake could not be sent");
        goto fail;
    }
    t0 = now_ns();
    for (;;) {
        uint8_t *end = NULL;
        size_t j;
        for (j = 0; j + 3 < w->inN; j++) {
            if (memcmp(w->in + j, "\r\n\r\n", 4) == 0) {
                end = w->in + j + 4;
                break;
            }
        }
        if (end != NULL) {
            size_t hl = (size_t)(end - w->in);
            if (hl < 12 || memcmp(w->in + 9, "101", 3) != 0) {
                char line[200];
                size_t m = hl < sizeof(line) - 1 ? hl : sizeof(line) - 1, z;
                for (z = 0; z < m && w->in[z] != '\r'; z++) {
                    line[z] = (char)w->in[z];
                }
                line[z] = '\0';
                SDL_snprintf(why, whySize, "the meeting point answered \"%s\"", line);
                goto fail;
            }
            memmove(w->in, end, w->inN - hl);
            w->inN -= hl;
            return w;
        }
        if (now_ns() - t0 > 10000000000ull || raw_more(w, 200) < 0) {
            SDL_snprintf(why, whySize, "no answer to the WebSocket handshake");
            goto fail;
        }
    }
fail:
    cCleanup(w->h);
    SDL_free(w);
    return NULL;
}

/* One whole text message out of w->in if there is one: its length + 1, else 0; -1 the other side closed. */
static int frame_take(Ws *w, char *out, size_t size) {
    for (;;) {
        size_t h = 2, n, i;
        int fin, op;
        if (w->inN < 2) {
            return 0;
        }
        fin = w->in[0] & 0x80;
        op = w->in[0] & 0x0F;
        n = w->in[1] & 0x7F;
        if (n == 126) {
            if (w->inN < 4) { return 0; }
            n = (size_t)w->in[2] << 8 | w->in[3];
            h = 4;
        } else if (n == 127) {
            if (w->inN < 10) { return 0; }
            for (n = 0, i = 0; i < 8; i++) {
                n = n << 8 | w->in[2 + i];
            }
            h = 10;
        }
        if (w->in[1] & 0x80) {
            h += 4; /* (a server never masks; taken anyway) */
        }
        if (n > sizeof(w->in) - 16) {
            return -1;
        }
        if (w->inN < h + n) {
            return 0;
        }
        if (w->in[1] & 0x80) {
            for (i = 0; i < n; i++) {
                w->in[h + i] ^= w->in[h - 4 + (i & 3)];
            }
        }
        if (op == 8) {
            if (n >= 2) {
                w->closeCode = w->in[h] << 8 | w->in[h + 1]; /* (part R3: for gs/net_hub.c) */
            }
            return -1;
        }
        if (op == 9) {
            frame_send(w, 10, w->in + h, n); /* ping -> pong */
        } else if (op == 1 || op == 0) {
            if (op == 1) {
                w->msgN = 0;
                w->msgOn = 1;
            }
            if (w->msgOn && w->msgN + n < sizeof(w->msg)) {
                memcpy(w->msg + w->msgN, w->in + h, n);
                w->msgN += n;
            }
        }
        memmove(w->in, w->in + h + n, w->inN - h - n);
        w->inN -= h + n;
        if ((op == 1 || op == 0) && fin && w->msgOn) {
            w->msgOn = 0;
            w->msg[w->msgN] = '\0';
            SDL_strlcpy(out, w->msg, size);
            return (int)strlen(out) + 1;
        }
    }
}

static int ws_recv(Ws *w, char *out, size_t size, int ms) {
    uint64_t until = now_ns() + (uint64_t)ms * 1000000ull;
    for (;;) {
        int r = frame_take(w, out, size), m;
        uint64_t now;
        if (r != 0) {
            if (r < 0) {
                w->gone = 1;
            }
            return r;
        }
        if (w->gone) {
            return -1;
        }
        now = now_ns();
        m = now >= until ? 0 : (int)((until - now) / 1000000ull);
        r = raw_more(w, m);
        if (r < 0) {
            w->gone = 1;
            return -1;
        }
        if (r == 0) {
            return 0;
        }
    }
}

static int ws_send(Ws *w, const char *text) {
    return frame_send(w, 1, (const uint8_t *)text, strlen(text));
}

static void ws_close(Ws *w) {
    static const uint8_t bye[2] = {0x03, 0xE8}; /* 1000 */
    frame_send(w, 8, bye, 2);
    cCleanup(w->h);
}
#endif

/* ================================================================================================================
 * The meeting point's state (the WebSocket thread writes it, the game's thread reads it; under R.m).
 * ================================================================================================================ */
typedef struct {
    struct sockaddr_in a[MAX_CANDS];
    char kind[MAX_CANDS];
    int n;
} Cands;
static int sFeedStallMs; /* (part espect12, testing: BT3_TEST_FEED_STALL_MS with a local meeting point) */

static struct {
    SDL_Mutex *m;
    SDL_Thread *thread;
    int stop, ended;
    /* the connection */
    int open, failed, lost;
    char failWhy[300];
    /* hello / welcome */
    uint64_t helloNs, welcomeNs, pingNs;
    int rttMs;  /* the control channel's round trip (hello -> welcome, then ping -> pong): for T0 */
    int pinged, firstPing;
    int welcomed, slot, waits;
    char code[8], nick[48], sessionId[48];
    /* lobby */
    int players, readyN, rosterGen;
    unsigned rMask, rReady, rConn; /* (part 297, the menu's list) the roster's slots present / ready / connected */
    char rNick[8][48];             /* (part randsel: 8 places) */
    unsigned rWatch, rPlaying;     /* (part randsel) the roster's spectators / the session's players */
    int seatGen;                   /* (part randsel) "seated": the host moved this player to another place (R.slot) */
    int relobbyGen;                /* (part randsel) "relobby" heard: the room is a lobby again (the watching host may start again) */
    /* (part espect12) the leader's place (welcome / roster "lead"; -1 none told: a matchmaker room, an older meeting point =
       slot 0); removed / banned by the leader (1 / 2); the room again because the leader removed a fighter or took everybody
       back (the copies still in the session leave it: toLobbyGen) */
    int rLead, kicked, toLobbyGen;
    char rRank[8]; /* (part espect12) each place's ranked rank letter (Z S A B C D; 0 none: guest, CPU, not ranked yet) */
    char relobbyWhy[12];
    /* (part espect12) this copy sends the spectators' feed of its session (start "feed"); off again on "feedOff" or when
       a message could not be queued (it is never waited for) */
    int feedOn, feedSeq; /* (part espect12b) feedSeq: this run's number of the session (never 0, never again) */
    unsigned feedMsgs, feedDropped;
    int feedLive; /* (part rachajuego13) 1 someone watches (or an older meeting point that never says): live; 0 quiet (gs/net.c holds the feed) */
    unsigned long long feedBytes;
    /* start / punch rounds */
    int started, startGen;
    uint64_t startNs;
    int t0In;
    uint32_t sid32;
    uint8_t key[16];
    char cfg[600]; /* (part lobbyfull: 200 -> 600, the host's free places and room rules) */
    int unreadyGen; /* (part lobbyfull) the meeting point took the host's start back (the places changed) */
    char room[200]; /* (part lobbyfull) the host's last "room" (its rules and free places), as it came */
    int roomGen;
    int maxFights; /* (part 294b) "start"'s mm.maxFights: -1 no "mm" object, 0 "mm" without it (no cap), N the cap */
    /* (part menus12, L) "start"'s tags: the session's awards rules as they came (PROTOCOL.md 13, the compact form; 40 tags
       of 4 conditions with the longest names: ~12 KB); 0 = none (the build's table) */
    char tags[16384];
    int tagsLen;
    /* (part R4) "start"'s mm: the server's teams of the meeting point's slots ("AABB": team 0 = A), the mode and the rules */
    char mmTeams[8];
    int mmOn, mmRanked;
    int mmRule[7]; /* newMechanics, revive, fusion, fusionSec, fusionBuffs, twoVsOneBuffs, timeSec; -1 = not in the message */
    char pnick[4][48];
    char rankL[4]; /* (part puntos15) start.ranks: each meeting-point slot's rank letter (0 none), ranked rooms only */
    int streakN[4], streakM[4]; /* (part rachajuego13) start.streak / "streak": each meeting-point slot's ranked win streak and its
                                   multiplier in hundredths (0 = not known; 100 = no fire) */
    Cands pc[4];
    int ptry[4]; /* 1: the meeting point asked for TURN on that link */
    char pmode[4]; /* (part turn4) the link's TURN mode: 'a' both sides' reservations, 'b' one side's (relayOf) */
    int prelay[4]; /* (part turn4) relayOf: the meeting point's slot whose reservation carries it, 4 = both, -1 not said */
    int turnOnly;  /* (part turn4) "start".turnOnly (the server's switch) */
    /* (part turn4) the TURN server and its short-lived login from "welcome" (NEVER in a log; wiped once used) */
    int turnGot;
    char turnSrv[200], turnUser[256], turnPass[256];
    int punchGen;
    unsigned punchMask;
    uint64_t punchNs;
    int punchIn;
    int route[4]; /* 0 not decided, 1 direct, 2 TURN */
    /* fights */
    int fightTold, fightDone, fightStatusOk;
    unsigned peerLeft, peerGone;
    /* the end */
    int closed, bye; /* (bye: this copy said close / leave: the line going is expected) */
    char closedWhy[48];
    int closedSlots[2];
    char err[48], errDetail[96];
    int errGen;
    /* (part T4) this player's last "zeni" */
    int zeniN, zeniApplied, zeniDelta, zeniCapLost, zeniBalance, zeniGen;
    int pointsPreviewGen; /* (part puntos15) the surrender's preview came ("points" preview:true) */
    /* (part reportes13) this player's reports of the others in this session, by the meeting point's place: 0 none, 1 sent and
       not answered yet (repNs: when), 2 taken by the meeting point, 3 refused (repCode: its word) */
    int rep[8];
    char repCode[8][16];
    uint64_t repNs[8];
    /* out */
    char *out[32];
    int outN;
    uint64_t lastIoNs;
} R;

static volatile int sRelayAlive; /* (part 297) the WebSocket's thread runs (a lobby of the menu is not opened again before) */
static int sOn;                  /* Relay4_Connect connected this copy */
static int sSock = -1, sMe = -1;
static struct sockaddr_in *sAddr; /* the mesh's 4 addresses (net.c sMeshAddr) */
static WsUrl sUrl;
static char sHello[4600];        /* (holds the token: never logged) */

/* (fixb13, the owner: "el personaje favorito y su traje y todo debe preseleccionarse en el selector online") This player's
   saved favourite (the online menu says it every frame: Relay4_SetLook) goes in the hello ("look"); the meeting point puts
   every playing slot's in "start" / "feedStart" ("looks", by its slots), the same list to every copy: the select's cursors
   start on them (src/menu/menu_e_b.c, Port_NetSlotLook). sLookMine*: the menu's thread writes, the hello reads (ints). */
static volatile int sLookMineC = -1, sLookMineCos, sLookMineDmg;
/* (part mapafav14, the owner: "que el mapa favorito se preseleccione en la selección de mapas para votar") the saved
   favourite map (stage id 0..34) when this player wants it preselected (Profile, Square: a setting of this PC), else -1:
   it goes in the same "look" ("map"); every copy's map vote starts that player's cursor on it (menu_e_b.c) */
static volatile int sLookMineMap = -1;
static int sLooks[4][4];          /* by the meeting point's slot: character (-1 none), costume, battle-damaged, map (-1 none); under R.m */
static int sLooksSet;             /* a "looks" came with this session's start */

/* (fixb13b, the owner: "en la primera pelea en online, si se elige el mapa aleatorio, siempre toca el mismo mapa ... el
   desierto de noche") Every session of 4 starts from the program's boot state (gs/state.c sBoot), its generators included:
   every "Random" (map, character, music, the map vote's tie) drew the same. The session's seed: the meeting point's
   start.seed / feedStart.seed (a new one per session); a meeting point without it: a hash of the session's id (the same
   on the 4 copies and a spectator; it changes per room, not per session of the same room). 0 = none (no session). */
static uint32_t sSessSeed;

static void take_seed(const char *s, const JTok *t, const char *kind) {
    int sd = j_get(s, t, 0, "seed");
    char sid[64] = "";
    long long v = j_int(s, t, sd, 0);
    uint32_t h = 2166136261u;
    const char *p;
    j_str(s, t, j_get(s, t, 0, "sessionId"), sid, sizeof(sid));
    for (p = sid; *p; p++) {
        h = (h ^ (unsigned char)*p) * 16777619u;
    }
    sSessSeed = v >= 1 && v <= 0xFFFFFFFFll ? (uint32_t)v : sid[0] ? (h ? h : 1u) : 0u;
    fprintf(stderr, "bt3: relay4: the session's seed (%s): %08x%s\n", kind, (unsigned)sSessSeed, v >= 1 ? "" : " (from the session's id: the meeting point sent none)");
}

/* (fixb13b) a test may use its hooks: the meeting point is this machine's (BT3_RELAY_URL ws://127.0.0.1:...) */
int Port_TestLocalRelay(void) {
    const char *ru = getenv("BT3_RELAY_URL");
    return ru != NULL && strncmp(ru, "ws://127.0.0.1:", 15) == 0;
}

/* gs/net.c Port_NetBootSeed: the seed of the session that is beginning (0 none) */
uint32_t Relay4_SessionSeed(void) {
    return sSessSeed;
}

void Relay4_SetLook(int c, int cos, int dmg) {
    sLookMineC = c >= 0 && c <= 160 ? c : -1;
    sLookMineCos = cos >= 0 && cos <= 3 ? cos : 0;
    sLookMineDmg = dmg != 0;
}

/* (part mapafav14) the favourite map to preselect in the map vote: 0..34, -1 none (no favourite map, or not wanted) */
void Relay4_SetLookMap(int map) {
    sLookMineMap = map >= 0 && map <= 34 ? map : -1;
}

/* the hello's ',"look":{...}' (empty without a favourite character nor a map to preselect; part mapafav14: "map" only when
   there is one, and then "c" -1 when there is no favourite character). BT3_TEST_LOOK=c,cos,dmg[,map] (testing: a local
   meeting point only; c -1 = no favourite character) */
static const char *look_json(void) {
    static char j[96];
    int c = sLookMineC, cos = sLookMineCos, dmg = sLookMineDmg, map = sLookMineMap;
    const char *tl = getenv("BT3_TEST_LOOK"), *ru = getenv("BT3_RELAY_URL");
    if (tl != NULL && ru != NULL && strncmp(ru, "ws://127.0.0.1:", 15) == 0) {
        c = cos = dmg = 0;
        map = -1;
        if (sscanf(tl, "%d,%d,%d,%d", &c, &cos, &dmg, &map) < 1 || c < 0 || c > 160 || cos < 0 || cos > 3) {
            c = -1;
            cos = dmg = 0;
        }
        map = map >= 0 && map <= 34 ? map : -1;
    }
    if (c < 0 && map < 0) {
        fprintf(stderr, "bt3: relay4: the hello carries no favourite\n");
        return "";
    }
    if (c < 0) {
        cos = dmg = 0;
    }
    if (map >= 0) {
        SDL_snprintf(j, sizeof(j), ",\"look\":{\"c\":%d,\"cos\":%d,\"dmg\":%s,\"map\":%d}", c, cos, dmg ? "true" : "false", map);
    } else {
        SDL_snprintf(j, sizeof(j), ",\"look\":{\"c\":%d,\"cos\":%d,\"dmg\":%s}", c, cos, dmg ? "true" : "false");
    }
    fprintf(stderr, "bt3: relay4: the hello carries this player's favourite: character %d, costume %d%s; map to preselect %d\n", c, cos + 1, dmg ? " battle-damaged" : "", map);
    return j;
}

/* "looks" of a start / feedStart: [{slot, c, cos, dmg[, map]}] into sLooks (under R.m) */
static void parse_looks(const char *s, const JTok *t, int arr) {
    int i, k, n = j_len(t, arr);
    for (k = 0; k < 4; k++) {
        sLooks[k][0] = sLooks[k][3] = -1;
        sLooks[k][1] = sLooks[k][2] = 0;
    }
    sLooksSet = arr >= 0 && t[arr].type == J_ARR;
    for (i = 0; sLooksSet && i < n && i < 8; i++) {
        int e = j_at(t, arr, i);
        long long sl = j_int(s, t, j_get(s, t, e, "slot"), -1), c = j_int(s, t, j_get(s, t, e, "c"), -1), cos = j_int(s, t, j_get(s, t, e, "cos"), -1);
        long long map = j_int(s, t, j_get(s, t, e, "map"), -1); /* (part mapafav14) */
        if (sl >= 0 && sl < 4 && c >= 0 && c <= 160 && cos >= 0 && cos <= 3) {
            sLooks[sl][0] = (int)c;
            sLooks[sl][1] = (int)cos;
            sLooks[sl][2] = j_bool(s, t, j_get(s, t, e, "dmg"));
        }
        if (sl >= 0 && sl < 4 && map >= 0 && map <= 34) {
            sLooks[sl][3] = (int)map;
        }
    }
    if (sLooksSet) {
        fprintf(stderr, "bt3: relay4: the players' favourites (by the meeting point's slot): %d/%d%s %d/%d%s %d/%d%s %d/%d%s; maps to preselect %d %d %d %d\n", sLooks[0][0], sLooks[0][1] + 1,
                sLooks[0][2] ? "d" : "", sLooks[1][0], sLooks[1][1] + 1, sLooks[1][2] ? "d" : "", sLooks[2][0], sLooks[2][1] + 1, sLooks[2][2] ? "d" : "",
                sLooks[3][0], sLooks[3][1] + 1, sLooks[3][2] ? "d" : "", sLooks[0][3], sLooks[1][3], sLooks[2][3], sLooks[3][3]);
    }
}

/* (part espect12b) THE SPECTATOR'S SIDE OF THE FEED (PROTOCOL.md 16): a copy that waits in the room of a code lobby (a
   spectator, the watching leader) gets "feedStart" (the session's cfg, its emitter) and then every "feed" (live) or
   "feedBulk" (the history, for one that came late): decoded here, on the WebSocket's thread, into the 4 pads of every blank
   from blank 0 (SPEC_PAD bytes each, gs/net.c's PAD), plus the emitter's configuration of the session (its first
   message's "c") and its check values (every message's "c"). The game's thread (gs/net.c, the spectator's session of 4)
   reads them. Host memory only; under R.m. */
enum { SPEC_PAD = 18, SPEC_C_MARK = 0x31435053u /* "SPC1" */ };
static struct {
    int gen;              /* feedStart count (a new one = from blank 0 again) */
    int on, ended, lost;  /* following a session's feed; it ended (feedEnd / feedOff / a hole); its start is not there */
    int none, waitMs;     /* "feedNone" (no fight to watch / this copy plays); "feedWait": ask again in this long */
    char sid[48];
    char cfg[600];
    int emitter;          /* the meeting point's slot of the emitter */
    unsigned told;        /* feedStart's next: the blanks the session had when this copy began following it */
    unsigned next;        /* blanks decoded, contiguous from 0 */
    uint8_t *in;          /* [blank][4][SPEC_PAD] */
    unsigned cap;
    uint8_t prev[4][SPEC_PAD];
    int confOk;
    Relay4SpecCfg conf;
    uint32_t *noteTick;   /* the emitter's check values (blank, value), in the order they came */
    uint64_t *noteVal;
    unsigned notes, noteCap;
    uint64_t lastNs;      /* when the last feed message came */
    unsigned msgs, bulks;
} SP;
static int sFeedSeq; /* (part espect12b) sessions begun in this run (R.feedSeq) */
static int sSpecOn; /* (part espect12b) the spectator's session runs: Relay4_CosmSlotOfFighter answers from the emitter's sInv */

static void r_lock(void) {
    SDL_LockMutex(R.m);
}
static void r_unlock(void) {
    SDL_UnlockMutex(R.m);
}

/* A message to the meeting point (the thread sends it). */
static void r_send(const char *json) {
    r_lock();
    if (R.outN < 32) {
        R.out[R.outN++] = SDL_strdup(json);
    }
    r_unlock();
}

static void parse_cands(const char *s, const JTok *t, int arr, Cands *c) {
    int i, n = j_len(t, arr);
    c->n = 0;
    for (i = 0; i < n && c->n < MAX_CANDS; i++) {
        int e = j_at(t, arr, i);
        char kind[12], a[40], *colon;
        struct sockaddr_in sa;
        if (!j_str(s, t, j_get(s, t, e, "k"), kind, sizeof(kind)) || !j_str(s, t, j_get(s, t, e, "a"), a, sizeof(a))) {
            continue;
        }
        colon = strrchr(a, ':');
        if (colon == NULL) {
            continue;
        }
        *colon = '\0';
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        if (inet_pton(AF_INET, a, &sa.sin_addr) != 1) {
            continue;
        }
        sa.sin_port = htons((uint16_t)atoi(colon + 1));
        if (envs("BT3_TEST_RELAY_LOOPBACK") != NULL && (ntohl(sa.sin_addr.s_addr) >> 24) == 10) {
            /* (testing: a "host" candidate 10.b.c.d is this machine's 127.b.c.d, see gather_cands) */
            sa.sin_addr.s_addr = htonl((ntohl(sa.sin_addr.s_addr) & 0x00FFFFFFu) | 0x7F000000u);
        }
        if (envs("BT3_TEST_RELAY_LOOPBACK") != NULL && kind[0] == 'r' && (ntohl(sa.sin_addr.s_addr) & 0xFFFFFF00u) == 0xC6120000u) {
            /* (part turn4, testing: a "relay" candidate 198.18.0.d is a local TURN server's 127.0.0.d, see cands_finish) */
            sa.sin_addr.s_addr = htonl((ntohl(sa.sin_addr.s_addr) & 0xFFu) | 0x7F000000u);
        }
        c->a[c->n] = sa;
        c->kind[c->n] = kind[0];
        c->n++;
    }
}

static int hex_byte(const char *p) {
    int v = 0, i;
    for (i = 0; i < 2; i++) {
        char h = p[i];
        v = v * 16 + (h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0);
    }
    return v;
}

/* The peers of "start" / "punch" (under R.m). */
static unsigned parse_peers(const char *s, const JTok *t, int arr) {
    unsigned mask = 0;
    int i, n = j_len(t, arr);
    for (i = 0; i < n; i++) {
        int e = j_at(t, arr, i), k = (int)j_int(s, t, j_get(s, t, e, "slot"), -1);
        char tr[12] = "";
        if (k < 0 || k > 3) {
            continue;
        }
        j_str(s, t, j_get(s, t, e, "nick"), R.pnick[k], sizeof(R.pnick[k]));
        parse_cands(s, t, j_get(s, t, e, "cand"), &R.pc[k]);
        j_str(s, t, j_get(s, t, e, "try"), tr, sizeof(tr));
        R.ptry[k] = strcmp(tr, "turn") == 0;
        {   /* (part turn4) the link's TURN mode and whose reservation carries it */
            int ro = j_get(s, t, e, "relayOf");
            tr[0] = '\0';
            j_str(s, t, j_get(s, t, e, "mode"), tr, sizeof(tr));
            R.pmode[k] = tr[0] == 'a' ? 'a' : tr[0] == 'b' ? 'b' : 0;
            R.prelay[k] = ro >= 0 && t[ro].type == J_NUM ? (int)j_int(s, t, ro, -1) : ro >= 0 && t[ro].type == J_STR ? 4 : -1;
            if (R.prelay[k] < -1 || R.prelay[k] > 4) {
                R.prelay[k] = -1;
            }
        }
        mask |= 1u << k;
    }
    return mask;
}

/* (part rachajuego13) start.streak / "streak".streak: [[winStreak, multiplier in hundredths] or null, x4] by meeting-point slot.
   Under r_lock. Only drawn (the select's names: bt3_hudinfo.c); nothing of the game's state. */
static void parse_streak(const char *s, const JTok *t, int arr, const char *when, int n) {
    int k;
    if (arr < 0 || j_len(t, arr) != 4) {
        return;
    }
    for (k = 0; k < 4; k++) {
        int e = j_at(t, arr, k);
        long long c = j_len(t, e) == 2 ? j_int(s, t, j_at(t, e, 0), -1) : -1, m = j_len(t, e) == 2 ? j_int(s, t, j_at(t, e, 1), -1) : -1;
        R.streakN[k] = c >= 0 && c <= 100000 && m >= 100 && m <= 1000 ? (int)c : 0;
        R.streakM[k] = c >= 0 && c <= 100000 && m >= 100 && m <= 1000 ? (int)m : 0;
    }
    fprintf(stderr, "bt3: relay4: the win streaks %s%s%.0d: %d (x%d.%02d) %d (x%d.%02d) %d (x%d.%02d) %d (x%d.%02d)\n", when, n > 0 ? " " : "", n,
            R.streakN[0], R.streakM[0] / 100, R.streakM[0] % 100, R.streakN[1], R.streakM[1] / 100, R.streakM[1] % 100, R.streakN[2], R.streakM[2] / 100,
            R.streakM[2] % 100, R.streakN[3], R.streakM[3] / 100, R.streakM[3] % 100);
}

static const char *err_text(const char *code) {
    static const struct { const char *code, *text; } k[] = {
        {"bad_session", "the Tag Team session token (BT3_TT_TOKEN, or the game's own sign-in) is not valid, has expired or was revoked: get a new one"},
        {"banned", "this account is banned"},
        {"version_mismatch", "the lobby's creator has another version of the game"},
        {"build_mismatch", "the lobby's creator has another build of the game (the same number, another program): all need the latest"}, /* (part rachajuego13) */
        {"disc_mismatch", "the lobby's creator has other game data (another disc image or mods): all 4 need the same"},
        {"version_too_old", "this version of the game is older than the one the server asks for"},
        {"maintenance", "the online service is in maintenance"},
        {"tagteam_off", "the Tag Team online service is turned off"},
        {"no_lobby", "there is no lobby with that code (wrong code, or it was closed / expired)"},
        {"full", "the lobby is full (4 players)"},
        {"started", "that lobby's session has already begun"},
        {"already_in", "this account is already in that lobby (from another copy)"},
        {"left", "this account left that session"},
        {"guests_disabled", "the meeting point does not take guests (BT3_TT_TOKEN=guest): a real token is needed"},
        {"server_not_configured", "the meeting point is not set up (its keys); not the player's fault"},
        {"backend_unavailable", "the BTLeague server did not answer in 90 s"},
        {"turn_unavailable", "the server asks for TURN only and TURN is not available"},
        {"rate_limited", "too many messages to the meeting point"},
        {"hello_timeout", "the greeting took too long"},
        {"protocol_mismatch", "this game speaks another version of the meeting point's protocol"},
        {"bad_message", "the meeting point did not understand a message"},
        {"bad_candidates", "the meeting point refused this copy's addresses"},
    };
    size_t i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (strcmp(k[i].code, code) == 0) {
            return k[i].text;
        }
    }
    return "";
}

/* (part 297) The lobby's list ("players" of welcome / roster: slot, nick, ready, connected, left), under R.m. */
static void parse_roster(const char *s, const JTok *t, int arr) {
    int i, np = j_len(t, arr);
    R.rMask = R.rReady = R.rConn = R.rWatch = R.rPlaying = 0;
    memset(R.rRank, 0, sizeof(R.rRank)); /* (part espect12) */
    for (i = 0; i < np; i++) {
        int e = j_at(t, arr, i), k = (int)j_int(s, t, j_get(s, t, e, "slot"), -1);
        if (k < 0 || k > 7 || j_bool(s, t, j_get(s, t, e, "left"))) {
            continue;
        }
        R.rMask |= 1u << k;
        R.rNick[k][0] = '\0';
        j_str(s, t, j_get(s, t, e, "nick"), R.rNick[k], sizeof(R.rNick[k]));
        if (j_bool(s, t, j_get(s, t, e, "ready"))) {
            R.rReady |= 1u << k;
        }
        if (j_get(s, t, e, "connected") < 0 || j_bool(s, t, j_get(s, t, e, "connected"))) {
            R.rConn |= 1u << k;
        }
        {   /* (part randsel) role / playing (code lobbies only) */
            char role[8] = "";
            j_str(s, t, j_get(s, t, e, "role"), role, sizeof(role));
            if (strcmp(role, "watch") == 0) {
                R.rWatch |= 1u << k;
            }
            if (j_bool(s, t, j_get(s, t, e, "playing"))) {
                R.rPlaying |= 1u << k;
            }
            {   /* (part espect12) the account's ranked rank letter, when it has one */
                char rk[4] = "";
                j_str(s, t, j_get(s, t, e, "rank"), rk, sizeof(rk));
                R.rRank[k] = rk[0] != '\0' && rk[1] == '\0' && strchr("ZSABCD", rk[0]) != NULL ? rk[0] : 0;
            }
            if (j_bool(s, t, j_get(s, t, e, "lead"))) {
                R.rLead = k; /* (part espect12) the leader's place (he may sit in a spectator's one) */
            }
        }
    }
}

/* (part espect12) this copy is the lobby's leader (under R.m): the meeting point's "lead"; without it (a matchmaker room, an
   older meeting point) R.rLead stays 0 = slot 0, as before */
static int r_lead(void) {
    return R.slot >= 0 && R.slot == R.rLead;
}

/* (part espect12b) base64 (no line breaks, no escapes: what the feed's "d" / "c" are) into out; its length, -1 bad / too long */
static int spec_b64(const char *s, int n, uint8_t *out, int room) {
    int i, o = 0, bits = 0;
    unsigned acc = 0;
    for (i = 0; i < n; i++) {
        char c = s[i];
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : c == '=' ? -2 : -1;
        if (v == -2) {
            break;
        }
        if (v < 0) {
            return -1;
        }
        acc = acc << 6 | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= room) {
                return -1;
            }
            out[o++] = (uint8_t)(acc >> bits & 0xFFu);
        }
    }
    return o;
}

/* (part espect12b) The emitter's "c" (gs/net.c mesh_feed_c): byte 0 = 1, byte 1 = what follows: bit 0 the session's
   configuration (the first message), bit 1 a check value. Under R.m. */
static void spec_take_c(const uint8_t *c, int n) {
    int at = 2;
    uint32_t w[16];
    if (n < 2 || c[0] != 1) {
        return;
    }
    if ((c[1] & 1) && n >= at + 4 * 16 + 8) {
        int k;
        memcpy(w, c + at, sizeof(w));
        at += (int)sizeof(w);
        if (w[0] == SPEC_C_MARK && !SP.confOk) {
            Relay4SpecCfg *f = &SP.conf;
            memset(f, 0, sizeof(*f));
            f->delay = w[1];
            f->rules = w[2];
            f->sesscfg = w[3];
            for (k = 0; k < 4; k++) {
                f->opts[k] = w[4 + k];
                f->kinds[k] = (char)(w[8] >> (8 * k) & 0xFFu);
                f->inv[k] = (int)(int8_t)(w[13] >> (8 * k) & 0xFFu);
            }
            f->kinds[4] = '\0';
            f->lv = (int)w[9];
            f->host = (int)w[10];
            f->leader = (int)w[11];
            f->me = (int)w[12];
            f->rollMax = (int)(w[14] & 0xFFu);
            f->release = w[15];
            memcpy(&f->fp, c + at, 8);
            at += 8;
            SP.confOk = f->me >= 0 && f->me < 4 && strspn(f->kinds, "HCE") == 4;
            fprintf(stderr, "bt3: relay4: spectator: the session's configuration from the emitter (game slot %d): delay %u, rules %08x, session %08x, "
                            "slots %s, CPU level %d, leader's game slot %d%s\n", f->me, f->delay, f->rules, f->sesscfg, f->kinds, f->lv, f->leader,
                    SP.confOk ? "" : " (NOT understood)");
        }
    }
    if ((c[1] & 2) && n >= at + 12) {
        uint32_t tick;
        uint64_t v;
        memcpy(&tick, c + at, 4);
        memcpy(&v, c + at + 4, 8);
        if (tick != 0 && (SP.notes == 0 || SP.noteTick[SP.notes - 1] != tick)) {
            if (SP.notes == SP.noteCap) {
                unsigned nc = SP.noteCap ? SP.noteCap * 2 : 1024;
                uint32_t *t2 = (uint32_t *)SDL_realloc(SP.noteTick, nc * sizeof(uint32_t));
                uint64_t *v2 = t2 != NULL ? (uint64_t *)SDL_realloc(SP.noteVal, nc * sizeof(uint64_t)) : NULL;
                if (t2 != NULL) {
                    SP.noteTick = t2;
                }
                if (v2 == NULL) {
                    return;
                }
                SP.noteVal = v2;
                SP.noteCap = nc;
            }
            SP.noteTick[SP.notes] = tick;
            SP.noteVal[SP.notes] = v;
            SP.notes++;
        }
    }
}

/* (part espect12b) One feed item {b, n, d, c} (the live "feed" or one of "feedBulk"'s): its blanks decoded on (gs/net.c
   mesh_feed's format: per blank one byte, 0x80 | k = the next k + 1 blanks as the one before, else the slots whose pad
   changed, then those pads; each message starts with all 4). A hole or anything not understood: the feed ends here for
   this copy (it cannot compute the fight past it). Under R.m. */
static void spec_take_item(const char *s, const JTok *t, int obj) {
    static uint8_t raw[6000];
    int di = j_get(s, t, obj, "d"), ci = j_get(s, t, obj, "c"), len, p = 0, k;
    long long b = j_int(s, t, j_get(s, t, obj, "b"), -1), n = j_int(s, t, j_get(s, t, obj, "n"), -1);
    unsigned got = 0;
    if (!SP.on || SP.ended) {
        return;
    }
    if (b < 0 || n < 1 || n > 240 || di < 0 || t[di].type != J_STR) {
        SP.ended = SP.lost = 1;
        fprintf(stderr, "bt3: relay4: spectator: a feed message was not understood: the feed ends here\n");
        return;
    }
    if ((unsigned)b < SP.next) {
        return; /* (already taken: the history again) */
    }
    if ((unsigned)b > SP.next) {
        SP.ended = SP.lost = 1;
        fprintf(stderr, "bt3: relay4: spectator: a hole in the feed (blank %lld, this copy has %u): the feed ends here\n", b, SP.next);
        return;
    }
    if (ci >= 0 && t[ci].type == J_STR) {
        uint8_t cb[400];
        int cn = spec_b64(s + t[ci].start, t[ci].end - t[ci].start, cb, (int)sizeof(cb));
        if (cn > 0) {
            spec_take_c(cb, cn);
        }
    }
    len = spec_b64(s + t[di].start, t[di].end - t[di].start, raw, (int)sizeof(raw));
    if (SP.next + (unsigned)n > SP.cap) {
        unsigned nc = SP.cap ? SP.cap : 65536;
        uint8_t *m;
        while (nc < SP.next + (unsigned)n) {
            nc *= 2;
        }
        m = (uint8_t *)SDL_realloc(SP.in, (size_t)nc * 4 * SPEC_PAD);
        if (m == NULL) {
            SP.ended = 1;
            return;
        }
        SP.in = m;
        SP.cap = nc;
    }
    while (len > 0 && got < (unsigned)n && p < len) {
        uint8_t x = raw[p++];
        unsigned reps = 1;
        if (x & 0x80) {
            reps = (unsigned)(x & 0x7F) + 1;
            if (got == 0) {
                break; /* (a message starts with its 4 pads) */
            }
        } else {
            if (got == 0 && x != 0x0F) {
                break;
            }
            for (k = 0; k < 4; k++) {
                if (x & (1u << k)) {
                    if (p + SPEC_PAD > len) {
                        reps = 0;
                        break;
                    }
                    memcpy(SP.prev[k], raw + p, SPEC_PAD);
                    p += SPEC_PAD;
                }
            }
            if (reps == 0) {
                break;
            }
        }
        while (reps-- > 0 && got < (unsigned)n) {
            memcpy(SP.in + (size_t)(SP.next + got) * 4 * SPEC_PAD, SP.prev, 4 * SPEC_PAD);
            got++;
        }
    }
    if (got != (unsigned)n || p != len) {
        SP.ended = SP.lost = 1;
        fprintf(stderr, "bt3: relay4: spectator: a feed message did not decode (blank %lld, %u of %lld blanks): the feed ends here\n", b, got, n);
        return;
    }
    SP.next += got;
    SP.msgs++;
    SP.lastNs = now_ns();
}

/* One message of the meeting point (the WebSocket thread). */
static void on_message(const char *s, int n) {
    static JTok t[JTOKS];
    char type[16] = "", text[96];
    int cnt;
    if (n == 4 && memcmp(s, "pong", 4) == 0) {
        r_lock();
        if (R.pingNs != 0) {
            /* (the ping's round trip: answered by Cloudflare itself, it is the line's; the hello's includes the backend's check) */
            int rtt = (int)((now_ns() - R.pingNs) / 1000000ull);
            if (!R.pinged || rtt < R.rttMs) {
                R.rttMs = rtt > 0 ? rtt : 1;
            }
            R.pinged = 1;
            R.pingNs = 0;
        }
        r_unlock();
        return;
    }
    cnt = j_parse(s, n, t, JTOKS);
    if (cnt <= 0 && n > 15 && n <= 40 * 1024 && memcmp(s, "{\"t\":\"cosmetics\"", 15) == 0) {
        Port_Cosm_RelayItems(PORT_COSM_SLOT_IN_TEXT, s, n); /* (part T4: too many tokens for this reader; the manager reads it) */
        return;
    }
    if (cnt <= 0 || !j_str(s, t, j_get(s, t, 0, "t"), type, sizeof(type))) {
        fprintf(stderr, "bt3: relay4: a message of the meeting point was not understood (%d bytes)\n", n);
        return;
    }
    if (strcmp(type, "cosmetics") == 0) {
        /* (part T4) what one player of the session wears: to the cosmetics manager (gs/net_cosm.c), outside this lock; its
           chunks are joined there by (n, slot) */
        int sl = (int)j_int(s, t, j_get(s, t, 0, "slot"), -1);
        if (sl >= 0 && sl < 4) {
            Port_Cosm_RelayItems(sl, s, n);
        }
        return;
    }
    if (strcmp(type, "chat") == 0 || strcmp(type, "chatNo") == 0) {
        /* (part chat13) a line of the room's chat / the meeting point's word on this player's line (PROTOCOL.md 20): to the
           chat (gs/net_chat.c), outside this lock */
        static char line[CHAT_ROOM_BYTES + 64];
        char nick[48] = "", ch[16] = "";
        int from = (int)j_int(s, t, j_get(s, t, 0, "from"), -1), me, rival = 0;
        if (strcmp(type, "chatNo") == 0) {
            j_str(s, t, j_get(s, t, 0, "code"), ch, sizeof(ch));
            fprintf(stderr, "bt3: relay4: chat: the meeting point did not pass this player's line: %s\n", ch);
            PortChat_RoomNotice(ch, (int)j_int(s, t, j_get(s, t, 0, "retryInMs"), 0));
            return;
        }
        if (from < 0 || from > 7 || !j_str(s, t, j_get(s, t, 0, "text"), line, sizeof(line))) {
            return;
        }
        j_str(s, t, j_get(s, t, 0, "nick"), nick, sizeof(nick));
        j_str(s, t, j_get(s, t, 0, "ch"), ch, sizeof(ch));
        r_lock();
        me = R.slot;
        if (sMenuMm && from < 4 && me >= 0 && me < 4) { /* a matchmaker's room: the server's teams ("AABB" until "start" says) */
            const char *tm = R.mmTeams[0] ? R.mmTeams : "AABB";
            rival = tm[from] != tm[me];
        }
        r_unlock();
        /* (the log names the place, the channel and the length: never the words) */
        fprintf(stderr, "bt3: relay4: chat: a line of place %d (%s, %d bytes%s%s)\n", from, strcmp(ch, "team") == 0 ? "partner" : "everybody", (int)strlen(line),
                from == me ? ", this player's" : "", rival ? ", a rival's" : "");
        PortChat_RoomHeard(from, nick, strcmp(ch, "team") == 0, line, from == me, rival);
        return;
    }
    if (strcmp(type, "reportAck") == 0) {
        /* (part reportes13) the meeting point's answer to this player's report of place `slot` (PROTOCOL.md 19) */
        int sl = (int)j_int(s, t, j_get(s, t, 0, "slot"), -1);
        if (sl >= 0 && sl < 8) {
            r_lock();
            R.rep[sl] = j_bool(s, t, j_get(s, t, 0, "ok")) ? 2 : 3;
            R.repCode[sl][0] = '\0';
            j_str(s, t, j_get(s, t, 0, "code"), R.repCode[sl], sizeof(R.repCode[sl]));
            fprintf(stderr, "bt3: relay4: report of place %d: %s%s%s\n", sl, R.rep[sl] == 2 ? "taken by the meeting point" : "refused",
                    R.repCode[sl][0] ? " - " : "", R.repCode[sl]);
            r_unlock();
        }
        return;
    }
    if (strcmp(type, "streak") == 0) { /* (part rachajuego13) the 4 streaks after a fight's result (a rematch's select) */
        r_lock();
        parse_streak(s, t, j_get(s, t, 0, "streak"), "after fight", (int)j_int(s, t, j_get(s, t, 0, "n"), 0));
        r_unlock();
        return;
    }
    if (strcmp(type, "points") == 0) {
        /* (part puntos15) this player's ranked points of fight n (gs/net_points.c: the end menu, the online menu's corner) */
        extern void Port_Points_Took(int n, int applied, int delta, int after, int preview, int before, const char *reason);
        char why[24] = "";
        int pv = j_bool(s, t, j_get(s, t, 0, "preview"));
        j_str(s, t, j_get(s, t, 0, "reason"), why, sizeof(why));
        Port_Points_Took((int)j_int(s, t, j_get(s, t, 0, "n"), 0), j_bool(s, t, j_get(s, t, 0, "applied")), (int)j_int(s, t, j_get(s, t, 0, "delta"), 0),
                         (int)j_int(s, t, j_get(s, t, 0, "after"), 0), pv, (int)j_int(s, t, j_get(s, t, 0, "before"), 0), why);
        if (pv) {
            r_lock();
            R.pointsPreviewGen++;
            r_unlock();
        }
        return;
    }
    if (strcmp(type, "zeni") == 0) {
        /* (part T4) this player's Zeni of fight n (only its own entry): kept for the screens (Relay4_LastZeni) */
        r_lock();
        R.zeniN = (int)j_int(s, t, j_get(s, t, 0, "n"), 0);
        R.zeniApplied = j_bool(s, t, j_get(s, t, 0, "applied"));
        R.zeniDelta = (int)j_int(s, t, j_get(s, t, 0, "delta"), 0);
        R.zeniCapLost = (int)j_int(s, t, j_get(s, t, 0, "capLost"), 0);
        R.zeniBalance = (int)j_int(s, t, j_get(s, t, 0, "balanceAfter"), -1);
        R.zeniGen++;
        fprintf(stderr, "bt3: relay4: Zeni of fight %d: %s, %+d (%d lost to the cap), balance %d\n", R.zeniN, R.zeniApplied ? "applied" : "not applied",
                R.zeniDelta, R.zeniCapLost, R.zeniBalance);
        r_unlock();
        {   /* (part zeni15) with its breakdown, for the end menu (gs/net_zeni.c: checked there) */
            extern void Port_Zeni_Took(int n, int applied, int delta, int capLost, int balance, int bdKind, const char *bd, int bdLen);
            int bd = j_get(s, t, 0, "breakdown"), kind = bd < 0 ? 0 : t[bd].type == J_OBJ ? 2 : t[bd].type == J_LIT && s[t[bd].start] == 'n' ? 1 : 3;
            Port_Zeni_Took((int)j_int(s, t, j_get(s, t, 0, "n"), 0), j_bool(s, t, j_get(s, t, 0, "applied")), (int)j_int(s, t, j_get(s, t, 0, "delta"), 0),
                           (int)j_int(s, t, j_get(s, t, 0, "capLost"), 0), (int)j_int(s, t, j_get(s, t, 0, "balanceAfter"), -1), kind,
                           kind == 2 ? s + t[bd].start : NULL, kind == 2 ? t[bd].end - t[bd].start : 0);
        }
        return;
    }
    r_lock();
    if (strcmp(type, "wait") == 0) {
        R.waits++;
        fprintf(stderr, "bt3: relay4: the BTLeague server is waking up: the meeting point waits for it (attempt %d, next in %d ms)\n",
                (int)j_int(s, t, j_get(s, t, 0, "attempt"), 0), (int)j_int(s, t, j_get(s, t, 0, "retryInMs"), 0));
    } else if (strcmp(type, "welcome") == 0) {
        if (!R.welcomed) {
            static char lastCode[8];
            char code[8] = "";
            j_str(s, t, j_get(s, t, 0, "code"), code, sizeof(code));
            if (strcmp(code, lastCode) != 0 || sMenuMm) { /* (part chat13) another room: its chat starts empty (back in the
                                                            same room after a fight, the lines stay) */
                PortChat_Reset();
                SDL_strlcpy(lastCode, code, sizeof(lastCode));
            }
            Port_Cosm_RelayReset(); /* (part T4) a new session: the last one's manifests and keys forgotten */
            SDL_memset(R.rep, 0, sizeof(R.rep)); /* (part reportes13) */
        }
        R.welcomeNs = now_ns();
        R.slot = (int)j_int(s, t, j_get(s, t, 0, "slot"), -1);
        j_str(s, t, j_get(s, t, 0, "code"), R.code, sizeof(R.code));
        j_str(s, t, j_get(s, t, 0, "nick"), R.nick, sizeof(R.nick));
        j_str(s, t, j_get(s, t, 0, "sessionId"), R.sessionId, sizeof(R.sessionId));
        R.players = j_len(t, j_get(s, t, 0, "players"));
        parse_roster(s, t, j_get(s, t, 0, "players"));
        R.rosterGen++;
        if (R.waits == 0) { /* (a hello the backend made wait says nothing of the line) */
            R.rttMs = (int)((R.welcomeNs - R.helloNs) / 1000000ull);
        }
        R.welcomed = 1;
        {   /* (part lobbyfull) the host's room (its rules and free places), when it sent one before this player came */
            int rm = j_get(s, t, 0, "room");
            if (rm >= 0 && t[rm].type == J_OBJ && t[rm].end - t[rm].start < (int)sizeof(R.room)) {
                SDL_snprintf(R.room, sizeof(R.room), "%.*s", t[rm].end - t[rm].start, s + t[rm].start);
                R.roomGen++;
            }
        }
        {   /* (part turn4) the TURN server (the first UDP one) and its login: kept for this copy's reservation, never logged */
            int tu = j_get(s, t, 0, "turn"), ul = j_get(s, t, tu, "urls"), i, nu = j_len(t, ul);
            char u[200];
            R.turnGot = 0;
            if (tu >= 0 && t[tu].type == J_OBJ && j_str(s, t, j_get(s, t, tu, "username"), R.turnUser, sizeof(R.turnUser)) &&
                j_str(s, t, j_get(s, t, tu, "credential"), R.turnPass, sizeof(R.turnPass))) {
                for (i = 0; i < nu && !R.turnGot; i++) {
                    char *q, *h;
                    if (!j_str(s, t, j_at(t, ul, i), u, sizeof(u)) || strncmp(u, "turn:", 5) != 0 || strstr(u, "transport=tcp") != NULL) {
                        continue;
                    }
                    h = u + 5;
                    if ((q = strchr(h, '?')) != NULL) {
                        *q = '\0';
                    }
                    if (strchr(h, ':') == NULL) {
                        SDL_strlcat(h, ":3478", sizeof(u) - 5);
                    }
                    SDL_strlcpy(R.turnSrv, h, sizeof(R.turnSrv));
                    R.turnGot = 1;
                }
            }
        }
        fprintf(stderr, "bt3: relay4: welcome: slot %d, nick \"%s\", %d player(s) in the lobby, the meeting point's TURN: %s%s; control channel %d ms\n", R.slot, R.nick,
                R.players, R.turnGot ? "offered, server " : "none", R.turnGot ? R.turnSrv : "", R.rttMs);
    } else if (strcmp(type, "seated") == 0) { /* (part randsel) the host moved this player (to play / to watch) */
        int k = (int)j_int(s, t, j_get(s, t, 0, "slot"), -1);
        if (k >= 0 && k <= 7) { /* (part espect12: 0 too, and the leader himself moves) */
            if (R.slot == R.rLead) {
                R.rLead = k;
            }
            R.slot = k;
            R.seatGen++;
            fprintf(stderr, "bt3: relay4: moved to place %d (%s)\n", k, k >= 4 ? "watching" : "playing");
        }
    } else if (strcmp(type, "relobby") == 0) { /* (part randsel) the players are back from their fight: the room again */
        parse_roster(s, t, j_get(s, t, 0, "players"));
        R.rosterGen++;
        R.relobbyGen++;
        R.relobbyWhy[0] = '\0';
        j_str(s, t, j_get(s, t, 0, "why"), R.relobbyWhy, sizeof(R.relobbyWhy));
        if (R.started && R.relobbyWhy[0] != '\0') { /* (part espect12) the leader ended the fight (removed a fighter / everybody back) */
            R.toLobbyGen++;
            fprintf(stderr, "bt3: relay4: the leader ended the fight (%s): this copy goes back to the room\n", R.relobbyWhy);
        }
    } else if (strcmp(type, "feedPace") == 0) { /* (part rachajuego13) somebody watches now (live) / nobody any more (quiet) */
        R.feedLive = j_bool(s, t, j_get(s, t, 0, "live"));
        fprintf(stderr, "bt3: relay4: the spectators' feed: %s\n", R.feedLive ? "someone watches: live" : "nobody watches: held, sent in batches");
    } else if (strcmp(type, "feedOff") == 0) { /* (part espect12) the meeting point stopped the spectators' feed */
        char why[12] = "";
        j_str(s, t, j_get(s, t, 0, "why"), why, sizeof(why));
        if (R.feedOn) {
            fprintf(stderr, "bt3: relay4: the meeting point stopped the spectators' feed (%s)\n", why);
        }
        R.feedOn = 0;
        if (SP.on && !SP.ended) { /* (part espect12b) a spectator: the fight cannot be followed past what came */
            SP.ended = 1;
            fprintf(stderr, "bt3: relay4: spectator: the meeting point stopped the feed (%s) at blank %u\n", why, SP.next);
        }
    } else if (strcmp(type, "feedStart") == 0) { /* (part espect12b) a spectator: the session to watch, from its blank 0 */
        char sid[48] = "";
        int c = j_get(s, t, 0, "cfg"), len = c >= 0 ? t[c].end - t[c].start : 0;
        j_str(s, t, j_get(s, t, 0, "sessionId"), sid, sizeof(sid));
        SP.gen++;
        SP.on = 1;
        SP.ended = SP.none = 0;
        SP.waitMs = 0;
        SP.lost = j_bool(s, t, j_get(s, t, 0, "lost"));
        SDL_strlcpy(SP.sid, sid, sizeof(SP.sid));
        SDL_snprintf(SP.cfg, sizeof(SP.cfg), "%.*s", len < (int)sizeof(SP.cfg) - 1 ? len : (int)sizeof(SP.cfg) - 1, c >= 0 ? s + t[c].start : "");
        SP.emitter = (int)j_int(s, t, j_get(s, t, 0, "emitter"), -1);
        SP.told = (unsigned)j_int(s, t, j_get(s, t, 0, "next"), 0);
        parse_looks(s, t, j_get(s, t, 0, "looks")); /* (fixb13) the players' favourites, as in their start: the same select */
        take_seed(s, t, "feedStart");               /* (fixb13b) the players' seed: the same draws */
        SP.next = 0;
        SP.confOk = 0;
        SP.notes = 0;
        SP.msgs = SP.bulks = 0;
        SP.lastNs = now_ns();
        memset(SP.prev, 0, sizeof(SP.prev));
        fprintf(stderr, "bt3: relay4: spectator: following session %s (the emitter is the meeting point's slot %d; it has %u blanks%s)\n", SP.sid,
                SP.emitter, SP.told, SP.lost ? "; ITS START IS NOT THERE ANY MORE" : "");
    } else if (strcmp(type, "feed") == 0) { /* (part espect12b) a spectator: the next blanks, live */
        spec_take_item(s, t, 0);
    } else if (strcmp(type, "feedBulk") == 0) { /* (part espect12b) a spectator who came late: the history, in order */
        int arr = j_get(s, t, 0, "items"), i, ni = j_len(t, arr);
        for (i = 0; i < ni; i++) {
            spec_take_item(s, t, j_at(t, arr, i));
        }
        SP.bulks++;
    } else if (strcmp(type, "feedEnd") == 0) { /* (part espect12b) the session is over (back to the room, or closed) */
        if (SP.on && !SP.ended) {
            fprintf(stderr, "bt3: relay4: spectator: the session's feed ended at blank %u (%u messages)\n", SP.next, SP.msgs);
        }
        SP.ended = 1;
    } else if (strcmp(type, "feedNone") == 0) { /* (part espect12b) nothing to watch now (no fight, or this copy plays) */
        SP.none = 1;
    } else if (strcmp(type, "feedWait") == 0) { /* (part espect12b) a backlog was sent a moment ago: again in a while */
        SP.waitMs = (int)j_int(s, t, j_get(s, t, 0, "retryInMs"), 10000);
    } else if (strcmp(type, "kicked") == 0) { /* (part espect12) the leader removed (or banned) this player from his lobby */
        R.kicked = j_bool(s, t, j_get(s, t, 0, "ban")) ? 2 : 1;
        fprintf(stderr, "bt3: relay4: the lobby's leader %s this player\n", R.kicked == 2 ? "BANNED" : "removed");
    } else if (strcmp(type, "roster") == 0) {
        int arr = j_get(s, t, 0, "players"), i, np = j_len(t, arr), nr = 0;
        for (i = 0; i < np; i++) {
            nr += j_bool(s, t, j_get(s, t, j_at(t, arr, i), "ready"));
        }
        if (np != R.players || nr != R.readyN) {
            fprintf(stderr, "bt3: relay4: lobby %s: %d of 4 players, %d ready\n", R.code, np, nr);
        }
        R.players = np;
        R.readyN = nr;
        parse_roster(s, t, arr);
        R.rosterGen++;
    } else if (strcmp(type, "start") == 0) {
        const char *key;
        char sid[12] = "", kx[40] = "";
        int i;
        R.startNs = now_ns();
        R.slot = (int)j_int(s, t, j_get(s, t, 0, "slot"), R.slot);
        R.t0In = (int)j_int(s, t, j_get(s, t, 0, "t0In"), 1500);
        j_str(s, t, j_get(s, t, 0, "sid32"), sid, sizeof(sid));
        j_str(s, t, j_get(s, t, 0, "key"), kx, sizeof(kx));
        R.sid32 = (uint32_t)strtoul(sid, NULL, 16);
        key = kx;
        for (i = 0; i < 16 && strlen(key) >= 32; i++) {
            R.key[i] = (uint8_t)hex_byte(key + 2 * i);
        }
        memset(kx, 0, sizeof(kx));
        {
            int c = j_get(s, t, 0, "cfg");
            int len = c >= 0 ? t[c].end - t[c].start : 0;
            SDL_snprintf(R.cfg, sizeof(R.cfg), "%.*s", len < (int)sizeof(R.cfg) - 1 ? len : (int)sizeof(R.cfg) - 1, c >= 0 ? s + t[c].start : "");
        }
        {   /* (part 294b) the matchmaker's room: mm.maxFights = the fights a match may have (ranked only: the Worker leaves the
               field OUT in quick = no cap; never 0 / null). Anything but a whole number >= 1 there counts as absent. */
            int mm = j_get(s, t, 0, "mm"), mf = j_get(s, t, mm, "maxFights");
            R.maxFights = mm < 0 || t[mm].type != J_OBJ ? -1 : 0;
            if (mf >= 0 && t[mf].type == J_NUM && memchr(s + t[mf].start, '.', (size_t)(t[mf].end - t[mf].start)) == NULL &&
                j_int(s, t, mf, 0) >= 1) {
                R.maxFights = (int)j_int(s, t, mf, 0);
            }
            /* (part R4) the matchmaker's room: the server's teams of the meeting point's slots (mm.teams [0,0,1,1]), the
               mode and the fixed rules (mm.rules, the same object as start.cfg there); a field missing or of another type
               stays -1 (the session's default rule) */
            R.mmOn = 0;
            R.mmTeams[0] = '\0';
            if (mm >= 0 && t[mm].type == J_OBJ) {
                static const char *const kRule[7] = {"newMechanics", "revive", "fusion", "fusionSec", "fusionBuffs", "twoVsOneBuffs", "timeSec"};
                int tm = j_get(s, t, mm, "teams"), ru = j_get(s, t, mm, "rules"), k, na = 0;
                char mode[12] = "";
                j_str(s, t, j_get(s, t, mm, "mode"), mode, sizeof(mode));
                R.mmOn = 1;
                R.mmRanked = strcmp(mode, "ranked") == 0;
                if (j_len(t, tm) == 4) {
                    for (k = 0; k < 4; k++) {
                        long long v = j_int(s, t, j_at(t, tm, k), -1);
                        R.mmTeams[k] = v == 0 ? 'A' : v == 1 ? 'B' : '?';
                        na += v == 0;
                    }
                    R.mmTeams[4] = '\0';
                    if (na != 2 || strchr(R.mmTeams, '?') != NULL) {
                        R.mmTeams[0] = '\0';
                    }
                }
                for (k = 0; k < 7; k++) {
                    int v = j_get(s, t, ru, kRule[k]);
                    R.mmRule[k] = v < 0 ? -1 : t[v].type == J_LIT ? j_bool(s, t, v) : t[v].type == J_NUM ? (int)j_int(s, t, v, -1) : -1;
                }
                fprintf(stderr, "bt3: relay4: the matchmaker's room: %s, the server's teams %s, rules nm %d revive %d fusion %d (%d s, buffs %d) 2v1 buffs %d "
                                "time %d s, fights cap %d\n", R.mmRanked ? "ranked" : "quick", R.mmTeams[0] ? R.mmTeams : "(none)", R.mmRule[0], R.mmRule[1],
                        R.mmRule[2], R.mmRule[3], R.mmRule[4], R.mmRule[5], R.mmRule[6], R.maxFights);
            }
        }
        {   /* (part menus12, L) the awards rules frozen for this session (start.tags): kept as text for the end menu
               (Relay4_TagsJson; it checks them); none or too long = the build's table */
            int tg = j_get(s, t, 0, "tags");
            int len = tg >= 0 && t[tg].type == J_OBJ ? t[tg].end - t[tg].start : 0;
            R.tagsLen = len > 0 && len < (int)sizeof(R.tags) ? len : 0;
            if (R.tagsLen > 0) {
                memcpy(R.tags, s + t[tg].start, (size_t)len);
            }
            R.tags[R.tagsLen] = '\0';
            fprintf(stderr, "bt3: relay4: the awards' rules: %s (%d bytes)\n", R.tagsLen > 0 ? "the meeting point's" : len > 0 ? "too long: the build's" : "none: the build's", len);
        }
        parse_peers(s, t, j_get(s, t, 0, "peers"));
        parse_looks(s, t, j_get(s, t, 0, "looks")); /* (fixb13) the players' favourites: the select starts on them */
        take_seed(s, t, "start");                   /* (fixb13b) */
        memset(R.streakN, 0, sizeof(R.streakN)); /* (part rachajuego13) */
        memset(R.streakM, 0, sizeof(R.streakM));
        parse_streak(s, t, j_get(s, t, 0, "streak"), "at the start", 0);
        {   /* (part puntos15) start.ranks: the 4 rank letters ("Z".."D" or null), for the select (an older Worker: none) */
            int ra = j_get(s, t, 0, "ranks"), k;
            for (k = 0; k < 4; k++) {
                char l[4] = "";
                R.rankL[k] = 0;
                if (j_len(t, ra) == 4 && j_str(s, t, j_at(t, ra, k), l, sizeof(l)) && l[0] != 0 && l[1] == 0 && strchr("ZSABCD", l[0]) != NULL) {
                    R.rankL[k] = l[0];
                }
            }
        }
        R.turnOnly = j_bool(s, t, j_get(s, t, 0, "turnOnly")); /* (part turn4) */
        {   /* (part espect12) the meeting point chose this copy to send the spectators' feed (BT3_FEED=0: never, testing) */
            const char *fe = getenv("BT3_FEED");
            const char *st = getenv("BT3_TEST_FEED_STALL_MS"), *ru = getenv("BT3_RELAY_URL");
            R.feedOn = j_get(s, t, 0, "feed") >= 0 && !(fe != NULL && strcmp(fe, "0") == 0);
            {   /* (part rachajuego13) start.feed.live: false = nobody watches (quiet); absent = live, as before */
                int lv = j_get(s, t, j_get(s, t, 0, "feed"), "live");
                R.feedLive = lv >= 0 ? j_bool(s, t, lv) : 1;
            }
            /* (testing only, a local meeting point) each feed message waits this long in the line: a slow / stuck upload */
            sFeedStallMs = st != NULL && ru != NULL && strncmp(ru, "ws://127.0.0.1:", 15) == 0 ? atoi(st) : 0;
            R.feedMsgs = R.feedDropped = 0;
            R.feedBytes = 0;
            if (R.feedOn) {
                fprintf(stderr, "bt3: relay4: this copy sends the spectators' feed of the session (2 messages a second, never waited for)\n");
            }
        }
        R.started = 1;
        R.startGen++;
        if (R.mmOn && R.mmRanked) { /* (part puntos15) a ranked set begins (gs/net_points.c) */
            extern void Port_Points_SetStart(void);
            Port_Points_SetStart();
        }
        R.feedSeq = ++sFeedSeq; /* (part espect12b) */
    } else if (strcmp(type, "unready") == 0) { /* (part lobbyfull) the host's start taken back: the places changed */
        R.unreadyGen++;
        fprintf(stderr, "bt3: relay4: the meeting point took the start back (someone joined a free place, or a player left): start again\n");
    } else if (strcmp(type, "room") == 0) { /* (part lobbyfull) the host's rules and free places, to show */
        int rm = j_get(s, t, 0, "room");
        if (rm >= 0 && t[rm].type == J_OBJ && t[rm].end - t[rm].start < (int)sizeof(R.room)) {
            SDL_snprintf(R.room, sizeof(R.room), "%.*s", t[rm].end - t[rm].start, s + t[rm].start);
            R.roomGen++;
        }
    } else if (strcmp(type, "punch") == 0) {
        R.punchNs = now_ns();
        R.punchIn = (int)j_int(s, t, j_get(s, t, 0, "t0In"), 1500);
        R.punchMask |= parse_peers(s, t, j_get(s, t, 0, "peers"));
        R.punchGen++;
    } else if (strcmp(type, "route") == 0) {
        int k = (int)j_int(s, t, j_get(s, t, 0, "peer"), -1);
        char rt[12] = "";
        j_str(s, t, j_get(s, t, 0, "route"), rt, sizeof(rt));
        if (k >= 0 && k < 4) {
            R.route[k] = strcmp(rt, "direct") == 0 ? 1 : 2;
            fprintf(stderr, "bt3: relay4: the meeting point decided link %d-%d: %s\n", R.slot, k, rt);
        }
    } else if (strcmp(type, "fight") == 0) {
        R.fightTold = (int)j_int(s, t, j_get(s, t, 0, "n"), R.fightTold);
    } else if (strcmp(type, "fightDone") == 0) {
        char st[16] = "";
        R.fightDone = (int)j_int(s, t, j_get(s, t, 0, "n"), R.fightDone);
        j_str(s, t, j_get(s, t, 0, "status"), st, sizeof(st));
        R.fightStatusOk = strcmp(st, "ok") == 0;
        if (R.mmOn && R.mmRanked) { /* (part puntos15) a ranked fight closed: its points are coming (gs/net_points.c) */
            extern void Port_Points_Expect(int n);
            Port_Points_Expect(R.fightDone);
        }
        fprintf(stderr, "bt3: relay4: fight %d closed at the meeting point: %s (%d copies reported); match %s-%d\n", R.fightDone, st,
                (int)j_int(s, t, j_get(s, t, 0, "reporters"), 0), R.sessionId, R.fightDone);
        {   /* (part tv15) the matchId of a fight that may go to the TV (for GET /me/tv/uploads after the session) */
            char mid[72] = "";
            if (j_str(s, t, j_get(s, t, 0, "mid"), mid, sizeof(mid)) && mid[0] != '\0') {
                NetTv_FightMid(R.fightDone, mid);
            }
        }
    } else if (strcmp(type, "tvUpload") == 0) { /* (part tv15) this copy uploads fight n's inputs to the TV */
        static char url[2100];
        char id[32] = "";
        int n = (int)j_int(s, t, j_get(s, t, 0, "n"), 0);
        long maxBytes = (long)j_int(s, t, j_get(s, t, 0, "maxBytes"), 0);
        url[0] = '\0';
        if (j_str(s, t, j_get(s, t, 0, "id"), id, sizeof(id)) && j_str(s, t, j_get(s, t, 0, "url"), url, sizeof(url))) {
            fprintf(stderr, "bt3: relay4: the TV wants fight %d: this copy uploads it\n", n);
            NetTv_UploadAsk(n, id, url, maxBytes);
        }
    } else if (strcmp(type, "peer") == 0) {
        int k = (int)j_int(s, t, j_get(s, t, 0, "slot"), -1);
        char st[12] = "";
        j_str(s, t, j_get(s, t, 0, "state"), st, sizeof(st));
        if (k >= 0 && k < 4) {
            if (strcmp(st, "left") == 0) {
                R.peerLeft |= 1u << k;
            } else if (strcmp(st, "gone") == 0) {
                R.peerGone |= 1u << k;
            } else if (strcmp(st, "back") == 0) {
                R.peerGone &= ~(1u << k);
            }
            fprintf(stderr, "bt3: relay4: slot %d %s the meeting point\n", k, strcmp(st, "left") == 0 ? "left" : strcmp(st, "gone") == 0 ? "lost its connection to" : "is back at");
        }
    } else if (strcmp(type, "closed") == 0) {
        int sl = j_get(s, t, 0, "slots");
        j_str(s, t, j_get(s, t, 0, "reason"), R.closedWhy, sizeof(R.closedWhy));
        R.closedSlots[0] = (int)j_int(s, t, j_at(t, sl, 0), -1);
        R.closedSlots[1] = (int)j_int(s, t, j_at(t, sl, 1), -1);
        R.closed = 1;
        fprintf(stderr, "bt3: relay4: the meeting point closed the session: %s%s\n", R.closedWhy, strcmp(R.closedWhy, "link_failed") == 0 ? " (a link could not be opened)" : "");
    } else if (strcmp(type, "error") == 0) {
        j_str(s, t, j_get(s, t, 0, "code"), R.err, sizeof(R.err));
        text[0] = '\0';
        j_str(s, t, j_get(s, t, 0, "detail"), R.errDetail, sizeof(R.errDetail));
        j_str(s, t, j_get(s, t, 0, "message"), text, sizeof(text));
        R.errGen++;
        fprintf(stderr, "bt3: relay4: the meeting point refused: %s%s%s%s%s%s\n", R.err, R.errDetail[0] ? " (" : "", R.errDetail, R.errDetail[0] ? ")" : "",
                err_text(R.err)[0] ? ": " : "", err_text(R.err));
        if (text[0] != '\0') {
            fprintf(stderr, "bt3: relay4: its message: %s\n", text);
        }
    }
    r_unlock();
}

/* (part chat13, testing) BT3_TEST_CHAT="<s>:<all|team>:<text>|...": this copy says each line <s> seconds after its first
   welcome of the run, through the chat (gs/net_chat.c PortChat_RoomSay: its caps too), as if typed. Nothing else. */
static void chat_test_tick(void) {
    static const char *spec;
    static int done, k;
    static uint64_t t0;
    const char *p;
    char item[512];
    int i = 0;
    if (done) {
        return;
    }
    if (spec == NULL) {
        spec = SDL_getenv("BT3_TEST_CHAT"); /* (SDL: UTF-8 on Windows too) */
        if (spec == NULL || !spec[0]) {
            done = 1;
            return;
        }
    }
    r_lock();
    if (t0 == 0 && R.welcomed) {
        t0 = now_ns();
    }
    r_unlock();
    if (t0 == 0) {
        return;
    }
    for (p = spec; *p && i <= k; i++) { /* the k-th item */
        const char *e = strchr(p, '|');
        size_t n = e != NULL ? (size_t)(e - p) : strlen(p);
        if (i == k) {
            char ch[8] = "";
            int at = 0, used = 0;
            SDL_snprintf(item, sizeof(item), "%.*s", (int)(n < sizeof(item) - 1 ? n : sizeof(item) - 1), p);
            if (SDL_sscanf(item, "%d:%7[a-z]:%n", &at, ch, &used) == 2 && used > 0) {
                if (now_ns() - t0 < (uint64_t)at * 1000000000ull) {
                    return;
                }
                fprintf(stderr, "bt3: relay4: chat test line %d (%s): %s\n", k, ch, PortChat_RoomSay(strcmp(ch, "team") == 0, item + used) ? "said" : "not said");
            }
            k++;
            return;
        }
        p = e != NULL ? e + 1 : p + n;
    }
    done = 1;
}

/* The WebSocket's thread: connects, says hello, then takes messages and sends the queued ones until told to stop. */
static int SDLCALL relay_thread(void *arg) {
    static char buf[65536];
    char why[300] = "";
    Ws *w;
    (void)arg;
    w = ws_open(&sUrl, why, sizeof(why));
    r_lock();
    if (w == NULL) {
        R.failed = 1;
        SDL_strlcpy(R.failWhy, why, sizeof(R.failWhy));
        R.ended = 1;
        SDL_memset(sHello, 0, sizeof(sHello)); /* (the token: not kept) */
        sRelayAlive = 0;
        r_unlock();
        return 0;
    }
    R.open = 1;
    R.helloNs = R.lastIoNs = now_ns();
    r_unlock();
    ws_send(w, sHello);
    SDL_memset(sHello, 0, sizeof(sHello)); /* (the token: not kept) */
    for (;;) {
        int n, i, stop;
        char *out[32];
        int outN;
        uint64_t now;
        n = ws_recv(w, buf, sizeof(buf), 100);
        if (n > 0) {
            r_lock();
            R.lastIoNs = now_ns();
            r_unlock();
            on_message(buf, n - 1);
        } else if (n < 0) {
            r_lock();
            R.lost = 1;
            stop = R.stop || R.bye || R.closed || R.errGen > 0; /* (after a refusal the server closes: expected) */
            r_unlock();
            if (!stop) {
                fprintf(stderr, "bt3: relay4: the connection to the meeting point was lost\n");
            }
            break;
        }
        chat_test_tick(); /* (part chat13, testing: BT3_TEST_CHAT) */
        r_lock();
        outN = R.outN;
        memcpy(out, R.out, sizeof(out[0]) * (size_t)outN);
        R.outN = 0;
        stop = R.stop;
        now = now_ns();
        if (outN < 32 && R.welcomed && R.pingNs == 0 && (now - R.lastIoNs > 60000000000ull || !R.firstPing)) {
            /* a "ping" after the welcome (the round trip for T0) and after 60 s without a message (keeps proxies / NATs from closing it);
               Cloudflare answers it without waking the session (PROTOCOL.md 1) */
            out[outN++] = SDL_strdup("ping");
            R.pingNs = now;
            R.firstPing = 1;
        }
        if (R.pingNs != 0 && now - R.pingNs > 30000000000ull) {
            R.pingNs = 0; /* (no pong: another one later) */
        }
        r_unlock();
        for (i = 0; i < outN; i++) {
            if (sFeedStallMs > 0 && strncmp(out[i], "{\"t\":\"feed\"", 11) == 0) {
                SDL_Delay((Uint32)sFeedStallMs); /* (part espect12, testing: a slow line under the feed; local meeting point only) */
            }
            if (!ws_send(w, out[i])) {
                fprintf(stderr, "bt3: relay4: a message to the meeting point could not be sent\n");
            }
            SDL_free(out[i]);
        }
        if (outN > 0) {
            r_lock();
            R.lastIoNs = now_ns();
            r_unlock();
        }
        if (stop) {
            break;
        }
    }
    ws_close(w);
    r_lock();
    R.open = 0;
    R.ended = 1;
    sRelayAlive = 0;
    r_unlock();
    return 0;
}

/* ================================================================================================================
 * UDP: this machine's addresses, STUN, the punching and the links.
 * ================================================================================================================ */
typedef struct {
    int heard, adopted, ready, failed;
    struct sockaddr_in obs, use;
    uint64_t adoptedNs, readyNs, lastReqNs;
    uint32_t seq;
    uint16_t rtt[RTT_RING];
    unsigned nrtt, rttAt;
    unsigned reqs, echoes;      /* since the last result: the loss */
    unsigned roundSamples;      /* round trips measured in the current round */
    uint64_t fightNs;           /* the wall time the current fight's link time counts from */
} Link;
static Link L[4];
/* (part cfg) each link's last round trip in ms (-1 none yet), written by the mesh's thread (rtt_add), read by the UI's
   (Relay4_PingMs): a plain copy, so the UI never sorts the ring the other thread writes */
static int sLinkLastMs[4] = {-1, -1, -1, -1};
extern int Port_NetMeshTestLine(int to, const void *buf, int n, const struct sockaddr_in *addr); /* gs/net.c (testing) */
static struct sockaddr_in sLocal;

static int lan_ip(struct in_addr *out) {
    struct sockaddr_in to, me;
    socklen_t len = sizeof(me);
    int s = (int)socket(AF_INET, SOCK_DGRAM, 0), ok = 0;
    if (s < 0) {
        return 0;
    }
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &to.sin_addr); /* (a documentation address: nothing is sent) */
    if (connect(s, (struct sockaddr *)&to, sizeof(to)) == 0 && getsockname(s, (struct sockaddr *)&me, &len) == 0 && me.sin_addr.s_addr != 0) {
        *out = me.sin_addr;
        ok = 1;
    }
    closesocket(s);
    return ok;
}

/* ================================================================================================================
 * (part turn4, D4 of DIRECT_CONNECTION_RECON.md) TURN PER LINK. Each copy holds one reservation (allocation) at the
 * TURN server the meeting point names in "welcome" (its short-lived login: never in a log), on the mesh's own socket,
 * and gives its relayed address as a "relay" candidate. Each link has two ways: DIRECT (L[k], the punching of part 289)
 * and TURN (T[k]): in the meeting point's mode "b" one side's reservation carries it (relayOf: that side sends from its
 * reservation, the other sends plain UDP to the relayed address; the side with the reservation lets the other's IP in
 * and learns its exact address from its first packets), in mode "a" (TURN-only, or a player hiding his IP) both
 * sides' (each sends from its own reservation to the other's relayed address). Both ways are punched and measured at
 * the connection; the meeting point decides (direct unless TURN is clearly better; TURN when direct failed). In the
 * session a link goes from direct to TURN when the direct way goes quiet for 1 s, or when TURN is clearly better for
 * 15 s, and NEVER back (the owner's rule, 2026-11-25: in a fight only direct -> TURN). Packets are taken from both ways
 * always, so the two ends may switch a moment apart. Only the transport: nothing here is the game's state.
 * ================================================================================================================ */
enum { PATH_DIRECT = 0, PATH_TURN = 1 };
static Link T[4]; /* each link's TURN way: its packets, round trips and loss (L[k] = the direct way's) */
static struct {
    int on;    /* a TURN way may carry this link */
    int mine;  /* this copy's reservation carries it: mode "a", or "b" with relayOf = this copy */
    int both;  /* mode "a" (both sides' reservations) */
    int tgtKnown;
    struct sockaddr_in peerRelay; /* the other's relayed address (mode "a", or "b" with relayOf = the other) */
    struct sockaddr_in tgt;       /* mine: where the reservation sends (mode "a" the other's relayed address; "b" learned) */
} TX[4];
static int sTurnHave, sTurnTried;     /* this copy holds a reservation; (one try a lobby) */
static char sTurnRelay[40];           /* its relayed address, "ip:port" */
static int sHideIp = -1;              /* "Hide my IP" (BT3_HIDE_IP / online_hide_ip): only the relay goes out, TURN both sides */
static int sRouteTurn[4];             /* the session's route of each link: 0 direct, 1 TURN (direct -> TURN only) */
static int sTurnOk[4];                /* the TURN way was measured at the connection (a fallback is there) */
static unsigned sSwitches[4];         /* route changes in the current fight */
static int sBetter[4];                /* consecutive checks with TURN clearly better */
static uint64_t sDirHeardNs[4], sTurnHeardNs[4], sLastTickNs, sLastBetterNs, sLastBackupNs[4];
static uint64_t sSecDirNs[4], sSecTurnNs[4]; /* the current fight's time on each route */
/* bytes through TURN as they go on the wire (with TURN's own headers): this copy's sent / received per link of the
   meeting point, for the current fight (F) and the whole session (S); logged at each fight's result and at the end */
static unsigned long long sTurnTxF[4], sTurnRxF[4], sTurnTxS[4], sTurnRxS[4];

/* (testing only, with a local meeting point: ws:// to a numeric loopback / private / documentation address) */
static int test_local(void) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sUrl.secure || sscanf(sUrl.host, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
        return 0;
    }
    return a == 127 || a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31) || (a == 198 && b == 51 && c == 100);
}
/* BT3_TEST_NO_DIRECT=<slots of the meeting point, e.g. 13>: the direct way to / from them is dropped (a NAT with no direct
   way, on one machine); BT3_TEST_CUT_DIRECT=<slot>:<s>: the same from s seconds after this copy told / heard of its first
   fight's start (fight_announce, 60 blanks into the fight) */
static uint64_t sOnNs, sFight1Ns;
static int direct_cut(int k) {
    static int init, noMask, cutK = -1, cutS;
    if (!init) {
        const char *e = SDL_getenv("BT3_TEST_NO_DIRECT"), *c = SDL_getenv("BT3_TEST_CUT_DIRECT");
        init = 1;
        if (test_local()) {
            for (; e != NULL && *e; e++) {
                if (*e >= '0' && *e <= '3') {
                    noMask |= 1 << (*e - '0');
                }
            }
            if (c != NULL && c[0] >= '0' && c[0] <= '3' && c[1] == ':') {
                cutK = c[0] - '0';
                cutS = atoi(c + 2);
            }
            if (noMask || cutK >= 0) {
                fprintf(stderr, "bt3: relay4: (testing) the direct way is dropped: to slots mask %x always, to slot %d after %d s of session\n", noMask, cutK, cutS);
            }
        }
    }
    if (noMask & 1 << k) {
        return 1;
    }
    return k == cutK && sOn && sFight1Ns != 0 && now_ns() - sFight1Ns >= (uint64_t)cutS * 1000000000ull;
}

/* Sends on the link's TURN way. 1 = it went out. */
static int turn_send(int k, const void *buf, int n) {
    int w;
    if (!TX[k].on) {
        return 0;
    }
    if (TX[k].mine) {
        if (!TX[k].tgtKnown || (w = Relay_Send(sSock, buf, n, &TX[k].tgt)) <= 0) {
            return 0;
        }
    } else {
        if (sendto(sSock, (const char *)buf, n, 0, (const struct sockaddr *)&TX[k].peerRelay, sizeof(TX[k].peerRelay)) != n) {
            return 0;
        }
        w = n;
    }
    sTurnTxF[k] += (unsigned)w;
    sTurnTxS[k] += (unsigned)w;
    return 1;
}

static void punch_send_on(int k, int path, const struct sockaddr_in *to, int flags, uint32_t echoMs, uint32_t echoSeq) {
    uint8_t p[PUNCH_LEN];
    uint32_t w[7];
    Link *lk = path == PATH_TURN ? &T[k] : &L[k];
    w[0] = MAGIC4;
    w[1] = T_MESH_PUNCH;
    w[2] = R.sid32;
    w[3] = (uint32_t)sMe | (uint32_t)k << 8 | (uint32_t)flags << 16;
    w[4] = ++lk->seq;
    w[5] = now_ms32();
    w[6] = flags & F_ECHO ? echoMs : echoSeq;
    memcpy(p, w, sizeof(w));
    if (flags & F_ECHO) {
        memcpy(p + 16, &echoSeq, 4); /* (an echo carries the request's sequence in place of its own) */
    }
    crypto_blake2b_keyed(p + PUNCH_SIGNED, 8, R.key, 16, p, PUNCH_SIGNED);
    if (path == PATH_TURN) {
        turn_send(k, p, PUNCH_LEN);
        return;
    }
    if (direct_cut(k)) {
        return;
    }
    if (sOn && Port_NetMeshTestLine(k, p, PUNCH_LEN, to)) {
        return; /* (testing: BT3_NET_LATENCY holds it back as the mesh's packets) */
    }
    sendto(sSock, (const char *)p, PUNCH_LEN, 0, (const struct sockaddr *)to, sizeof(*to));
}
static void punch_send(int k, const struct sockaddr_in *to, int flags, uint32_t echoMs, uint32_t echoSeq) {
    punch_send_on(k, PATH_DIRECT, to, flags, echoMs, echoSeq);
}

static int link_flags(int k) {
    int f = L[k].heard ? F_HEARD : 0;
    if (sMe < k && L[k].adopted) {
        f |= F_NOM;
    }
    if (sMe > k && L[k].adopted) {
        f |= F_NOMOK;
    }
    return f;
}

static void rtt_add(int k, int path, uint32_t ms) {
    Link *lk = path == PATH_TURN ? &T[k] : &L[k];
    if (ms > 10000) {
        return;
    }
    lk->rtt[lk->rttAt++ % RTT_RING] = (uint16_t)ms;
    if (!sOn || sRouteTurn[k] == (path == PATH_TURN)) { /* (part turn4) the ping shown is the way the link uses */
        __atomic_store_n(&sLinkLastMs[k], (int)ms, __ATOMIC_RELAXED);
    }
    if (lk->nrtt < RTT_RING) {
        lk->nrtt++;
    }
    lk->roundSamples++;
    if (path == PATH_TURN && !lk->ready) {
        lk->ready = 1; /* (the TURN way: open with its first echo) */
        lk->readyNs = now_ns();
    }
}

static int cmp_u16(const void *a, const void *b) {
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}
/* A way's round trip at percentile pc (0..100) over its samples (the last `last` of them; 0 = all); -1 none. */
static int rtt_pct_of(const Link *lk, int pc, unsigned last) {
    uint16_t v[RTT_RING];
    unsigned n = lk->nrtt, i;
    if (last != 0 && last < n) {
        n = last;
    }
    if (n == 0) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        v[i] = lk->rtt[(lk->rttAt - 1 - i) % RTT_RING]; /* (the newest first) */
    }
    qsort(v, n, sizeof(v[0]), cmp_u16);
    i = n * (unsigned)pc / 100;
    return v[i < n ? i : n - 1];
}
static double loss_of(const Link *lk) {
    unsigned sent = lk->reqs > 1 ? lk->reqs - 1 : 0; /* (the last one may be on its way) */
    if (sent == 0 || lk->echoes >= sent) {
        return 0.0;
    }
    return (double)(sent - lk->echoes) * 100.0 / sent;
}
/* The link's round trip / loss on the way it uses (TURN once switched) */
static int rtt_pct(int k, int pc) {
    return rtt_pct_of(sRouteTurn[k] ? &T[k] : &L[k], pc, 0);
}
static double loss_pct(int k) {
    return loss_of(sRouteTurn[k] ? &T[k] : &L[k]);
}

/* A punch packet came (connection or mesh): checked; answered; the link's state moves on. */
static void punch_take(const uint8_t *p, int n, const struct sockaddr_in *from, int path) {
    uint32_t w[7];
    uint8_t mac[8], d = 0;
    int k, to, flags, i;
    char at[40];
    if (n < PUNCH_LEN || sMe < 0) {
        return;
    }
    memcpy(w, p, sizeof(w));
    k = (int)(w[3] & 0xFF);
    to = (int)(w[3] >> 8 & 0xFF);
    flags = (int)(w[3] >> 16 & 0xFF);
    if (w[0] != MAGIC4 || w[1] != T_MESH_PUNCH || w[2] != R.sid32 || to != sMe || k < 0 || k > 3 || k == sMe) {
        return;
    }
    crypto_blake2b_keyed(mac, 8, R.key, 16, p, PUNCH_SIGNED);
    for (i = 0; i < 8; i++) {
        d |= (uint8_t)(mac[i] ^ p[PUNCH_SIGNED + i]);
    }
    if (d != 0) {
        return; /* (another session's, or forged) */
    }
    if (path == PATH_TURN) { /* (part turn4) the TURN way: measured and answered on it; no choosing of addresses */
        if (!TX[k].on) {
            return;
        }
        if (TX[k].mine && !TX[k].tgtKnown) {
            TX[k].tgt = *from; /* (mode "b": the exact address the other's packets reach the reservation from) */
            TX[k].tgtKnown = 1;
        }
        if (flags & F_ECHO) {
            rtt_add(k, PATH_TURN, now_ms32() - w[6]);
            T[k].echoes++;
        }
        if (!T[k].heard) {
            T[k].heard = 1;
            fprintf(stderr, "bt3: relay4: link %d-%d: first signed packet from slot %d through TURN (%s), %u ms after the session began\n", sMe, k, k,
                    TX[k].both ? "both sides' reservations" : TX[k].mine ? "this copy's reservation" : "its reservation",
                    (unsigned)((now_ns() - R.startNs) / 1000000ull));
        }
        if (flags & F_REQ) {
            punch_send_on(k, PATH_TURN, NULL, F_ECHO | F_HEARD, w[5], w[4]);
        }
        return;
    }
    if (direct_cut(k)) {
        return; /* (testing) */
    }
    sDirHeardNs[k] = now_ns();
    if (flags & F_ECHO) {
        rtt_add(k, PATH_DIRECT, now_ms32() - w[6]);
        L[k].echoes++;
    }
    if (!L[k].heard) {
        L[k].heard = 1;
        L[k].obs = *from;
        addr_text(from, at, sizeof(at));
        fprintf(stderr, "bt3: relay4: link %d-%d: first signed packet from slot %d (%s), %u ms after the session began\n", sMe, k, k, at,
                (unsigned)((now_ns() - R.startNs) / 1000000ull));
    }
    if (sOn) { /* (the mesh runs: its addresses are fixed; only answered) */
        if (flags & F_REQ) {
            punch_send(k, from, F_ECHO | F_HEARD, w[5], w[4]);
        }
        return;
    }
    if (sMe < k) { /* this side chooses the pair of addresses: the first one the other's packets came from */
        if (!L[k].adopted) {
            L[k].adopted = 1;
            L[k].use = *from;
            L[k].adoptedNs = now_ns();
        }
        if ((flags & F_NOMOK) && same_addr4(from, &L[k].use) && !L[k].ready) {
            L[k].ready = 1;
            L[k].readyNs = now_ns();
            addr_text(&L[k].use, at, sizeof(at));
            fprintf(stderr, "bt3: relay4: link %d-%d: DIRECT through %s (this side chose it, slot %d confirmed)\n", sMe, k, at, k);
        }
    } else { /* the other side (the lower slot) chooses: its chosen packets carry F_NOM */
        if (!L[k].adopted) {
            L[k].use = *from; /* (where to answer meanwhile) */
        }
        if (flags & F_NOM) {
            if (!L[k].adopted || !same_addr4(from, &L[k].use)) {
                L[k].use = *from;
                L[k].adopted = 1;
            }
            if (!L[k].ready) {
                L[k].ready = 1;
                L[k].readyNs = now_ns();
                addr_text(&L[k].use, at, sizeof(at));
                fprintf(stderr, "bt3: relay4: link %d-%d: DIRECT through %s (slot %d chose it)\n", sMe, k, at, k);
            }
        }
    }
    if (flags & F_REQ) {
        punch_send(k, from, F_ECHO | link_flags(k), w[5], w[4]);
    }
}

/* STUN (RFC 5389) binding answers to pick out of the socket while the connection is made. */
static uint8_t sStunTx[12];
static int sStunGot;
static struct sockaddr_in sStunMapped;

/* (part turn4) What came on the socket, before anything else reads it: a packet of this copy's TURN server is unwrapped
   (the other copy's packet inside it, or the server's own business: consumed), and the packet is placed on a link of
   the meeting point (its slot) and a way (*path). -1 = on no link known (a STUN answer, a first packet...), -2 = nothing
   more to do with it. */
static int inbound(uint8_t *pkt, int *n, struct sockaddr_in *from, int *path) {
    int k;
    *path = PATH_DIRECT;
    if (*n >= 20 && pkt[0] == 0x01 && pkt[1] == 0x01 && memcmp(pkt + 8, sStunTx, 12) == 0) {
        return -1; /* (a STUN answer: the TURN server may be the STUN server too) */
    }
    if (sTurnHave && Relay_IsServer(from)) {
        uint8_t *d = NULL;
        int len = 0, wire = *n;
        if (Relay_Unwrap(pkt, *n, from, &d, &len) != 1 || len <= 0) {
            return -2;
        }
        memmove(pkt, d, (size_t)len);
        *n = len;
        *path = PATH_TURN;
        for (k = 0; k < 4; k++) {
            if (TX[k].on && TX[k].mine && TX[k].tgtKnown && same_addr4(from, &TX[k].tgt)) {
                break;
            }
        }
        if (k == 4 && len >= PUNCH_LEN) { /* (not placed yet, mode "b": a punch says whose; punch_take checks it and learns the address) */
            uint32_t w3;
            memcpy(&w3, pkt + 12, 4);
            k = (int)(w3 & 0xFF);
            if (k < 0 || k > 3 || !TX[k].on || !TX[k].mine || TX[k].tgtKnown) {
                k = 4;
            }
        }
        if (k == 4) {
            return -1;
        }
        sTurnRxF[k] += (unsigned)wire;
        sTurnRxS[k] += (unsigned)wire;
        return k;
    }
    for (k = 0; k < 4; k++) {
        if (TX[k].on && !TX[k].mine && same_addr4(from, &TX[k].peerRelay)) {
            *path = PATH_TURN; /* (the other's reservation sends from its relayed address) */
            sTurnRxF[k] += (unsigned)*n;
            sTurnRxS[k] += (unsigned)*n;
            return k;
        }
    }
    for (k = 0; k < 4; k++) {
        if (k != sMe && (L[k].ready || L[k].adopted) && same_addr4(from, &L[k].use)) {
            return k;
        }
    }
    return -1;
}

/* Everything that came on the socket: punches answered, a STUN answer kept, the rest dropped. */
static void pump(void) {
    uint8_t p[1500];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = (int)recvfrom(sSock, (char *)p, (int)sizeof(p), 0, (struct sockaddr *)&from, &fl), path = PATH_DIRECT;
        uint32_t magic, type;
        if (n < 0) {
            break;
        }
        if (inbound(p, &n, &from, &path) == -2) {
            continue;
        }
        if (path == PATH_DIRECT && n >= 20 && p[0] == 0x01 && p[1] == 0x01 && memcmp(p + 8, sStunTx, 12) == 0) {
            int at;
            for (at = 20; at + 4 <= n;) {
                int ty = p[at] << 8 | p[at + 1], len = p[at + 2] << 8 | p[at + 3];
                if (at + 4 + len > n) {
                    break;
                }
                if ((ty == 0x0020 || ty == 0x0001) && len >= 8 && p[at + 5] == 0x01) {
                    const uint8_t *v = &p[at + 4];
                    unsigned port = (unsigned)(v[2] << 8 | v[3]);
                    uint8_t ip[4] = {v[4], v[5], v[6], v[7]};
                    if (ty == 0x0020) {
                        port ^= 0x2112;
                        ip[0] ^= 0x21; ip[1] ^= 0x12; ip[2] ^= 0xA4; ip[3] ^= 0x42;
                    }
                    memset(&sStunMapped, 0, sizeof(sStunMapped));
                    sStunMapped.sin_family = AF_INET;
                    memcpy(&sStunMapped.sin_addr, ip, 4);
                    sStunMapped.sin_port = htons((uint16_t)port);
                    sStunGot = 1;
                    break;
                }
                at += 4 + ((len + 3) & ~3);
            }
            continue;
        }
        if (n < 8) {
            continue;
        }
        memcpy(&magic, p, 4);
        memcpy(&type, p + 4, 4);
        if (magic == MAGIC4 && type == T_MESH_PUNCH && R.started && (path == PATH_TURN || envs("BT3_TEST_RELAY_DEAF") == NULL)) { /* (testing: DEAF = a NAT that lets nothing in; part turn4: its answers from the TURN server it asked still come, as in a real NAT) */
            punch_take(p, n, &from, path);
        }
    }
}

/* One STUN server's view of this socket's address ("host:port"). 1 = `out` filled. */
static int stun_ask(const char *server, struct sockaddr_in *out) {
    char host[200], *colon;
    struct addrinfo hints, *res = NULL;
    uint8_t req[20];
    int tries, i;
    SDL_strlcpy(host, server, sizeof(host));
    colon = strrchr(host, ':');
    if (colon == NULL) {
        return 0;
    }
    *colon = '\0';
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, colon + 1, &hints, &res) != 0 || res == NULL) {
        fprintf(stderr, "bt3: relay4: STUN server %s: its name could not be resolved\n", server);
        return 0;
    }
    memset(req, 0, sizeof(req));
    req[1] = 0x01;
    req[4] = 0x21; req[5] = 0x12; req[6] = 0xA4; req[7] = 0x42;
    for (i = 8; i < 20; i++) {
        req[i] = (uint8_t)SDL_rand(256);
    }
    memcpy(sStunTx, req + 8, 12);
    sStunGot = 0;
    for (tries = 0; tries < 3 && !sStunGot; tries++) {
        uint64_t t0 = now_ns();
        sendto(sSock, (const char *)req, sizeof(req), 0, res->ai_addr, (int)res->ai_addrlen);
        while (!sStunGot && now_ns() - t0 < 500000000ull) {
            pump();
            SDL_Delay(5);
        }
    }
    freeaddrinfo(res);
    if (sStunGot) {
        *out = sStunMapped;
    }
    memset(sStunTx, 0, sizeof(sStunTx));
    return sStunGot;
}

/* This copy's candidates: its local-network address (as "host", if private) and what the STUN servers saw ("srflx", if
   public). `json` = the "cand" array; *symmetric: two servers saw two different ports (-1: not known). */
static char sServers[2][200];
static int sServerN;
static void gather_cands(char *json, size_t size, int *symmetric, struct sockaddr_in *seen) {
    struct in_addr lan;
    struct sockaddr_in m[2];
    int got[2] = {0, 0}, i, n = 0;
    char a[40], b[40];
    size_t at = 0;
    *symmetric = -1;
    memset(seen, 0, sizeof(*seen));
    at += (size_t)SDL_snprintf(json + at, size - at, "[");
    if (envs("BT3_TEST_RELAY_LOOPBACK") != NULL) {
        /* (testing on one machine without the firewall's question: the socket is on 127.0.0.1 and its "host" candidate is
           written 10.b.c.d for 127.b.c.d, which the meeting point takes as private; the other copies turn it back) */
        uint32_t ip = ntohl(sLocal.sin_addr.s_addr);
        at += (size_t)SDL_snprintf(json + at, size - at, "{\"k\":\"host\",\"a\":\"10.%u.%u.%u:%u\"}", ip >> 16 & 0xFF, ip >> 8 & 0xFF, ip & 0xFF,
                                   (unsigned)ntohs(sLocal.sin_port));
        n++;
        fprintf(stderr, "bt3: relay4: candidates (testing, BT3_TEST_RELAY_LOOPBACK): host 10.%u.%u.%u:%u = 127.%u.%u.%u\n", ip >> 16 & 0xFF, ip >> 8 & 0xFF,
                ip & 0xFF, (unsigned)ntohs(sLocal.sin_port), ip >> 16 & 0xFF, ip >> 8 & 0xFF, ip & 0xFF);
    } else if (lan_ip(&lan)) {
        struct sockaddr_in h = sLocal;
        h.sin_addr = lan;
        addr_text(&h, a, sizeof(a));
        if (ip_private(ntohl(lan.s_addr))) {
            at += (size_t)SDL_snprintf(json + at, size - at, "{\"k\":\"host\",\"a\":\"%s\"}", a);
            n++;
            fprintf(stderr, "bt3: relay4: candidate: this machine's local-network address %s\n", a);
        } else if (ip_public(ntohl(lan.s_addr)) && sServerN == 0) {
            at += (size_t)SDL_snprintf(json + at, size - at, "{\"k\":\"srflx\",\"a\":\"%s\"}", a);
            n++;
            fprintf(stderr, "bt3: relay4: candidate: this machine's own public address %s (no NAT)\n", a);
        }
    }
    for (i = 0; i < sServerN; i++) {
        got[i] = stun_ask(sServers[i], &m[i]);
        if (got[i]) {
            addr_text(&m[i], a, sizeof(a));
            fprintf(stderr, "bt3: relay4: STUN server %s sees this copy as %s\n", sServers[i], a);
        } else {
            fprintf(stderr, "bt3: relay4: STUN server %s did not answer\n", sServers[i]);
        }
    }
    if (got[0] && got[1]) {
        *symmetric = !same_addr4(&m[0], &m[1]);
        addr_text(&m[0], a, sizeof(a));
        addr_text(&m[1], b, sizeof(b));
        fprintf(stderr, "bt3: relay4: NAT: %s (%s / %s)\n", *symmetric ? "SYMMETRIC (each server saw another mapping): direct links may fail (TURN carries them, part turn4)"
                                                                 : "the same mapping for both servers (not symmetric)", a, b);
    } else if (sServerN == 0) {
        fprintf(stderr, "bt3: relay4: no STUN server is set (BT3_STUN_SERVERS): only the local-network address goes out; players behind other routers "
                        "will not reach this copy directly (only through TURN)\n");
    } else {
        fprintf(stderr, !got[0] && !got[1] ? "bt3: relay4: no STUN server answered: the session goes on with the local-network address only (players behind "
                                             "other routers will not reach this copy directly: only through TURN)\n"
                                           : "bt3: relay4: NAT: not known (two STUN servers are needed to find a symmetric NAT)\n");
    }
    for (i = 0; i < 2; i++) {
        if (got[i]) {
            uint32_t ip = ntohl(m[i].sin_addr.s_addr);
            if (seen->sin_port == 0) {
                *seen = m[i]; /* (the first server's: the one the lobby asks again; a symmetric NAT gives the second another) */
            }
            if (ip_public(ip)) {
                addr_text(&m[i], a, sizeof(a));
                if (strstr(json, a) == NULL) {
                    at += (size_t)SDL_snprintf(json + at, size - at, "%s{\"k\":\"srflx\",\"a\":\"%s\"}", n ? "," : "", a);
                    n++;
                }
            }
        }
    }
    SDL_snprintf(json + at, size - at, "]");
}

/* (part turn4) "Hide my IP": BT3_HIDE_IP=1 / 0, or the setting online_hide_ip (bt3_settings.txt; no menu item yet). */
extern int Port_Setting(const char *name, int def); /* plat_settings.c */
static int hide_ip(void) {
    if (sHideIp < 0) {
        const char *e = SDL_getenv("BT3_HIDE_IP");
        sHideIp = e != NULL ? atoi(e) != 0 : Port_Setting("online_hide_ip", 0) != 0;
        if (sHideIp) {
            fprintf(stderr, "bt3: relay4: \"Hide my IP\" is on: only the TURN relay address goes out, and every link goes through TURN on both sides\n");
        }
    }
    return sHideIp;
}

/* (part turn4) This copy's reservation at the meeting point's TURN server ("welcome"), once a lobby: before the first
   "ready" (PROTOCOL.md: "ready" after the reservation). At most one Relay_Allocate (a refused login stops at its second
   answer; no answer: 10 tries of 0.7 s, 3478 / 53). The login is wiped from here once used (the TURN client keeps its
   own copy for the refreshes). */
static void turn_prepare(void) {
    char srv[200], user[256], pass[256], out[40];
    int got;
    if (sTurnTried) {
        return;
    }
    sTurnTried = 1;
    r_lock();
    got = R.turnGot;
    SDL_strlcpy(srv, R.turnSrv, sizeof(srv));
    SDL_strlcpy(user, R.turnUser, sizeof(user));
    SDL_strlcpy(pass, R.turnPass, sizeof(pass));
    Port_Login_Wipe(R.turnUser, sizeof(R.turnUser));
    Port_Login_Wipe(R.turnPass, sizeof(R.turnPass));
    r_unlock();
    if (!got) {
        fprintf(stderr, "bt3: relay4: TURN: the meeting point gave no TURN server: links without a direct way cannot be made%s\n",
                hide_ip() ? " (and \"Hide my IP\" needs TURN: this copy cannot connect)" : "");
        return;
    }
    if (Relay_Allocate(sSock, srv, user, pass, out, (int)sizeof(out))) {
        sTurnHave = 1;
        SDL_strlcpy(sTurnRelay, out, sizeof(sTurnRelay));
        fprintf(stderr, "bt3: relay4: TURN: relay address %s reserved at %s (UDP)\n", out, srv);
    } else {
        int e = Relay_LastError();
        fprintf(stderr, "bt3: relay4: TURN: no relay address at %s (%s): links without a direct way cannot be made%s\n", srv,
                e == 401 ? "the server refused the login: expired or wrong" : e != 0 ? "the server refused it" : "no answer", hide_ip() ? "; \"Hide my IP\" needs TURN" : "");
        if (e != 0 && e != 401) {
            fprintf(stderr, "bt3: relay4: TURN: its error %d\n", e);
        }
    }
    Port_Login_Wipe(user, sizeof(user));
    Port_Login_Wipe(pass, sizeof(pass));
}

/* (part turn4) The "cand" array as it goes in "ready": with "Hide my IP" only the relay address (or none), else the
   gathered ones plus the relay address. Testing (BT3_TEST_RELAY_LOOPBACK): a local TURN server's 127.0.0.d is written
   198.18.0.d (the meeting point takes no loopback address; the other copies turn it back, parse_cands). */
static void cands_finish(char *json, size_t size) {
    char rel[48] = "";
    size_t at;
    if (sTurnHave) {
        unsigned a = 0, b = 0, c = 0, d = 0, port = 0;
        if (envs("BT3_TEST_RELAY_LOOPBACK") != NULL && sscanf(sTurnRelay, "%u.%u.%u.%u:%u", &a, &b, &c, &d, &port) == 5 && a == 127 && b == 0 && c == 0) {
            SDL_snprintf(rel, sizeof(rel), "198.18.0.%u:%u", d, port);
        } else {
            SDL_strlcpy(rel, sTurnRelay, sizeof(rel));
        }
    }
    if (hide_ip()) {
        if (rel[0] != '\0') {
            SDL_snprintf(json, size, "[{\"k\":\"relay\",\"a\":\"%s\"}]", rel);
        } else {
            SDL_snprintf(json, size, "[]");
        }
        return;
    }
    at = strlen(json);
    {   /* the public address the TURN server saw, when no STUN server gave one (it is the same NAT mapping: a direct way may
           open on it, and the other's reservation can let this copy's IP in) */
        struct sockaddr_in mp;
        char ma[40];
        if (sTurnHave && Relay_Mapped(&mp) && ip_public(ntohl(mp.sin_addr.s_addr)) && strstr(json, "\"srflx\"") == NULL && at >= 2 && json[at - 1] == ']') {
            addr_text(&mp, ma, sizeof(ma));
            SDL_snprintf(json + at - 1, size - (at - 1), "%s{\"k\":\"srflx\",\"a\":\"%s\"}]", at > 2 ? "," : "", ma);
            at = strlen(json);
            fprintf(stderr, "bt3: relay4: candidate: the public address the TURN server saw, %s (no STUN answer gave one)\n", ma);
        }
    }
    if (rel[0] == '\0' || at < 2 || json[at - 1] != ']' || strstr(json, rel) != NULL) {
        return;
    }
    SDL_snprintf(json + at - 1, size - (at - 1), "%s{\"k\":\"relay\",\"a\":\"%s\"}]", at > 2 ? "," : "", rel);
}

/* (part turn4) The TURN way of each link of `mask`, from "start" / "punch": the meeting point's mode and relayOf, the
   other's relay address. With this copy's reservation, the other's addresses are let in (mode "a": its relay address;
   "b": the IPs of its candidates, as a TURN permission is by IP only). */
static void turn_links_setup(unsigned mask) {
    int k, c;
    char at[40];
    for (k = 0; k < 4; k++) {
        int relayOf, havePeerRelay = 0;
        char mode;
        Cands pc;
        if (!(mask & 1u << k) || k == sMe) {
            continue;
        }
        r_lock();
        pc = R.pc[k];
        mode = R.pmode[k];
        relayOf = R.prelay[k];
        r_unlock();
        memset(&TX[k], 0, sizeof(TX[k]));
        for (c = 0; c < pc.n; c++) {
            if (pc.kind[c] == 'r' && !havePeerRelay) {
                TX[k].peerRelay = pc.a[c];
                havePeerRelay = 1;
            }
        }
        if (mode == 0) { /* (a meeting point before this part: one side, the lower slot) */
            mode = 'b';
            relayOf = sMe < k ? sMe : k;
        }
        if (mode == 'b' && (relayOf != sMe && relayOf != k)) {
            relayOf = sMe < k ? sMe : k;
        }
        if (mode == 'b' && !(relayOf == sMe ? sTurnHave : havePeerRelay)) {
            /* the side the meeting point named has no reservation: the other side's carries the link, if it has one (both
               ends see the same: each knows its own reservation and the other's relay candidate) */
            relayOf = relayOf == sMe ? k : sMe;
        }
        TX[k].both = mode == 'a';
        TX[k].mine = sTurnHave && (TX[k].both || relayOf == sMe);
        TX[k].on = TX[k].both ? sTurnHave && havePeerRelay : relayOf == sMe ? sTurnHave : havePeerRelay;
        if (TX[k].on && TX[k].mine) {
            if (TX[k].both) {
                TX[k].tgt = TX[k].peerRelay;
                TX[k].tgtKnown = 1;
                Relay_Permit(sSock, &TX[k].peerRelay);
            } else {
                int n = 0;
                for (c = 0; c < pc.n; c++) {
                    if (pc.kind[c] != 'r') {
                        Relay_Permit(sSock, &pc.a[c]);
                        n++;
                    }
                }
                if (n == 0) {
                    TX[k].on = 0; /* (no address of it to let in) */
                }
            }
        }
        addr_text(&TX[k].peerRelay, at, sizeof(at));
        fprintf(stderr, "bt3: relay4: link %d-%d: TURN way %s (mode %c, %s)\n", sMe, k, TX[k].on ? "possible" : "NOT possible", mode,
                TX[k].both ? "both sides' reservations" : relayOf == sMe ? "this copy's reservation" : havePeerRelay ? at : "the other side has no relay address");
    }
}

/* (part turn4) The bytes through TURN of this copy (what it sent / received on the wire), per link: the current fight's
   (`fight` 1) or the session's. */
static unsigned sWIn; /* (defined below: the meeting point's slots that have a copy) */
static void turn_bytes_log(const char *when, int fight) {
    int k;
    unsigned long long tx = 0, rx = 0;
    char line[300] = "";
    for (k = 0; k < 4; k++) {
        unsigned long long a = fight ? sTurnTxF[k] : sTurnTxS[k], b = fight ? sTurnRxF[k] : sTurnRxS[k];
        if (k == sMe || !(sWIn & 1u << k)) {
            continue;
        }
        tx += a;
        rx += b;
        SDL_snprintf(line + strlen(line), sizeof(line) - strlen(line), " link %d-%d %s sent %llu B / received %llu B;", sMe, k, sRouteTurn[k] ? "(TURN)" : "(direct)", a, b);
    }
    fprintf(stderr, "bt3: relay4: TURN bytes %s:%s this copy %llu B sent + %llu B received = %llu B\n", when, line, tx, rx, tx + rx);
}

/* (part turn4) The end of a lobby / session with a reservation: its bytes logged (a session) and the reservation given up
   (one refresh with a lifetime of 0). Only from the thread that uses the socket, while it is open. */
static void turn_end(void) {
    if (sTurnHave && sSock >= 0) {
        if (sOn) {
            turn_bytes_log("of the whole session", 0);
        }
        Relay_Close(sSock);
        fprintf(stderr, "bt3: relay4: TURN: the relay address was given up\n");
    }
    sTurnHave = 0;
}

/* (part turn4) A new lobby: nothing of the last one's TURN. */
static void turn_reset(void) {
    memset(T, 0, sizeof(T));
    memset(TX, 0, sizeof(TX));
    memset(sRouteTurn, 0, sizeof(sRouteTurn));
    memset(sTurnOk, 0, sizeof(sTurnOk));
    memset(sSwitches, 0, sizeof(sSwitches));
    memset(sBetter, 0, sizeof(sBetter));
    memset(sTurnTxF, 0, sizeof(sTurnTxF));
    memset(sTurnRxF, 0, sizeof(sTurnRxF));
    memset(sTurnTxS, 0, sizeof(sTurnTxS));
    memset(sTurnRxS, 0, sizeof(sTurnRxS));
    memset(sTurnHeardNs, 0, sizeof(sTurnHeardNs));
    memset(sLastBackupNs, 0, sizeof(sLastBackupNs));
    sTurnHave = sTurnTried = 0;
    sTurnRelay[0] = '\0';
    sHideIp = -1;
    sOnNs = sFight1Ns = 0;
}

static char sMenuTeams[8]; /* (part 297) the host's teams for the Worker's slots 0..3, "A" / "B" each ("" = none chosen) */
/* (part lobbyfull) the host's free places ("free": H a player, C a CPU, E empty, per slot of the meeting point; "" = the 4
   players as before) and the room's rules (the session's configuration word, gs/net.c sSessCfg's low 24 bits) and the
   CPUs' level (0..4, the game's Very Weak .. Very Strong): in slot 0's cfg of "ready", which the meeting point hands AS IT IS
   to every copy in "start" (so every copy reads the same layout and rules: Relay4_GameKinds / Relay4_LobbyCfg) */
static char sMenuFree[8];
static unsigned sMenuRules;
static int sMenuLv = -1;
static int sMenuLd; /* (part espect12) the leader's place when he starts (0..3 he plays, 4..7 he watches): cfg lobby.ld */
static void ready_send(const char *cands, int symmetric) {
    char msg[1400];
    if (r_lead()) { /* (part espect12: the leader's place; slot 0 as before when nobody moved him) */
        /* slot 0's configuration (informative: the mesh's greeting of slot 0 carries the real one to the 3 others);
           (part 297) with the online menu, also the teams its host chose: "teams" = the team of each slot of the meeting
           point, in slot order (the meeting point hands slot 0's cfg as it is to all 4 in "start") */
        const char *d = envs("BT3_NET_DELAY"), *rb = envs("BT3_NET_ROLLBACK"), *ru = envs("BT3_NET_RULES");
        char teams[120] = "";
        if (sMenuTeams[0] != '\0') {
            SDL_snprintf(teams, sizeof(teams), ",\"teams\":\"%s\"", sMenuTeams);
        }
        if (sMenuLv >= 0) { /* (part lobbyfull) */
            SDL_snprintf(teams + strlen(teams), sizeof(teams) - strlen(teams), ",\"lobby\":{\"rules\":\"%06x\",\"lv\":%d,\"ld\":%d}%s%s%s", sMenuRules & 0xFFFFFFu, sMenuLv,
                         sMenuLd, sMenuFree[0] ? ",\"free\":\"" : "", sMenuFree, sMenuFree[0] ? "\"" : "");
        }
        SDL_snprintf(msg, sizeof(msg), "{\"t\":\"ready\",\"cand\":%s,\"nat\":{\"symmetric\":%s},\"hideIp\":%s,\"cfg\":{\"mesh\":4,\"release\":%d,\"delay\":%d,"
                                       "\"rollback\":%d,\"rules\":\"%06lx\"%s}}",
                     cands, symmetric == 1 ? "true" : "false", hide_ip() ? "true" : "false", PORT_RELEASE, d != NULL ? atoi(d) : 2, rb != NULL ? atoi(rb) : 0,
                     ru != NULL ? strtoul(ru, NULL, 16) & 0xFFFFFFul : 0xC7ul, teams);
    } else {
        SDL_snprintf(msg, sizeof(msg), "{\"t\":\"ready\",\"cand\":%s,\"nat\":{\"symmetric\":%s},\"hideIp\":%s}", cands, symmetric == 1 ? "true" : "false", hide_ip() ? "true" : "false");
    }
    r_send(msg);
}

/* (part 297) Why the last lobby / session of the online menu ended (Relay4_MenuEnd); the menu shows it in words. */
static int sEndKind;
static char sEndWord[48];
static unsigned sEndSlots;
static int sFailHint; /* (a caller of fail_exit that knows the kind better than the meeting point's state) */
static int sPerm[4] = {0, 1, 2, 3}; /* (part 297) the game's slot of each slot of the meeting point (the host's teams) */
static void end_note(int kind, const char *word, unsigned slots) {
    sEndKind = kind;
    if (word != sEndWord) {
        SDL_strlcpy(sEndWord, word != NULL ? word : "", sizeof(sEndWord));
    }
    sEndSlots = slots;
}
/* the kind of a failure, from the meeting point's state (under R.m) */
static void end_from_state(void) {
    if (R.kicked != 0) { /* (part espect12) removed / banned by the lobby's leader: said so, whatever closed after it */
        end_note(R4END_CLOSED, R.kicked == 2 ? "banned" : "kicked", 0);
    } else if (sFailHint != 0) {
        end_note(sFailHint, sEndWord, sEndSlots);
    } else if (R.failed) {
        fprintf(stderr, "bt3: relay4: could not connect to the meeting point (%s://%s:%d): %s\n", sUrl.secure ? "wss" : "ws", sUrl.host, sUrl.port, R.failWhy);
        /* (the meeting point refuses more lobbies / connections from one address for a while: HTTP 429) */
        end_note(strstr(R.failWhy, "HTTP 429") != NULL ? R4END_REFUSED : R4END_CONNECT, strstr(R.failWhy, "HTTP 429") != NULL ? "rate_limited" : "", 0);
    } else if (R.closed) {
        unsigned m = 0;
        if (R.closedSlots[0] >= 0 && R.closedSlots[0] < 4) {
            m |= 1u << R.closedSlots[0];
        }
        if (R.closedSlots[1] >= 0 && R.closedSlots[1] < 4) {
            m |= 1u << R.closedSlots[1];
        }
        end_note(R4END_CLOSED, R.closedWhy, m);
    } else if (R.errGen > 0 && R.err[0] != '\0') {
        end_note(R4END_REFUSED, R.err, 0);
    } else if (R.lost) {
        end_note(R4END_LOST, "", 0);
    } else {
        end_note(R4END_OTHER, "", 0);
    }
}

extern void Port_NetMeshFail(int why, const char *line); /* gs/net.c (part 297): back to the online menu (does not return) */

/* Leaves the meeting point cleanly before the program ends at a failure of the connection; (part 297) a session of the
   online menu goes back to the menu instead, which says why. */
static void fail_exit(const char *line) {
    uint64_t t0;
    fprintf(stderr, "bt3: relay4: %s\n", line);
    if (sMenu) {
        fprintf(stderr, "bt3: relay4: THE ONLINE SESSION COULD NOT GO ON: back to the online menu\n");
    } else {
        fprintf(stderr, "bt3: relay4: THE ONLINE SESSION COULD NOT BEGIN: this copy ends (the online menu will show this; part D3 only logs it)\n");
    }
    r_lock();
    if (sMenu) {
        end_from_state();
    }
    if (R.welcomed && !R.closed && R.open) {
        R.bye = 1;
        R.out[R.outN < 32 ? R.outN++ : 31] = SDL_strdup(r_lead() ? "{\"t\":\"close\"}" : "{\"t\":\"leave\",\"frame\":0}"); /* (part espect12: the leader) */
    }
    r_unlock();
    for (t0 = now_ns(); now_ns() - t0 < 1500000000ull;) {
        int left;
        r_lock();
        left = R.outN;
        r_unlock();
        if (left == 0) {
            SDL_Delay(300);
            break;
        }
        SDL_Delay(20);
    }
    r_lock();
    R.stop = 1;
    r_unlock();
    fflush(NULL);
    if (sMenu) {
        Port_NetMeshFail(sEndKind, line); /* (does not return) */
    }
    turn_end(); /* (part turn4) */
    exit(2);
}

/* The meeting point said no, or the line to it is gone: the end, with its reason. */
static void check_fatal(void) {
    char line[400];
    int failed, lost, closed, errGen;
    static int errSeen;
    r_lock();
    failed = R.failed;
    lost = R.lost;
    closed = R.closed;
    errGen = R.errGen;
    if (failed) {
        SDL_snprintf(line, sizeof(line), "could not connect to the meeting point (%s://%s:%d): %s", sUrl.secure ? "wss" : "ws", sUrl.host, sUrl.port, R.failWhy);
    } else if (closed) {
        if (strcmp(R.closedWhy, "link_failed") == 0) {
            SDL_snprintf(line, sizeof(line), "the link between slot %d and slot %d could not be opened (neither directly nor through TURN): "
                                             "the meeting point closed the session (link_failed)", R.closedSlots[0], R.closedSlots[1]);
        } else {
            SDL_snprintf(line, sizeof(line), "the meeting point closed the session (%s)", R.closedWhy);
        }
    } else if (errGen != errSeen && R.err[0] != '\0' && strcmp(R.err, "bad_links") != 0 && strcmp(R.err, "unknown_type") != 0) {
        SDL_snprintf(line, sizeof(line), "the meeting point refused this copy: %s%s%s", R.err, err_text(R.err)[0] ? ": " : "", err_text(R.err));
    } else if (lost) {
        SDL_snprintf(line, sizeof(line), "the connection to the meeting point was lost");
    } else {
        line[0] = '\0';
    }
    errSeen = errGen;
    r_unlock();
    if (line[0] != '\0') {
        fail_exit(line);
    }
}

/* Waits a little with the window alive and the socket emptied. */
static void idle(const char *banner) {
    pump();
    if (sTurnHave) {
        Relay_Tick(sSock); /* (part turn4) the reservation, its permissions and channels kept */
    }
    if (banner != NULL && !sMenu) { /* (part 297: the online menu's last picture says it already, in the game's style) */
        Port_UiBanner(banner, 0);
    }
    Gs_HoldFrame();
    SDL_Delay(10);
}

/* One punching round for the links in `mask`, from the local T0 to all of them open and measured, or ~5 s. (part turn4)
   Both ways of each link at once: the direct one (the candidates) and the TURN one (TX[k]), each measured. */
static Cands PC[4]; /* (the game's thread's copy of the others' candidates, taken under R.m at each round) */
static int direct_possible(int k) {
    int c;
    for (c = 0; c < PC[k].n; c++) {
        if (PC[k].kind[c] != 'r') {
            return 1;
        }
    }
    return 0;
}
static void punch_round(unsigned mask, uint64_t t0, uint64_t limit) {
    uint64_t lastSpray = 0;
    int k;
    r_lock();
    memcpy(PC, R.pc, sizeof(PC));
    r_unlock();
    for (k = 0; k < 4; k++) {
        if (mask & 1u << k) {
            L[k].roundSamples = 0;
            L[k].failed = 0;
            T[k].roundSamples = 0;
            T[k].failed = 0;
        }
    }
    while (now_ns() < t0) {
        check_fatal();
        idle("Connecting to the other players...");
    }
    fprintf(stderr, "bt3: relay4: punching now (links to slots%s%s%s%s)\n", mask & 1 ? " 0" : "", mask & 2 ? " 1" : "", mask & 4 ? " 2" : "", mask & 8 ? " 3" : "");
    for (;;) {
        uint64_t now = now_ns();
        int open = 1;
        if (now - lastSpray >= 50000000ull) {
            lastSpray = now;
            for (k = 0; k < 4; k++) {
                int c;
                if (!(mask & 1u << k)) {
                    continue;
                }
                if (TX[k].on && (!TX[k].mine || TX[k].tgtKnown)) { /* (part turn4) the TURN way (mine in mode "b": once the other's packets came) */
                    punch_send_on(k, PATH_TURN, NULL, F_REQ | F_HEARD, 0, 0);
                    if (T[k].heard) {
                        T[k].reqs++;
                    }
                }
                if (!direct_possible(k)) {
                    continue; /* (mode "a": no direct address of it is known) */
                }
                if (L[k].adopted && sMe < k && !L[k].ready && now - L[k].adoptedNs > 1500000000ull) {
                    L[k].adopted = 0; /* (chosen 1.5 s ago and never confirmed: choose again) */
                }
                if (L[k].ready || (L[k].adopted && sMe < k)) {
                    punch_send(k, &L[k].use, F_REQ | link_flags(k), 0, 0);
                    if (L[k].ready) {
                        L[k].reqs++;
                    }
                } else {
                    for (c = 0; c < PC[k].n; c++) {
                        if (PC[k].kind[c] != 'r') { /* (part turn4: the relay address is the TURN way's, not a direct one) */
                            punch_send(k, &PC[k].a[c], F_REQ | link_flags(k), 0, 0);
                        }
                    }
                    if (L[k].heard) {
                        int known = 0;
                        for (c = 0; c < PC[k].n; c++) {
                            known |= same_addr4(&PC[k].a[c], &L[k].obs);
                        }
                        if (!known) {
                            punch_send(k, &L[k].obs, F_REQ | link_flags(k), 0, 0); /* (the address its packets come from: a NAT's own) */
                        }
                    }
                }
            }
        }
        pump();
        if (sTurnHave) {
            Relay_Tick(sSock); /* (part turn4: the channels asked for as soon as the other's address is known) */
        }
        now = now_ns(); /* (a link may have opened in pump: its time is after `now`) */
        for (k = 0; k < 4; k++) {
            if (!(mask & 1u << k)) {
                continue;
            }
            if (direct_possible(k) && !(L[k].ready && (L[k].roundSamples >= 20 || now - L[k].readyNs > 1500000000ull))) {
                open = 0;
            }
            if (TX[k].on && !(T[k].ready && (T[k].roundSamples >= 20 || now - T[k].readyNs > 1500000000ull))) {
                open = 0;
            }
        }
        if (open || now - t0 > ROUND_NS || now > limit) {
            break;
        }
        check_fatal();
        if (!sMenu) {
            Port_UiBanner("Connecting to the other players...", 0);
        }
        Gs_HoldFrame();
        SDL_Delay(2);
    }
    for (k = 0; k < 4; k++) {
        if (mask & 1u << k) {
            L[k].failed = !L[k].ready;
            T[k].failed = !T[k].ready;
            if (L[k].failed) {
                fprintf(stderr, "bt3: relay4: link %d-%d: direct way FAILED this round (%s; %d candidate(s) of slot %d tried)\n", sMe, k,
                        !direct_possible(k) ? "no direct address of it: TURN only" : L[k].heard ? "its packets came, but no pair of addresses was agreed" : "nothing came from it",
                        PC[k].n, k);
            } else {
                fprintf(stderr, "bt3: relay4: link %d-%d: direct round trip p50 %d ms, p90 %d ms (%u samples)\n", sMe, k, rtt_pct_of(&L[k], 50, 0), rtt_pct_of(&L[k], 90, 0),
                        L[k].nrtt);
            }
            if (!TX[k].on) {
                fprintf(stderr, "bt3: relay4: link %d-%d: no TURN way (%s)\n", sMe, k,
                        !sTurnHave && (TX[k].both || R.prelay[k] == sMe) ? "this copy has no TURN reservation" : "the other side's relay address is not known");
            } else if (T[k].failed) {
                fprintf(stderr, "bt3: relay4: link %d-%d: TURN way FAILED this round (%s)\n", sMe, k, T[k].heard ? "packets came but no echo" : "nothing came through it");
            } else {
                fprintf(stderr, "bt3: relay4: link %d-%d: TURN round trip p50 %d ms, p90 %d ms (%u samples)\n", sMe, k, rtt_pct_of(&T[k], 50, 0), rtt_pct_of(&T[k], 90, 0),
                        T[k].nrtt);
            }
        }
    }
}

static void links_send(unsigned mask) {
    char msg[900];
    size_t at = 0;
    int k, first = 1;
    static int extra = -1, fail = -1;
    if (fail < 0) { /* (part randsel, testing) BT3_TEST_LINK_FAIL=1: this copy reports every link failed (direct and TURN), so a
                       local test can see the lobby's link_failed text; only with a local meeting point */
        const char *e = SDL_getenv("BT3_TEST_LINK_FAIL"), *u = SDL_getenv("BT3_RELAY_URL");
        fail = e != NULL && atoi(e) == 1 && u != NULL && strncmp(u, "ws://127.0.0.1:", 15) == 0;
    }
    if (extra < 0) { /* (part R4, testing) BT3_TEST_LINK_MS=<ms>: added to the round trips this copy reports, so a local test can
                        see a matchmaker's room closed for latency; only with a local meeting point (ws://127.0.0.1:...) */
        const char *e = SDL_getenv("BT3_TEST_LINK_MS"), *u = SDL_getenv("BT3_RELAY_URL");
        extra = e != NULL && u != NULL && strncmp(u, "ws://127.0.0.1:", 15) == 0 && atoi(e) > 0 && atoi(e) < 5000 ? atoi(e) : 0;
        if (extra > 0) {
            fprintf(stderr, "bt3: relay4: (testing) BT3_TEST_LINK_MS: %d ms added to the reported round trips\n", extra);
        }
    }
    at +=(size_t)SDL_snprintf(msg + at, sizeof(msg) - at, "{\"t\":\"links\",\"links\":[");
    for (k = 0; k < 4; k++) {
        char d[80], u[80];
        if (!(mask & 1u << k) || k == sMe) {
            continue;
        }
        if (L[k].ready && !fail) {
            int p50 = rtt_pct_of(&L[k], 50, 0);
            SDL_snprintf(d, sizeof(d), "{\"ok\":true,\"p50\":%d,\"loss\":%.1f}", (p50 < 0 ? 0 : p50) + extra, loss_of(&L[k]));
        } else {
            SDL_strlcpy(d, "{\"ok\":false}", sizeof(d));
        }
        if (TX[k].on && T[k].ready && !fail) { /* (part turn4) the TURN way's measure: the meeting point picks direct unless TURN is clearly better */
            int p50 = rtt_pct_of(&T[k], 50, 0);
            SDL_snprintf(u, sizeof(u), "{\"ok\":true,\"p50\":%d,\"loss\":%.1f}", (p50 < 0 ? 0 : p50) + extra, loss_of(&T[k]));
        } else {
            SDL_strlcpy(u, "{\"ok\":false}", sizeof(u));
        }
        at += (size_t)SDL_snprintf(msg + at, sizeof(msg) - at, "%s{\"peer\":%d,\"direct\":%s,\"turn\":%s}", first ? "" : ",", k, d, u);
        first = 0;
    }
    SDL_snprintf(msg + at, sizeof(msg) - at, "]}");
    r_send(msg);
}

/* (part 295) the sign-in's waits: the window alive, the banner the sign-in asks for (the code to approve) */
static char sLoginToken[4200];
static void login_wait(const char *banner) {
    Port_UiBanner(banner, 0);
    Gs_HoldFrame();
    SDL_Delay(20);
}

static int parse_url(const char *url, WsUrl *u) {
    const char *p = url, *slash;
    char hostport[300], *colon;
    memset(u, 0, sizeof(*u));
    if (strncmp(p, "wss://", 6) == 0 || strncmp(p, "https://", 8) == 0) {
        u->secure = 1;
        p += p[1] == 's' ? 6 : 8;
    } else if (strncmp(p, "ws://", 5) == 0 || strncmp(p, "http://", 7) == 0) {
        p += p[1] == 's' ? 5 : 7;
    } else {
        return 0;
    }
    slash = strchr(p, '/');
    SDL_snprintf(hostport, sizeof(hostport), "%.*s", slash != NULL ? (int)(slash - p) : (int)strlen(p), p);
    colon = strrchr(hostport, ':');
    u->port = u->secure ? 443 : 80;
    if (colon != NULL) {
        u->port = atoi(colon + 1);
        *colon = '\0';
    }
    SDL_strlcpy(u->host, hostport, sizeof(u->host));
    return u->host[0] != '\0' && u->port > 0 && u->port < 65536;
}

/* ---- the set-up the environment's lobby (BT3_LOBBY) and (part 297) the online menu's share ---- */
static int setup_url(void) {
    const char *url = envs("BT3_RELAY_URL");
    if (url == NULL) {
        url = RELAY_URL_DEFAULT;
    }
    if (!parse_url(url, &sUrl)) {
        fprintf(stderr, "bt3: relay4: BT3_RELAY_URL=%s is not a ws://, wss://, http:// or https:// address\n", url);
        return 0;
    }
    return 1;
}

static void setup_stun(void) {
    const char *stun = envs("BT3_STUN_SERVERS");
    sServerN = 0;
    /* (the owner, 2026-11-26: "si lo activamos por defecto, sino no va a funcionar el online") the code lobby asks Cloudflare's
       STUN unless BT3_STUN_SERVERS is set (set and empty = no STUN); two ports of one server find a symmetric NAT too. Only here:
       without a code lobby the game asks no STUN server. */
    if (stun != NULL && (strcmp(stun, "none") == 0 || strcmp(stun, "off") == 0)) {
        stun = NULL; /* (Windows cannot hold an empty variable: "none" says the same) */
    }
    if (getenv("BT3_STUN_SERVERS") == NULL) {
        stun = STUN_DEFAULT;
        fprintf(stderr, "bt3: relay4: STUN: stun.cloudflare.com (by default; BT3_STUN_SERVERS=<host:port,...> another, BT3_STUN_SERVERS=none none)\n");
    } else if (stun == NULL) {
        fprintf(stderr, "bt3: relay4: STUN: none (BT3_STUN_SERVERS is set empty or \"none\")\n");
    } else {
        fprintf(stderr, "bt3: relay4: STUN: %s (BT3_STUN_SERVERS)\n", stun);
    }
    if (stun != NULL) {
        const char *p = stun;
        while (*p != '\0' && sServerN < 2) {
            const char *e = strchr(p, ',');
            size_t n = e != NULL ? (size_t)(e - p) : strlen(p);
            if (n > 0 && n < sizeof(sServers[0])) {
                memcpy(sServers[sServerN], p, n);
                sServers[sServerN][n] = '\0';
                sServerN++;
            }
            p = e != NULL ? e + 1 : p + n;
        }
    }
}

/* the socket: the mesh's from then on (STUN, punching and the game's packets, one mapping in the NAT). 0 = it failed. */
static int setup_socket(void) {
    const char *portEnv = envs("BT3_NET_PORT");
    int port = portEnv != NULL ? atoi(portEnv) : 0;
    socklen_t len = sizeof(sLocal);
    if (port != 0 && (port < 1024 || port > 65535)) {
        fprintf(stderr, "bt3: relay4: BT3_NET_PORT=%s: 1024..65535 (or unset: any)\n", portEnv);
        return 0;
    }
#ifdef _WIN32
    {
        WSADATA wd;
        u_long on = 1;
        WSAStartup(MAKEWORD(2, 2), &wd);
        sSock = (int)socket(AF_INET, SOCK_DGRAM, 0);
        if (sSock >= 0) {
            ioctlsocket(sSock, FIONBIO, &on);
        }
    }
#else
    sSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sSock >= 0) {
        fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
    }
#endif
    memset(&sLocal, 0, sizeof(sLocal));
    sLocal.sin_family = AF_INET;
    sLocal.sin_addr.s_addr = htonl(envs("BT3_TEST_RELAY_LOOPBACK") != NULL ? INADDR_LOOPBACK : INADDR_ANY);
    sLocal.sin_port = htons((uint16_t)port);
    if (sSock < 0 || bind(sSock, (struct sockaddr *)&sLocal, sizeof(sLocal)) != 0) {
        fprintf(stderr, "bt3: relay4: cannot use UDP port %d (another program has it?)\n", port);
        if (sSock >= 0) {
            closesocket(sSock);
            sSock = -1;
        }
        return 0;
    }
    getsockname(sSock, (struct sockaddr *)&sLocal, &len);
    if (envs("BT3_TEST_RELAY_LOOPBACK") != NULL) {
        sLocal.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    return 1;
}

static void game_version(char *version, size_t size) {
    const char *ver = envs("BT3_RELAY_VERSION");
    if (ver != NULL) {
        SDL_strlcpy(version, ver, size); /* (testing: another version) */
    } else {
        /* (part rc100) <major>.<minor>.<patch> of PORT_RELEASE (port_release.h): 144 = 0.1.44, 10000 = 1.0.0 */
        SDL_snprintf(version, size, "%d.%d.%d", PORT_RELEASE / 10000, PORT_RELEASE / 100 % 100, PORT_RELEASE % 100);
    }
}

/* (part rachajuego13) The hello's game.build: ,"build":"<the commit this program was built from>" (gs/net_update.c
   Port_BuildCommit), or nothing when the build was not told it. BT3_RELAY_BUILD=<7..40 hex> (testing) another build.
   The meeting point and the Hub let only the same build play together (tools/relay/PROTOCOL.md). */
/* (part tv15) the TV's "same game": the hello's version and build (the commit; "" none) */
void Port_TvCompat(char *version, size_t vsize, char *build, size_t bsize) {
    extern const char *Port_BuildCommit(void);
    const char *b = envs("BT3_RELAY_BUILD") != NULL ? envs("BT3_RELAY_BUILD") : Port_BuildCommit();
    size_t n = b != NULL ? strlen(b) : 0;
    game_version(version, vsize);
    build[0] = '\0';
    if (n >= 7 && n <= 40 && strspn(b, "0123456789abcdef") == n) {
        SDL_strlcpy(build, b, bsize);
    }
}

void Port_GameBuildField(char *out, size_t size) {
    extern const char *Port_BuildCommit(void);
    const char *b = envs("BT3_RELAY_BUILD") != NULL ? envs("BT3_RELAY_BUILD") : Port_BuildCommit();
    size_t n = b != NULL ? strlen(b) : 0;
    out[0] = '\0';
    if (n >= 7 && n <= 40 && strspn(b, "0123456789abcdef") == n) {
        SDL_snprintf(out, size, ",\"build\":\"%s\"", b);
    }
}

/* (part espect12, the shared contract "pc" of REGLAS_AGENTES_INTEG12.md) This copy's id: 32 hex digits drawn at random the
   first time and kept in the game's user data (<BT3_SAVES or saves>/tagteam_pc.txt). Not the hardware's nor the person's:
   only so that a lobby's leader can ban a copy (with its account and its connection) for as long as his lobby exists. It
   goes in the hello to the meeting point and to the Hub, never in a log. 1 = out has it. */
int Port_PcId(char out[33]) {
    static char id[33];
    int k;
    if (id[0] == '\0') {
        char path[400], buf[40] = "";
        const char *root = getenv("BT3_SAVES") != NULL ? getenv("BT3_SAVES") : "saves";
        FILE *f;
        SDL_snprintf(path, sizeof(path), "%s/tagteam_pc.txt", root);
        f = fopen(path, "rb");
        if (f != NULL) {
            size_t n = fread(buf, 1, 32, f);
            buf[n] = '\0';
            fclose(f);
        }
        if (strlen(buf) != 32 || strspn(buf, "0123456789abcdef") != 32) {
            for (k = 0; k < 32; k++) {
                uint32_t r = SDL_rand_bits() ^ (uint32_t)SDL_GetPerformanceCounter() ^ (uint32_t)(SDL_GetTicksNS() >> (k % 8));
                buf[k] = "0123456789abcdef"[(r >> (k % 5)) & 15u];
            }
            buf[32] = '\0';
            f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(buf, 1, 32, f);
                fclose(f);
            }
        }
        SDL_strlcpy(id, buf, sizeof(id));
    }
    SDL_strlcpy(out, id, 33);
    return 1;
}

/* (part antitrampas14, A7) The machine's own id, NOT the random file above (deleting the game's saves does not change it):
   Windows' MachineGuid (HKLM\SOFTWARE\Microsoft\Cryptography, read through advapi32 loaded at run time: no new link
   library), Linux's /etc/machine-id (or /var/lib/dbus/machine-id). "" when there is none. Never sent nor logged as is:
   only its hash leaves the program (Port_PcHashField). */
static void machine_id(char *out, size_t size) {
    out[0] = '\0';
#ifdef _WIN32
    {
        typedef LONG(WINAPI * RegGetValueA_t)(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD);
        SDL_SharedObject *lib = SDL_LoadObject("advapi32.dll");
        RegGetValueA_t get = lib != NULL ? (RegGetValueA_t)SDL_LoadFunction(lib, "RegGetValueA") : NULL;
        DWORD n = (DWORD)size;
        /* RRF_RT_REG_SZ (0x2) | RRF_SUBKEY_WOW6464KEY (0x10000): the 64-bit key also from a 32-bit view */
        if (get == NULL || get(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid", 0x10002, NULL, out, &n) != 0) {
            out[0] = '\0';
        }
        if (lib != NULL) {
            SDL_UnloadObject(lib);
        }
    }
#else
    {
        static const char *const paths[] = {"/etc/machine-id", "/var/lib/dbus/machine-id"};
        size_t i;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]) && out[0] == '\0'; i++) {
            FILE *f = fopen(paths[i], "rb");
            if (f != NULL) {
                size_t n = fread(out, 1, size - 1, f);
                out[n] = '\0';
                fclose(f);
            }
        }
    }
#endif
    out[size - 1] = '\0';
    out[strcspn(out, "\r\n \t")] = '\0';
}

/* (part antitrampas14, A7) The hellos' ,"pch":"<64 hex>": SHA-256 of "bt3tt-pc-v1|" + the machine's id (above), so the
   backend can link the accounts used from one PC and the admin can ban a PC (tools/relay/PROTOCOL.md 22). Nothing (an
   empty field) when the machine has no id. BT3_TEST_PCID=<text> (testing: the harness's copies) uses that text as the id. */
void Port_PcHashField(char *out, size_t size) {
    static char field[80];
    static int done;
    if (!done) {
        char id[128];
        const char *t = envs("BT3_TEST_PCID");
        done = 1;
        if (t != NULL && t[0] != '\0') {
            SDL_strlcpy(id, t, sizeof(id));
        } else {
            machine_id(id, sizeof(id));
        }
        if (id[0] != '\0') {
            char text[160];
            uint8_t h[32];
            int n = SDL_snprintf(text, sizeof(text), "bt3tt-pc-v1|%s", id), k, at;
            Sign_Sha256((const uint8_t *)text, (size_t)(n < (int)sizeof(text) ? n : (int)sizeof(text) - 1), h);
            at = SDL_snprintf(field, sizeof(field), ",\"pch\":\"");
            for (k = 0; k < 32; k++) {
                at += SDL_snprintf(field + at, sizeof(field) - at, "%02x", h[k]);
            }
            SDL_snprintf(field + at, sizeof(field) - at, "\"");
            SDL_memset(text, 0, sizeof(text));
        }
        SDL_memset(id, 0, sizeof(id));
    }
    SDL_strlcpy(out, field, size);
}

/* 1 when `token` looks like a session token (or "guest"); its length in *n */
static int token_ok(const char *token, int *n) {
    int i;
    for (i = 0; token[i] != '\0'; i++) {
        char c = token[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            break;
        }
    }
    *n = i;
    return !(token[i] != '\0' || i > 4096 || (i < 16 && strcmp(token, "guest") != 0));
}

/* A lobby code as the meeting point writes it: 5 of ABCDEFGHJKMNPQRSTUVWXYZ23456789 (spaces / dashes skipped, small
   letters made capitals). 1 = `code` (6 bytes) filled. */
static int code_clean(const char *in, char *code) {
    int n = 0;
    for (; *in != '\0'; in++) {
        char ch = (char)(*in >= 'a' && *in <= 'z' ? *in - 32 : *in);
        if (ch == ' ' || ch == '-') {
            continue;
        }
        if (n >= 5 || strchr("ABCDEFGHJKMNPQRSTUVWXYZ23456789", ch) == NULL) {
            return 0;
        }
        code[n++] = ch;
    }
    code[n] = '\0';
    return n == 5;
}

static void menu_connect(void);
static struct sockaddr_in sWAddr[4]; /* the 4 copies' addresses in the meeting point's slot order (the keep-alive's) */
static int sInv[4] = {0, 1, 2, 3};   /* (part 297) the meeting point's slot of each slot of the game (sPerm's inverse) */

/* (part 297) The host's teams in slot 0's "cfg" of "start" ("teams":"ABBA": the team of each slot of the meeting point):
   the game's slot of each one. Team A = the game's slots 0 and 2, team B = 1 and 3 (the Tag Team's parity rule:
   Bt3TagTeam_Team); within a team, the lower slot of the meeting point first. No teams (a host without the online menu,
   or anything else than two and two): the meeting point's slots as they are, as before (A = its slots 0 and 2). */
/* (part lobbyfull) The layout of a code lobby with CPU / empty places (cfg "free", see sMenuFree): the kind of each slot of
   the GAME ('H' a player's copy, 'C' a CPU no copy plays, 'E' no fighter), the meeting point's slots that have a copy
   (sWIn), and the room's rules / CPU level. Every copy computes the same from the same "start" cfg. Without "free": "HHHH",
   0xF, as before. */
static char sGameKind[5] = "HHHH";
static unsigned sWIn = 0xFu;
static int sLobbyCfgOn, sLobbyLv = 2;
static unsigned sLobbyRules;

static int sLobbyLd; /* (part espect12) the leader's place of the meeting point (cfg lobby.ld: 4..7 = he watches) */
static int lobby_layout(const char *cfg) {
    const char *f = strstr(cfg, "\"free\":\""), *t = strstr(cfg, "\"teams\":\""), *ld = strstr(cfg, "\"ld\":");
    int k, side, humans = 0, n[2] = {0, 0}, order[2][4], cnt[2] = {0, 0};
    char fr[5], tm[5];
    sLobbyLd = ld != NULL ? atoi(ld + 5) : 0;
    sLobbyLd = sLobbyLd < 0 || sLobbyLd > 7 ? 0 : sLobbyLd;
    if (f == NULL || t == NULL) {
        return 0;
    }
    f += 8;
    t += 9;
    for (k = 0; k < 4; k++) {
        if ((f[k] != 'H' && f[k] != 'C' && f[k] != 'E' && !(k == 0 && f[k] == 'W')) || (t[k] != 'A' && t[k] != 'B')) {
            return 0;
        }
        fr[k] = f[k];
        tm[k] = t[k];
        humans += f[k] == 'H';
        if (f[k] != 'E' && f[k] != 'W') { /* (part randsel: W = the host watches, no fighter) */
            n[t[k] == 'B']++;
        }
    }
    fr[4] = tm[4] = '\0';
    if ((fr[0] != 'H' && fr[0] != 'W' && sLobbyLd < 4) || humans < 2 || humans == 4 || n[0] < 1 || n[0] > 2 || n[1] < 1 || n[1] > 2) { /* (part espect12: place 0 free when the leader watches) */
        return 0; /* (the meeting point's own check: lobbyPlan) */
    }
    {   /* team A (the game's slots 0 / 2) needs a player: the game's slot 0 is the mesh's host (its rollback window) */
        int aHuman = 0;
        for (k = 0; k < 4; k++) {
            aHuman |= fr[k] == 'H' && tm[k] == 'A';
        }
        if (!aHuman) {
            for (k = 0; k < 4; k++) {
                tm[k] = tm[k] == 'A' ? 'B' : 'A';
            }
        }
    }
    /* each team: its players first (the leaders 0 / 1 are people when they can be), then its CPUs, each in slot order */
    for (side = 0; side < 2; side++) {
        char want = side == 0 ? 'A' : 'B';
        int pass;
        for (pass = 0; pass < 2; pass++) {
            for (k = 0; k < 4; k++) {
                if (tm[k] == want && fr[k] == (pass == 0 ? 'H' : 'C')) {
                    order[side][cnt[side]++] = k;
                }
            }
        }
    }
    SDL_strlcpy(sGameKind, "EEEE", sizeof(sGameKind));
    sWIn = 0;
    for (k = 0; k < 4; k++) {
        sPerm[k] = -1;
        sInv[k] = -1;
    }
    for (side = 0; side < 2; side++) {
        int m;
        for (m = 0; m < cnt[side]; m++) {
            int w = order[side][m], g = side + 2 * m;
            sPerm[w] = g;
            sGameKind[g] = fr[w];
            if (fr[w] == 'H') {
                sInv[g] = w;
                sWIn |= 1u << w;
            }
        }
    }
    fprintf(stderr, "bt3: relay4: lobby with free places \"%s\" (teams \"%s\"): the game's slots 0-3 are %c %c %c %c (H a player, C a CPU, E none); "
                    "the meeting point's slots 0-3 play the game's %d %d %d %d (-1: no copy)\n", fr, tm, sGameKind[0], sGameKind[1], sGameKind[2], sGameKind[3],
            sPerm[0], sPerm[1], sPerm[2], sPerm[3]);
    return 1;
}

static void lobby_cfg(const char *cfg) {
    const char *l = strstr(cfg, "\"lobby\":{");
    sLobbyCfgOn = 0;
    sLobbyLd = 0; /* (part espect12; lobby_layout reads it) */
    if (l != NULL) {
        const char *r = strstr(l, "\"rules\":\""), *v = strstr(l, "\"lv\":");
        if (r != NULL && v != NULL) {
            sLobbyRules = (unsigned)strtoul(r + 9, NULL, 16) & 0xFFFFFFu;
            sLobbyLv = atoi(v + 5);
            sLobbyLv = sLobbyLv < 0 ? 0 : sLobbyLv > 4 ? 4 : sLobbyLv;
            sLobbyCfgOn = 1;
            fprintf(stderr, "bt3: relay4: the lobby's rules: word %06x, CPU level %d\n", sLobbyRules, sLobbyLv);
        }
    }
}

/* (part lobbyfull) For gs/net.c: the kind of each of the game's 4 slots ('H' / 'C' / 'E'), "HHHH" in every other session. */
void Relay4_GameKinds(char out[5]) {
    SDL_strlcpy(out, sGameKind, 5);
}
/* (part espect12) The game's slot of the lobby's LEADER when he plays in this session, -1 when he watches (his place 4..7,
   or the older free[0] W). Every copy computes it from the same "start" cfg (lobby.ld): the select's Triangle of the leader
   (everybody back to the room) is his alone, never the game slot 0's player's when the leader watches. */
int Relay4_LeaderGameSlot(void) {
    int ld = sLobbyLd >= 0 && sLobbyLd < 4 ? sLobbyLd : -1;
    if (ld < 0 || sPerm[ld] < 0 || sPerm[ld] > 3 || sGameKind[sPerm[ld]] != 'H') {
        return -1;
    }
    return sPerm[ld];
}
/* (part lobbyfull) The game's slot of the lobby's host (the meeting point's slot 0). (part espect12) The leader's, when he
   plays (he may sit in any place); when he watches, the game's slot 0 (always a player: lobby_layout) chooses the CPUs. */
int Relay4_HostGameSlot(void) {
    int g = Relay4_LeaderGameSlot();
    return g >= 0 ? g : 0;
}
/* (part lobbyfull) The lobby's rules word (the low 24 bits of the session's configuration) and its CPU level; 0 = none (a
   lobby before this part, the matchmaker's rooms). */
int Relay4_LobbyCfg(unsigned *rules, int *lv) {
    if (!sLobbyCfgOn || sMenuMm) {
        return 0;
    }
    *rules = sLobbyRules;
    *lv = sLobbyLv;
    return 1;
}

static void teams_from_cfg(const char *cfg) {
    const char *t = strstr(cfg, "\"teams\":\"");
    int k, a = 0, b = 1, na = 0, nb = 0;
    for (k = 0; k < 4; k++) {
        sPerm[k] = k;
    }
    SDL_strlcpy(sGameKind, "HHHH", sizeof(sGameKind)); /* (part lobbyfull) */
    sWIn = 0xFu;
    lobby_cfg(cfg);
    if (!sMenuMm && lobby_layout(cfg)) {
        return;
    }
    if (t != NULL) {
        t += 9;
        for (k = 0; k < 4; k++) {
            na += t[k] == 'A';
            nb += t[k] == 'B';
        }
        if (na == 2 && nb == 2) {
            for (k = 0; k < 4; k++) {
                if (t[k] == 'A') {
                    sPerm[k] = a;
                    a += 2;
                } else {
                    sPerm[k] = b;
                    b += 2;
                }
            }
            fprintf(stderr, "bt3: relay4: the host's teams \"%.4s\": the meeting point's slots 0-3 play as the game's slots %d %d %d %d (team A = 0 and 2, "
                            "team B = 1 and 3)\n", t, sPerm[0], sPerm[1], sPerm[2], sPerm[3]);
        } else {
            fprintf(stderr, "bt3: relay4: the host's teams \"%.4s\" are not two and two: the meeting point's slots as they are\n", t);
        }
    }
    for (k = 0; k < 4; k++) {
        sInv[sPerm[k]] = k;
    }
}

/* The session (both ways, once "start" came): slot, key, the others' candidates, T0, the punching, the routes. */
static void connect_session(int *sock, struct sockaddr_in addr[4], int *slot) {
    char line[640], banner[160], at[40];
    int i, k;
    uint64_t t0, deadline;

    r_lock();
    sMe = R.slot;
    deadline = R.startNs + CONNECT_LIMIT_NS;
    t0 = R.startNs + (uint64_t)R.t0In * 1000000ull - (uint64_t)(R.rttMs > 0 && R.rttMs < 2 * R.t0In ? R.rttMs / 2 : 0) * 1000000ull;
    SDL_snprintf(line, sizeof(line), "%s", R.cfg);
    r_unlock();
    if (sMe < 0 || sMe > 3) {
        fail_exit("the meeting point gave no slot");
    }
    fprintf(stderr, "bt3: relay4: the session begins: this copy is slot %d of 4 (sid32 %08x); slot 0's configuration %s; punching in %d ms (control channel %d ms)\n",
            sMe, (unsigned)R.sid32, line[0] ? line : "none", R.t0In, R.rttMs);
    if (sMenuMm) { /* (part R4) a matchmaker's room: the server's teams (mm.teams), never slot 0's cfg (the server's rules there) */
        char tm[24];
        r_lock();
        SDL_snprintf(tm, sizeof(tm), "\"teams\":\"%s\"", R.mmTeams[0] ? R.mmTeams : "AABB");
        r_unlock();
        teams_from_cfg(tm);
    } else {
        teams_from_cfg(line);
    }
    for (k = 0; k < 4; k++) {
        if (k == sMe || !(sWIn & 1u << k)) { /* (part lobbyfull: a free place has no copy) */
            continue;
        }
        line[0] = '\0';
        for (i = 0; i < R.pc[k].n; i++) {
            addr_text(&R.pc[k].a[i], at, sizeof(at));
            SDL_snprintf(line + strlen(line), sizeof(line) - strlen(line), " %s %s", R.pc[k].kind[i] == 'h' ? "host" : R.pc[k].kind[i] == 's' ? "srflx" : "relay", at);
        }
        fprintf(stderr, "bt3: relay4: slot %d \"%s\": %d candidate(s):%s%s\n", k, R.pnick[k], R.pc[k].n, line,
                R.ptry[k] ? " (the meeting point says TURN for this link: symmetric NAT, TURN-only or a hidden IP; the direct way is tried too when there is one)" : "");
    }
    if (R.turnOnly) {
        fprintf(stderr, "bt3: relay4: the server's TURN-only switch is on: every link through TURN on both sides\n");
    }
    turn_links_setup(sWIn & ~(1u << sMe)); /* (part turn4) */
    punch_round(sWIn & ~(1u << sMe), t0, deadline);
    links_send(sWIn & ~(1u << sMe));

    /* the routes; a link both ends failed gets one more round from the meeting point ("punch"), then link_failed */
    {
        int punchSeen;
        r_lock();
        punchSeen = R.punchGen;
        r_unlock();
        for (;;) {
            int done = 1, gen;
            unsigned mask, left;
            uint64_t pt0;
            check_fatal();
            r_lock();
            for (k = 0; k < 4; k++) {
                if (k != sMe && (sWIn & 1u << k) && R.route[k] == 0) {
                    done = 0;
                }
            }
            gen = R.punchGen;
            mask = R.punchMask & ~(1u << sMe); /* (several "punch" may come during one round: all their links in the next) */
            if (gen != punchSeen) {
                R.punchMask = 0;
            }
            pt0 = R.punchNs + (uint64_t)R.punchIn * 1000000ull - (uint64_t)(R.rttMs > 0 && R.rttMs < 2 * R.punchIn ? R.rttMs / 2 : 0) * 1000000ull;
            left = R.peerLeft;
            r_unlock();
            if (left != 0) {
                SDL_snprintf(line, sizeof(line), "a player left before the session began (slots%s%s%s%s)", left & 1 ? " 0" : "", left & 2 ? " 1" : "", left & 4 ? " 2" : "",
                             left & 8 ? " 3" : "");
                sFailHint = R4END_LEFT;
                sEndWord[0] = '\0';
                sEndSlots = left;
                fail_exit(line);
            }
            if (done) {
                break;
            }
            if (gen != punchSeen) {
                punchSeen = gen;
                for (k = 0; k < 4; k++) {
                    if (mask & 1u << k) {
                        memset(&L[k], 0, sizeof(L[k]));
                        memset(&T[k], 0, sizeof(T[k])); /* (part turn4) */
                    }
                }
                fprintf(stderr, "bt3: relay4: the meeting point asks for another punching round (links to slots%s%s%s%s)\n", mask & 1 ? " 0" : "", mask & 2 ? " 1" : "",
                        mask & 4 ? " 2" : "", mask & 8 ? " 3" : "");
                turn_links_setup(mask); /* (part turn4) */
                punch_round(mask, pt0, deadline);
                links_send(mask);
                continue;
            }
            for (k = 0; k < 4; k++) { /* (open links: kept alive and measured while the others finish) */
                if (k != sMe && L[k].ready && now_ns() - L[k].lastReqNs > 250000000ull) {
                    L[k].lastReqNs = now_ns();
                    punch_send(k, &L[k].use, F_REQ | link_flags(k), 0, 0);
                }
                if (k != sMe && TX[k].on && T[k].ready && now_ns() - T[k].lastReqNs > 500000000ull) { /* (part turn4) the TURN way too */
                    T[k].lastReqNs = now_ns();
                    punch_send_on(k, PATH_TURN, NULL, F_REQ | F_HEARD, 0, 0);
                }
                if (sTurnHave) {
                    Relay_Tick(sSock);
                }
            }
            if (now_ns() > deadline) {
                unsigned failedMask = 0;
                line[0] = '\0';
                for (k = 0; k < 4; k++) {
                    if (k != sMe && (sWIn & 1u << k) && R.route[k] == 0) {
                        SDL_snprintf(line + strlen(line), sizeof(line) - strlen(line), " %d (\"%s\")", k, R.pnick[k]);
                        failedMask |= 1u << k;
                    }
                }
                SDL_snprintf(banner, sizeof(banner), "could not connect with slot(s)%s in %u s: no way, neither direct nor through TURN", line,
                             (unsigned)(CONNECT_LIMIT_NS / 1000000000ull));
                sFailHint = R4END_LINKS;
                sEndWord[0] = '\0';
                sEndSlots = failedMask;
                fail_exit(banner);
            }
            idle("Connecting to the other players...");
        }
    }
    for (k = 0; k < 4; k++) { /* (part turn4) the routes: direct, or TURN (its way open here) */
        sRouteTurn[k] = 0;
        sSwitches[k] = 0;
        sTurnOk[k] = k != sMe && TX[k].on && T[k].ready;
        if (k == sMe || !(sWIn & 1u << k)) {
            continue;
        }
        if (R.route[k] == 2 && sTurnOk[k]) {
            sRouteTurn[k] = 1;
        } else if (R.route[k] != 1 || !L[k].ready) {
            sFailHint = R4END_LINKS;
            sEndWord[0] = '\0';
            sEndSlots = 1u << k;
            fail_exit(R.route[k] == 2 ? "the meeting point decided TURN for a link whose TURN way is not open here" : "the meeting point decided a direct link whose direct way is not open here");
        }
        fprintf(stderr, "bt3: relay4: link %d-%d goes %s%s\n", sMe, k, sRouteTurn[k] ? "THROUGH TURN" : "DIRECT",
                sRouteTurn[k] ? (TX[k].both ? " (both sides' reservations: mode a)" : TX[k].mine ? " (this copy's reservation: mode b)" : " (slot's reservation: mode b)")
                              : sTurnOk[k] ? " (TURN open as the fallback)" : " (no TURN fallback)");
    }
    memset(addr, 0, 4 * sizeof(addr[0])); /* (part lobbyfull: a game slot without a copy keeps no address) */
    for (k = 0; k < 4; k++) {
        sWAddr[k] = k == sMe ? sLocal : L[k].ready ? L[k].use : TX[k].mine ? TX[k].tgt : TX[k].peerRelay; /* (part turn4: a TURN link's address only names it) */
        if (!(sWIn & 1u << k)) {
            continue;
        }
        sDirHeardNs[k] = now_ns(); /* (part turn4) */
        sSecDirNs[k] = sSecTurnNs[k] = 0;
        sTurnTxF[k] = sTurnRxF[k] = 0;
        T[k].reqs = T[k].echoes = 0;
        T[k].lastReqNs = now_ns();
        addr[sPerm[k]] = sWAddr[k]; /* (part 297: the mesh's slots are the game's) */
        L[k].reqs = L[k].echoes = 0;
        L[k].fightNs = now_ns();
        L[k].lastReqNs = now_ns();
    }
    line[0] = '\0';
    for (k = 0; k < 4; k++) {
        addr_text(&addr[k], at, sizeof(at));
        SDL_snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s%s", k ? "," : "", at);
    }
    if (!sMenu) {
        Port_UiBanner(NULL, 0);
    }
    fprintf(stderr, "bt3: relay4: the 3 links are open (%u ms after the session began); the mesh's addresses (the game's slot order): %s\n",
            (unsigned)((now_ns() - R.startNs) / 1000000ull), line);
    sAddr = sWAddr;
    *sock = sSock;
    *slot = sPerm[sMe];
    sOnNs = sLastTickNs = now_ns(); /* (part turn4) */
    sOn = 1;
}

void Relay4_Connect(int *sock, struct sockaddr_in addr[4], int *slot, unsigned long long fp) {
    const char *lobby = getenv("BT3_LOBBY"), *token = envs("BT3_TT_TOKEN");
    char code[8] = "", version[40], cands[600], banner[160], at[40], pcid[33], bfield[64], pch[80];
    struct sockaddr_in seen;
    int symmetric, k, n, lastPlayers = -1;
    uint64_t t0, lastStun;

    if (sMenu) { /* (part 297) the online menu's lobby: it is already full and its session has begun */
        menu_connect();
        connect_session(sock, addr, slot);
        return;
    }
    if (!setup_url()) {
        exit(2);
    }
    if (strncmp(lobby, "join:", 5) == 0 && !code_clean(lobby + 5, code)) {
        fprintf(stderr, "bt3: relay4: BT3_LOBBY=%s: a lobby code is 5 characters of ABCDEFGHJKMNPQRSTUVWXYZ23456789\n", lobby);
        exit(2);
    }
    if (token == NULL) {
        /* (part 295, L1) no BT3_TT_TOKEN: the player's own Tag Team session (gs/net_login.c), saved or signed in now */
        if (!Port_Login_ForRelay(sLoginToken, sizeof(sLoginToken), login_wait)) {
            fprintf(stderr, "bt3: relay4: no Tag Team session: the meeting point needs one (sign in, or BT3_TT_TOKEN for a test copy)\n");
            exit(2);
        }
        token = sLoginToken;
    }
    if (!token_ok(token, &n)) {
        fprintf(stderr, "bt3: relay4: BT3_TT_TOKEN does not look like a session token (%d characters; it is not printed)\n", n);
        exit(2);
    }
    game_version(version, sizeof(version));
    setup_stun();
    if (!setup_socket()) {
        exit(2);
    }

    /* the meeting point: hello (the token goes only there, and is not kept after) */
    R.m = SDL_CreateMutex();
    R.slot = -1;
    Port_PcId(pcid); /* (part espect12: the contract "pc") */
    Port_PcHashField(pch, sizeof(pch)); /* (part antitrampas14, A7) */
    Port_GameBuildField(bfield, sizeof(bfield)); /* (part rachajuego13) */
    SDL_snprintf(sHello, sizeof(sHello), "{\"t\":\"hello\",\"p\":1,\"token\":\"%s\",\"pc\":\"%s\"%s,\"game\":{\"version\":\"%s\",\"fp\":\"%016llx\"%s},\"caps\":[\"cosmetics\",\"zeni\",\"tags\",\"looks\",\"streak\",\"feedq\"]%s}", token, pcid, pch, version, fp, bfield, look_json()); /* (part T4: caps; part menus12: tags, start.tags; fixb13: looks, start.looks; part rachajuego13: build, streak, feedq) */
    Port_Login_Wipe(sLoginToken, sizeof(sLoginToken)); /* (part 295: the copy of the access token, not kept) */
    SDL_snprintf(sUrl.path, sizeof(sUrl.path), "/v1/session/%s", code[0] != '\0' ? code : "new");
    fprintf(stderr, "bt3: relay4: %s %s at the meeting point %s://%s:%d (game %s, gameplay fingerprint %016llx); this copy's UDP port %u\n",
            code[0] != '\0' ? "joining lobby" : "creating a lobby", code[0] != '\0' ? code : "", sUrl.secure ? "wss" : "ws", sUrl.host, sUrl.port, version, fp,
            (unsigned)ntohs(sLocal.sin_port));
    sRelayAlive = 1;
    R.thread = SDL_CreateThread(relay_thread, "relay4", NULL);

    gather_cands(cands, sizeof(cands), &symmetric, &seen);

    for (t0 = now_ns();;) {
        int welcomed;
        check_fatal();
        r_lock();
        welcomed = R.welcomed;
        r_unlock();
        if (welcomed) {
            break;
        }
        if (now_ns() - t0 > 150000000000ull) {
            fail_exit("the meeting point did not answer the greeting in 150 s");
        }
        idle("Connecting to the online service...");
    }
    r_lock();
    SDL_strlcpy(code, R.code, sizeof(code));
    k = R.slot;
    r_unlock();
    fprintf(stderr, "bt3: relay4: ==============================================================\n");
    fprintf(stderr, "bt3: relay4: LOBBY CODE: %s   (%s)\n", code, k == 0 ? "you created it: give it to the other 3 players" : "joined");
    fprintf(stderr, "bt3: relay4: ==============================================================\n");
    fflush(stderr);
    turn_prepare(); /* (part turn4) this copy's TURN reservation, its relay address a candidate */
    cands_finish(cands, sizeof(cands));
    ready_send(cands, symmetric);

    /* the lobby: until the 4 are ready (the meeting point closes it at 15 min) */
    lastStun = now_ns();
    for (t0 = now_ns();;) {
        int started, players;
        check_fatal();
        r_lock();
        started = R.started;
        players = R.players;
        r_unlock();
        if (started) {
            break;
        }
        if (players != lastPlayers) {
            lastPlayers = players;
            SDL_snprintf(banner, sizeof(banner), "Lobby code %s: %d of 4 players", code, players);
        }
        if (sServerN > 0 && seen.sin_port != 0 && now_ns() - lastStun > 20000000000ull) { /* (none answered at first: not asked again) */
            /* keep the NAT's mapping of the STUN address alive while the lobby fills (they close idle UDP after 30-60 s) */
            struct sockaddr_in m;
            lastStun = now_ns();
            if (stun_ask(sServers[0], &m) && seen.sin_port != 0 && !same_addr4(&m, &seen)) {
                addr_text(&m, at, sizeof(at));
                fprintf(stderr, "bt3: relay4: the NAT changed this copy's public address (now %s): the candidates go again\n", at);
                gather_cands(cands, sizeof(cands), &symmetric, &seen);
                cands_finish(cands, sizeof(cands)); /* (part turn4) */
                ready_send(cands, symmetric);
            }
        }
        if (now_ns() - t0 > LOBBY_LIMIT_NS) {
            fail_exit("the lobby did not fill in 16 minutes");
        }
        idle(banner);
    }
    connect_session(sock, addr, slot);
}

int Relay4_On(void) {
    return sOn;
}

/* (part T4) For the cosmetics manager (gs/net_cosm.c, Port_Cosm_FightBegin): the meeting point's slot of fighter f of
   this online session (the host's teams: sInv), -1 when no session runs. */
/* (part rachajuego13) The ranked win streak of game slot f's player (the select's names, bt3_hudinfo.c): its multiplier in
   hundredths (110 = x1.10; 0 or 100 = nothing to show) and *n the wins in a row. Drawing only. */
int Relay4_StreakOfFighter(int f, int *n) {
    int m = Relay4_CosmSlotOfFighter(f), mult = 0;
    *n = 0;
    if (m < 0 || m > 3 || R.m == NULL) {
        return 0;
    }
    r_lock();
    *n = R.streakN[m];
    mult = R.streakM[m];
    r_unlock();
    return mult;
}

/* (part puntos15; the owner: the rank icon under each name in the select, Ranked only, no points) The rank letter of the
   player in the game's slot f: 'Z' 'S' 'A' 'B' 'C' 'D', or 0 (not a ranked room, a CPU / guest, not ranked yet, an older
   Worker). Drawing only. */
int Relay4_RankOfFighter(int f) {
    int m = Relay4_CosmSlotOfFighter(f), l = 0;
    if (m < 0 || m > 3 || R.m == NULL) {
        return 0;
    }
    r_lock();
    if (R.mmOn && R.mmRanked) {
        l = R.rankL[m];
    }
    r_unlock();
    return l;
}

int Relay4_CosmSlotOfFighter(int f) {
    return (__atomic_load_n(&sOn, __ATOMIC_ACQUIRE) || __atomic_load_n(&sSpecOn, __ATOMIC_ACQUIRE)) && f >= 0 && f < 4 ? sInv[f] : -1; /* (part espect12b: a spectator's too) */
}

/* (fixb13) The saved favourite of the player in the game's slot g (0..3) of this session, as the meeting point's start /
   feedStart said it (the same on every copy): 1 = one (character 0..160, costume 0..3, battle-damaged 0/1); 0 = none (a
   CPU, a guest, no favourite, a meeting point without "looks"). */
int Port_NetSlotLook(int g, int *c, int *cos, int *dmg) {
    int mp = Relay4_CosmSlotOfFighter(g), ok = 0;
    if (mp < 0 || mp > 3 || R.m == NULL) {
        return 0;
    }
    r_lock();
    if (sLooksSet && sLooks[mp][0] >= 0) {
        *c = sLooks[mp][0];
        *cos = sLooks[mp][1];
        *dmg = sLooks[mp][2];
        ok = 1;
    }
    r_unlock();
    return ok;
}

/* (part mapafav14) The favourite map (stage id 0..34) the player in the game's slot g wants preselected in the map vote, as
   the meeting point's start / feedStart said it (the same on every copy); -1 none (a CPU, a guest, no favourite map, the
   player turned it off on Profile, a meeting point without "looks" or without "map"). */
int Port_NetSlotFavMap(int g) {
    int mp = Relay4_CosmSlotOfFighter(g), map = -1;
    if (mp < 0 || mp > 3 || R.m == NULL) {
        return -1;
    }
    r_lock();
    if (sLooksSet && sLooks[mp][3] >= 0 && sLooks[mp][3] <= 34) {
        map = sLooks[mp][3];
    }
    r_unlock();
    return map;
}

/* (part T4) This player's Zeni of its last fight ("zeni" of the meeting point): 0 = none yet; else *n the fight, and
   balance -1 when the fight moved nothing (casual, a dev account). */
int Relay4_LastZeni(int *n, int *applied, int *delta, int *capLost, int *balance) {
    int g;
    if (R.m == NULL) {
        return 0;
    }
    r_lock();
    g = R.zeniGen;
    *n = R.zeniN, *applied = R.zeniApplied, *delta = R.zeniDelta, *capLost = R.zeniCapLost, *balance = R.zeniBalance;
    r_unlock();
    return g;
}

/* (part cfg) Read only: the worst of this copy's links to the slots still in the session, by each one's last round trip;
   -1 when not connected or none measured yet. */
int Relay4_PingMs(void) {
    int k, worst = -1, me = __atomic_load_n(&sMe, __ATOMIC_RELAXED);
    if (!__atomic_load_n(&sOn, __ATOMIC_ACQUIRE)) {
        return -1;
    }
    for (k = 0; k < 4; k++) {
        int ms = __atomic_load_n(&sLinkLastMs[k], __ATOMIC_RELAXED);
        if (k != me && ms >= 0 && Port_NetSessionGoneAt(k) == 0 && ms > worst) {
            worst = ms;
        }
    }
    return worst;
}

int Relay4_MaxFights(void) {
    int n;
    if (!sOn) {
        return -1;
    }
    r_lock();
    n = R.maxFights;
    r_unlock();
    return n;
}

/* (part menus12, L) The awards rules of this online session (start.tags, PROTOCOL.md 13), as text into out (NUL-ended):
   its length; 0 = none (no session, an old meeting point, no table, or it does not fit `size`: the build's table). */
int Relay4_TagsJson(char *out, int size) {
    int n = 0;
    if (!__atomic_load_n(&sOn, __ATOMIC_ACQUIRE) || R.m == NULL || size <= 0) {
        return 0;
    }
    r_lock();
    if (R.tagsLen > 0 && R.tagsLen < size) {
        n = R.tagsLen;
        memcpy(out, R.tags, (size_t)n);
    }
    r_unlock();
    out[n] = '\0';
    return n;
}

void Relay4_Packet(const uint8_t *pkt, int n, const struct sockaddr_in *from) {
    if (sOn) {
        punch_take(pkt, n, from, PATH_DIRECT);
    }
}

/* (part turn4) mesh_receive, each datagram before anything else: see net_relay4.h. */
int Relay4_Inbound(uint8_t *pkt, int *n, struct sockaddr_in *from) {
    int k, path;
    uint32_t magic, type;
    if (!sOn) {
        return -1;
    }
    k = inbound(pkt, n, from, &path);
    if (k == -2) {
        return -2;
    }
    if (path == PATH_TURN && k >= 0 && k < 4) {
        sTurnHeardNs[k] = now_ns();
    }
    if (*n >= 8) {
        memcpy(&magic, pkt, 4);
        memcpy(&type, pkt + 4, 4);
        if (magic == MAGIC4 && type == T_MESH_PUNCH) {
            punch_take(pkt, *n, from, path); /* (signed; answered on the way it came, measured) */
            return -2;
        }
    }
    if (k < 0 || k > 3 || k == sMe || !(sWIn & 1u << k)) {
        return -1;
    }
    if (path == PATH_DIRECT) {
        if (direct_cut(k)) {
            return -2; /* (testing) */
        }
        sDirHeardNs[k] = now_ns();
    }
    return sPerm[k];
}

/* (part turn4) mesh_raw: a mesh packet to the game's slot `to` through TURN when its link goes that way. */
int Relay4_Outbound(int to, const void *buf, int n) {
    int k;
    if (!sOn || to < 0 || to > 3) {
        return 0;
    }
    k = sInv[to];
    if (k < 0 || k > 3 || k == sMe) {
        return 0;
    }
    if (sRouteTurn[k]) {
        turn_send(k, buf, n);
        return 1;
    }
    return direct_cut(k); /* (testing: dropped) */
}

static void switch_to_turn(int k, const char *why) {
    sRouteTurn[k] = 1;
    sSwitches[k]++;
    T[k].reqs = T[k].echoes = 0;
    fprintf(stderr, "bt3: relay4: link %d-%d: %s: THE LINK GOES THROUGH TURN from now on (never back to direct in this session; blank-independent, the game's state is not touched)\n",
            sMe, k, why);
}

void Relay4_Tick(void) {
    static uint64_t last;
    uint64_t now, dt;
    int k, checkBetter;
    if (!sOn) {
        return;
    }
    now = now_ns();
    if (now - last < 100000000ull) {
        return;
    }
    dt = now - last;
    last = now;
    if (sTurnHave) {
        Relay_Tick(sSock); /* (part turn4) the reservation, its permissions and channels kept */
    }
    if (now - sLastTickNs > 500000000ull) {
        /* (part turn4) this copy did not look at the socket for a while (a long load, the window held): what it did not
           hear meanwhile says nothing of the line */
        for (k = 0; k < 4; k++) {
            sDirHeardNs[k] = now;
        }
        dt = 0;
    }
    sLastTickNs = now;
    checkBetter = now - sLastBetterNs >= 5000000000ull;
    if (checkBetter) {
        sLastBetterNs = now;
    }
    for (k = 0; k < 4; k++) {
        if (k == sMe || !(sWIn & 1u << k) || Port_NetSessionGoneAt(sPerm[k]) != 0) { /* (a slot that left: no more; part lobbyfull: a free place has no link) */
            continue;
        }
        if (sRouteTurn[k]) {
            sSecTurnNs[k] += dt;
        } else {
            sSecDirNs[k] += dt;
        }
        if (!sRouteTurn[k] && sTurnOk[k]) { /* (part turn4) direct -> TURN, never back */
            if (now - sDirHeardNs[k] > 1000000000ull && sTurnHeardNs[k] > sDirHeardNs[k]) {
                /* (the direct way quiet for 1 s while the TURN way still brings its packets: the direct way is gone; a
                   copy that stands still, a long load, is quiet on both and changes nothing) */
                char why[80];
                SDL_snprintf(why, sizeof(why), "nothing by the direct way for %u ms", (unsigned)((now - sDirHeardNs[k]) / 1000000ull));
                switch_to_turn(k, why);
            } else if (checkBetter) {
                int d = rtt_pct_of(&L[k], 50, 15), u = rtt_pct_of(&T[k], 50, 8);
                sBetter[k] = d >= 0 && u >= 0 && L[k].nrtt >= 10 && T[k].nrtt >= 4 && u + 20 < d ? sBetter[k] + 1 : 0;
                if (sBetter[k] >= 3) {
                    char why[80];
                    SDL_snprintf(why, sizeof(why), "TURN better for 15 s (%d ms against %d ms direct)", u, d);
                    switch_to_turn(k, why);
                }
            }
        }
        if (now - (sRouteTurn[k] ? T[k].lastReqNs : L[k].lastReqNs) >= 1000000000ull) { /* the keep-alive, on the link's way */
            if (sRouteTurn[k]) {
                T[k].lastReqNs = now;
                punch_send_on(k, PATH_TURN, NULL, F_REQ | F_HEARD, 0, 0);
                T[k].reqs++;
            } else {
                L[k].lastReqNs = now;
                punch_send(k, &sAddr[k], F_REQ | F_HEARD, 0, 0);
                L[k].reqs++;
            }
        }
        if (!sRouteTurn[k] && sTurnOk[k] && now - sLastBackupNs[k] >= 2000000000ull) {
            /* (part turn4) the TURN fallback kept open (its permission, channel and the NATs' mappings) and measured: a signed
               packet every 2 s, echoed */
            sLastBackupNs[k] = now;
            punch_send_on(k, PATH_TURN, NULL, F_REQ | F_HEARD, 0, 0);
        }
    }
}

void Relay4_Check(void) {
    if (sOn) {
        check_fatal();
    }
}

void Relay4_Fail(const char *line) {
    fail_exit(line);
}

/* ================================================================================================================
 * Fights: slot 0 tells each fight's start; every copy tells its result (part 276's summary M1 inside).
 * ================================================================================================================ */
extern int Bt3MatchStats_Live(void);
extern int Bt3MatchStats_Ready(void);
extern int Bt3MatchStats_Fighter(int i, int *team, int *c0, int *cpu);
extern void Bt3MatchStats_Outcome(int *win, int *sec);
extern int Bt3MatchStats_Json(char *out, int size);
extern unsigned long long Bt3MatchStats_Hash(const char *s, int n);
extern int Battle_GetStage(void);
extern unsigned Port_NetMeshDiffered(void); /* gs/net.c: checks against the other copies that differed */

static int sWatchLive, sLiveBlanks, sWatchReady, sReadyBlanks;
static int sAnnouncedSerial, sResultSerial, sFightN, sResultN;
static char *sPendingResult; /* (a result waiting for the meeting point's "fight" of its number: copies 1..3) */
static uint64_t sPendingNs;

static int fight_players(char *out, size_t size, int withLeft) {
    size_t at = 0;
    int i, team0 = 0, told = 0;
    at += (size_t)SDL_snprintf(out + at, size - at, "[");
    for (i = 0; i < 4; i++) {
        int team, c0, cpu;
        if (sGameKind[i] != 'H') { /* (part lobbyfull) a CPU / empty place of a lobby: no player to tell */
            continue;
        }
        if (!Bt3MatchStats_Fighter(i, &team, &c0, &cpu) || team < 0 || team > 1 || c0 < 0 || c0 > 160) {
            return 0;
        }
        team0 += team == 0;
        if (withLeft) {
            at += (size_t)SDL_snprintf(out + at, size - at, "%s{\"slot\":%d,\"team\":%d,\"character\":%d,\"leftAtFrame\":", told ? "," : "", sInv[i], team, c0); /* (part 297: the meeting point's slot of fighter i) */
            at += (size_t)(cpu > 0 ? SDL_snprintf(out + at, size - at, "%d}", cpu) : SDL_snprintf(out + at, size - at, "null}"));
        } else {
            at += (size_t)SDL_snprintf(out + at, size - at, "%s{\"slot\":%d,\"team\":%d,\"character\":%d}", told ? "," : "", sInv[i], team, c0); /* (part 297: the meeting point's slot of fighter i) */
        }
        told++;
    }
    SDL_snprintf(out + at, size - at, "]");
    return strcmp(sGameKind, "HHHH") == 0 ? team0 == 2 : told >= 2;
}

static void fight_announce(int serial) {
    char players[400], msg[600];
    int stage = Battle_GetStage();
    sAnnouncedSerial = serial;
    sFightN++;
    if (sFightN == 1) {
        sFight1Ns = now_ns(); /* (part turn4: the test hook BT3_TEST_CUT_DIRECT counts from here) */
    }
    if (sMe != 0) {
        return;
    }
    if (!fight_players(players, sizeof(players), 0) || stage < 0 || stage > 255) {
        fprintf(stderr, "bt3: relay4: fight %d: not 4 fighters in 2 teams with known characters (or stage %d): not told to the meeting point\n", sFightN, stage);
        return;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"fight\",\"n\":%d,\"map\":%d,\"players\":%s}", sFightN, stage, players);
    r_send(msg);
    fprintf(stderr, "bt3: relay4: fight %d began (stage %d): told to the meeting point\n", sFightN, stage);
}

/* (part tv15) a summary's "s" (the game's fighter number) into the meeting point's slot (sInv), in place */
void Relay4_SummarySlots(char *summary) {
    char *q = summary;
    while ((q = strstr(q, "{\"s\":")) != NULL) {
        q += 5;
        if (q[0] >= '0' && q[0] <= '3' && (q[1] == ',' || q[1] == '}')) {
            int f = q[0] - '0';
            if (sInv[f] >= 0 && sInv[f] <= 3) {
                q[0] = (char)('0' + sInv[f]);
            }
        }
    }
}

static void fight_result(int serial) {
    static char summary[4096];
    char players[500], links[700], tvField[120];
    char *msg;
    unsigned long long h;
    int win, sec, n, k, stage = Battle_GetStage();
    size_t at = 0;
    if (serial != sAnnouncedSerial) {
        fight_announce(serial); /* (a fight too short to have been told: told now) */
    }
    sResultSerial = serial;
    n = Bt3MatchStats_Json(summary, (int)sizeof(summary));
    {   /* (part M3) the summary is a 2 vs 2's (198 keys; the backend takes 200): a fight with a 5th / 6th fighter (3 vs 3:
           289 keys and more) is never told, here (the session of 4 has 4 fighters: this only guards that rule) */
        int t5, c5, p5;
        if (Bt3MatchStats_Fighter(4, &t5, &c5, &p5) || Bt3MatchStats_Fighter(5, &t5, &c5, &p5)) {
            n = -1;
        }
    }
    if (n > 0) {
        /* (part tv15, the supervisor's OK 2026-12-04) each fighter's "s" in the summary is the MEETING POINT'S slot, as in
           `players` (fight_players: sInv[i]) and as the backend reads it (TAGTEAM_API.md section 2: "s = slot de players[]").
           It was the game's fighter number: with the matchmaker's teams AABB (the meeting point's slots 0-3 are the game's
           fighters 0 2 1 3) slot 1 came with team 1 while players[slot 1] is team 0, and the backend kept every such fight's
           summary as "invalid" (no B3 statistics, awards, summary Zeni bonuses; no TV). Text only, after the summary is
           made: the 4 copies rewrite it alike (the same sInv), so their summaries and hashes still agree. */
        Relay4_SummarySlots(summary);
    }
    Bt3MatchStats_Outcome(&win, &sec);
    if (n < 0 || !fight_players(players, sizeof(players), 1) || stage < 0 || stage > 255) {
        fprintf(stderr, "bt3: relay4: fight %d: its result cannot be told (summary %d bytes, stage %d, the 4 fighters)\n", sFightN, n, stage);
        return;
    }
    h = Bt3MatchStats_Hash(summary, n);
    at += (size_t)SDL_snprintf(links + at, sizeof(links) - at, "[");
    for (k = 0; k < 4; k++) {
        int p50, p90;
        if (k == sMe || !(sWIn & 1u << k)) { /* (part lobbyfull) */
            continue;
        }
        p50 = rtt_pct(k, 50);
        p90 = rtt_pct(k, 90);
        /* (part turn4) the link's route now, its time on each route and its changes in this fight */
        at += (size_t)SDL_snprintf(links + at, sizeof(links) - at, "%s{\"peer\":%d,\"route\":\"%s\",\"p50\":%d,\"p90\":%d,\"loss\":%.1f,\"secDirect\":%u,\"secTurn\":%u,\"switches\":%u}",
                                   at > 1 ? "," : "", k, sRouteTurn[k] ? "turn" : "direct", p50 < 0 ? 0 : p50, p90 < 0 ? 0 : p90, loss_pct(k),
                                   (unsigned)(sSecDirNs[k] / 1000000000ull), (unsigned)(sSecTurnNs[k] / 1000000000ull), sSwitches[k]);
        L[k].reqs = L[k].echoes = 0;
        T[k].reqs = T[k].echoes = 0;
        L[k].fightNs = now_ns();
    }
    SDL_snprintf(links + at, sizeof(links) - at, "]");
    {   /* (part turn4) the bytes through TURN of this fight, for the owner's estimate of TURN's cost */
        char when[40];
        SDL_snprintf(when, sizeof(when), "of fight %d", sFightN);
        turn_bytes_log(when, 1);
        for (k = 0; k < 4; k++) {
            sTurnTxF[k] = sTurnRxF[k] = 0;
            sSecDirNs[k] = sSecTurnNs[k] = 0;
            sSwitches[k] = 0;
        }
    }
    {   /* (part tv15) a matchmaker's room: the TV's inputs hash of this fight (blanks 0 .. its close), OUTSIDE `r` (the meeting
           point never compares it with the result: it cannot change or annul one); not known = not sent */
        char hex[65];
        unsigned frames = 0;
        tvField[0] = '\0';
        static int all = -1; /* (testing) BT3_TEST_TV_ALL=1: every session's fights hashed (a code lobby's too: the replay tests) */
        if (all < 0) {
            all = envs("BT3_TEST_TV_ALL") != NULL;
        }
        if ((sMenuMm || all) && NetTv_FightHash(sFightN, serial, sSessSeed, (const int(*)[4])sLooks, sLooksSet, hex, &frames)) {
            SDL_snprintf(tvField, sizeof(tvField), ",\"tv\":{\"h\":\"%s\",\"e\":%u}", hex, frames);
            NetTv_TestSave(sFightN);
        }
    }
    msg = (char *)SDL_malloc(8192);
    /* `r`: the same on the 4 copies (the game's state only); `hash` = FNV-1a 64 of the summary (a function of the state at the
       fight's close); `links` = this copy's */
    SDL_snprintf(msg, 8192, "{\"t\":\"result\",\"n\":%d,\"hash\":\"%016llx\",\"r\":{\"winnerTeam\":%d,\"durationSec\":%d,\"map\":%d,\"desync\":%s,\"players\":%s,\"summary\":%s},"
                            "\"links\":%s%s}",
                 sFightN, h, win == 0 || win == 1 ? win : -1, sec < 0 ? 0 : sec > 7200 ? 7200 : sec, stage, Port_NetMeshDiffered() != 0 ? "true" : "false", players,
                 summary, links, tvField);
    sResultN = sFightN;
    fprintf(stderr, "bt3: relay4: fight %d over: winner team %d, %d s, summary %016llx (%d bytes); result %s\n", sFightN, win, sec, h, n,
            sMe == 0 ? "told to the meeting point" : "told once the meeting point knows the fight");
    if (sMe == 0) {
        r_send(msg);
        SDL_free(msg);
    } else {
        SDL_free(sPendingResult);
        sPendingResult = msg;
        sPendingNs = now_ns();
    }
}

void Relay4_FightBlank(void) {
    int live, ready;
    if (!sOn) {
        return;
    }
    if (sPendingResult != NULL) { /* copies 1..3: after the meeting point heard slot 0's "fight" (30 s at most) */
        int told;
        r_lock();
        told = R.fightTold;
        r_unlock();
        if (told >= sResultN || now_ns() - sPendingNs > 30000000000ull) {
            r_send(sPendingResult);
            SDL_free(sPendingResult);
            sPendingResult = NULL;
        }
    }
    if (gPortResim) {
        return;
    }
    live = Bt3MatchStats_Live();
    if (live != 0 && live == sWatchLive) {
        if (++sLiveBlanks == 60 && live != sAnnouncedSerial && live != sResultSerial) {
            fight_announce(live);
        }
    } else {
        sWatchLive = live;
        sLiveBlanks = 0;
    }
    ready = Bt3MatchStats_Ready();
    if (ready != 0 && ready == sWatchReady) {
        if (++sReadyBlanks == 60 && ready != sResultSerial) {
            fight_result(ready);
        }
    } else {
        sWatchReady = ready;
        sReadyBlanks = 0;
    }
}

static void at_exit_core(unsigned blank);
void Relay4_AtExit(unsigned blank) {
    static int done;
    if (!sOn || done) {
        return;
    }
    done = 1;
    at_exit_core(blank);
}

static void at_exit_core(unsigned blank) {
    uint64_t t0;
    char msg[80];
    int closed, others, k, inFight, hostLeaves, surrender = 0, pv0 = 0;
    k = Bt3MatchStats_Ready();
    if (k != 0 && k != sResultSerial) {
        fight_result(k); /* (integ4) a fight closed less than 60 blanks ago: its result goes now, not lost */
    }
    if (sPendingResult != NULL) {
        r_send(sPendingResult);
        SDL_free(sPendingResult);
        sPendingResult = NULL;
    }
    /* the last result checked by the meeting point first (3 s at most), then the session closed (slot 0) or left */
    for (t0 = now_ns(); now_ns() - t0 < 3000000000ull;) {
        int busy;
        r_lock();
        busy = R.open && !R.closed && (R.outN > 0 || (sResultN > 0 && R.fightDone < sResultN));
        r_unlock();
        if (!busy) {
            break;
        }
        SDL_Delay(20);
    }
    r_lock();
    closed = R.closed || !R.open;
    R.bye = !closed;
    others = 0;
    for (k = 0; k < 4; k++) {
        if (k != sMe && (sWIn & 1u << k) && Port_NetSessionGoneAt(sPerm[k]) == 0 && (R.peerLeft & (1u << k)) == 0) {
            others++;
        }
    }
    r_unlock();
    /* (integ4) slot 0 closes the session only when no fight is going on (lobby, between fights, after the last fightDone) or
       nobody else is left; leaving in the middle of a fight (surrender, window closed, back to the menu) it LEAVES like any
       other slot: the meeting point records the abandonment and the copies that stay report the fight's result (a "close"
       here ended the session and lost that fight). In a fight = told (or counting) and this copy has no result of it. */
    inFight = sFightN > sResultN || Bt3MatchStats_Live() != 0;
    hostLeaves = sMe == 0 && inFight && others > 0;
    if (!closed) {
        extern int Port_NetLeaveKindNow(void); /* gs/net.c (part randsel) */
        if (Port_NetLeaveKindNow() == 6) { /* (part randsel) back to the lobby: every copy, the host too, LEAVES (why 6): the room
                                              stays at the meeting point and the menu comes back to it */
            SDL_snprintf(msg, sizeof(msg), "{\"t\":\"leave\",\"frame\":%u,\"why\":6}", blank);
        } else if (sMe == 0 && !hostLeaves) {
            SDL_strlcpy(msg, "{\"t\":\"close\"}", sizeof(msg));
        } else if (Port_NetLeaveKindNow() == 3) { /* (part rendirse14) Surrender (the pause menu, gs/net.c LEAVE_SURRENDER): told
                                                     as why 3, so that in Ranked the meeting point reports exit "surrender" (a
                                                     normal defeat, without the abandonment's -100; tools/relay/src/match.js
                                                     onLeave). Only the network notice: nothing of the game's state changes */
            SDL_snprintf(msg, sizeof(msg), "{\"t\":\"leave\",\"frame\":%u,\"why\":3}", blank);
            surrender = R.mmOn && R.mmRanked && inFight; /* (part puntos15) its preview comes before the meeting point closes the socket */
        } else {
            SDL_snprintf(msg, sizeof(msg), "{\"t\":\"leave\",\"frame\":%u}", blank);
        }
        r_lock();
        pv0 = R.pointsPreviewGen;
        r_unlock();
        if (R.mmOn && R.mmRanked && inFight) { /* (part puntos15) left in the middle of a ranked fight: its points come later */
            extern void Port_Points_Expect(int n);
            Port_Points_Expect(sFightN);
        }
        r_send(msg);
        for (t0 = now_ns(); now_ns() - t0 < (surrender ? 3000000000ull : 1500000000ull);) {
            int busy;
            r_lock();
            busy = R.open && (R.outN > 0 || (sMe == 0 && !hostLeaves && Port_NetLeaveKindNow() != 6 && !R.closed));
            /* (part puntos15) a surrender also waits (3 s at most) for its preview or the socket's close (a Worker without it
               closes at once) */
            busy = busy || (surrender && R.open && !R.closed && R.pointsPreviewGen == pv0);
            r_unlock();
            if (!busy) {
                break;
            }
            SDL_Delay(20);
        }
        fprintf(stderr, "bt3: relay4: %s\n", hostLeaves ? "this copy (slot 0) left the session at the meeting point in the middle of a fight: the other copies report it"
                                             : sMe == 0 ? "the session was closed at the meeting point (slot 0)" : "this copy left the session at the meeting point");
    }
    r_lock();
    R.stop = 1;
    r_unlock();
    for (t0 = now_ns(); now_ns() - t0 < 1000000000ull;) {
        int ended;
        r_lock();
        ended = R.ended;
        r_unlock();
        if (ended) {
            break;
        }
        SDL_Delay(10);
    }
    turn_end(); /* (part turn4) the session's TURN bytes logged, the reservation given up */
    {   /* (part puntos15) the set is over: the online menu takes its points now (gs/net_points.c) */
        extern void Port_Points_SetOver(void);
        Port_Points_SetOver();
    }
}

/* ================================================================================================================
 * (part 297) The online menu's lobby: opened, watched and left by the menu (src/menu/port_online.c) without the
 * environment; once the 4 are there and the host starts, its session begins in this same run (gs/state.c exchanges
 * the game's state, gs/net.c Port_NetSessionBegin role 4) and ends back in the menu. The WebSocket's thread is the
 * one above; this file's second thread (menu_thread) does what Relay4_Connect does on the game's thread for BT3_LOBBY
 * (the token, the greeting, the STUN, "ready"), so the menu never waits on the network. The host's "ready" is sent
 * only when it starts: the meeting point begins the session when all 4 are ready, so the host decides when.
 * ================================================================================================================ */
extern int Port_DataFingerprint(unsigned long long *out); /* plat_fprint.c: 1 = known */
extern int Port_DataFingerprintNeed(void);
enum { MENU_OPENS = 5 };                      /* lobbies the menu may open ... */
#define MENU_OPENS_NS 120000000000ull         /* ... in two minutes */
static SDL_Thread *sMenuThread;
static volatile int sMenuStop, sMenuAlive, sMenuStartAsk, sMenuReadySent, sMenuCandsOk, sMenuFailed;
/* (part Lobby) the online menu's Lobby page (src/menu/online_lobby.c): a player who joined holds his "ready" until he
   says he is ready (Relay4_MenuOpenHeld / Relay4_MenuReady); a lobby opened by Relay4_MenuOpen does not hold it */
static volatile int sMenuHold, sMenuReadyAsk;
static int sToLobbySeen, sKickedNote, sLeaderEnded; /* (part espect12) Relay4_SessionOrder / Relay4_MenuKickedTake */
static int sMenuCreate;
static int sMenuGuest; /* (part menus12) the lobby without an account: token "guest" */
void Relay4_MenuGuest(int on) {
    sMenuGuest = on != 0;
}
static char sMenuCode[8];
static char sMenuCands[600];
static int sMenuSym = -1;
static struct sockaddr_in sMenuSeen;

static void menu_fail(int kind, const char *word, const char *line) {
    fprintf(stderr, "bt3: relay4: (online menu) %s\n", line);
    r_lock();
    end_note(kind, word, 0);
    sMenuFailed = 1;
    r_unlock();
}

/* the meeting point's error codes after which it closes the connection */
static int err_fatal(const char *code) {
    return code[0] != '\0' && strcmp(code, "bad_links") != 0 && strcmp(code, "unknown_type") != 0 && strcmp(code, "bad_cfg") != 0 &&
           strcmp(code, "cfg_host_only") != 0 && strcmp(code, "close_host_only") != 0 &&
           strcmp(code, "spectator_readonly") != 0 && strcmp(code, "bad_seat") != 0 && strcmp(code, "seat_host_only") != 0 && /* (part randsel) */
           strcmp(code, "bad_kick") != 0 && strcmp(code, "kick_host_only") != 0 && strcmp(code, "tolobby_host_only") != 0 && strcmp(code, "not_lobby") != 0; /* (part espect12) */
}

static int SDLCALL menu_thread(void *arg) {
    static char token[4200];
    char why[200] = "", version[40], at[40], pcid[33], bfield[64], pch[80];
    const char *tt = envs("BT3_TT_TOKEN");
    unsigned long long fp = 0;
    uint64_t t0, lastStun;
    int n, codeSaid = 0;
    (void)arg;
    /* this game's fingerprint (the meeting point compares it with the creator's) */
    if (getenv("BT3_TEST_FPRINT") != NULL && strcmp(getenv("BT3_TEST_FPRINT"), "off") == 0) {
        menu_fail(R4END_OTHER, "fingerprint", "this game's gameplay fingerprint is not known: the meeting point needs it");
        goto out;
    }
    Port_DataFingerprintNeed();
    for (t0 = now_ns(); Port_DataFingerprint(&fp) != 1;) {
        if (sMenuStop) {
            goto out;
        }
        if (now_ns() - t0 > 180000000000ull) {
            menu_fail(R4END_OTHER, "fingerprint", "this game's gameplay data were not checked in 3 minutes");
            goto out;
        }
        SDL_Delay(20);
    }
    game_version(version, sizeof(version));
    Port_GameBuildField(bfield, sizeof(bfield)); /* (part rachajuego13) the build (the commit) */
    if (sMenuMm) { /* (part R4) a matchmaker's room: its one-use pass instead of the token (PROTOCOL.md 10 "La sala del emparejador") */
        Port_PcId(pcid); /* (part espect12: the contract "pc") */
        SDL_snprintf(sHello, sizeof(sHello), "{\"t\":\"hello\",\"p\":1,\"pass\":\"%s\",\"pc\":\"%s\",\"game\":{\"version\":\"%s\",\"fp\":\"%016" SDL_PRIx64 "\"%s},\"caps\":[\"mm\",\"cosmetics\",\"zeni\",\"tags\",\"looks\",\"streak\",\"tv\"]%s}", /* (part tv15: tv; integration 10: T4's caps in the matchmaker's room too; part menus12: tags; fixb13: looks; part rachajuego13: build, streak) */
                     sMenuMmPass, pcid, version, (Uint64)fp, bfield, look_json());
        Port_Login_Wipe(sMenuMmPass, sizeof(sMenuMmPass));
        SDL_strlcpy(sUrl.path, sMenuMmPath, sizeof(sUrl.path));
        fprintf(stderr, "bt3: relay4: (online menu) entering the matchmaker's room %.18s... at %s://%s:%d (game %s, gameplay fingerprint %016llx); this copy's UDP port %u\n",
                sMenuMmPath, sUrl.secure ? "wss" : "ws", sUrl.host, sUrl.port, version, fp, (unsigned)ntohs(sLocal.sin_port));
        goto hello_made;
    }
    /* the player's Tag Team session (gs/net_login.c), renewed if needed; a test copy's BT3_TT_TOKEN */
    if (tt != NULL) {
        SDL_strlcpy(token, tt, sizeof(token));
    } else if (sMenuGuest) { /* (part menus12) a guest (no sign-in): the Worker gives him a guest-<number> */
        SDL_strlcpy(token, "guest", sizeof(token));
    } else if (!Port_Login_GetAccessToken(token, sizeof(token), 120000, why, sizeof(why))) {
        menu_fail(R4END_TOKEN, "", why[0] != '\0' ? why : "no Tag Team session");
        goto out;
    }
    if (!token_ok(token, &n)) {
        Port_Login_Wipe(token, sizeof(token));
        menu_fail(R4END_TOKEN, "", "the Tag Team session token does not look like one");
        goto out;
    }
    game_version(version, sizeof(version));
    Port_PcId(pcid); /* (part espect12: the contract "pc") */
    Port_PcHashField(pch, sizeof(pch)); /* (part antitrampas14, A7) */
    SDL_snprintf(sHello, sizeof(sHello), "{\"t\":\"hello\",\"p\":1,\"token\":\"%s\",\"pc\":\"%s\"%s,\"game\":{\"version\":\"%s\",\"fp\":\"%016" SDL_PRIx64 "\"%s},\"caps\":[\"cosmetics\",\"zeni\",\"tags\",\"looks\",\"streak\",\"feedq\"]%s}", token, pcid, pch, version, (Uint64)fp, bfield, look_json()); /* (part T4: caps; part menus12: tags; fixb13: looks; part rachajuego13: build, streak, feedq) */
    Port_Login_Wipe(token, sizeof(token)); /* (the copy of the access token, not kept) */
    SDL_snprintf(sUrl.path, sizeof(sUrl.path), "/v1/session/%s", sMenuCreate ? "new" : sMenuCode);
    fprintf(stderr, "bt3: relay4: (online menu) %s %s at the meeting point %s://%s:%d (game %s, gameplay fingerprint %016llx); this copy's UDP port %u\n",
            sMenuCreate ? "creating a lobby" : "joining lobby", sMenuCreate ? "" : sMenuCode, sUrl.secure ? "wss" : "ws", sUrl.host, sUrl.port, version, fp,
            (unsigned)ntohs(sLocal.sin_port));
hello_made:
    if (sMenuStop) {
        SDL_memset(sHello, 0, sizeof(sHello));
        goto out;
    }
    sRelayAlive = 1;
    R.thread = SDL_CreateThread(relay_thread, "relay4", NULL);
    if (R.thread == NULL) {
        sRelayAlive = 0;
        SDL_memset(sHello, 0, sizeof(sHello));
        menu_fail(R4END_CONNECT, "", "the meeting point's thread could not be started");
        goto out;
    }
    gather_cands(sMenuCands, sizeof(sMenuCands), &sMenuSym, &sMenuSeen);
    sMenuCandsOk = 1;
    lastStun = t0 = now_ns(); /* (the lobby's time from here) */
    for (;;) {
        int welcomed, started, slot, failed, logged = 0;
        r_lock();
        welcomed = R.welcomed;
        started = R.started;
        slot = R.slot;
        failed = R.failed || R.closed || (R.lost && !R.stop) || (R.errGen > 0 && err_fatal(R.err));
        {   /* (part lobbyfull) the meeting point took the host's start back (someone joined a free place, or left): the host
               may start again (its next start sends its "ready" again) */
            static int unreadySeen;
            if (R.unreadyGen != unreadySeen) {
                unreadySeen = R.unreadyGen;
                if (r_lead() && sMenuReadySent && !started) { /* (part espect12: the leader's place) */
                    sMenuReadySent = 0;
                    sMenuStartAsk = 0;
                }
            }
        }
        if (R.rPlaying != 0) {
            t0 = now_ns(); /* (part randsel) the players' fight goes on (this copy waits in the room: a watching host, a spectator) */
        }
        if (welcomed && !sMenuReadySent && (sMenuStartAsk || (!r_lead() && slot >= 0 && slot < 4 && (!sMenuHold || sMenuReadyAsk)))) { /* (part Lobby: held; espect12: not the leader) */
            sMenuReadySent = 1;
            logged = 1;
        }
        r_unlock();
        if (welcomed && !sTurnTried) { /* (part turn4) this copy's TURN reservation (before its first "ready"), its relay address a candidate */
            turn_prepare();
            cands_finish(sMenuCands, sizeof(sMenuCands));
        }
        if (welcomed && !codeSaid && !sMenuMm) { /* (part R4: a matchmaker's room has no code to share) */
            char code[8];
            codeSaid = 1;
            r_lock();
            SDL_strlcpy(code, R.code, sizeof(code));
            r_unlock();
            fprintf(stderr, "bt3: relay4: ==============================================================\n");
            fprintf(stderr, "bt3: relay4: LOBBY CODE: %s   (online menu: %s)\n", code, slot == 0 ? "you created it" : "joined");
            fprintf(stderr, "bt3: relay4: ==============================================================\n");
            fflush(stderr);
        }
        if (logged) {
            /* the others are ready as soon as their addresses are known; the host when it starts */
            ready_send(sMenuCands, sMenuSym);
            fprintf(stderr, "bt3: relay4: (online menu) ready sent (slot %d%s)\n", slot, sMenuMm ? ", the matchmaker's room" : slot == 0 ? ", the host started" : "");
        }
        if (sMenuStop || started || failed) {
            break;
        }
        if (now_ns() - t0 > LOBBY_LIMIT_NS) { /* (as the environment's lobby: 16 minutes at most, its STUN and pings with it) */
            menu_fail(R4END_CLOSED, "lobby_expired", "the lobby did not start in 16 minutes");
            break;
        }
        if (sServerN > 0 && sMenuSeen.sin_port != 0 && now_ns() - lastStun > 20000000000ull) {
            /* keep the NAT's mapping of the STUN address alive while the lobby fills (they close idle UDP after 30-60 s) */
            struct sockaddr_in m;
            lastStun = now_ns();
            if (stun_ask(sServers[0], &m) && !same_addr4(&m, &sMenuSeen)) {
                char c2[600];
                int sym2;
                struct sockaddr_in seen2;
                addr_text(&m, at, sizeof(at));
                fprintf(stderr, "bt3: relay4: the NAT changed this copy's public address (now %s): the candidates go again\n", at);
                gather_cands(c2, sizeof(c2), &sym2, &seen2);
                cands_finish(c2, sizeof(c2)); /* (part turn4) */
                SDL_strlcpy(sMenuCands, c2, sizeof(sMenuCands));
                sMenuSym = sym2;
                sMenuSeen = seen2;
                if (sMenuReadySent) {
                    ready_send(sMenuCands, sMenuSym);
                }
            }
        }
        r_lock();
        started = R.started;
        r_unlock();
        if (!started) {
            pump(); /* (stray packets out of the socket) */
            if (sTurnHave) {
                Relay_Tick(sSock); /* (part turn4) the reservation kept while the lobby fills */
            }
        }
        SDL_Delay(20);
    }
out:
    r_lock();
    if (sMenuStop && sSock >= 0) { /* (left meanwhile: the socket is this thread's to close) */
        turn_end(); /* (part turn4) */
        closesocket(sSock);
        sSock = -1;
    }
    sMenuAlive = 0;
    r_unlock();
    return 0;
}

static int menu_open(int create, const char *code, int mm);
int Relay4_MenuOpen(int create, const char *code) {
    return menu_open(create, code, 0);
}

/* (part R4) The matchmaker's room of the Hub's last "matched" (gs/net_hub.c: its url and one-use pass, taken from there:
   the pass never goes through the game's memory). As a lobby joined, but every copy is ready as soon as it is welcomed
   (the server begins the session when the 4 are: nobody "starts" it), and its teams and rules are the server's
   (start.mm). Same answers as Relay4_MenuOpen; -1 also when the Hub has no room for this copy (or it was taken). */
extern int Port_Hub_MatchTicket(char *url, int urlSize, char *pass, int passSize); /* gs/net_hub.c */
int Relay4_MenuOpenMatch(void) {
    char url[80], pass[40];
    int r;
    if (sMenu || sMenuAlive || sRelayAlive) {
        return 0;
    }
    if (!Port_Hub_MatchTicket(url, (int)sizeof(url), pass, (int)sizeof(pass))) {
        if (R.m != NULL) {
            r_lock();
        }
        end_note(R4END_REFUSED, "no_room", 0);
        if (R.m != NULL) {
            r_unlock();
        }
        fprintf(stderr, "bt3: relay4: (online menu) no matchmaker's room to enter (the Hub gave none, or it was entered already)\n");
        return -1;
    }
    SDL_strlcpy(sMenuMmPath, url, sizeof(sMenuMmPath));
    SDL_strlcpy(sMenuMmPass, pass, sizeof(sMenuMmPass));
    Port_Login_Wipe(pass, sizeof(pass));
    r = menu_open(0, NULL, 1);
    if (r <= 0) {
        Port_Login_Wipe(sMenuMmPass, sizeof(sMenuMmPass));
    }
    return r;
}

static int menu_open(int create, const char *code, int mm) {
    SDL_Mutex *m;
    int k;
    if (sMenu) {
        return 0;
    }
    if (sMenuAlive || sRelayAlive) {
        return 0; /* (the lobby before is still being closed: a moment) */
    }
    {   /* (the owner's rule: the meeting point costs by use) at most MENU_OPENS lobbies opened in MENU_OPENS_NS, whatever the
           player (or a test) presses: one more is refused here, before any request, with "too many tries" */
        static uint64_t opens[MENU_OPENS];
        static int at;
        uint64_t now = now_ns();
        if (opens[at] != 0 && now - opens[at] < MENU_OPENS_NS) {
            if (R.m != NULL) {
                r_lock();
            }
            end_note(R4END_REFUSED, "rate_limited", 0);
            if (R.m != NULL) {
                r_unlock();
            }
            fprintf(stderr, "bt3: relay4: (online menu) %d lobbies in %d s already: not opened (wait a moment)\n", MENU_OPENS,
                    (int)(MENU_OPENS_NS / 1000000000ull));
            return -1;
        }
        opens[at] = now;
        at = (at + 1) % MENU_OPENS;
    }
    m = R.m != NULL ? R.m : SDL_CreateMutex();
    for (k = 0; k < R.outN && k < 32; k++) {
        SDL_free(R.out[k]);
    }
    memset(&R, 0, sizeof(R));
    R.m = m;
    R.slot = -1;
    SP.on = SP.ended = SP.none = SP.waitMs = 0; /* (part espect12b) no feed followed in a new lobby */
    SP.next = 0;
    sToLobbySeen = 0; /* (part espect12; R.toLobbyGen starts again at 0) */
    memset(L, 0, sizeof(L));
    turn_reset(); /* (part turn4) */
    sOn = 0;
    sMe = -1;
    sAddr = NULL;
    sMenuStop = sMenuStartAsk = sMenuReadySent = sMenuCandsOk = sMenuFailed = 0;
    sMenuSym = -1;
    sMenuTeams[0] = '\0';
    sMenuCands[0] = '\0';
    sEndKind = 0;
    sEndWord[0] = '\0';
    sEndSlots = 0;
    sFailHint = 0;
    for (k = 0; k < 4; k++) {
        sPerm[k] = sInv[k] = k;
    }
    SDL_strlcpy(sGameKind, "HHHH", sizeof(sGameKind)); /* (part lobbyfull) */
    sWIn = 0xFu;
    sLobbyCfgOn = 0;
    sMenuFree[0] = '\0';
    sMenuLv = -1;
    sWatchLive = sLiveBlanks = sWatchReady = sReadyBlanks = 0;
    sAnnouncedSerial = sResultSerial = sFightN = sResultN = 0;
    SDL_free(sPendingResult);
    sPendingResult = NULL;
    sMenuCreate = create != 0 && !mm;
    sMenuCode[0] = '\0';
    sMenuMm = mm != 0;
    sMenuStartAsk = mm != 0; /* (part R4: a matchmaker's room is ready at once, every slot) */
    if (!mm && !sMenuCreate && (code == NULL || !code_clean(code, sMenuCode))) {
        end_note(R4END_REFUSED, "no_lobby", 0);
        fprintf(stderr, "bt3: relay4: (online menu) \"%s\" is not a lobby code\n", code != NULL ? code : "");
        return -1;
    }
    if (!setup_url()) {
        end_note(R4END_OTHER, "url", 0);
        return -1;
    }
    setup_stun();
    if (!setup_socket()) {
        end_note(R4END_OTHER, "socket", 0);
        return -1;
    }
    sMenu = 1;
    sMenuAlive = 1;
    sMenuThread = SDL_CreateThread(menu_thread, "relay4menu", NULL);
    if (sMenuThread == NULL) {
        sMenuAlive = 0;
        sMenu = 0;
        closesocket(sSock);
        sSock = -1;
        end_note(R4END_OTHER, "thread", 0);
        return -1;
    }
    return 1;
}

void Relay4_MenuView(Relay4MenuView *v) {
    int k;
    memset(v, 0, sizeof(*v));
    v->slot = -1;
    if (R.m == NULL) {
        v->phase = sEndKind != 0 ? -1 : 0;
        v->end = sEndKind;
        return;
    }
    r_lock();
    if (!sMenu) {
        v->phase = sEndKind != 0 ? -1 : 0;
    } else if (sMenuFailed || R.failed || R.closed || (R.lost && !R.stop) || (R.errGen > 0 && err_fatal(R.err))) {
        if (sEndKind == 0) {
            end_from_state();
        }
        v->phase = -1;
    } else if (R.started) {
        v->phase = 3;
    } else if (R.welcomed) {
        v->phase = 2;
    } else {
        v->phase = 1;
    }
    v->waking = R.waits;
    v->slot = R.slot;
    SDL_strlcpy(v->code, R.code[0] != '\0' ? R.code : sMenuCode, sizeof(v->code));
    v->mask = R.rMask;
    v->ready = R.rReady;
    v->conn = R.rConn;
    for (k = 0; k < 8; k++) {
        SDL_strlcpy(v->nick[k], R.rNick[k], sizeof(v->nick[k]));
    }
    v->watch = R.rWatch;
    v->lead = R.rLead; /* (part espect12) */
    memcpy(v->rank, R.rRank, sizeof(v->rank));
    {   /* (part randsel) moved by the host: this player's ready again from nothing (he says it again where he plays) */
        static int seatSeen;
        if (R.seatGen != seatSeen) {
            seatSeen = R.seatGen;
            if (!R.started) {
                sMenuReadySent = 0;
                sMenuReadyAsk = 0;
            }
        }
    }
    {   /* (part randsel) a watching host started the players' fight; once they are back, he may start the next one */
        static int seen;
        if (R.relobbyGen != seen) {
            seen = R.relobbyGen;
            if (!R.started) {
                sMenuStartAsk = 0;
                sMenuReadySent = 0;
            }
        }
    }
    v->playing = R.rPlaying;
    v->candsOk = sMenuCandsOk;
    v->started = sMenuStartAsk;
    {   /* (part lobbyfull) the host's room as the others see it: {"r":"<rules hex>","f":"<4: - a player's place, C, E>",
           "t":"<4 teams>","lv":n} */
        const char *r = strstr(R.room, "\"r\":\""), *f = strstr(R.room, "\"f\":\""), *tm = strstr(R.room, "\"t\":\""), *lv = strstr(R.room, "\"lv\":");
        v->roomGen = R.roomGen;
        if (R.roomGen > 0 && r != NULL && f != NULL && tm != NULL && lv != NULL) {
            v->roomOn = 1;
            v->roomRules = (unsigned)strtoul(r + 5, NULL, 16) & 0xFFFFFFu;
            for (k = 0; k < 4 && f[5 + k] != '\0' && f[5 + k] != '"'; k++) {
                v->roomFree[k] = f[5 + k];
                v->roomTeams[k] = tm[5 + k];
            }
            v->roomLv = atoi(lv + 5);
            {   /* (part randsel) */
                const char *wa = strstr(R.room, "\"w\":");
                v->roomWatchAt = wa != NULL ? atoi(wa + 4) : -1;
            }
        }
    }
    v->end = sEndKind;
    SDL_strlcpy(v->endWord, sEndWord, sizeof(v->endWord));
    v->endSlots = sEndSlots;
    r_unlock();
}

int Relay4_MenuStart(const char *teams) {
    int slot;
    if (!sMenu || !sMenuCandsOk || sMenuReadySent || sMenuStartAsk || teams == NULL || strlen(teams) != 4) {
        return 0;
    }
    r_lock();
    slot = r_lead() ? R.slot : -1; /* (part espect12: the leader, wherever he sits) */
    if (slot >= 0) {
        SDL_strlcpy(sMenuTeams, teams, sizeof(sMenuTeams));
        sMenuLd = slot;
        sMenuStartAsk = 1;
    }
    r_unlock();
    if (slot >= 0) {
        fprintf(stderr, "bt3: relay4: (online menu) the host starts the session, teams %s (the meeting point's slots 0-3; the leader at place %d)\n", teams, slot);
    }
    return slot >= 0;
}

/* (part lobbyfull) The host starts a lobby with its room: `free` = 4 letters H / C / E per slot of the meeting point (or "" /
   NULL: the 4 players, as Relay4_MenuStart), the room's rules word (its low 24 bits) and the CPU level 0..4. 1 = asked. */
int Relay4_MenuStartLobby(const char *teams, const char *free, unsigned rules, int lv) {
    int ok;
    if (!sMenu || !sMenuCandsOk || sMenuReadySent || sMenuStartAsk) {
        return 0;
    }
    r_lock();
    /* (part randsel) free[0] 'W': the host watches */
    /* (part espect12) the leader in a spectator's place: place 0 is a place as any (H / C / E) */
    SDL_strlcpy(sMenuFree, free != NULL && strlen(free) == 4 && strchr(R.slot >= 4 ? "HCE" : "HW", free[0]) != NULL && strspn(free + 1, "HCE") == 3 ? free : "", sizeof(sMenuFree));
    if (strcmp(sMenuFree, "HHHH") == 0) {
        sMenuFree[0] = '\0';
    }
    sMenuRules = rules & 0xFFFFFFu;
    sMenuLv = lv < 0 ? 0 : lv > 4 ? 4 : lv;
    r_unlock();
    ok = Relay4_MenuStart(teams);
    if (ok) {
        fprintf(stderr, "bt3: relay4: (online menu) the lobby's places %s, rules %06x, CPU level %d\n", sMenuFree[0] ? sMenuFree : "HHHH", sMenuRules, sMenuLv);
    }
    return ok;
}

/* (part lobbyfull) The host tells the others its room (rules, free places, teams, CPU level) while they wait: a "room" message
   (one, when it changed; the caller holds it 1.5 s at least between two: the meeting point counts every message). */
void Relay4_MenuRoom(unsigned rules, const char *free, const char *teams, int lv, int watchAt) {
    char msg[200];
    if (!sMenu || free == NULL || teams == NULL || strlen(free) != 4 || strlen(teams) != 4) {
        return;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"room\",\"room\":{\"r\":\"%06x\",\"f\":\"%s\",\"t\":\"%s\",\"lv\":%d,\"w\":%d}}", rules & 0xFFFFFFu, free, teams, lv,
                 watchAt >= 4 && watchAt <= 7 ? watchAt : -1); /* (part randsel) w: the watching leader's place */
    r_lock();
    if (R.welcomed && r_lead() && !R.started && !R.closed && R.open && R.outN < 32) { /* (part espect12: the leader) */
        R.out[R.outN++] = SDL_strdup(msg);
    }
    r_unlock();
}

/* (part randsel) The host moves a person from place `from` to `to` (1..7: 1..3 play, 4..7 watch; swapping when taken).
   (part espect12) 0..7: the leader moves himself too (to watch, also with the 4 play places taken: a swap). */
int Relay4_MenuSeat(int from, int to) {
    char msg[64];
    int ok = 0;
    if (!sMenu || from < 0 || from > 7 || to < 0 || to > 7 || from == to) {
        return 0;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"seat\",\"from\":%d,\"to\":%d}", from, to);
    r_lock();
    if (R.welcomed && r_lead() && !R.started && !R.closed && R.open && R.outN < 32) {
        R.out[R.outN++] = SDL_strdup(msg);
        ok = 1;
    }
    r_unlock();
    return ok;
}

/* (part espect12) The leader removes (ban 0) or bans (1) the person at place `slot` (the room's Circle). 1 = sent. In the
   room, also while the players fight (this copy waits in the room). */
int Relay4_MenuKick(int slot, int ban) {
    char msg[64];
    int ok = 0;
    if (!sMenu || slot < 0 || slot > 7) {
        return 0;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"kick\",\"slot\":%d,\"ban\":%s}", slot, ban ? "true" : "false");
    r_lock();
    if (R.welcomed && r_lead() && slot != R.slot && !R.started && !R.closed && R.open && R.outN < 32) {
        R.out[R.outN++] = SDL_strdup(msg);
        ok = 1;
    }
    r_unlock();
    if (ok) {
        fprintf(stderr, "bt3: relay4: (online menu) the leader %s the person at place %d\n", ban ? "bans" : "removes", slot);
    }
    return ok;
}
/* (part espect12) The WATCHING leader's "Everybody back to the room": the players' fight ends. 1 = sent. */
int Relay4_MenuToLobby(void) {
    int ok = 0;
    if (!sMenu) {
        return 0;
    }
    r_lock();
    if (R.welcomed && r_lead() && !R.started && !R.closed && R.open && R.outN < 32 && R.rPlaying != 0) {
        R.out[R.outN++] = SDL_strdup("{\"t\":\"tolobby\"}");
        ok = 1;
    }
    r_unlock();
    return ok;
}
/* (part espect12) For gs/net.c, a copy in the session (each blank): 2 = the leader removed this player (leave the session,
   back to the online menu), 1 = the leader ended the fight (back to the room, as Back to the Lobby), 0 nothing. */
int Relay4_SessionOrder(void) {
    int r = 0;
    if (!sMenu || R.m == NULL) {
        return 0;
    }
    r_lock();
    if (R.kicked != 0) {
        sKickedNote = R.kicked;
        r = 2;
    } else if (R.toLobbyGen != sToLobbySeen) {
        sToLobbySeen = R.toLobbyGen;
        sLeaderEnded = strcmp(R.relobbyWhy, "kick") == 0 ? 1 : 2;
        r = 1;
    }
    r_unlock();
    return r;
}
/* (part espect12) The spectators' feed (PROTOCOL.md 16), for gs/net.c (the game's thread): the session's start number while
   this copy sends it (a new session = a new number), 0 when it does not. */
int Relay4_FeedOn(void) {
    return R.m != NULL && R.feedOn && R.started ? R.feedSeq : 0; /* (part espect12b: not startGen, which starts again at 1 in each lobby opened: the
                                                                   second fight of a room after Back to the Lobby went on from the first one's blanks, "gap") */
}
/* One feed message: blanks b .. b + n - 1 of the session, encoded (gs/net.c mesh_feed), as base64 in the JSON. Queued for
   the meeting point's thread and NEVER waited for: when the queue is not short (the line is slow or gone), it is dropped
   and the feed stops for this session (the meeting point needs every blank in order: the spectators stop, the players
   notice nothing). */
static int b64_put(char *out, const unsigned char *data, int len) {
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int at = 0, i;
    for (i = 0; i < len; i += 3) {
        unsigned v = (unsigned)data[i] << 16 | (i + 1 < len ? (unsigned)data[i + 1] << 8 : 0u) | (i + 2 < len ? (unsigned)data[i + 2] : 0u);
        out[at++] = kB64[v >> 18 & 63u];
        out[at++] = kB64[v >> 12 & 63u];
        out[at++] = i + 1 < len ? kB64[v >> 6 & 63u] : '=';
        out[at++] = i + 2 < len ? kB64[v & 63u] : '=';
    }
    return at;
}
/* (part espect12b) `c` (clen <= 300 bytes, NULL none): the emitter's configuration of the session / its check value, for the
   spectators (gs/net.c mesh_feed_c; the meeting point takes up to 512 base64 characters and hands it on as it is) */
/* (part rachajuego13) 1 = live (someone watches, or the meeting point never said), 0 = quiet: gs/net.c holds the feed */
int Relay4_FeedLive(void) {
    int v;
    if (R.m == NULL) {
        return 1;
    }
    r_lock();
    v = R.feedLive;
    r_unlock();
    return v;
}
int Relay4_FeedSend(unsigned b, int n, const unsigned char *data, int len, const unsigned char *c, int clen) {
    extern int Relay4_FeedSendE(unsigned b, int n, const unsigned char *data, int len, const unsigned char *c, int clen, int end);
    return Relay4_FeedSendE(b, n, data, len, c, clen, 0);
}
/* (part rachajuego13) end = 1: the last message of a quiet batch ("e":1, the meeting point stores its row at once) */
int Relay4_FeedSendE(unsigned b, int n, const unsigned char *data, int len, const unsigned char *c, int clen, int end) {
    static char msg[6700];
    int at, ok = 0;
    if (R.m == NULL || !R.feedOn || len <= 0 || len > 4400 || n <= 0) {
        return -1;
    }
    if (R.outN >= 16) { /* (the line is busy: not now; gs/net.c keeps the message and tries again next blank) */
        return 0;
    }
    at = SDL_snprintf(msg, sizeof(msg), "{\"t\":\"feed\",\"b\":%u,\"n\":%d,\"d\":\"", b, n);
    at += b64_put(msg + at, data, len);
    msg[at++] = '"';
    if (c != NULL && clen > 0 && clen <= 300) {
        memcpy(msg + at, ",\"c\":\"", 6);
        at += 6;
        at += b64_put(msg + at, c, clen);
        msg[at++] = '"';
    }
    if (end) {
        memcpy(msg + at, ",\"e\":1", 6);
        at += 6;
    }
    msg[at++] = '}';
    msg[at] = '\0';
    r_lock();
    if (R.feedOn && R.open && !R.closed && R.outN < 30) {
        R.out[R.outN++] = SDL_strdup(msg);
        R.feedMsgs++;
        R.feedBytes += (unsigned long long)at;
        ok = 1;
    } else if (R.feedOn) {
        R.feedOn = 0;
        R.feedDropped++;
    }
    if (ok && R.feedMsgs % 120 == 0) {
        fprintf(stderr, "bt3: relay4: spectators' feed so far: %u messages, %llu bytes (%llu B/s), blanks up to %u\n", R.feedMsgs, R.feedBytes,
                R.feedBytes * 2ull / (unsigned long long)R.feedMsgs, b + (unsigned)n);
    }
    r_unlock();
    if (!ok) {
        fprintf(stderr, "bt3: relay4: the spectators' feed could not be queued (the line to the meeting point is busy): stopped for this session\n");
    }
    return ok ? 1 : -1;
}
/* (part espect12) gs/net.c gave up (the feed fell too far behind the session): off for this session */
void Relay4_FeedStop(const char *why) {
    if (R.m == NULL || !R.feedOn) {
        return;
    }
    r_lock();
    R.feedOn = 0;
    R.feedDropped++;
    r_unlock();
    fprintf(stderr, "bt3: relay4: the spectators' feed stopped for this session: %s\n", why);
}

/* (part tv15) THE TV'S REPLAY in the spectator's place: the feed is a file the online menu downloaded and checked
   (gs/net_tv.c), whole before the session begins, without the meeting point. Set once before the session (the game's
   thread), only read during it: no lock. Its seed and favourites are the players' (the file's header). */
static int sTvFile;
void Relay4_TvSessionSet(uint32_t seed, const int looks[4][4], int looksSet) {
    sSessSeed = seed;
    memcpy(sLooks, looks, sizeof(sLooks));
    sLooksSet = looksSet != 0;
}
void Relay4_SpecFromFile(const uint8_t *pads, unsigned blanks, const uint32_t *noteTick, const uint64_t *noteVal, unsigned notes,
                         const uint8_t *conf, int confLen) {
    uint8_t *in = (uint8_t *)SDL_malloc((size_t)(blanks ? blanks : 1) * 4 * SPEC_PAD);
    uint32_t *nt = (uint32_t *)SDL_malloc((notes ? notes : 1) * sizeof(uint32_t));
    uint64_t *nv = (uint64_t *)SDL_malloc((notes ? notes : 1) * sizeof(uint64_t));
    if (in == NULL || nt == NULL || nv == NULL) {
        SDL_free(in);
        SDL_free(nt);
        SDL_free(nv);
        return;
    }
    memcpy(in, pads, (size_t)blanks * 4 * SPEC_PAD);
    if (notes) {
        memcpy(nt, noteTick, notes * sizeof(uint32_t));
        memcpy(nv, noteVal, notes * sizeof(uint64_t));
    }
    SDL_free(SP.in);
    SDL_free(SP.noteTick);
    SDL_free(SP.noteVal);
    SP.in = in;
    SP.cap = SP.next = blanks;
    SP.noteTick = nt;
    SP.noteVal = nv;
    SP.notes = SP.noteCap = notes ? notes : 1;
    SP.notes = notes;
    SP.gen++;
    SP.on = 1;
    SP.ended = 1; /* (all of it is here: nothing more comes; the session ends at its last blank) */
    SP.lost = SP.none = SP.waitMs = 0;
    SP.confOk = 0;
    SP.lastNs = now_ns();
    SDL_strlcpy(SP.sid, "tv", sizeof(SP.sid));
    spec_take_c(conf, confLen);
    sTvFile = SP.confOk;
    fprintf(stderr, "bt3: relay4: the TV's replay: %u blanks, %u check values, the configuration %s\n", blanks, notes, SP.confOk ? "understood" : "NOT understood");
}
int Relay4_TvFile(void) {
    return sTvFile;
}
void Relay4_TvFileEnd(void) {
    if (sTvFile) {
        sTvFile = 0;
        SP.on = 0;
        SP.ended = 1;
    }
}

/* (part espect12b) THE SPECTATOR'S FEED for gs/net.c and the room (src/menu/online_lobby.c). Any thread; under R.m. */
/* The feed this copy follows: its number (a new session = a new number), 0 none. */
int Relay4_SpecGen(void) {
    int g;
    if (R.m == NULL || !sMenu) {
        return 0;
    }
    r_lock();
    g = SP.on ? SP.gen : 0;
    r_unlock();
    return g;
}
/* The emitter's configuration of the session (its first message's "c"): 1 once it came. */
int Relay4_SpecCfg(Relay4SpecCfg *c) {
    int ok;
    if (sTvFile) { /* (part tv15) */
        *c = SP.conf;
        return SP.confOk;
    }
    if (R.m == NULL) {
        return 0;
    }
    r_lock();
    ok = SP.on && SP.confOk;
    if (ok) {
        *c = SP.conf;
    }
    r_unlock();
    return ok;
}
/* The blanks known (contiguous from 0); *ended: no more will come (the session is over, the feed stopped, a hole);
   *lost: its start is not there (it cannot be computed); *quietMs: since the last feed message. */
unsigned Relay4_SpecHave(int *ended, int *lost, unsigned *quietMs) {
    unsigned n;
    if (sTvFile) { /* (part tv15) the whole file: ended, never quiet, never lost */
        *ended = 1;
        *lost = 0;
        *quietMs = 0;
        return SP.next;
    }
    if (R.m == NULL) {
        *ended = 1;
        *lost = 0;
        *quietMs = 0;
        return 0;
    }
    r_lock();
    n = SP.on ? SP.next : 0;
    *ended = !SP.on || SP.ended || R.closed || R.lost || !R.open;
    *lost = SP.lost;
    *quietMs = (unsigned)((now_ns() - SP.lastNs) / 1000000ull);
    r_unlock();
    return n;
}
/* The 4 pads of blank b (game slot order: the emitter's sMIn), 1 if known. */
int Relay4_SpecBlank(unsigned b, unsigned char out[4][18]) {
    int ok;
    if (sTvFile) { /* (part tv15) */
        if (b >= SP.next || SP.in == NULL) {
            return 0;
        }
        memcpy(out, SP.in + (size_t)b * 4 * SPEC_PAD, 4 * SPEC_PAD);
        return 1;
    }
    if (R.m == NULL) {
        return 0;
    }
    r_lock();
    ok = SP.on && b < SP.next && SP.in != NULL;
    if (ok) {
        memcpy(out, SP.in + (size_t)b * 4 * SPEC_PAD, 4 * SPEC_PAD);
    }
    r_unlock();
    return ok;
}
/* The emitter's check value of blank `tick` (a multiple of 32), 1 if it sent one. From the newest down: a spectator asks
   in blank order, a little behind. */
int Relay4_SpecNote(unsigned tick, unsigned long long *v) {
    int ok = 0;
    unsigned i;
    if (sTvFile) { /* (part tv15: read only) */
        for (i = SP.notes; i > 0; i--) {
            if (SP.noteTick[i - 1] == tick) {
                *v = SP.noteVal[i - 1];
                return 1;
            }
        }
        return 0;
    }
    if (R.m == NULL) {
        return 0;
    }
    r_lock();
    for (i = SP.notes; i > 0; i--) {
        if (SP.noteTick[i - 1] == tick) {
            *v = SP.noteVal[i - 1];
            ok = 1;
            break;
        }
        if (SP.noteTick[i - 1] < tick) {
            break;
        }
    }
    r_unlock();
    return ok;
}
/* "watch" (follow the fight going on, its history first) / "unwatch" (stop: the feed is forgotten). 1 = sent. Only the
   player's own choices call it (no timer): a spectator's two messages count in the meeting point's bill. */
int Relay4_SpecWatch(int on) {
    int ok = 0;
    if (R.m == NULL || !sMenu) {
        return 0;
    }
    r_lock();
    if (R.welcomed && !R.closed && R.open && R.outN < 30) {
        R.out[R.outN++] = SDL_strdup(on ? "{\"t\":\"watch\"}" : "{\"t\":\"unwatch\"}");
        ok = 1;
    }
    if (!on) {
        SP.on = 0;
        SP.ended = 1;
    } else {
        SP.none = 0;
        SP.waitMs = 0;
    }
    r_unlock();
    fprintf(stderr, "bt3: relay4: spectator: %s%s\n", on ? "watch the fight" : "stop watching", ok ? "" : " (not sent: no line to the meeting point)");
    return ok;
}
/* What the room shows: 1 following a feed (*gen its number), 0 not; *none: the meeting point said there is nothing to
   watch; *waitMs: ask again after that long (0 no). */
int Relay4_SpecRoom(int *gen, int *none, int *waitMs) {
    int on;
    *gen = *none = *waitMs = 0;
    if (R.m == NULL || !sMenu) {
        return 0;
    }
    r_lock();
    on = SP.on && !SP.ended;
    *gen = SP.gen;
    *none = SP.none;
    *waitMs = SP.waitMs;
    SP.none = 0;
    SP.waitMs = 0;
    r_unlock();
    return on;
}
/* The spectator's session cannot go on: 2 the leader removed / banned this copy, 1 the room is closed or the line lost, 0. */
int Relay4_SpecGone(void) {
    int g = 0;
    if (sTvFile) { /* (part tv15) no room to lose */
        return 0;
    }
    if (R.m == NULL || !sMenu) {
        return 1;
    }
    r_lock();
    if (R.kicked != 0) {
        g = 2;
    } else if (R.closed || R.failed || (R.lost && !R.stop) || !R.open) {
        g = 1;
    }
    r_unlock();
    return g;
}
/* The spectator's session begins (1) / ends (0): the fighters' places of the meeting point (nicks, cosmetics) are the
   emitter's (its sInv, in the configuration). */
void Relay4_SpecSession(int on) {
    int k;
    if (on && sTvFile) { /* (part tv15) */
        for (k = 0; k < 4; k++) {
            sInv[k] = SP.conf.inv[k] >= 0 && SP.conf.inv[k] < 4 ? SP.conf.inv[k] : -1;
        }
    } else if (on && R.m != NULL) {
        r_lock();
        for (k = 0; k < 4; k++) {
            sInv[k] = SP.conf.inv[k] >= 0 && SP.conf.inv[k] < 4 ? SP.conf.inv[k] : -1;
        }
        r_unlock();
    }
    __atomic_store_n(&sSpecOn, on, __ATOMIC_RELEASE);
}

/* (part espect12) For the room after the fight: 1 the leader removed a fighter, 2 he took everybody back, 0 neither (once). */
int Relay4_MenuLeaderEndedTake(void) {
    int k = sLeaderEnded;
    sLeaderEnded = 0;
    return k;
}
/* (part espect12) For the online menu: 1 removed / 2 banned by the lobby's leader since the last call, else 0 (taken once). */
int Relay4_MenuKickedTake(void) {
    int k = sKickedNote;
    if (k == 0 && R.m != NULL) {
        r_lock();
        k = R.kicked;
        R.kicked = 0;
        r_unlock();
    }
    sKickedNote = 0;
    return k;
}

void Relay4_MenuLeave(void) {
    if (!sMenu) {
        return;
    }
    r_lock();
    if (R.welcomed && !R.closed && R.open && !R.bye) {
        R.bye = 1;
        if (R.outN < 32) {
            R.out[R.outN++] = SDL_strdup(r_lead() ? "{\"t\":\"close\"}" : "{\"t\":\"leave\",\"frame\":0}"); /* (part espect12: the leader) */
        }
    }
    R.stop = 1;
    sMenuStop = 1;
    SP.on = 0; /* (part espect12b) */
    SP.ended = 1;
    if (!sMenuAlive && sSock >= 0) {
        turn_end(); /* (part turn4) */
        closesocket(sSock);
        sSock = -1;
    }
    r_unlock();
    if (sMenuThread != NULL) {
        SDL_DetachThread(sMenuThread);
        sMenuThread = NULL;
    }
    if (R.thread != NULL) {
        SDL_DetachThread(R.thread);
        R.thread = NULL;
    }
    fprintf(stderr, "bt3: relay4: (online menu) the lobby was left\n");
    sMenu = 0;
    sMenuHold = 0; /* (part Lobby) */
}

/* Relay4_Connect with the menu's lobby: the menu's thread ends once "start" came (its socket is the game thread's then). */
static void menu_connect(void) {
    uint64_t t0 = now_ns();
    while (sMenuAlive && now_ns() - t0 < 5000000000ull) {
        Gs_HoldFrame();
        SDL_Delay(5);
    }
    if (sMenuThread != NULL) {
        if (!sMenuAlive) {
            SDL_WaitThread(sMenuThread, NULL);
        } else {
            SDL_DetachThread(sMenuThread);
        }
        sMenuThread = NULL;
    }
    if (sMenuAlive) {
        fail_exit("the lobby's thread did not end in 5 s");
    }
}

void Relay4_MenuSessionEnd(unsigned blank) {
    if (!sMenu) {
        return;
    }
    if (sOn) {
        at_exit_core(blank); /* the last result, then the session closed (slot 0) or left */
    } else {
        r_lock();
        R.stop = 1;
        r_unlock();
        {   /* (part puntos15) no session after all: the set (if any) is over */
            extern void Port_Points_SetOver(void);
            Port_Points_SetOver();
        }
    }
    if (R.thread != NULL) {
        SDL_DetachThread(R.thread);
        R.thread = NULL;
    }
    r_lock();
    sMenuStop = 1;
    if (!sMenuAlive && sSock >= 0) {
        turn_end(); /* (part turn4; after a session: done already by at_exit_core) */
        closesocket(sSock);
        sSock = -1;
    }
    r_unlock();
    SDL_free(sPendingResult);
    sPendingResult = NULL;
    sOn = 0;
    sAddr = NULL;
    sMenu = 0;
    sMenuHold = 0; /* (part Lobby) */
    Port_Cosm_RelayReset(); /* (part T4) the session ended: the other players' manifests and keys forgotten */
}

void Relay4_MenuNote(int kind, const char *word, unsigned gameSlots) {
    unsigned m = 0;
    int k;
    for (k = 0; k < 4; k++) {
        if (gameSlots & 1u << k) {
            m |= 1u << sInv[k];
        }
    }
    if (R.m != NULL) {
        r_lock();
    }
    end_note(kind, word, m);
    if (R.m != NULL) {
        r_unlock();
    }
}

/* (part R4) This session came from a matchmaker's room (Relay4_MenuOpenMatch) and its "start" had the server's mm:
   1 and out[0] = ranked (1) or quick (0), out[1..7] = mm.rules' newMechanics, revive, fusion, fusionSec, fusionBuffs,
   twoVsOneBuffs, timeSec (-1 = not in the message: the session's default). 0 otherwise (a lobby by code, the
   environment's session): nothing changes for those. Any thread (gs/net.c mesh_start, slot 0's configuration). */
int Relay4_MmCfg(int out[8]) {
    int k, on;
    if (!sMenu || !sMenuMm || R.m == NULL) {
        return 0;
    }
    r_lock();
    on = R.mmOn;
    out[0] = R.mmRanked;
    for (k = 0; k < 7; k++) {
        out[k + 1] = R.mmRule[k];
    }
    r_unlock();
    return on;
}

/* (part randsel, R5) In a session of a matchmaker's room: the character select's time ran out for these GAME slots
   (gs/net.c Port_NetSelectTimeout): one "abort {slot: the meeting point's slot, reason: select_timeout}" each, queued
   before this copy's leave (the thread sends them in order). The meeting point accepts it from the culprit itself or from
   copies of both teams, and checks with its own clock that the select has run 45 s (match.js onAbort). At most 4
   messages, once per select; nothing outside such a session. */
void Relay4_MmSelectTimeout(unsigned gameSlots) {
    char buf[96];
    int k;
    if (!sMenu || !sMenuMm || !sOn || R.m == NULL) {
        return;
    }
    for (k = 0; k < 4; k++) {
        if (gameSlots & 1u << k) {
            SDL_snprintf(buf, sizeof(buf), "{\"t\":\"abort\",\"slot\":%d,\"reason\":\"select_timeout\"}", sInv[k]);
            r_send(buf);
            fprintf(stderr, "bt3: relay4: (matchmaker's room) told: game slot %d (meeting point slot %d) did not choose in time\n", k, sInv[k]);
        }
    }
}

/* (part R4) In a session of a matchmaker's room: 1 when the server closed the room (latency, no_show, select_abort,
   select_stall, link_failed...): its reason is noted for the menu (Relay4_MenuView: R4END_CLOSED, endWord). 0 otherwise
   (and always outside such a session). gs/net.c, once a blank: the copy goes back to the menu. */
int Relay4_MmClosed(void) {
    int closed;
    if (!sMenu || !sMenuMm || !sOn || R.m == NULL) {
        return 0;
    }
    r_lock();
    closed = R.closed;
    if (closed) {
        end_from_state();
    }
    r_unlock();
    return closed;
}

/* (part 297, testing: the online menu's test driver, src/menu/port_online.c) the lobby code to join: BT3_P297_AUTO_CODE, or
   the file BT3_P297_AUTO_CODEFILE once something wrote a code in it. 1 = `out` holds a valid code. */
int Relay4_MenuTestCode(char *out, int max) {
    const char *e = getenv("BT3_P297_AUTO_CODE"), *f = getenv("BT3_P297_AUTO_CODEFILE");
    char buf[32] = "", code[8];
    size_t i;
    if (e != NULL && e[0] != '\0') {
        SDL_strlcpy(buf, e, sizeof(buf));
    } else if (f != NULL && f[0] != '\0') {
        FILE *fp = fopen(f, "rb");
        if (fp != NULL) {
            size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
            buf[n] = '\0';
            fclose(fp);
        }
    }
    for (i = 0; buf[i] != '\0'; i++) {
        if (buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\t') {
            buf[i] = ' ';
        }
    }
    if (!code_clean(buf, code)) {
        return 0;
    }
    SDL_strlcpy(out, code, (size_t)max);
    return 1;
}

/* (part Lobby) The online menu's Lobby page (src/menu/online_lobby.c). As Relay4_MenuOpen (same answers, same cap of
   lobbies, same requests), but a player who JOINS does not send his "ready" by himself: he sends it when he says he is
   ready (Relay4_MenuReady, once: the meeting point has no "not ready"). The host's "ready" is still sent only when he
   starts (Relay4_MenuStart), so the session begins when the host starts with the other 3 ready. No message more. */
int Relay4_MenuOpenHeld(int create, const char *code) {
    int r;
    if (sMenu || sMenuAlive || sRelayAlive) {
        return 0; /* (as Relay4_MenuOpen: the lobby before is still being closed) */
    }
    sMenuHold = 1;
    sMenuReadyAsk = 0;
    r = Relay4_MenuOpen(create, code);
    if (r != 1) {
        sMenuHold = 0;
    }
    return r;
}
/* The player who joined is ready: his "ready" goes as soon as the meeting point welcomed him (at once if it did). 1 =
   taken; 0 = not a held lobby of a player who joined, or said already. */
int Relay4_MenuReady(void) {
    int slot, ok;
    if (!sMenu || !sMenuHold || sMenuReadyAsk || R.m == NULL) {
        return 0;
    }
    r_lock();
    slot = R.slot;
    ok = !r_lead(); /* (part espect12: the leader, wherever he sits; a player at place 0 is ready as any other) */
    if (ok) {
        sMenuReadyAsk = 1;
    }
    r_unlock();
    if (ok) {
        fprintf(stderr, "bt3: relay4: (online menu) the player is ready (slot %d)\n", slot);
    }
    return ok;
}
/* (part Lobby, testing) 1 when the meeting point is a local one (BT3_RELAY_URL = ws://127.0.0.1:<port>) and STUN is
   off (BT3_STUN_SERVERS=none): the online menu's test script opens no lobby otherwise (no request to anyone). */
int Relay4_MenuTestLocal(void) {
    const char *url = SDL_getenv("BT3_RELAY_URL"), *stun = SDL_getenv("BT3_STUN_SERVERS");
    size_t n = url != NULL ? strlen(url) : 0;
    return url != NULL && strncmp(url, "ws://127.0.0.1:", 15) == 0 && n > 15 && n <= 21 && strspn(url + 15, "0123456789") == n - 15 &&
           stun != NULL && strcmp(stun, "none") == 0;
}

/* ================================================================================================================
 * (part R3) The same WebSocket for another client of the meeting point (gs/net_hub.c, the matchmaker's Hub): a
 * connection of its own, used from that client's own thread. Nothing of the session above is touched.
 * ================================================================================================================ */
void *Relay4_WsOpen(const char *origin, const char *path, char *why, size_t whySize) {
    WsUrl u;
    if (origin == NULL || path == NULL || path[0] != '/' || strlen(path) >= sizeof(u.path) || !parse_url(origin, &u)) {
        SDL_snprintf(why, whySize, "not a ws://, wss://, http:// or https:// address");
        return NULL;
    }
    SDL_strlcpy(u.path, path, sizeof(u.path));
    return ws_open(&u, why, whySize);
}
int Relay4_WsRecv(void *w, char *out, size_t size, int ms) {
    return ws_recv((Ws *)w, out, size, ms);
}
int Relay4_WsSend(void *w, const char *text) {
    return ws_send((Ws *)w, text);
}
int Relay4_WsCloseCode(void *w) {
    Ws *x = (Ws *)w;
    int code;
#ifdef _WIN32
    SDL_LockMutex(x->m);
    code = x->closeCode;
    SDL_UnlockMutex(x->m);
#else
    code = x->closeCode;
#endif
    return code;
}
void Relay4_WsClose(void *w) {
    ws_close((Ws *)w);
#ifndef _WIN32
    SDL_free(w); /* (Windows: the reader thread may still look at it while it ends: left, as the session's) */
#endif
}
void Relay4_GameVersion(char *out, size_t size) {
    game_version(out, size);
}
const char *Relay4_DefaultUrl(void) {
    return RELAY_URL_DEFAULT;
}

/* (part friends) The nick the meeting point gave slot k of this session (its "start" peers; "" none / not known): the
   end-of-fight menu's friend request to the partner (src/menu/port_netend.c). Host code only. */
void Relay4_PeerNick(int k, char *out, int size) {
    if (out == NULL || size <= 0) {
        return;
    }
    out[0] = 0;
    if (k < 0 || k > 3 || R.m == NULL) {
        return;
    }
    SDL_LockMutex(R.m);
    SDL_strlcpy(out, R.pnick[k], (size_t)size);
    SDL_UnlockMutex(R.m);
}

/* (part reportes13) THE REPORT OF A PLAYER (PROTOCOL.md 19; the end-of-fight menu's report box, src/menu/port_netend.c).
   Host code only; nothing of it is the game's state. `f` is a slot of the game (a fighter of this session): the meeting
   point's place of it is sent (never an account id: the Worker checks who sits there and that he shared the session);
   why 0 toxic, 1 cheat, 2 other. 1 = queued on the session's connection (the Worker answers "reportAck"). */
int Relay4_Report(int f, int why) {
    static const char *const kWhy[3] = {"toxic", "cheat", "other"};
    char msg[64];
    int k = Relay4_CosmSlotOfFighter(f), ok = 0;
    if (k < 0 || k > 7 || why < 0 || why > 2 || R.m == NULL) {
        return 0;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"report\",\"slot\":%d,\"why\":\"%s\"}", k, kWhy[why]);
    r_lock();
    if (R.welcomed && R.open && !R.closed && R.outN < 32 && R.rep[k] != 1 && R.rep[k] != 2) {
        R.out[R.outN++] = SDL_strdup(msg);
        R.rep[k] = 1;
        R.repCode[k][0] = '\0';
        R.repNs[k] = now_ns();
        ok = 1;
    }
    r_unlock();
    fprintf(stderr, "bt3: relay4: report of place %d (fighter %d, %s): %s\n", k, f, kWhy[why], ok ? "sent" : "not sent (no connection, or already sent)");
    return ok;
}
/* 0 none, 1 under way, 2 taken, 3 refused (code: the meeting point's word, or "no_answer" after 15 s without one). */
int Relay4_ReportState(int f, char *code, int size) {
    int k = Relay4_CosmSlotOfFighter(f), st;
    if (code != NULL && size > 0) {
        code[0] = '\0';
    }
    if (k < 0 || k > 7 || R.m == NULL) {
        return 0;
    }
    r_lock();
    if (R.rep[k] == 1 && now_ns() - R.repNs[k] > 15000000000ull) {
        R.rep[k] = 3;
        SDL_strlcpy(R.repCode[k], "no_answer", sizeof(R.repCode[k]));
    }
    st = R.rep[k];
    if (code != NULL && size > 0) {
        SDL_strlcpy(code, R.repCode[k], (size_t)size);
    }
    r_unlock();
    return st;
}
/* A new fight's end: the reports of the last one are forgotten (the meeting point allows one per player per fight). */
void Relay4_ReportReset(void) {
    if (R.m == NULL) {
        return;
    }
    r_lock();
    SDL_memset(R.rep, 0, sizeof(R.rep));
    r_unlock();
}

/* (part chat13) THE CHAT OF THE ROOM (PROTOCOL.md 20; gs/net_chat.c, the overlay ui.cpp). Host code only: nothing of it is
   the game's state. The room = this copy's lobby / session at the meeting point (code lobby or matchmaker's room): the
   lobby's room, the character select, the map vote, the fight, the end-of-fight menu; not the online menu's other
   pages nor the search (no room there). 0 no room, 1 read only (a spectator's place, or place 0 while the leader
   watches: the Worker's rule), 2 read and write. *mm: a matchmaker's room. */
int Relay4_ChatRoom(int *mm) {
    int r = 0;
    if (mm != NULL) {
        *mm = sMenuMm != 0;
    }
    if (R.m == NULL) {
        return 0;
    }
    r_lock();
    if (R.welcomed && R.open && !R.closed && R.slot >= 0 && R.slot < 8) {
        r = R.slot >= 4 || ((R.rWatch >> R.slot) & 1u) ? 1 : 2;
    }
    r_unlock();
    return r;
}
/* Queues {t:"chat", ch, text} (the line already cleaned: whole UTF-8 characters, no control characters); the exact
   beginning {"t":"chat", is the Worker's (its own caps). 1 = queued. */
int Relay4_ChatSend(int team, const char *text) {
    char msg[CHAT_ROOM_BYTES * 2 + 64];
    size_t o;
    int ok = 0;
    const unsigned char *p;
    if (text == NULL || R.m == NULL) {
        return 0;
    }
    o = (size_t)SDL_snprintf(msg, sizeof(msg), "{\"t\":\"chat\",\"ch\":\"%s\",\"text\":\"", team ? "team" : "all");
    for (p = (const unsigned char *)text; *p != 0 && o + 8 < sizeof(msg); p++) {
        if (*p == '"' || *p == 0x5C) { /* (a quote, a backslash) */
            msg[o++] = 0x5C;
            msg[o++] = (char)*p;
        } else if (*p >= 0x20 && *p != 0x7F) {
            msg[o++] = (char)*p;
        }
    }
    msg[o++] = '"';
    msg[o++] = '}';
    msg[o] = '\0';
    r_lock();
    if (R.welcomed && R.open && !R.closed && R.outN < 32) {
        R.out[R.outN++] = SDL_strdup(msg);
        ok = 1;
    }
    r_unlock();
    return ok;
}

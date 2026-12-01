/* End-of-fight awards, part G-T1 (decomp/tagteam_pc_port/TAGS_RECON.md, its "Parte G-T1"): the game's copy of the
 * backend's algorithm (bto-back/src/tagteam/tt-tags.ts evaluateAwards, the source of truth; the rules are versioned and
 * both sides are tested with the same vectors, port/tags/tt_tags_vectors.json, port/tests/tags/).
 *
 * PURE: it reads the match summary's JSON text and the rules, and writes only its output. No game state, no renderer,
 * no allocation, no floating point (integers only, as tt-tags.ts, so C and TS give the same numbers). Not in PORT_STATE:
 * nothing here is saved or rolled back (there is nothing to save).
 *
 * The algorithm (tt_tags.json "_doc"; every step as tt-tags.ts):
 *  - the summary must be an object with "v" and "sec" integers >= 0 and an array "p"; else nobody is evaluated;
 *  - the blocks: the first block of "p" per slot (an object with an integer "s" >= 0) of a player that did not leave and
 *    whose block says cpu = 0 (a block with cpu > 0 is skipped: a later block of the same slot may still be taken, as
 *    tt-tags.ts does);
 *  - D = sec. D < minSec: evaluated, nothing. Ds = max(D, scaleFloorSec); scaling when Ds < baseSec;
 *  - per block the keys of the summary whose version <= v (a key absent, not an integer or negative is ABSENT: a rule on
 *    it is not met; k0 from the block or, when the block has no "k0" key at all, from the root array k0[slot]);
 *    derived: won = (t == win) (both integers), di_pm = di * 1000 / hpm (hpm > 0), sup = b2 + ul, trfu = tr + fu (absent
 *    when a part is), do_top / hi_top = 1 when its do / hi is the maximum among the blocks (ties: all), 0 if not;
 *  - a rule with need <= v is met when all its conditions are; in a scaling fight a rule with scale has every threshold
 *    on a key other than near air di_pm won do_top hi_top scaled: ">=" and "<" -> max(1, (N * Ds + baseSec - 1) / baseSec),
 *    "<=" -> N * Ds / baseSec (integer divisions);
 *  - rarest first (rarity descending, a stable order); a family keeps only its rarest; the first maxPerPlayer are shown;
 *    value = the show key's value (0 when absent).
 * JSON numbers: an integer is what JavaScript's Number.isSafeInteger accepts (3.0 and 1e3 are integers, 1.5 is not,
 * |x| <= 2^53 - 1), decided exactly on the decimal text (a number of more than 17 significant digits that a double would
 * round to an integer is the one case where this and JavaScript could differ; the game never writes one). A key written
 * twice in an object: the last one counts (JSON.parse). */
#include <string.h>
#include "bt3_tags.h"

#define JS_DEPTH 64
#define SAFE_MAX 9007199254740991LL

/* ---- a small strict JSON reader over the text (validate once, then walk) ---- */

static const char *ws(const char *p, const char *e) {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        p++;
    }
    return p;
}

static int hexv(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* p at '"': past the closing quote, NULL when not a valid string */
static const char *skip_string(const char *p, const char *e) {
    p++;
    while (p < e) {
        unsigned char c = (unsigned char)*p;
        if (c == '"') {
            return p + 1;
        }
        if (c < 0x20) {
            return NULL;
        }
        if (c == '\\') {
            if (p + 1 >= e) {
                return NULL;
            }
            c = (unsigned char)p[1];
            if (c == 'u') {
                int k;
                if (p + 6 > e) {
                    return NULL;
                }
                for (k = 2; k < 6; k++) {
                    if (hexv(p[k]) < 0) {
                        return NULL;
                    }
                }
                p += 6;
                continue;
            }
            if (!strchr("\"\\/bfnrt", c) || c == 0) {
                return NULL;
            }
            p += 2;
            continue;
        }
        p++;
    }
    return NULL;
}

static int digit(const char *p, const char *e) {
    return p < e && *p >= '0' && *p <= '9';
}

static const char *skip_number(const char *p, const char *e) {
    if (p < e && *p == '-') {
        p++;
    }
    if (!digit(p, e)) {
        return NULL;
    }
    if (*p == '0') {
        p++;
    } else {
        while (digit(p, e)) {
            p++;
        }
    }
    if (p < e && *p == '.') {
        p++;
        if (!digit(p, e)) {
            return NULL;
        }
        while (digit(p, e)) {
            p++;
        }
    }
    if (p < e && (*p == 'e' || *p == 'E')) {
        p++;
        if (p < e && (*p == '+' || *p == '-')) {
            p++;
        }
        if (!digit(p, e)) {
            return NULL;
        }
        while (digit(p, e)) {
            p++;
        }
    }
    return p;
}

static const char *lit(const char *p, const char *e, const char *w) {
    size_t n = strlen(w);
    return (size_t)(e - p) >= n && memcmp(p, w, n) == 0 ? p + n : NULL;
}

/* p at a value (no leading spaces): past it, NULL when not valid */
static const char *skip_value(const char *p, const char *e, int depth) {
    if (p >= e || depth > JS_DEPTH) {
        return NULL;
    }
    switch (*p) {
    case '"':
        return skip_string(p, e);
    case 't':
        return lit(p, e, "true");
    case 'f':
        return lit(p, e, "false");
    case 'n':
        return lit(p, e, "null");
    case '{':
        p = ws(p + 1, e);
        if (p < e && *p == '}') {
            return p + 1;
        }
        for (;;) {
            if (p >= e || *p != '"' || (p = skip_string(p, e)) == NULL) {
                return NULL;
            }
            p = ws(p, e);
            if (p >= e || *p != ':') {
                return NULL;
            }
            p = skip_value(ws(p + 1, e), e, depth + 1);
            if (p == NULL) {
                return NULL;
            }
            p = ws(p, e);
            if (p < e && *p == ',') {
                p = ws(p + 1, e);
                continue;
            }
            return p < e && *p == '}' ? p + 1 : NULL;
        }
    case '[':
        p = ws(p + 1, e);
        if (p < e && *p == ']') {
            return p + 1;
        }
        for (;;) {
            p = skip_value(p, e, depth + 1);
            if (p == NULL) {
                return NULL;
            }
            p = ws(p, e);
            if (p < e && *p == ',') {
                p = ws(p + 1, e);
                continue;
            }
            return p < e && *p == ']' ? p + 1 : NULL;
        }
    default:
        return skip_number(p, e);
    }
}

/* the string at p (valid) equals the plain ASCII key k (escapes decoded) */
static int key_is(const char *p, const char *k) {
    p++;
    for (;;) {
        int c;
        if (*p == '"') {
            return *k == 0;
        }
        if (*p == '\\') {
            switch (p[1]) {
            case 'u':
                c = hexv(p[2]) << 12 | hexv(p[3]) << 8 | hexv(p[4]) << 4 | hexv(p[5]);
                p += 6;
                break;
            case 'b': c = '\b'; p += 2; break;
            case 'f': c = '\f'; p += 2; break;
            case 'n': c = '\n'; p += 2; break;
            case 'r': c = '\r'; p += 2; break;
            case 't': c = '\t'; p += 2; break;
            default: c = (unsigned char)p[1]; p += 2; break;
            }
        } else {
            c = (unsigned char)*p++;
        }
        if (*k == 0 || c != (unsigned char)*k) {
            return 0;
        }
        k++;
    }
}

/* the value of key k in the (valid) object at o, the LAST one written; NULL absent / o not an object */
static const char *obj_get(const char *o, const char *e, const char *k) {
    const char *p, *found = NULL;
    if (o == NULL || *o != '{') {
        return NULL;
    }
    p = ws(o + 1, e);
    while (p < e && *p == '"') {
        int is = key_is(p, k);
        p = ws(skip_string(p, e), e) + 1; /* (past ':') */
        p = ws(p, e);
        if (is) {
            found = p;
        }
        p = ws(skip_value(p, e, 0), e);
        if (*p == ',') {
            p = ws(p + 1, e);
        }
    }
    return found;
}

/* element i of the (valid) array at a; NULL past its end / a not an array */
static const char *arr_at(const char *a, const char *e, long long i) {
    const char *p;
    if (a == NULL || *a != '[' || i < 0) {
        return NULL;
    }
    p = ws(a + 1, e);
    while (p < e && *p != ']') {
        if (i-- == 0) {
            return p;
        }
        p = ws(skip_value(p, e, 0), e);
        if (*p == ',') {
            p = ws(p + 1, e);
        }
    }
    return NULL;
}

/* the (valid) value at v is a number that Number.isSafeInteger accepts: 1 and *out */
static int safe_int(const char *v, const char *e, long long *out) {
    char m[24];
    int nm = 0, neg = 0, big = 0, i;
    long long ex = 0, fr = 0;
    unsigned long long x = 0;
    if (v == NULL || v >= e || !(*v == '-' || (*v >= '0' && *v <= '9'))) {
        return 0;
    }
    if (*v == '-') {
        neg = 1;
        v++;
    }
    /* significant digits (leading zeros dropped) and the decimal exponent of the last one */
    for (; digit(v, e); v++) {
        if (nm == 0 && *v == '0') {
            continue;
        }
        if (nm < (int)sizeof m) {
            m[nm++] = *v;
        } else {
            big++; /* (digits past 24: only zeros may follow for an integer; counted in the exponent) */
            if (*v != '0') {
                return 0; /* (more than 24 significant digits: > 2^53 anyway) */
            }
        }
    }
    if (v < e && *v == '.') {
        for (v++; digit(v, e); v++) {
            if (nm == 0 && *v == '0') {
                fr++;
                continue;
            }
            if (nm < (int)sizeof m) {
                m[nm++] = *v;
                fr++;
            } else if (*v != '0') {
                return 0;
            } else {
                fr++;
                big++;
            }
        }
    }
    if (v < e && (*v == 'e' || *v == 'E')) {
        int eneg = 0;
        v++;
        if (*v == '+' || *v == '-') {
            eneg = *v == '-';
            v++;
        }
        for (; digit(v, e); v++) {
            if (ex < 100000) {
                ex = ex * 10 + (*v - '0');
            }
        }
        if (eneg) {
            ex = -ex;
        }
    }
    if (nm == 0) {
        *out = 0;
        return 1;
    }
    ex += big - fr; /* value = m * 10^ex */
    while (nm > 0 && m[nm - 1] == '0') {
        nm--;
        ex++;
    }
    if (ex < 0 || nm + ex > 16) {
        return 0;
    }
    for (i = 0; i < nm; i++) {
        x = x * 10 + (unsigned)(m[i] - '0');
    }
    for (i = 0; i < ex; i++) {
        x *= 10;
    }
    if (x > (unsigned long long)SAFE_MAX) {
        return 0;
    }
    *out = neg ? -(long long)x : (long long)x;
    return 1;
}

static int ok_int(const char *v, const char *e, long long *out) {
    return safe_int(v, e, out) && *out >= 0;
}

/* ---- the keys a rule can read ---- */

static const struct {
    const char *k;
    int need;
} kSummary[] = {
    /* v1 */
    {"hp", 1}, {"hpm", 1}, {"di", 1}, {"hi", 1}, {"ko", 1}, {"rv", 1}, {"kis", 1}, {"kig", 1}, {"bls", 1}, {"kb", 1},
    {"b1", 1}, {"b2", 1}, {"ul", 1}, {"tr", 1}, {"fu", 1}, {"sp", 1}, {"kx", 1}, {"gd", 1}, {"ds", 1}, {"vn", 1},
    {"th", 1}, {"bs", 1}, {"as", 1}, {"air", 1}, {"near", 1},
    /* v2 (M2) */
    {"do", 2}, {"dm", 2}, {"dk", 2}, {"d2", 2}, {"du", 2}, {"dx", 2}, {"hl", 2}, {"hh", 2}, {"mc", 2}, {"kd", 2},
    {"gg", 2}, {"zc", 2}, {"ev", 2}, {"tb", 2}, {"cw", 2}, {"cl", 2}, {"rm", 2},
    /* M3: times the ki reached 0 (the block's or the root array's k0[slot]); the game sends it in summary v2, read from v2
       since rules v3 (bto-back tt-tags.ts TAG_SUMMARY_KEYS; it asked for v3 before, which the game never sends) */
    {"k0", 2},
};
#define NSUM ((int)(sizeof kSummary / sizeof kSummary[0]))
enum { K_WON = NSUM, K_DIPM, K_SUP, K_TRFU, K_DOTOP, K_HITOP, NKEYS };
static const char *const kDerived[] = {"won", "di_pm", "sup", "trfu", "do_top", "hi_top"};

static int key_index(const char *k) {
    int i;
    if (k == NULL) {
        return -1;
    }
    for (i = 0; i < NSUM; i++) {
        if (strcmp(kSummary[i].k, k) == 0) {
            return i;
        }
    }
    for (i = 0; i < NKEYS - NSUM; i++) {
        if (strcmp(kDerived[i], k) == 0) {
            return NSUM + i;
        }
    }
    return -1;
}

static int no_scale(int ki) { /* near air di_pm won do_top hi_top */
    return ki == K_WON || ki == K_DIPM || ki == K_DOTOP || ki == K_HITOP ||
           (ki >= 0 && ki < NSUM && (strcmp(kSummary[ki].k, "near") == 0 || strcmp(kSummary[ki].k, "air") == 0));
}

static long long scaled(int op, long long n, long long ds, long long base) {
    long long t;
    if (op == BT3_TAG_LE) {
        return n * ds / base;
    }
    t = (n * ds + base - 1) / base;
    return t < 1 ? 1 : t;
}

static int cmp(int op, long long x, long long n) {
    return op == BT3_TAG_GE ? x >= n : op == BT3_TAG_LE ? x <= n : op == BT3_TAG_LT ? x < n : 0;
}

typedef struct {
    long long slot;
    const char *obj;
    long long val[NKEYS];
    char has[NKEYS];
} Block;

int Bt3Tags_Evaluate(const Bt3TagRules *rules, const char *summary, int len, const Bt3TagPlayer *players, int n,
                     Bt3TagSlot *out) {
    const char *e = summary + (len > 0 ? len : 0), *root, *pv, *el, *k0Root;
    long long v, sec, ds, win, s, t;
    int i, j, c, nb = 0, scaling, hasWin, order[BT3_TAGS_MAX_RULES], nr;
    Block b[BT3_TAGS_MAX_PLAYERS];

    for (i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof out[i]);
        out[i].slot = players[i].slot;
    }
    if (rules == NULL || summary == NULL || len <= 0) {
        return n;
    }
    root = ws(summary, e);
    {
        const char *end = skip_value(root, e, 0);
        if (end == NULL || ws(end, e) != e || *root != '{') {
            return n;
        }
    }
    pv = obj_get(root, e, "p");
    if (!ok_int(obj_get(root, e, "v"), e, &v) || pv == NULL || *pv != '[') {
        return n;
    }
    if (!ok_int(obj_get(root, e, "sec"), e, &sec)) {
        return n;
    }
    /* the blocks of the players that get awards (the first block per slot) */
    for (j = 0; (el = arr_at(pv, e, j)) != NULL; j++) {
        long long cpu;
        int last = -1, dup = 0;
        if (*el != '{' || !ok_int(obj_get(el, e, "s"), e, &s)) {
            continue;
        }
        for (i = 0; i < n; i++) {
            if (players[i].slot == s) {
                last = i; /* (the last entry of a slot decides "left", as new Map(players...)) */
            }
        }
        for (i = 0; i < nb; i++) {
            dup |= b[i].slot == s;
        }
        if (last < 0 || players[last].left || dup) {
            continue;
        }
        if (ok_int(obj_get(el, e, "cpu"), e, &cpu) && cpu > 0) {
            continue; /* (left: the CPU played it) */
        }
        if (nb < BT3_TAGS_MAX_PLAYERS) {
            memset(&b[nb], 0, sizeof b[nb]);
            b[nb].slot = s;
            b[nb].obj = el;
            nb++;
        }
    }
    if (sec < rules->minSec) { /* (too short: evaluated, nothing) */
        for (i = 0; i < n; i++) {
            for (j = 0; j < nb; j++) {
                out[i].evaluated |= b[j].slot == players[i].slot;
            }
        }
        return n;
    }
    ds = sec > rules->scaleFloorSec ? sec : rules->scaleFloorSec;
    scaling = ds < rules->baseSec;
    hasWin = safe_int(obj_get(root, e, "win"), e, &win);
    k0Root = obj_get(root, e, "k0");
    if (k0Root != NULL && *k0Root != '[') {
        k0Root = NULL;
    }
    for (j = 0; j < nb; j++) {
        Block *x = &b[j];
        for (i = 0; i < NSUM; i++) {
            const char *y;
            if (kSummary[i].need > v) {
                continue;
            }
            y = obj_get(x->obj, e, kSummary[i].k);
            if (i == NSUM - 1 && y == NULL && k0Root != NULL) { /* (k0: the root array when the block has no k0) */
                y = arr_at(k0Root, e, x->slot);
            }
            x->has[i] = (char)ok_int(y, e, &x->val[i]);
        }
        if (safe_int(obj_get(x->obj, e, "t"), e, &t) && hasWin) {
            x->val[K_WON] = t == win;
            x->has[K_WON] = 1;
        }
        {
            int di = key_index("di"), hpm = key_index("hpm"), b2 = key_index("b2"), ul = key_index("ul");
            int tr = key_index("tr"), fu = key_index("fu");
            if (x->has[di] && x->has[hpm] && x->val[hpm] > 0) {
                x->val[K_DIPM] = x->val[di] * 1000 / x->val[hpm];
                x->has[K_DIPM] = 1;
            }
            if (x->has[b2] && x->has[ul]) {
                x->val[K_SUP] = x->val[b2] + x->val[ul];
                x->has[K_SUP] = 1;
            }
            if (x->has[tr] && x->has[fu]) {
                x->val[K_TRFU] = x->val[tr] + x->val[fu];
                x->has[K_TRFU] = 1;
            }
        }
    }
    for (c = 0; c < 2; c++) { /* "the most": the maximum among the blocks (ties: all of them) */
        int k = key_index(c == 0 ? "do" : "hi"), top = c == 0 ? K_DOTOP : K_HITOP, any = 0;
        long long max = 0;
        for (j = 0; j < nb; j++) {
            if (b[j].has[k] && (!any || b[j].val[k] > max)) {
                max = b[j].val[k];
                any = 1;
            }
        }
        for (j = 0; j < nb; j++) {
            if (b[j].has[k]) {
                b[j].val[top] = b[j].val[k] == max;
                b[j].has[top] = 1;
            }
        }
    }
    /* rarest first: a stable sort by rarity, descending */
    nr = rules->nTags < BT3_TAGS_MAX_RULES ? rules->nTags : BT3_TAGS_MAX_RULES;
    for (i = 0; i < nr; i++) {
        int at = i;
        while (at > 0 && rules->tags[order[at - 1]].rarity < rules->tags[i].rarity) {
            order[at] = order[at - 1];
            at--;
        }
        order[at] = i;
    }
    for (j = 0; j < nb; j++) {
        const Block *x = &b[j];
        Bt3TagSlot r;
        const char *fam[BT3_TAGS_MAX_RULES];
        int nf = 0, cap = rules->maxPerPlayer < BT3_TAGS_MAX_PER_PLAYER ? rules->maxPerPlayer : BT3_TAGS_MAX_PER_PLAYER;
        memset(&r, 0, sizeof r);
        r.evaluated = 1;
        for (i = 0; i < nr; i++) {
            const Bt3TagRule *tg = &rules->tags[order[i]];
            int ok = 1;
            if (tg->need > v) {
                continue;
            }
            for (c = 0; c < tg->nAll && ok; c++) {
                const Bt3TagCond *cd = &tg->all[c];
                int ki = key_index(cd->key);
                long long th;
                if (ki < 0 || !x->has[ki]) {
                    ok = 0;
                    break;
                }
                th = tg->scale && scaling && !no_scale(ki) ? scaled(cd->op, cd->n, ds, rules->baseSec) : cd->n;
                ok = cmp(cd->op, x->val[ki], th);
            }
            if (ok) {
                r.qualified[r.nQualified++] = order[i];
            }
        }
        for (i = 0; i < r.nQualified; i++) {
            const Bt3TagRule *tg = &rules->tags[r.qualified[i]];
            if (tg->family != NULL) {
                int seen = 0;
                for (c = 0; c < nf; c++) {
                    seen |= strcmp(fam[c], tg->family) == 0;
                }
                if (seen) {
                    continue;
                }
                fam[nf++] = tg->family;
            }
            if (r.nAwards < cap) {
                int ki = key_index(tg->show);
                r.awards[r.nAwards].rule = r.qualified[i];
                r.awards[r.nAwards].value = ki >= 0 && x->has[ki] ? x->val[ki] : 0;
                r.nAwards++;
            }
        }
        for (i = 0; i < n; i++) {
            if (players[i].slot == x->slot) {
                r.slot = players[i].slot;
                out[i] = r;
            }
        }
    }
    return n;
}

/* ---- (part menus12, L) the meeting point's rules: start.tags, the compact form (tools/relay/PROTOCOL.md 13) ---- */

/* the (valid) string at p: plain letters [a-z0-9_] only (no escapes), its first one a-z, lo..hi long; copied into
   store at *at (NUL-ended) and returned; NULL when not so or the store is full. lo 0 = "" allowed. */
static const char *wire_name(const char *p, const char *e, int lo, int hi, char *store, int size, int *at) {
    const char *q;
    int n;
    if (p == NULL || p >= e || *p != '"') {
        return NULL;
    }
    for (q = p + 1, n = 0; q < e && *q != '"'; q++, n++) {
        char c = *q;
        if (!((c >= 'a' && c <= 'z') || (n > 0 && ((c >= '0' && c <= '9') || c == '_')))) {
            return NULL;
        }
    }
    if (q >= e || n < lo || n > hi || *at + n + 1 > size) {
        return NULL;
    }
    memcpy(store + *at, p + 1, (size_t)n);
    store[*at + n] = '\0';
    *at += n + 1;
    return store + *at - n - 1;
}

static int wire_int(const char *v, const char *e, long long lo, long long hi, long long *out) {
    return safe_int(v, e, out) && *out >= lo && *out <= hi;
}

static int wire_op(const char *p, const char *e) {
    if (p == NULL || p >= e || *p != '"') {
        return -1;
    }
    if (e - p >= 4 && p[1] == '>' && p[2] == '=' && p[3] == '"') {
        return BT3_TAG_GE;
    }
    if (e - p >= 4 && p[1] == '<' && p[2] == '=' && p[3] == '"') {
        return BT3_TAG_LE;
    }
    if (e - p >= 3 && p[1] == '<' && p[2] == '"') {
        return BT3_TAG_LT;
    }
    return -1;
}

int Bt3Tags_ParseWire(const char *json, int len, Bt3TagRules *out, char *store, int size) {
    const char *e = json + (len > 0 ? len : 0), *p, *t;
    long long v, b, m, f, x, nt, i;
    int at = 0;
    if (json == NULL || len <= 0 || out == NULL || store == NULL) {
        return 0;
    }
    p = ws(json, e);
    if (p >= e || *p != '{' || (t = skip_value(p, e, 0)) == NULL || ws(t, e) != e) {
        return 0; /* (not one valid JSON object) */
    }
    if (!wire_int(obj_get(p, e, "v"), e, 1, 1000000000LL, &v) || !wire_int(obj_get(p, e, "b"), e, 30, 3600, &b) ||
        !wire_int(obj_get(p, e, "m"), e, 0, b, &m) || !wire_int(obj_get(p, e, "f"), e, m, b, &f) ||
        !wire_int(obj_get(p, e, "x"), e, 1, BT3_TAGS_MAX_PER_PLAYER, &x)) {
        return 0;
    }
    t = obj_get(p, e, "t");
    if (t == NULL || *t != '[') {
        return 0;
    }
    for (nt = 0; arr_at(t, e, nt) != NULL; nt++) {
    }
    if (nt < 1 || nt > BT3_TAGS_MAX_RULES) {
        return 0;
    }
    memset(out, 0, sizeof *out);
    out->version = (int)v, out->baseSec = (int)b, out->minSec = (int)m, out->scaleFloorSec = (int)f;
    out->maxPerPlayer = (int)x, out->nTags = (int)nt;
    for (i = 0; i < nt; i++) {
        const char *row = arr_at(t, e, i), *fam;
        Bt3TagRule *r = &out->tags[i];
        long long n, k, nc;
        if (row == NULL || *row != '[') {
            return 0;
        }
        for (n = 0; arr_at(row, e, n) != NULL; n++) {
        }
        nc = (n - 6) / 3;
        if (n < 9 || (n - 6) % 3 != 0 || nc > BT3_TAGS_MAX_CONDS) {
            return 0;
        }
        if ((r->id = wire_name(arr_at(row, e, 0), e, 2, 24, store, size, &at)) == NULL ||
            !wire_int(arr_at(row, e, 1), e, 1, 10000, &k) || (r->rarity = (int)k, 0) ||
            !wire_int(arr_at(row, e, 2), e, 1, 9, &k) || (r->need = (int)k, 0) ||
            !wire_int(arr_at(row, e, 3), e, 0, 1, &k) || (r->scale = (int)k, 0) ||
            (r->show = wire_name(arr_at(row, e, 4), e, 1, 24, store, size, &at)) == NULL ||
            (fam = wire_name(arr_at(row, e, 5), e, 0, 24, store, size, &at)) == NULL) {
            return 0;
        }
        r->family = fam[0] != '\0' ? fam : NULL;
        r->nAll = (int)nc;
        for (k = 0; k < nc; k++) {
            Bt3TagCond *c = &r->all[k];
            if ((c->key = wire_name(arr_at(row, e, 6 + 3 * k), e, 1, 24, store, size, &at)) == NULL ||
                (c->op = wire_op(arr_at(row, e, 7 + 3 * k), e)) < 0 || !wire_int(arr_at(row, e, 8 + 3 * k), e, 0, 1000000000LL, &c->n)) {
                return 0;
            }
        }
    }
    return 1;
}

/* json_lite.c - a small strict JSON reader for the shop client (part T1). See json_lite.h.
 * Recursive descent, depth-limited (the recursion is at most maxDepth deep), tokens in one growing array (at most
 * maxTokens), no copy of the text. Checked by port/tests/shop (valid / invalid documents, limits, escapes; ASan). */
#include "json_lite.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *s;
    size_t n, i;
    JsonTok *tok;
    int ntok, cap, maxTok, maxDepth, err;
} P;

static void ws(P *p) {
    while (p->i < p->n && (p->s[p->i] == ' ' || p->s[p->i] == '\t' || p->s[p->i] == '\n' || p->s[p->i] == '\r')) {
        p->i++;
    }
}

static int fail(P *p, int e) {
    if (p->err == 0) {
        p->err = e;
    }
    return -1;
}

static int add(P *p, int type) {
    if (p->ntok >= p->maxTok) {
        return fail(p, JSON_ERR_TOKENS);
    }
    if (p->ntok == p->cap) {
        int cap = p->cap ? p->cap * 2 : 64;
        JsonTok *t;
        if (cap > p->maxTok) {
            cap = p->maxTok;
        }
        t = (JsonTok *)realloc(p->tok, (size_t)cap * sizeof(JsonTok));
        if (t == NULL) {
            return fail(p, JSON_ERR_MEMORY);
        }
        p->tok = t;
        p->cap = cap;
    }
    memset(&p->tok[p->ntok], 0, sizeof(JsonTok));
    p->tok[p->ntok].type = (uint8_t)type;
    p->tok[p->ntok].start = (int32_t)p->i;
    return p->ntok++;
}

static int hexv(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* a string at p->i (the opening quote): checked (escapes, no raw control characters, UTF-8 left as it is) */
static int str(P *p) {
    int t;
    p->i++;
    if ((t = add(p, JSON_STRING)) < 0) {
        return -1;
    }
    p->tok[t].start = (int32_t)p->i;
    while (p->i < p->n) {
        unsigned char c = (unsigned char)p->s[p->i];
        if (c == '"') {
            p->tok[t].end = (int32_t)p->i;
            p->i++;
            p->tok[t].next = p->ntok;
            return t;
        }
        if (c < 0x20) {
            return fail(p, JSON_ERR_SYNTAX);
        }
        if (c == '\\') {
            char e;
            if (p->i + 1 >= p->n) {
                return fail(p, JSON_ERR_SYNTAX);
            }
            e = p->s[p->i + 1];
            if (e == 'u') {
                int k;
                if (p->i + 6 > p->n) {
                    return fail(p, JSON_ERR_SYNTAX);
                }
                for (k = 2; k < 6; k++) {
                    if (hexv(p->s[p->i + (size_t)k]) < 0) {
                        return fail(p, JSON_ERR_SYNTAX);
                    }
                }
                p->i += 6;
                continue;
            }
            if (strchr("\"\\/bfnrt", e) == NULL || e == '\0') {
                return fail(p, JSON_ERR_SYNTAX);
            }
            p->i += 2;
            continue;
        }
        p->i++;
    }
    return fail(p, JSON_ERR_SYNTAX);
}

static int num(P *p) {
    size_t i = p->i, d0;
    int t;
    if (i < p->n && p->s[i] == '-') {
        i++;
    }
    if (i >= p->n) {
        return fail(p, JSON_ERR_SYNTAX);
    }
    if (p->s[i] == '0') {
        i++;
    } else if (p->s[i] >= '1' && p->s[i] <= '9') {
        while (i < p->n && p->s[i] >= '0' && p->s[i] <= '9') {
            i++;
        }
    } else {
        return fail(p, JSON_ERR_SYNTAX);
    }
    if (i < p->n && p->s[i] == '.') {
        d0 = ++i;
        while (i < p->n && p->s[i] >= '0' && p->s[i] <= '9') {
            i++;
        }
        if (i == d0) {
            return fail(p, JSON_ERR_SYNTAX);
        }
    }
    if (i < p->n && (p->s[i] == 'e' || p->s[i] == 'E')) {
        i++;
        if (i < p->n && (p->s[i] == '+' || p->s[i] == '-')) {
            i++;
        }
        d0 = i;
        while (i < p->n && p->s[i] >= '0' && p->s[i] <= '9') {
            i++;
        }
        if (i == d0) {
            return fail(p, JSON_ERR_SYNTAX);
        }
    }
    if ((t = add(p, JSON_NUMBER)) < 0) {
        return -1;
    }
    p->tok[t].end = (int32_t)i;
    p->tok[t].next = p->ntok;
    p->i = i;
    return t;
}

static int lit(P *p, const char *w, int type) {
    size_t k = strlen(w);
    int t;
    if (p->n - p->i < k || memcmp(p->s + p->i, w, k) != 0) {
        return fail(p, JSON_ERR_SYNTAX);
    }
    if ((t = add(p, type)) < 0) {
        return -1;
    }
    p->i += k;
    p->tok[t].end = (int32_t)p->i;
    p->tok[t].next = p->ntok;
    return t;
}

static int value(P *p, int depth);

static int container(P *p, int depth, int obj) {
    int t = add(p, obj ? JSON_OBJECT : JSON_ARRAY), count = 0;
    char close = obj ? '}' : ']';
    if (t < 0) {
        return -1;
    }
    if (depth >= p->maxDepth) {
        return fail(p, JSON_ERR_DEPTH);
    }
    p->i++;
    ws(p);
    if (p->i < p->n && p->s[p->i] == close) {
        p->i++;
    } else {
        for (;;) {
            ws(p);
            if (obj) {
                if (p->i >= p->n || p->s[p->i] != '"' || str(p) < 0) {
                    return fail(p, JSON_ERR_SYNTAX);
                }
                ws(p);
                if (p->i >= p->n || p->s[p->i] != ':') {
                    return fail(p, JSON_ERR_SYNTAX);
                }
                p->i++;
            }
            if (value(p, depth + 1) < 0) {
                return -1;
            }
            count++;
            ws(p);
            if (p->i < p->n && p->s[p->i] == ',') {
                p->i++;
                continue;
            }
            if (p->i < p->n && p->s[p->i] == close) {
                p->i++;
                break;
            }
            return fail(p, JSON_ERR_SYNTAX);
        }
    }
    p->tok[t].end = (int32_t)p->i;
    p->tok[t].count = count;
    p->tok[t].next = p->ntok;
    return t;
}

static int value(P *p, int depth) {
    ws(p);
    if (p->i >= p->n) {
        return fail(p, JSON_ERR_SYNTAX);
    }
    switch (p->s[p->i]) {
    case '{': return container(p, depth, 1);
    case '[': return container(p, depth, 0);
    case '"': return str(p);
    case 't': return lit(p, "true", JSON_TRUE);
    case 'f': return lit(p, "false", JSON_FALSE);
    case 'n': return lit(p, "null", JSON_NULL);
    default: return num(p);
    }
}

int Json_Parse(JsonDoc *d, const char *text, size_t len, int maxTokens, int maxDepth) {
    P p;
    memset(d, 0, sizeof(*d));
    memset(&p, 0, sizeof(p));
    if (text == NULL) {
        d->error = JSON_ERR_SYNTAX;
        return d->error;
    }
    if (len > JSON_MAX_TEXT) {
        d->error = JSON_ERR_SIZE;
        return d->error;
    }
    p.s = text;
    p.n = len;
    p.maxTok = maxTokens > 0 ? maxTokens : JSON_DEFAULT_MAX_TOKENS;
    p.maxDepth = maxDepth > 0 ? maxDepth : JSON_DEFAULT_MAX_DEPTH;
    if (value(&p, 0) >= 0) {
        ws(&p);
        if (p.i != p.n) {
            fail(&p, JSON_ERR_SYNTAX);
        }
    } else if (p.err == 0) {
        p.err = JSON_ERR_SYNTAX;
    }
    if (p.err != 0) {
        free(p.tok);
        d->error = p.err;
        d->errorAt = p.i;
        return d->error;
    }
    d->text = text;
    d->len = len;
    d->tok = p.tok;
    d->ntok = p.ntok;
    return JSON_OK;
}

void Json_Free(JsonDoc *d) {
    if (d != NULL) {
        free(d->tok);
        d->tok = NULL;
        d->ntok = 0;
    }
}

static int ok(const JsonDoc *d, int t) {
    return d != NULL && d->tok != NULL && t >= 0 && t < d->ntok;
}

int Json_Type(const JsonDoc *d, int t) {
    return ok(d, t) ? d->tok[t].type : JSON_NONE;
}

int Json_Count(const JsonDoc *d, int t) {
    return ok(d, t) && (d->tok[t].type == JSON_OBJECT || d->tok[t].type == JSON_ARRAY) ? d->tok[t].count : 0;
}

int Json_At(const JsonDoc *d, int arr, int i) {
    int t, k;
    if (Json_Type(d, arr) != JSON_ARRAY || i < 0 || i >= d->tok[arr].count) {
        return -1;
    }
    for (t = arr + 1, k = 0; k < i; k++) {
        t = d->tok[t].next;
    }
    return t;
}

int Json_KeyAt(const JsonDoc *d, int obj, int i) {
    int t, k;
    if (Json_Type(d, obj) != JSON_OBJECT || i < 0 || i >= d->tok[obj].count) {
        return -1;
    }
    for (t = obj + 1, k = 0; k < i; k++) {
        t = d->tok[d->tok[t].next].next; /* past the key, then past its value */
    }
    return t;
}

int Json_ValueOfKey(const JsonDoc *d, int keyTok) {
    return ok(d, keyTok) && ok(d, keyTok + 1) ? keyTok + 1 : -1;
}

/* 1 when token t (a string) holds exactly the bytes s[0..n) once unescaped */
static int str_eq(const JsonDoc *d, int t, const char *s, size_t n) {
    char buf[256];
    const JsonTok *k = &d->tok[t];
    if (k->type != JSON_STRING) {
        return 0;
    }
    if (memchr(d->text + k->start, '\\', (size_t)(k->end - k->start)) == NULL) {
        return (size_t)(k->end - k->start) == n && memcmp(d->text + k->start, s, n) == 0;
    }
    return n < sizeof(buf) && Json_String(d, t, buf, sizeof(buf)) && strlen(buf) == n && memcmp(buf, s, n) == 0;
}

static int get_n(const JsonDoc *d, int obj, const char *key, size_t n) {
    int t, k;
    if (Json_Type(d, obj) != JSON_OBJECT) {
        return -1;
    }
    for (t = obj + 1, k = 0; k < d->tok[obj].count; k++) {
        if (str_eq(d, t, key, n)) {
            return t + 1;
        }
        t = d->tok[t + 1].next;
    }
    return -1;
}

int Json_Get(const JsonDoc *d, int obj, const char *key) {
    return key != NULL ? get_n(d, obj, key, strlen(key)) : -1;
}

int Json_StrEq(const JsonDoc *d, int t, const char *s) {
    return ok(d, t) && s != NULL && str_eq(d, t, s, strlen(s));
}

int Json_Path(const JsonDoc *d, int t, const char *path) {
    const char *p = path;
    while (t >= 0 && p != NULL && *p != '\0') {
        const char *e = strchr(p, '.');
        size_t n = e != NULL ? (size_t)(e - p) : strlen(p);
        if (Json_Type(d, t) == JSON_ARRAY) {
            size_t k;
            int idx = 0;
            if (n == 0 || n > 6) {
                return -1;
            }
            for (k = 0; k < n; k++) {
                if (p[k] < '0' || p[k] > '9') {
                    return -1;
                }
                idx = idx * 10 + (p[k] - '0');
            }
            t = Json_At(d, t, idx);
        } else {
            t = get_n(d, t, p, n);
        }
        p = e != NULL ? e + 1 : NULL;
    }
    return t;
}

static size_t put_utf8(char *o, unsigned cp) {
    if (cp < 0x80) {
        o[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        o[0] = (char)(0xC0 | cp >> 6);
        o[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | cp >> 12);
        o[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    o[0] = (char)(0xF0 | cp >> 18);
    o[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    o[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static unsigned hex4(const char *s) {
    return (unsigned)(hexv(s[0]) << 12 | hexv(s[1]) << 8 | hexv(s[2]) << 4 | hexv(s[3]));
}

int Json_String(const JsonDoc *d, int t, char *out, size_t size) {
    const char *s, *e;
    size_t o = 0;
    if (out == NULL || size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (Json_Type(d, t) != JSON_STRING) {
        return 0;
    }
    s = d->text + d->tok[t].start;
    e = d->text + d->tok[t].end;
    while (s < e) {
        char tmp[4];
        size_t k;
        if (*s != '\\') {
            if (o + 1 >= size) {
                out[0] = '\0';
                return 0;
            }
            out[o++] = *s++;
            continue;
        }
        s++;
        switch (*s) {
        case 'b': tmp[0] = '\b'; k = 1; break;
        case 'f': tmp[0] = '\f'; k = 1; break;
        case 'n': tmp[0] = '\n'; k = 1; break;
        case 'r': tmp[0] = '\r'; k = 1; break;
        case 't': tmp[0] = '\t'; k = 1; break;
        case 'u': {
            unsigned cp = hex4(s + 1);
            s += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF) { /* a surrogate pair */
                unsigned lo;
                if (e - s < 7 || s[1] != '\\' || s[2] != 'u') {
                    out[0] = '\0';
                    return 0;
                }
                lo = hex4(s + 3);
                if (lo < 0xDC00 || lo > 0xDFFF) {
                    out[0] = '\0';
                    return 0;
                }
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                s += 6;
            } else if ((cp >= 0xDC00 && cp <= 0xDFFF) || cp == 0) {
                out[0] = '\0';
                return 0;
            }
            k = put_utf8(tmp, cp);
            break;
        }
        default: tmp[0] = *s; k = 1; break; /* " \ / */
        }
        s++;
        if (o + k >= size) {
            out[0] = '\0';
            return 0;
        }
        memcpy(out + o, tmp, k);
        o += k;
    }
    out[o] = '\0';
    return 1;
}

int Json_Int(const JsonDoc *d, int t, int64_t *out) {
    const char *s, *e;
    int neg = 0;
    uint64_t v = 0;
    if (Json_Type(d, t) != JSON_NUMBER) {
        return 0;
    }
    s = d->text + d->tok[t].start;
    e = d->text + d->tok[t].end;
    if (*s == '-') {
        neg = 1;
        s++;
    }
    if (s == e) {
        return 0;
    }
    for (; s < e; s++) {
        if (*s < '0' || *s > '9') {
            return 0; /* a fraction or an exponent */
        }
        if (v > (UINT64_C(9223372036854775808) - (uint64_t)(*s - '0')) / 10) {
            return 0;
        }
        v = v * 10 + (uint64_t)(*s - '0');
    }
    if ((!neg && v > UINT64_C(9223372036854775807)) || (neg && v > UINT64_C(9223372036854775808))) {
        return 0;
    }
    if (out != NULL) {
        *out = neg ? (v == UINT64_C(9223372036854775808) ? INT64_MIN : -(int64_t)v) : (int64_t)v;
    }
    return 1;
}

int64_t Json_IntOr(const JsonDoc *d, int t, int64_t def) {
    int64_t v;
    return Json_Int(d, t, &v) ? v : def;
}

int Json_Bool(const JsonDoc *d, int t, int def) {
    int ty = Json_Type(d, t);
    return ty == JSON_TRUE ? 1 : ty == JSON_FALSE ? 0 : def;
}

int Json_Quote(char *out, size_t size, const char *s) {
    static const char hx[] = "0123456789abcdef";
    size_t o = 0;
    if (out == NULL || size < 3 || s == NULL) {
        if (out != NULL && size > 0) {
            out[0] = '\0';
        }
        return -1;
    }
    out[o++] = '"';
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        char tmp[6];
        size_t k = 0;
        if (c == '"' || c == '\\') {
            tmp[k++] = '\\';
            tmp[k++] = (char)c;
        } else if (c < 0x20 || c == 0x7F) {
            tmp[k++] = '\\';
            tmp[k++] = 'u';
            tmp[k++] = '0';
            tmp[k++] = '0';
            tmp[k++] = hx[c >> 4];
            tmp[k++] = hx[c & 15];
        } else {
            tmp[k++] = (char)c;
        }
        if (o + k + 2 > size) {
            out[0] = '\0';
            return -1;
        }
        memcpy(out + o, tmp, k);
        o += k;
    }
    out[o++] = '"';
    out[o] = '\0';
    return (int)o;
}

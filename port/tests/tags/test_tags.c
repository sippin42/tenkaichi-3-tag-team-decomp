/* Part G-T1: the game's awards (port/src/bt3_tags.c) against the backend's vectors (port/tags/tt_tags_vectors.json, a copy
 * of bto-back/src/tagteam/data/tt_tags_vectors.json: summary + players -> the awards shown and the rules met, written by
 * hand), with the default rules the game builds in (gBt3TagRulesDefault, port/src/bt3_tags_table.c). The same checks as
 * bto-back/src/tagteam/tt-tags.spec.ts: every vector (computeAwards toEqual expect: the same slots, the same awards in the
 * same order; evaluateAwards qualified for the slots listed), the integer scale, odd inputs never fail, maxPerPlayer 1.
 *   port/tests/tags/run.sh <scratch dir>     (Linux, in the image bt3-port-local:jammy; also -m32 as the game builds it)
 * The test includes bt3_tags.c to use its JSON reader. */
#include <stdio.h>
#include <stdlib.h>
#include "../../src/bt3_tags.c"

static int sFail, sChecks;

static void check(int ok, const char *what, const char *name) {
    sChecks++;
    if (!ok) {
        sFail++;
        printf("FAIL %s: %s\n", name, what);
    }
}

/* member i of the (valid) object o: its key (at '"') and value */
static int obj_member(const char *o, const char *e, int i, const char **key, const char **val) {
    const char *p = ws(o + 1, e);
    while (p < e && *p == '"') {
        *key = p;
        p = ws(ws(skip_string(p, e), e) + 1, e);
        *val = p;
        if (i-- == 0) {
            return 1;
        }
        p = ws(skip_value(p, e, 0), e);
        if (*p == ',') {
            p = ws(p + 1, e);
        }
    }
    return 0;
}

static void str_of(const char *s, const char *e, char *out, int size) { /* a plain string's text */
    int n = 0;
    if (s == NULL || *s != '"') {
        snprintf(out, size, "?");
        return;
    }
    for (s++; s < e && *s != '"' && n < size - 1; s++) {
        out[n++] = *s;
    }
    out[n] = 0;
}

static int rule_of(const char *idv, const char *e) {
    int i;
    for (i = 0; i < gBt3TagRulesDefault.nTags; i++) {
        if (idv != NULL && *idv == '"' && key_is(idv, gBt3TagRulesDefault.tags[i].id)) {
            return i;
        }
    }
    return -1;
}

static void print_got(const Bt3TagSlot *r) {
    int i;
    printf("      got slot %d:", r->slot);
    for (i = 0; i < r->nAwards; i++) {
        printf(" %s=%lld", gBt3TagRulesDefault.tags[r->awards[i].rule].id, r->awards[i].value);
    }
    printf(" | qualified%s", r->evaluated ? ":" : " null");
    for (i = 0; i < r->nQualified; i++) {
        printf(" %s", gBt3TagRulesDefault.tags[r->qualified[i]].id);
    }
    printf("\n");
}

static void run_case(const char *c, const char *e, const Bt3TagRules *rules, int printAll) {
    char name[96], slotText[24], what[200];
    const char *sum = obj_get(c, e, "summary"), *pl = obj_get(c, e, "players"), *ex = obj_get(c, e, "expect");
    const char *q = obj_get(c, e, "qualified"), *el, *k, *v;
    Bt3TagPlayer players[BT3_TAGS_MAX_PLAYERS];
    Bt3TagSlot out[BT3_TAGS_MAX_PLAYERS];
    int n = 0, i, j, bad0 = sFail;
    str_of(obj_get(c, e, "name"), e, name, sizeof name);
    for (i = 0; (el = arr_at(pl, e, i)) != NULL && n < BT3_TAGS_MAX_PLAYERS; i++) {
        long long s;
        const char *lv = obj_get(el, e, "left");
        safe_int(obj_get(el, e, "slot"), e, &s);
        players[n].slot = (int)s;
        players[n].left = lv != NULL && lit(lv, e, "true") != NULL; /* (!!p.left: only true here) */
        n++;
    }
    Bt3Tags_ComputeAwards(rules, sum, (int)(skip_value(sum, e, 0) - sum), players, n, out);
    /* computeAwards toEqual expect: the same set of slots */
    for (i = 0; obj_member(ex, e, i, &k, &v); i++) {
        int found = 0;
        for (j = 0; j < n; j++) {
            snprintf(slotText, sizeof slotText, "%d", out[j].slot);
            found |= key_is(k, slotText);
        }
        str_of(k, e, slotText, sizeof slotText);
        snprintf(what, sizeof what, "expect slot %s is not a result slot", slotText);
        check(found, what, name);
    }
    for (j = 0; j < n; j++) {
        const char *want = NULL;
        Bt3TagSlot *r = &out[j];
        snprintf(slotText, sizeof slotText, "%d", r->slot);
        for (i = 0; obj_member(ex, e, i, &k, &v); i++) {
            if (key_is(k, slotText)) {
                want = v; /* (the last one, as JSON.parse) */
            }
        }
        snprintf(what, sizeof what, "slot %s has a result but no expect entry", slotText);
        check(want != NULL, what, name);
        if (want == NULL) {
            continue;
        }
        for (i = 0; (el = arr_at(want, e, i)) != NULL; i++) {
            long long wv = -1;
            int rule = rule_of(obj_get(el, e, "id"), e);
            safe_int(obj_get(el, e, "value"), e, &wv);
            snprintf(what, sizeof what, "slot %s award %d: want %s=%lld", slotText, i,
                     rule >= 0 ? gBt3TagRulesDefault.tags[rule].id : "?", wv);
            check(i < r->nAwards && r->awards[i].rule == rule && r->awards[i].value == wv, what, name);
        }
        snprintf(what, sizeof what, "slot %s: %d awards, want %d", slotText, r->nAwards, i);
        check(r->nAwards == i, what, name);
        /* evaluateAwards qualified, for the slots the vector lists */
        {
            const char *wq = NULL;
            for (i = 0; obj_member(q, e, i, &k, &v); i++) {
                if (key_is(k, slotText)) {
                    wq = v;
                }
            }
            if (wq != NULL) {
                if (*wq == 'n') {
                    snprintf(what, sizeof what, "slot %s: qualified should be null", slotText);
                    check(!r->evaluated, what, name);
                } else {
                    snprintf(what, sizeof what, "slot %s: qualified should be a list", slotText);
                    check(r->evaluated, what, name);
                    for (i = 0; (el = arr_at(wq, e, i)) != NULL; i++) {
                        snprintf(what, sizeof what, "slot %s qualified[%d]", slotText, i);
                        check(i < r->nQualified && r->qualified[i] == rule_of(el, e), what, name);
                    }
                    snprintf(what, sizeof what, "slot %s: %d qualified, want %d", slotText, r->nQualified, i);
                    check(r->nQualified == i, what, name);
                }
            }
        }
    }
    printf("%s %s\n", sFail == bad0 ? "ok  " : "FAIL", name);
    if (sFail != bad0 || printAll) {
        for (j = 0; j < n; j++) {
            print_got(&out[j]);
        }
    }
}

static char *read_all(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    char *b;
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (char *)malloc((size_t)*len + 1);
    if (fread(b, 1, (size_t)*len, f) != (size_t)*len) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    b[*len] = 0;
    return b;
}

static int awards_of(const char *json, int slot0Only, Bt3TagSlot *out) {
    Bt3TagPlayer p[1] = {{0, 0}};
    (void)slot0Only;
    Bt3Tags_ComputeAwards(&gBt3TagRulesDefault, json, (int)strlen(json), p, 1, out);
    return out[0].nAwards;
}

int main(int argc, char **argv) {
    long len;
    char *t = read_all(argc > 1 ? argv[1] : "port/tags/tt_tags_vectors.json", &len);
    const char *e, *root, *cases, *c;
    long long rv = -1;
    int i, nCases = 0, printAll = argc > 2;
    if (t == NULL) {
        printf("cannot read the vectors\n");
        return 2;
    }
    e = t + len;
    root = ws(t, e);
    if (skip_value(root, e, 0) == NULL) {
        printf("the vectors file is not valid JSON\n");
        return 2;
    }
    /* rules: the default table = the version the vectors were written with, 19 tags */
    safe_int(obj_get(root, e, "rulesVersion"), e, &rv);
    check(rv == gBt3TagRulesDefault.version, "rulesVersion = the default rules' version", "rules");
    check(gBt3TagRulesDefault.nTags == 19, "19 tags", "rules");
    check(gBt3TagRulesDefault.baseSec == 180 && gBt3TagRulesDefault.minSec == 30 && gBt3TagRulesDefault.scaleFloorSec == 60 &&
              gBt3TagRulesDefault.maxPerPlayer == 2, "baseSec 180, minSec 30, scaleFloorSec 60, maxPerPlayer 2", "rules");
    cases = obj_get(root, e, "cases");
    for (i = 0; (c = arr_at(cases, e, i)) != NULL; i++) {
        run_case(c, e, &gBt3TagRulesDefault, printAll);
        nCases++;
    }
    check(nCases >= 15, "at least 15 vectors", "vectors");
    /* the integer scale (tt-tags.spec.ts) */
    check(scaled(BT3_TAG_GE, 120, 101, 180) == 68, ">= 120 at 101 s = 68", "scale");
    check(scaled(BT3_TAG_GE, 2, 60, 180) == 1, ">= 2 at 60 s = 1", "scale");
    check(scaled(BT3_TAG_GE, 1, 60, 180) == 1, ">= 1 at 60 s = 1", "scale");
    check(scaled(BT3_TAG_LE, 5, 90, 180) == 2, "<= 5 at 90 s = 2", "scale");
    check(scaled(BT3_TAG_LE, 5, 60, 180) == 1, "<= 5 at 60 s = 1", "scale");
    check(scaled(BT3_TAG_LT, 10, 90, 180) == 5, "< 10 at 90 s = 5", "scale");
    /* odd inputs never fail: nothing for slot 0 (tt-tags.spec.ts "nunca tira con entradas raras", + a few of ours) */
    {
        static const char *const odd[] = {"null", "1", "\"x\"", "[]", "{\"v\":2}", "{\"v\":2,\"sec\":100,\"p\":3}",
                                          "{\"v\":2,\"sec\":100,\"win\":0,\"p\":[null,{\"s\":-1},{\"s\":0,\"hi\":-5}]}",
                                          "", "{", "{\"v\":2,\"sec\":100,\"p\":[{\"s\":0,\"hi\":200,}]}",
                                          "{\"v\":2.5,\"sec\":100,\"p\":[{\"s\":0,\"ul\":1}]}",
                                          "{\"v\":\"2\",\"sec\":100,\"p\":[{\"s\":0,\"ul\":1}]}"};
        Bt3TagSlot o[1];
        char what[160];
        for (i = 0; i < (int)(sizeof odd / sizeof odd[0]); i++) {
            int a = awards_of(odd[i], 1, o);
            snprintf(what, sizeof what, "odd input %d (%s) gives nothing", i, odd[i]);
            check(a == 0, what, "odd");
        }
        /* numbers as JavaScript reads them: 1.0 and 1e0 are integers, 1.5 is not; a key written twice: the last */
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"ul\":1.0}]}", 1, o) == 1, "ul 1.0 = 1 (showman)", "numbers");
        check(awards_of("{\"v\":1e0,\"sec\":18e1,\"p\":[{\"s\":0,\"ul\":10e-1}]}", 1, o) == 1, "1e0 / 18e1 / 10e-1", "numbers");
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"ul\":1.5}]}", 1, o) == 0, "ul 1.5 is not an integer", "numbers");
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"ul\":1,\"ul\":0}]}", 1, o) == 0, "ul twice: the last (0)", "numbers");
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"\\u0075l\":1}]}", 1, o) == 1, "an escaped key", "numbers");
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"ul\":9007199254740992}]}", 1, o) == 0, "2^53 is not safe", "numbers");
        check(awards_of("{\"v\":1,\"sec\":180,\"p\":[{\"s\":0,\"ul\":9007199254740991}]}", 1, o) == 1, "2^53-1 is safe", "numbers");
    }
    /* maxPerPlayer and changed rules are respected (cap_two_rarest with maxPerPlayer 1: contra 10 only) */
    {
        static Bt3TagRules r;
        r = gBt3TagRulesDefault;
        r.maxPerPlayer = 1;
        for (i = 0; (c = arr_at(cases, e, i)) != NULL; i++) {
            char nm[64];
            str_of(obj_get(c, e, "name"), e, nm, sizeof nm);
            if (strcmp(nm, "cap_two_rarest") == 0) {
                const char *sum = obj_get(c, e, "summary");
                Bt3TagPlayer p[1] = {{0, 0}};
                Bt3TagSlot o[1];
                Bt3Tags_ComputeAwards(&r, sum, (int)(skip_value(sum, e, 0) - sum), p, 1, o);
                check(o[0].nAwards == 1 && strcmp(r.tags[o[0].awards[0].rule].id, "contra") == 0 && o[0].awards[0].value == 10,
                      "maxPerPlayer 1: contra 10", "cap");
            }
        }
    }
    printf("%d vectors, %d checks, %d failed: %s\n", nCases, sChecks, sFail, sFail ? "FAIL" : "PASS");
    free(t);
    return sFail ? 1 : 0;
}

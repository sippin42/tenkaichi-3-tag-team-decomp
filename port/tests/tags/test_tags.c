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
    /* (part menus12, L) the meeting point's rules (start.tags, the compact form): Bt3Tags_ParseWire */
    {
        static Bt3TagRules w, w2;
        static char store[8192], json[16384], big[16384];
        static const char *const ops[3] = {">=", "<=", "<"};
        int at, ok, a, ci;
        /* 1. the build's table written in the Worker's form (tagsWire) reads back the same, and gives every vector */
        at = snprintf(json, sizeof json, "{\"v\":%d,\"b\":%d,\"m\":%d,\"f\":%d,\"x\":%d,\"t\":[", gBt3TagRulesDefault.version,
                      gBt3TagRulesDefault.baseSec, gBt3TagRulesDefault.minSec, gBt3TagRulesDefault.scaleFloorSec,
                      gBt3TagRulesDefault.maxPerPlayer);
        for (i = 0; i < gBt3TagRulesDefault.nTags; i++) {
            const Bt3TagRule *r = &gBt3TagRulesDefault.tags[i];
            at += snprintf(json + at, sizeof json - at, "%s[\"%s\",%d,%d,%d,\"%s\",\"%s\"", i ? "," : "", r->id, r->rarity, r->need,
                           r->scale, r->show, r->family ? r->family : "");
            for (a = 0; a < r->nAll; a++) {
                at += snprintf(json + at, sizeof json - at, ",\"%s\",\"%s\",%lld", r->all[a].key, ops[r->all[a].op], r->all[a].n);
            }
            at += snprintf(json + at, sizeof json - at, "]");
        }
        at += snprintf(json + at, sizeof json - at, "]}");
        ok = Bt3Tags_ParseWire(json, at, &w, store, sizeof store);
        check(ok, "the build's table in the compact form is usable", "wire");
        if (ok) {
            int same = w.version == gBt3TagRulesDefault.version && w.nTags == gBt3TagRulesDefault.nTags &&
                       w.baseSec == gBt3TagRulesDefault.baseSec && w.minSec == gBt3TagRulesDefault.minSec &&
                       w.scaleFloorSec == gBt3TagRulesDefault.scaleFloorSec && w.maxPerPlayer == gBt3TagRulesDefault.maxPerPlayer;
            for (i = 0; same && i < w.nTags; i++) {
                const Bt3TagRule *x = &w.tags[i], *y = &gBt3TagRulesDefault.tags[i];
                same = strcmp(x->id, y->id) == 0 && x->rarity == y->rarity && x->need == y->need && x->scale == y->scale &&
                       strcmp(x->show, y->show) == 0 && (x->family == NULL) == (y->family == NULL) &&
                       (x->family == NULL || strcmp(x->family, y->family) == 0) && x->nAll == y->nAll;
                for (a = 0; same && a < x->nAll; a++) {
                    same = strcmp(x->all[a].key, y->all[a].key) == 0 && x->all[a].op == y->all[a].op && x->all[a].n == y->all[a].n;
                }
            }
            check(same, "read back = the build's table, field by field", "wire");
            for (ci = 0; (c = arr_at(cases, e, ci)) != NULL; ci++) {
                run_case(c, e, &w, 0); /* (the same order: the vectors' rule indices hold) */
            }
        }
        /* 2. a changed table is what counts: contra from 10 Z-Counters down to 3, cap 1, a new rule this build has no
              phrase for ("nueva_regla", rarest of all: ul >= 1) */
        {
            char changed[16384], *p;
            int n2;
            snprintf(changed, sizeof changed, "%s", json);
            p = strstr(changed, "\"zc\",\">=\",10]");
            check(p != NULL, "the compact table has contra's zc >= 10", "wire");
            if (p != NULL) {
                memmove(p + 11, p + 12, strlen(p + 12) + 1); /* "10]" -> "3]" */
                p[10] = '3';
            }
            p = strstr(changed, "\"x\":2");
            if (p != NULL) {
                p[4] = '1';
            }
            p = strstr(changed, "\"t\":[");
            n2 = (int)strlen(changed);
            if (p != NULL) {
                char tail[16384];
                snprintf(tail, sizeof tail, "%s", p + 5);
                snprintf(p + 5, sizeof changed - (size_t)(p + 5 - changed), "[\"nueva_regla\",9999,1,0,\"ul\",\"\",\"ul\",\">=\",1],%s", tail);
                n2 = (int)strlen(changed);
            }
            ok = Bt3Tags_ParseWire(changed, n2, &w2, store, sizeof store);
            check(ok && w2.nTags == gBt3TagRulesDefault.nTags + 1 && w2.maxPerPlayer == 1 && strcmp(w2.tags[0].id, "nueva_regla") == 0,
                  "a changed table reads (20 tags, cap 1, the new rule first)", "wire");
            if (ok) {
                Bt3TagPlayer p1[1] = {{0, 0}};
                Bt3TagSlot o[1];
                const char *s3 = "{\"v\":2,\"sec\":180,\"win\":0,\"p\":[{\"s\":0,\"t\":0,\"zc\":3}]}";
                const char *s4 = "{\"v\":2,\"sec\":180,\"win\":0,\"p\":[{\"s\":0,\"t\":0,\"zc\":3,\"ul\":1}]}";
                Bt3Tags_ComputeAwards(&w2, s3, (int)strlen(s3), p1, 1, o);
                check(o[0].nAwards == 1 && strcmp(w2.tags[o[0].awards[0].rule].id, "contra") == 0 && o[0].awards[0].value == 3,
                      "changed table: 3 Z-Counters = contra (the build's table: none)", "wire");
                Bt3Tags_ComputeAwards(&gBt3TagRulesDefault, s3, (int)strlen(s3), p1, 1, o);
                check(o[0].nAwards == 0, "the build's table: 3 Z-Counters = nothing", "wire");
                Bt3Tags_ComputeAwards(&w2, s4, (int)strlen(s4), p1, 1, o);
                check(o[0].nAwards == 1 && strcmp(w2.tags[o[0].awards[0].rule].id, "nueva_regla") == 0 && o[0].nQualified >= 2,
                      "changed table, cap 1: the unknown rule is the rarest (the end menu shows the next known one)", "wire");
            }
        }
        /* 3. the largest table the panel allows (40 tags of 4 conditions, every name 24 letters, the largest numbers) */
        at = snprintf(big, sizeof big, "{\"v\":1000000000,\"b\":3600,\"m\":3600,\"f\":3600,\"x\":5,\"t\":[");
        for (i = 0; i < 40; i++) {
            at += snprintf(big + at, sizeof big - at, "%s[\"r%023d\",10000,9,1,\"s%023d\",\"f%023d\"", i ? "," : "", i, i, i);
            for (a = 0; a < 4; a++) {
                at += snprintf(big + at, sizeof big - at, ",\"k%023d\",\"<=\",1000000000", i * 4 + a);
            }
            at += snprintf(big + at, sizeof big - at, "]");
        }
        at += snprintf(big + at, sizeof big - at, "]}");
        ok = Bt3Tags_ParseWire(big, at, &w2, store, sizeof store);
        {
            char what[96];
            snprintf(what, sizeof what, "the largest table (%d bytes, < 16384 the game keeps) is usable", at);
            check(ok && at < 16384 && w2.nTags == 40 && w2.tags[39].nAll == 4 && w2.tags[39].all[3].n == 1000000000LL, what, "wire");
            printf("the largest compact table: %d bytes\n", at);
        }
        /* 4. not usable: the build's table is kept (each one a single change of a good table) */
        {
            static const char *const bad[] = {
                "", "null", "[]", "{}", "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[]}",
                "{\"v\":0,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":29,\"m\":0,\"f\":0,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":90,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":6,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1.5,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"Ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"a\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"a\\u0062\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",0,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,10,0,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,2,\"ul\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"\",\"\",\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",1,\"ul\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\"]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\"]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",-1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1000000001]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"a\",\">=\",1,\"b\",\">=\",1,\"c\",\">=\",1,\"d\",\">=\",1,\"e\",\">=\",1]]}",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]} x",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]",
                "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":{\"0\":1}}",
            };
            char what[400];
            const char *good = "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]]}";
            check(Bt3Tags_ParseWire(good, (int)strlen(good), &w2, store, sizeof store) == 1 && w2.tags[0].family == NULL,
                  "the small good table is usable (family \"\" = none)", "wire");
            for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
                snprintf(what, sizeof what, "not usable %d: %s", i, bad[i]);
                check(Bt3Tags_ParseWire(bad[i], (int)strlen(bad[i]), &w2, store, sizeof store) == 0, what, "wire");
            }
            /* 41 tags */
            at = snprintf(big, sizeof big, "{\"v\":1,\"b\":180,\"m\":30,\"f\":60,\"x\":2,\"t\":[");
            for (i = 0; i < 41; i++) {
                at += snprintf(big + at, sizeof big - at, "%s[\"ab\",1,1,0,\"ul\",\"\",\"ul\",\">=\",1]", i ? "," : "");
            }
            at += snprintf(big + at, sizeof big - at, "]}");
            check(Bt3Tags_ParseWire(big, at, &w2, store, sizeof store) == 0, "41 tags: not usable", "wire");
            /* a store too small: not usable (never past it) */
            check(Bt3Tags_ParseWire(json, (int)strlen(json), &w2, store, 64) == 0, "a 64-byte store: not usable", "wire");
        }
    }
    printf("%d vectors, %d checks, %d failed: %s\n", nCases, sChecks, sFail, sFail ? "FAIL" : "PASS");
    free(t);
    return sFail ? 1 : 0;
}

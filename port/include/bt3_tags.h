/* End-of-fight awards ("etiquetas", part G-T1; decomp/tagteam_pc_port/TAGS_RECON.md). A PURE library: the same algorithm
 * as the backend's bto-back/src/tagteam/tt-tags.ts (computeAwards / evaluateAwards), on the match summary's JSON text.
 * No game state, no renderer, no allocation, no floating point: it builds on the host alone (port/tests/tags). */
#ifndef BT3_TAGS_H
#define BT3_TAGS_H

#define BT3_TAGS_MAX_RULES 40 /* (tt-tags.ts validateTagRules: 1..40 tags) */
#define BT3_TAGS_MAX_CONDS 4
#define BT3_TAGS_MAX_PER_PLAYER 5
#define BT3_TAGS_MAX_PLAYERS 8

enum { BT3_TAG_GE = 0, BT3_TAG_LE = 1, BT3_TAG_LT = 2 }; /* ">=", "<=", "<" */

typedef struct {
    const char *key; /* a summary key or a derived one (won di_pm sup trfu do_top hi_top) */
    int op;          /* BT3_TAG_GE / LE / LT */
    long long n;
} Bt3TagCond;

typedef struct {
    const char *id;
    int rarity; /* higher = rarer = shown first (unique) */
    int need;   /* the summary's minimum "v" */
    int scale;  /* scale the minimums in fights shorter than baseSec */
    int nAll;
    Bt3TagCond all[BT3_TAGS_MAX_CONDS];
    const char *show;   /* the key whose value goes with the award */
    const char *family; /* NULL none; inside a family only the rarest stays */
} Bt3TagRule;

typedef struct {
    int version, baseSec, minSec, scaleFloorSec, maxPerPlayer, nTags;
    Bt3TagRule tags[BT3_TAGS_MAX_RULES];
} Bt3TagRules;

typedef struct {
    int slot;
    int left; /* left the fight (abandonment): no awards */
} Bt3TagPlayer;

typedef struct {
    int rule; /* index in Bt3TagRules.tags */
    long long value;
} Bt3TagAward;

typedef struct {
    int slot;
    int evaluated;  /* 0 = "qualified: null" (left, no block, a summary that is not valid) */
    int nAwards;    /* shown: at most maxPerPlayer, rarest first */
    Bt3TagAward awards[BT3_TAGS_MAX_PER_PLAYER];
    int nQualified; /* every rule it met, rarest first (before families and the cap) */
    int qualified[BT3_TAGS_MAX_RULES];
} Bt3TagSlot;

/* The default rules (port/src/bt3_tags_table.c, generated from port/tags/tt_tags.json by port/tools/gen_tags_table.py). */
extern const Bt3TagRules gBt3TagRulesDefault;

/* evaluateAwards: one entry per players[i] (same order; a slot repeated in players gives the same result twice). Never
 * fails: a summary that is not a valid JSON object with integer "v", "sec" and an array "p" gives "not evaluated" to all.
 * summary = the JSON text (len bytes, no terminator needed). Returns n. */
int Bt3Tags_Evaluate(const Bt3TagRules *rules, const char *summary, int len, const Bt3TagPlayer *players, int n,
                     Bt3TagSlot *out);

/* (part menus12, L) The meeting point's rules (start.tags, tools/relay/PROTOCOL.md 13: {v,b,m,f,x,t:[[id, rarity, need,
 * scale, show, family, key, op, n, ...]]}) into *out, every name copied into store (size bytes; 8192 hold 40 tags of 4
 * conditions with the longest names). Checked as the Worker's tagsWire: one valid JSON object, v 1..1e9, b 30..3600,
 * m 0..b, f m..b, x 1..5, 1..40 tags, id [a-z][a-z0-9_]{1,23}, rarity 1..10000, need 1..9, scale 0|1, show / keys
 * [a-z][a-z0-9_]{0,23}, family the same or "", 1..4 conditions of op >= <= < and n 0..1e9. 1 = usable; 0 = not (then
 * *out is garbage: keep the build's table). */
int Bt3Tags_ParseWire(const char *json, int len, Bt3TagRules *out, char *store, int size);

/* computeAwards: as Bt3Tags_Evaluate (the awards only are the computeAwards result). */
#define Bt3Tags_ComputeAwards Bt3Tags_Evaluate

#endif

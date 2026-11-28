/* Skins per fighter (port/src/plat_skin.c, part S1) on their own, without the game: the strict check and the fight table.
 * It needs the game's data (the files extracted from the disc; nothing of them is kept or written). Checked:
 *   - every character model of the disc is accepted as a skin of itself (0 bytes differ), the 64-byte placeholders refused;
 *   - a skin that only changes drawn bytes (palettes, a TEX0 value, a UV) is accepted;
 *   - refused, whole: a deformed mesh, one vertex moved, a bone weight, a normal, the 1.0 of a vertex's (s, t, 1), a UV or
 *     TEX0 word with the binder's mark, the technique names, a lip track, a node box (1 ULP), the body volumes, a parameter
 *     entry, one texture more, a cut / padded / zero-filled file, another character's model, another costume, the torn one;
 *   - 3000 random corruptions: no read outside the buffers (the sanitizers) and what is accepted differs only in drawn bytes;
 *   - the table: assign, freeze, the skin put over a copy, nothing over a bound copy or for a fighter without a skin.
 * Built with the address and undefined-behaviour sanitizers:
 *
 *   cc -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Iport/src port/tests/skins/test_skins.c -o skins_test
 *   ./skins_test <the game's data folder, e.g. gamedata>
 *
 * Ends with "skins OK"; a failed check prints it and exits with 1. */
#include "../../src/plat_skin.c"

unsigned gPortVBlanks;
void Port_Cosm_FightBegin(void) {} /* (part T3: the cosmetics manager's hooks, gs/net_cosm.c; nothing here) */
void Port_Cosm_FightEnd(void) {}
static const char *gData;
static int gFail;

long Port_GameFileSize(int id) {
    char p[600];
    FILE *f;
    long s;
    snprintf(p, sizeof(p), "%s/pzs3us1/%05d.bin", gData, id - 1);
    if ((f = fopen(p, "rb")) == NULL) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    s = ftell(f);
    fclose(f);
    return s;
}

int Port_GameFileReadAt(int id, long offset, void *buf, int bytes) {
    char p[600];
    FILE *f;
    int got;
    snprintf(p, sizeof(p), "%s/pzs3us1/%05d.bin", gData, id - 1);
    if ((f = fopen(p, "rb")) == NULL) {
        return 0;
    }
    fseek(f, offset, SEEK_SET);
    got = (int)fread(buf, 1, (size_t)bytes, f);
    fclose(f);
    return got;
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void expect(const char *name, const Buf *base, const uint8_t *d, size_t n, int ok) {
    Buf s = { d, n };
    char note[200];
    const char *w = skin_check(base, &s, note, sizeof(note));
    if ((w == NULL) != ok) {
        printf("FAILED: %s: %s\n", name, w == NULL ? note : w);
        gFail++;
    } else {
        printf("ok: %-44s %s\n", name, w == NULL ? note : w);
    }
}

/* the drawn bytes of `b` (the walk skin_check does) */
static uint8_t *mask_of(const Buf *b) {
    uint8_t *allow = calloc(b->n, 1);
    size_t o, len, rb;
    uint32_t k;
    int last = 0, r;
    entry(b, BODY, &o, &len);
    allow[o + 0x4C] = A_FACE;
    rb = rd32(b->d + o + 0x6C);
    for (r = 0; r < 4096 && !last; r++) {
        int32_t next = (int32_t)rd32(b->d + o + rb);
        last = (rd32(b->d + o + rb + 4) >> 16) != 0;
        if (next > 0x60) {
            mesh_allow(b->d, o + rb + 0x60, o + rb + (size_t)next, allow);
        }
        if (!last) {
            rb += (size_t)next;
        }
    }
    for (k = MESH_FIRST; k <= MESH_LAST; k++) {
        uint32_t c;
        int64_t t, cl;
        entry(b, k, &o, &len);
        if (len == 0) {
            continue;
        }
        if (tex_shape(b->d + o, len, &c, &t, &cl)) {
            memset(allow + o, A_TEXTURE, len);
        } else if (mesh_allow(b->d, o, o + len, allow) != NULL) {
            memset(allow + o, A_NO, len);
        }
    }
    return allow;
}

/* the file offset of the first vertex of the first vertex block of the body mesh from node record `want` on; its count */
static size_t vertex_block(const Buf *b, int want, int *count) {
    size_t o, len, rb;
    int last = 0, r;
    entry(b, BODY, &o, &len);
    rb = rd32(b->d + o + 0x6C);
    for (r = 0; r < 4096 && !last; r++) {
        int32_t next = (int32_t)rd32(b->d + o + rb);
        last = (rd32(b->d + o + rb + 4) >> 16) != 0;
        if (next > 0x60 && r >= want) {
            Stream s;
            size_t i = 0;
            stream_of(b->d, o + rb + 0x60, o + rb + (size_t)next, &s);
            while (i + 4 <= s.total) {
                uint32_t w = sword(b->d, &s, i), cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF;
                if (cmd == 0x6C && (w & 0x3FF) != 0) {
                    *count = (int)num / 3;
                    return soff(&s, i + 4);
                }
                i += cmd >= 0x60 ? 4 + (size_t)(num != 0 ? num : 256) * 16 : 4;
            }
        }
        if (!last) {
            rb += (size_t)next;
        }
    }
    *count = 0;
    return 0;
}

/* the palettes of the texture entry tinted: a skin that changes only drawn bytes */
static void tint(uint8_t *d, const Buf *b) {
    size_t o, len;
    uint32_t cnt, eo, j, q;
    entry(b, TEX_ENTRY, &o, &len);
    cnt = rd32(d + o);
    eo = rd32(d + o + 4);
    for (j = 0; j < cnt; j++) {
        uint8_t *r = d + o + eo * 4 + j * 0x40;
        uint32_t po = rd32(r + 4);
        int32_t ps = (int32_t)rd32(r + 0xC);
        if (po == 0 || ps < 0xA0) {
            continue;
        }
        for (q = 0; q < 16; q++) {
            uint8_t *px = d + o + po * 4 + 0x60 + q * 4;
            px[0] = (uint8_t)(px[0] > 0x60 ? 0x80 : px[0] + 0x20);
            px[1] = (uint8_t)(px[1] / 2);
        }
    }
}

int main(int argc, char **argv) {
    Buf disc, other;
    uint8_t *a, *t, *allow;
    size_t i, o, len;
    int c, k, acc = 0, ref = 0, cnt;
    uint32_t seed = 12345;

    if (argc < 2) {
        printf("skins_test <the game's data folder>\n");
        return 2;
    }
    gData = argv[1];
    for (c = 0; c <= 160; c++) { /* every model against itself */
        for (k = 0; k < 8; k++) {
            Buf b;
            char note[200];
            if (!read_game(file_id(c, k & 3, k >= 4), &b)) {
                continue;
            }
            if (skin_check(&b, &b, note, sizeof(note)) == NULL) {
                acc++;
            } else if (b.n >= 0x80) {
                printf("FAILED: model 0x%X refused as a skin of itself\n", file_id(c, k & 3, k >= 4));
                gFail++;
            } else {
                ref++;
            }
            free((void *)b.d);
        }
    }
    printf("ok: the disc's models against themselves: %d accepted, %d placeholders refused\n", acc, ref);
    if (acc < 600 || !read_game(file_id(14, 0, 0), &disc)) {
        printf("FAILED: the game's data at %s has no character models\n", gData);
        return 1;
    }
    allow = mask_of(&disc);
    a = malloc(disc.n);
    t = malloc(disc.n + 64);
    memcpy(a, disc.d, disc.n);
    tint(a, &disc);
    expect("palettes tinted", &disc, a, disc.n, 1);
    {
        size_t v = vertex_block(&disc, 10, &cnt), j;
        float x;
        memcpy(t, a, disc.n);
        memcpy(&x, t + v + 32, 4);
        x += 0.125f;
        memcpy(t + v + 32, &x, 4);
        entry(&disc, BODY, &o, &len);
        for (j = o; j < o + len; j += 4) { /* and one TEX0 value */
            if (allow[j] == A_TEX0) {
                t[j] ^= 0x10;
                break;
            }
        }
        expect("a UV and a TEX0 value changed", &disc, t, disc.n, 1);
        memcpy(t, a, disc.n);
        for (j = 0; j < (size_t)cnt; j++) {
            for (k = 0; k < 3; k++) {
                memcpy(&x, t + v + j * 48 + k * 4, 4);
                x *= 1.25f;
                memcpy(t + v + j * 48 + k * 4, &x, 4);
            }
        }
        expect("deformed mesh (positions x1.25)", &disc, t, disc.n, 0);
        memcpy(t, a, disc.n);
        memcpy(&x, t + v, 4);
        x += 1.0f;
        memcpy(t + v, &x, 4);
        expect("one vertex moved", &disc, t, disc.n, 0);
        memcpy(t, a, disc.n);
        t[v + 12] ^= 1;
        expect("one bone weight (1 ULP)", &disc, t, disc.n, 0);
        memcpy(t, a, disc.n);
        t[v + 16] ^= 1;
        expect("one normal (1 ULP)", &disc, t, disc.n, 0);
        memcpy(t, a, disc.n);
        t[v + 40] ^= 1;
        expect("the 1.0 of a vertex's (s, t, 1)", &disc, t, disc.n, 0);
        memcpy(t, a, disc.n);
        wr32(t + v + 36, VIF_END);
        expect("a UV with the binder's end mark", &disc, t, disc.n, 0);
    }
    memcpy(t, a, disc.n);
    entry(&disc, 0x2D, &o, &len);
    t[o + len / 2] ^= 0x20;
    expect("technique names", &disc, t, disc.n, 0);
    memcpy(t, a, disc.n);
    entry(&disc, 0x40, &o, &len);
    memset(t + o, 0, len);
    expect("a lip track emptied", &disc, t, disc.n, len == 0);
    memcpy(t, a, disc.n);
    entry(&disc, BODY, &o, &len);
    t[o + rd32(t + o + 0x6C) + 0x40] ^= 1;
    expect("a node box (1 ULP)", &disc, t, disc.n, 0);
    memcpy(t, a, disc.n);
    entry(&disc, 2, &o, &len);
    t[o + len / 2] ^= 1;
    expect("the body volumes (entry 2)", &disc, t, disc.n, 0);
    memcpy(t, a, disc.n);
    entry(&disc, 0x12, &o, &len);
    t[o + len / 2] ^= 1;
    expect("entry 0x12", &disc, t, disc.n, len == 0);
    memcpy(t, a, disc.n);
    entry(&disc, TEX_ENTRY, &o, &len);
    wr32(t + o, rd32(t + o) + 1);
    expect("one texture more", &disc, t, disc.n, 0);
    expect("cut (300000 bytes)", &disc, a, 300000, 0);
    memcpy(t, a, disc.n);
    memset(t + disc.n, 0, 64);
    expect("padded (+64 bytes)", &disc, t, disc.n + 64, 0);
    memcpy(t, a, disc.n);
    memset(t + disc.n - 4096, 0, 4096);
    expect("cut, zero-filled to the same size", &disc, t, disc.n, 0);
    for (k = 0; k < 3; k++) {
        static const int who[3][3] = { { 13, 0, 0 }, { 14, 1, 0 }, { 14, 0, 1 } };
        static const char *const what[3] = { "another character's model", "another costume", "the torn-clothes model" };
        if (read_game(file_id(who[k][0], who[k][1], who[k][2]), &other)) {
            expect(what[k], &disc, other.d, other.n, 0);
            free((void *)other.d);
        }
    }
    {
        int it, accN = 0, refN = 0;
        for (it = 0; it < 3000; it++) {
            int n = 1 + (int)((seed = seed * 1103515245u + 12345u) >> 16) % 8, q;
            size_t sz = disc.n;
            memcpy(t, a, disc.n);
            for (q = 0; q < n; q++) {
                uint32_t r = (seed = seed * 1103515245u + 12345u);
                size_t at = 0;
                switch ((r >> 8) % 5) {
                case 0: at = (r >> 3) % 0x400; break;
                case 1: entry(&disc, BODY, &o, &len); at = o + (r >> 4) % len; break;
                case 2: entry(&disc, TEX_ENTRY, &o, &len); at = o + (r >> 4) % 0x400; break;
                case 3: at = (r >> 2) % disc.n; break;
                default: sz = (r >> 4) % disc.n + 1; break;
                }
                t[at] = (uint8_t)(r >> 24);
                if ((r & 7) == 0) {
                    wr32(t + (((r >> 5) % (disc.n - 4)) & ~3u), r * 2654435761u);
                }
            }
            {
                Buf s = { t, sz };
                char note[200];
                if (skin_check(&disc, &s, note, sizeof(note)) == NULL) {
                    accN++;
                    for (i = 0; i < disc.n; i++) {
                        if (t[i] != disc.d[i] && allow[i] == A_NO) {
                            printf("FAILED: a corruption at byte 0x%X was accepted\n", (unsigned)i);
                            gFail++;
                            break;
                        }
                    }
                } else {
                    refN++;
                }
            }
        }
        printf("ok: 3000 random corruptions: %d accepted (drawn bytes only), %d refused\n", accN, refN);
    }
    {   /* the table */
        PortSkinFile f = { 14, 0, 0, a, disc.n };
        uint8_t *copy = malloc(MODEL_MAX);
        size_t o3;
        if (Port_Skin_AssignFighter(0, 14, 0, &f, 1, "test", NULL, 0) != 1) {
            printf("FAILED: assign\n");
            gFail++;
        }
        Port_Skin_Freeze();
        memcpy(copy, disc.d, disc.n);
        Port_Skin_Apply(0, file_id(14, 0, 0), copy, MODEL_MAX);
        if (memcmp(copy, a, disc.n) != 0) {
            printf("FAILED: the skin is not put over the copy\n");
            gFail++;
        }
        o3 = rd32(copy + 12) & ~3u;
        copy[o3 + 0xF] |= 0x80; /* bound */
        memcpy(copy, disc.d, disc.n);
        copy[o3 + 0xF] |= 0x80;
        memcpy(t, copy, disc.n);
        Port_Skin_Apply(0, file_id(14, 0, 0), copy, MODEL_MAX);
        Port_Skin_Apply(1, file_id(14, 0, 0), copy, MODEL_MAX);
        if (memcmp(copy, t, disc.n) != 0) {
            printf("FAILED: a bound copy, or a fighter without a skin, was changed\n");
            gFail++;
        }
        Port_Skin_Thaw();
        Port_Skin_ClearAll();
        free(copy);
        printf("ok: the table\n");
    }
    free(a);
    free(t);
    free(allow);
    free((void *)disc.d);
    printf(gFail ? "skins FAILED (%d)\n" : "skins OK\n", gFail);
    return gFail != 0;
}

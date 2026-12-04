/*
 * The skin tool (part S1b, tagteam_pc_port/SKIN_TEST_RECON.md "Parte S1b"): makes, from what a modder sends, a skin file
 * the game accepts (plat_skin.c's strict check), built on the owner's OWN model file of the disc.
 *
 *   BT3_SKIN_NORMALIZE=<input> [BT3_DATA=<game data folder>] [BT3_SKIN_OUT=<.pak>] [BT3_SKIN_REPORT=<.txt>]
 *   [BT3_SKIN_CHARA=<0..160> BT3_SKIN_COSTUME=<0..3> BT3_SKIN_DAMAGED=1]     (Tenkaichi3Decomp.exe; plat_mem.c)
 *
 * Input: the modder's glTF package (a folder, a .zip, or the .gltf / .glb inside the folder: the glTF and its .bin, the
 * PNG textures, and the map .json of the modder's tool when it comes), or a skin .pak already built.
 *
 * glTF package: the model file it dresses is found by the textures (the disc's model whose textures equal most of the
 * package's PNG: one that was not edited is the disc's texture pixel for pixel), or given by BT3_SKIN_CHARA / _COSTUME /
 * _DAMAGED. Every material's PNG that equals a texture of that model keeps that texture; a PNG that equals none (the
 * edited ones) goes into the texture place its strips use (or a free one of the same size), reduced to 16 colours (as
 * the game's: 4 bits with a palette; a PNG of 16 colours or fewer is taken exactly). Which strips use which material:
 * the map's "refs" (node record, strip) per object when it comes, else by the strips' UV. A strip whose material is on
 * another texture place gets that place's TEX0 values. Geometry and UV are the disc's: a glTF that moves vertices or
 * UV is reported (those changes are left out), never written. Everything else of the file is the disc's.
 *
 * .pak: the disc's file with only the drawn bytes of the .pak (the texture entries, TEX0 values, s / t and the eyes'
 * byte, plat_skin.c's map); what else the .pak changes is left out and listed (texts, technique names, lip tracks, node
 * boxes); a .pak whose geometry differs is refused.
 *
 * Both: the result is checked with the game's own check (Port_Skin_CheckBytes) and only written when it passes; the
 * report (Spanish, plain ASCII: the owner reads it in a console) says what was kept, what was left out, the warnings,
 * OK / NO and the result's sha256. Deterministic: the same input gives the same bytes; a result given back gives itself.
 * Nothing of this runs in the game (it returns before the game starts) and nothing is part of the saved state.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat_skin.h"

#define MINIZ_NO_ARCHIVE_WRITING_APIS /* (as net_update.c, where miniz is compiled) */
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "../third_party/miniz/miniz.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

extern long Port_FileSize(const char *rel); /* plat_fcache.c: the file the game would read (the disc's, or mods/) */
extern size_t Port_FileReadAt(const char *rel, long offset, void *buf, size_t bytes);
extern void Sign_Sha256(const uint8_t *msg, size_t len, uint8_t out[32]); /* gs/net_sign.c */

enum { MODEL_MAX = 0xCE000, FILES_MAX = 256, SLOTS_MAX = 64, MATS_MAX = 64, BATCH_MAX = 4096 };

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static float rdf(const uint8_t *p) {
    uint32_t v = rd32(p);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* ============================================================================================================ report */
static char *sRep;
static size_t sRepN, sRepCap;
static int sWarn;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    va_list ap;
    int n;
    if (sRepN + 1024 > sRepCap) {
        size_t cap = sRepCap ? sRepCap * 2 : 8192;
        char *p = realloc(sRep, cap);
        if (p == NULL) {
            return;
        }
        sRep = p;
        sRepCap = cap;
    }
    va_start(ap, fmt);
    n = vsnprintf(sRep + sRepN, sRepCap - sRepN, fmt, ap);
    va_end(ap);
    if (n > 0) {
        sRepN += (size_t)n < sRepCap - sRepN ? (size_t)n : sRepCap - sRepN - 1;
    }
}
#define WARN(...) (sWarn++, say("  ADVERTENCIA: " __VA_ARGS__))

/* ============================================================================================================= files */
typedef struct PFile {
    char name[260]; /* the base name (lower case for matching: lname) */
    char lname[260];
    uint8_t *d;
    size_t n;
} PFile;
static PFile sF[FILES_MAX];
static int sNF;

static const char *base_name(const char *p) {
    const char *a = strrchr(p, '/'), *b = strrchr(p, '\\'), *r = p;
    if (a != NULL && a + 1 > r) {
        r = a + 1;
    }
    if (b != NULL && b + 1 > r) {
        r = b + 1;
    }
    return r;
}
static int ends_with(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}
static uint8_t *read_file(const char *path, size_t *n, size_t max) {
    FILE *f = fopen(path, "rb");
    uint8_t *d;
    long s;
    *n = 0;
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (s = ftell(f)) < 0 || (size_t)s > max || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    d = malloc((size_t)s + 1);
    if (d == NULL || fread(d, 1, (size_t)s, f) != (size_t)s) {
        free(d);
        fclose(f);
        return NULL;
    }
    fclose(f);
    d[s] = 0;
    *n = (size_t)s;
    return d;
}
static void add_file(const char *name, uint8_t *d, size_t n) {
    size_t i;
    if (sNF >= FILES_MAX) {
        free(d);
        return;
    }
    snprintf(sF[sNF].name, sizeof(sF[0].name), "%s", base_name(name));
    for (i = 0; i < sizeof(sF[0].lname) - 1 && sF[sNF].name[i]; i++) {
        sF[sNF].lname[i] = (char)(sF[sNF].name[i] >= 'A' && sF[sNF].name[i] <= 'Z' ? sF[sNF].name[i] + 32 : sF[sNF].name[i]);
    }
    sF[sNF].lname[i] = 0;
    sF[sNF].d = d;
    sF[sNF].n = n;
    sNF++;
}
static PFile *find_file(const char *name) {
    char l[260];
    size_t i;
    int k;
    name = base_name(name);
    for (i = 0; i < sizeof(l) - 1 && name[i]; i++) {
        l[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    }
    l[i] = 0;
    for (k = 0; k < sNF; k++) {
        if (strcmp(sF[k].lname, l) == 0) {
            return &sF[k];
        }
    }
    return NULL;
}
/* the interesting files of a folder (not its sub-folders): .gltf .glb .bin .png .json .pak */
static int interesting(const char *lname) {
    return ends_with(lname, ".gltf") || ends_with(lname, ".glb") || ends_with(lname, ".bin") || ends_with(lname, ".png") || ends_with(lname, ".json") ||
           ends_with(lname, ".pak");
}
static void lower(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z') {
            *s = (char)(*s + 32);
        }
    }
}
static int load_dir(const char *dir) {
    char path[1024], l[260];
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    snprintf(path, sizeof(path), "%s\\*", dir);
    h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        size_t n;
        uint8_t *d;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            continue;
        }
        snprintf(l, sizeof(l), "%s", fd.cFileName);
        lower(l);
        if (!interesting(l)) {
            continue;
        }
        snprintf(path, sizeof(path), "%s\\%s", dir, fd.cFileName);
        if ((d = read_file(path, &n, 64u << 20)) != NULL) {
            add_file(fd.cFileName, d, n);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *dp = opendir(dir);
    struct dirent *e;
    if (dp == NULL) {
        return 0;
    }
    while ((e = readdir(dp)) != NULL) {
        size_t n;
        uint8_t *d;
        struct stat st;
        snprintf(l, sizeof(l), "%s", e->d_name);
        lower(l);
        if (!interesting(l)) {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        if ((d = read_file(path, &n, 64u << 20)) != NULL) {
            add_file(e->d_name, d, n);
        }
    }
    closedir(dp);
#endif
    {   /* (sorted by name: the same input, the same choices) */
        int a, b;
        for (a = 0; a < sNF; a++) {
            for (b = a + 1; b < sNF; b++) {
                if (strcmp(sF[b].lname, sF[a].lname) < 0) {
                    PFile t = sF[a];
                    sF[a] = sF[b];
                    sF[b] = t;
                }
            }
        }
    }
    return 1;
}
static int load_zip(const uint8_t *z, size_t n) {
    mz_zip_archive zip;
    mz_uint i, cnt;
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, z, n, 0)) {
        return 0;
    }
    cnt = mz_zip_reader_get_num_files(&zip);
    for (i = 0; i < cnt; i++) {
        mz_zip_archive_file_stat st;
        char l[260];
        size_t sz = 0;
        void *d;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || st.m_uncomp_size > (64u << 20)) {
            continue;
        }
        snprintf(l, sizeof(l), "%s", base_name(st.m_filename));
        lower(l);
        if (!interesting(l)) {
            continue;
        }
        d = mz_zip_reader_extract_to_heap(&zip, i, &sz, 0);
        if (d != NULL) {
            uint8_t *c = malloc(sz + 1);
            if (c != NULL) {
                memcpy(c, d, sz);
                c[sz] = 0;
                add_file(st.m_filename, c, sz);
            }
            mz_free(d);
        }
    }
    mz_zip_reader_end(&zip);
    return 1;
}

/* ============================================================================================================== JSON */
typedef struct J {
    int t; /* 0 null, 1 bool, 2 number, 3 string, 4 array, 5 object */
    double num;
    char *str;
    int n;
    struct J *kid;
    char **key;
} J;
static const char *jp;
static int jdepth;
static void jws(void) {
    while (*jp == ' ' || *jp == '\t' || *jp == '\n' || *jp == '\r') {
        jp++;
    }
}
static int jstr(char **out) {
    size_t cap = 32, n = 0;
    char *s = malloc(cap);
    if (s == NULL || *jp != '"') {
        free(s);
        return 0;
    }
    jp++;
    while (*jp && *jp != '"') {
        char c = *jp++;
        if (c == '\\') {
            c = *jp++;
            if (c == 'n') {
                c = '\n';
            } else if (c == 't') {
                c = '\t';
            } else if (c == 'u') {
                int k;
                for (k = 0; k < 4 && *jp; k++) {
                    jp++;
                }
                c = '?';
            } else if (c == 0) {
                break;
            }
        }
        if (n + 2 > cap) {
            char *p = realloc(s, cap *= 2);
            if (p == NULL) {
                free(s);
                return 0;
            }
            s = p;
        }
        s[n++] = c;
    }
    if (*jp != '"') {
        free(s);
        return 0;
    }
    jp++;
    s[n] = 0;
    *out = s;
    return 1;
}
static int jval(J *v);
static int jlist(J *v, int obj) {
    int cap = 0;
    jp++;
    v->t = obj ? 5 : 4;
    jws();
    if (*jp == (obj ? '}' : ']')) {
        jp++;
        return 1;
    }
    for (;;) {
        if (v->n >= cap) {
            J *k2;
            cap = cap ? cap * 2 : 8;
            k2 = realloc(v->kid, sizeof(J) * (size_t)cap);
            if (k2 == NULL) {
                return 0;
            }
            v->kid = k2;
            if (obj) {
                char **kk = realloc(v->key, sizeof(char *) * (size_t)cap);
                if (kk == NULL) {
                    return 0;
                }
                v->key = kk;
            }
        }
        memset(&v->kid[v->n], 0, sizeof(J));
        jws();
        if (obj) {
            if (!jstr(&v->key[v->n])) {
                return 0;
            }
            jws();
            if (*jp++ != ':') {
                v->n++;
                return 0;
            }
        }
        if (!jval(&v->kid[v->n])) {
            v->n++;
            return 0;
        }
        v->n++;
        jws();
        if (*jp == ',') {
            jp++;
            continue;
        }
        if (*jp == (obj ? '}' : ']')) {
            jp++;
            return 1;
        }
        return 0;
    }
}
static int jval(J *v) {
    int ok;
    jws();
    if (++jdepth > 64) {
        return 0;
    }
    if (*jp == '{' || *jp == '[') {
        ok = jlist(v, *jp == '{');
    } else if (*jp == '"') {
        v->t = 3;
        ok = jstr(&v->str);
    } else if (strncmp(jp, "true", 4) == 0 || strncmp(jp, "false", 5) == 0) {
        v->t = 1;
        v->num = *jp == 't';
        jp += *jp == 't' ? 4 : 5;
        ok = 1;
    } else if (strncmp(jp, "null", 4) == 0) {
        jp += 4;
        ok = 1;
    } else { /* a number, read here: the game's program has its own strtod (the PS2's), which does not read these */
        const char *s = jp;
        double x = 0.0, f = 0.1;
        int neg = 0, ex = 0, eneg = 0;
        v->t = 2;
        if (*jp == '-') {
            neg = 1;
            jp++;
        }
        while (*jp >= '0' && *jp <= '9') {
            x = x * 10.0 + (*jp++ - '0');
        }
        if (*jp == '.') {
            jp++;
            while (*jp >= '0' && *jp <= '9') {
                x += (*jp++ - '0') * f;
                f *= 0.1;
            }
        }
        if (*jp == 'e' || *jp == 'E') {
            jp++;
            if (*jp == '-' || *jp == '+') {
                eneg = *jp++ == '-';
            }
            while (*jp >= '0' && *jp <= '9' && ex < 400) {
                ex = ex * 10 + (*jp++ - '0');
            }
            while (ex-- > 0) {
                x = eneg ? x / 10.0 : x * 10.0;
            }
        }
        v->num = neg ? -x : x;
        ok = jp != s && !(jp == s + 1 && neg);
    }
    jdepth--;
    return ok;
}
static void jfree(J *v) {
    int i;
    if (v == NULL) {
        return;
    }
    for (i = 0; i < v->n; i++) {
        jfree(&v->kid[i]);
        if (v->t == 5) {
            free(v->key[i]);
        }
    }
    free(v->kid);
    free(v->key);
    free(v->str);
}
static int jparse(const char *text, size_t n, J *out) {
    (void)n;
    memset(out, 0, sizeof(*out));
    jp = text;
    jdepth = 0;
    if (!jval(out)) {
        jfree(out);
        memset(out, 0, sizeof(*out));
        return 0;
    }
    return 1;
}
static J *jget(J *o, const char *k) {
    int i;
    if (o == NULL || o->t != 5) {
        return NULL;
    }
    for (i = 0; i < o->n; i++) {
        if (strcmp(o->key[i], k) == 0) {
            return &o->kid[i];
        }
    }
    return NULL;
}
static J *jat(J *a, int i) { return a != NULL && a->t == 4 && i >= 0 && i < a->n ? &a->kid[i] : NULL; }
static int jint(J *v, int def) { return v != NULL && v->t == 2 ? (int)v->num : def; }
static double jnum(J *v) { return v != NULL && v->t == 2 ? v->num : 0.0; }
static const char *jtxt(J *v) { return v != NULL && v->t == 3 ? v->str : NULL; }

/* =============================================================================================================== PNG */
typedef struct Img {
    int w, h;
    uint8_t *px; /* RGBA */
} Img;
static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
/* An 8-bit (or palette 1..8-bit) PNG, not interlaced, into RGBA. NULL and why in `err`. */
static const char *png_decode(const uint8_t *d, size_t n, Img *img) {
    size_t p = 8, idn = 0, cap = 0, stride, need, i;
    uint8_t *idat = NULL, *raw = NULL, plte[768], trns[256];
    int w = 0, h = 0, bd = 0, ct = -1, il = 0, np = 0, nt = 0, bpp, ch, x, y;
    mz_ulong rawn;

    memset(trns, 255, sizeof(trns));
    memset(img, 0, sizeof(*img));
    if (n < 8 || memcmp(d, "\x89PNG\r\n\x1a\n", 8) != 0) {
        return "no es un PNG";
    }
    while (p + 12 <= n) {
        uint32_t ln = (uint32_t)d[p] << 24 | (uint32_t)d[p + 1] << 16 | (uint32_t)d[p + 2] << 8 | d[p + 3];
        const uint8_t *c = d + p + 8;
        if (ln > n - p - 12) {
            break;
        }
        if (memcmp(d + p + 4, "IHDR", 4) == 0 && ln >= 13) {
            w = (int)rd32((const uint8_t[]){c[3], c[2], c[1], c[0]});
            h = (int)rd32((const uint8_t[]){c[7], c[6], c[5], c[4]});
            bd = c[8];
            ct = c[9];
            il = c[12];
        } else if (memcmp(d + p + 4, "PLTE", 4) == 0 && ln <= 768) {
            memcpy(plte, c, ln);
            np = (int)ln / 3;
        } else if (memcmp(d + p + 4, "tRNS", 4) == 0 && ln <= 256) {
            memcpy(trns, c, ln);
            nt = (int)ln;
        } else if (memcmp(d + p + 4, "IDAT", 4) == 0) {
            if (idn + ln > cap) {
                uint8_t *q;
                cap = (idn + ln) * 2;
                q = realloc(idat, cap);
                if (q == NULL) {
                    free(idat);
                    return "sin memoria";
                }
                idat = q;
            }
            memcpy(idat + idn, c, ln);
            idn += ln;
        } else if (memcmp(d + p + 4, "IEND", 4) == 0) {
            break;
        }
        p += 12 + ln;
    }
    (void)nt;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || il != 0 || idat == NULL) {
        free(idat);
        return "PNG con un tamano o un formato que esta herramienta no lee (entrelazado o vacio)";
    }
    ch = ct == 6 ? 4 : ct == 2 ? 3 : ct == 4 ? 2 : 1;
    if ((ct != 3 && bd != 8) || (ct == 3 && bd != 1 && bd != 2 && bd != 4 && bd != 8) || (ct != 0 && ct != 2 && ct != 3 && ct != 4 && ct != 6)) {
        free(idat);
        return "PNG de 16 bits por canal o de un tipo que esta herramienta no lee";
    }
    stride = ((size_t)w * (size_t)ch * (size_t)bd + 7) / 8;
    bpp = (ch * bd + 7) / 8;
    need = (stride + 1) * (size_t)h;
    raw = malloc(need);
    rawn = (mz_ulong)need;
    if (raw == NULL || mz_uncompress(raw, &rawn, idat, (mz_ulong)idn) != MZ_OK || rawn != need) {
        free(idat);
        free(raw);
        return "PNG danado (los datos no se descomprimen)";
    }
    free(idat);
    for (y = 0; y < h; y++) { /* the row filters */
        uint8_t *r = raw + (size_t)y * (stride + 1), f = r[0], *cur = r + 1, *up = y > 0 ? r - stride : NULL;
        for (i = 0; i < stride; i++) {
            int a = i >= (size_t)bpp ? cur[i - (size_t)bpp] : 0, b = up ? up[i] : 0, c2 = (up && i >= (size_t)bpp) ? up[i - (size_t)bpp] : 0;
            cur[i] = (uint8_t)(cur[i] + (f == 1 ? a : f == 2 ? b : f == 3 ? (a + b) / 2 : f == 4 ? paeth(a, b, c2) : 0));
        }
    }
    img->px = malloc((size_t)w * (size_t)h * 4);
    if (img->px == NULL) {
        free(raw);
        return "sin memoria";
    }
    for (y = 0; y < h; y++) {
        const uint8_t *r = raw + (size_t)y * (stride + 1) + 1;
        for (x = 0; x < w; x++) {
            uint8_t *o = img->px + ((size_t)y * (size_t)w + (size_t)x) * 4;
            if (ct == 6) {
                memcpy(o, r + x * 4, 4);
            } else if (ct == 2) {
                memcpy(o, r + x * 3, 3);
                o[3] = 255;
            } else if (ct == 4) {
                o[0] = o[1] = o[2] = r[x * 2];
                o[3] = r[x * 2 + 1];
            } else if (ct == 0) {
                o[0] = o[1] = o[2] = r[x];
                o[3] = 255;
            } else {
                int v = bd == 8 ? r[x] : (r[(x * bd) / 8] >> (8 - bd - (x * bd) % 8)) & ((1 << bd) - 1);
                if (v < np) {
                    memcpy(o, plte + v * 3, 3);
                } else {
                    o[0] = o[1] = o[2] = 0;
                }
                o[3] = trns[v];
            }
        }
    }
    free(raw);
    img->w = w;
    img->h = h;
    return NULL;
}

/* ===================================================================================== GS memory (gs/gs_core.c's) */
static const uint8_t kBlock32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23}, {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
static const uint8_t kBlock16[8][4] = {{0, 2, 8, 10}, {1, 3, 9, 11}, {4, 6, 12, 14}, {5, 7, 13, 15}, {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
static const uint8_t kCol32[8][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}, {16, 17, 20, 21, 24, 25, 28, 29}, {18, 19, 22, 23, 26, 27, 30, 31},
                                     {32, 33, 36, 37, 40, 41, 44, 45}, {34, 35, 38, 39, 42, 43, 46, 47}, {48, 49, 52, 53, 56, 57, 60, 61}, {50, 51, 54, 55, 58, 59, 62, 63}};
static const uint8_t kCol4First[4][32] = {
    {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
    {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
    {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
    {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63}};
static uint16_t sCol4[16][32];
static void col4_init(void) {
    int y, x;
    for (y = 0; y < 16; y++) {
        int col = y >> 2;
        for (x = 0; x < 32; x++) {
            sCol4[y][x] = (uint16_t)(kCol4First[y & 3][(col & 1) ? (x ^ 4) : x] + col * 128);
        }
    }
}
static uint32_t a32(uint32_t bw, uint32_t x, uint32_t y) { /* word address at buffer pointer 0 */
    return (((y & ~0x1Fu) * bw + ((x >> 1) & ~0x1Fu) + kBlock32[(y >> 3) & 3][(x >> 3) & 7]) << 6) + kCol32[y & 7][x & 7];
}
static uint32_t a4(uint32_t bw, uint32_t x, uint32_t y) { /* nibble address at buffer pointer 0 */
    return ((((y >> 2) & ~0x1Fu) * (bw >> 1) + ((x >> 2) & ~0x1Fu) + kBlock16[(y >> 4) & 7][(x >> 5) & 3]) << 9) + sCol4[y & 15][x & 31];
}

/* ============================================================================================= the disc's model */
typedef struct Slot {
    int ok;              /* a 4-bit texture with a 16-colour palette, as the character textures are */
    int up_w, up_h;      /* the upload rectangle (32-bit pixels) */
    int tw, th;          /* the texture (4-bit pixels): 2 up_w x 4 up_h */
    uint32_t tOfs, cOfs; /* its blocks (the TEX0 values point at these) */
    size_t img, imgN;    /* file offsets of the upload's pixel data and of the palette's 16 colours */
    size_t pal;
    uint8_t *idx;        /* decoded indices (tw x th), on demand */
} Slot;
typedef struct Batch {
    int rec, nb;          /* node record, strip in that record */
    size_t tex0;          /* file offset of TEX0_1's low word (the high one follows) */
    size_t tex0b;         /* (part skincel13) the same for TEX0_2: the shading pass (its CLUT = the material's shading ramp) */
    int slot;             /* the slot its TEX0_1 points at, -1 none */
    int node;             /* (part skincel13) its node record's node id (u16 at +0x0A) */
    int nv;
    size_t *st;           /* file offset of each vertex's s (t follows) */
} Batch;
typedef struct Model {
    const uint8_t *d;
    size_t n;
    int id;
    int nslot;
    Slot slot[SLOTS_MAX];
    int nb;
    Batch *b;
    int nrec;
} Model;

static int ent(const uint8_t *d, size_t n, uint32_t k, size_t *o, size_t *len) {
    uint32_t N, a, z;
    if (n < 16) {
        return 0;
    }
    N = rd32(d);
    if (k < 1 || k > N || (uint64_t)4 * (k + 2) > n) {
        return 0;
    }
    a = rd32(d + 4 * k) & ~3u;
    z = rd32(d + 4 * k + 4) & ~3u;
    if (z < a || z > n) {
        return 0;
    }
    *o = a;
    *len = z - a;
    return 1;
}
/* A DIRECT packet of the texture entry at [p, end): its A+D registers 0x50 / 0x52 and its image data. */
static int packet_image(const uint8_t *d, size_t p, size_t end, uint64_t *trxreg, size_t *img, size_t *imgN) {
    p += 16;
    *img = *imgN = 0;
    *trxreg = 0;
    while (p + 16 <= end) {
        uint64_t lo = (uint64_t)rd32(d + p) | (uint64_t)rd32(d + p + 4) << 32;
        uint32_t nloop = (uint32_t)(lo & 0x7FFF), flg = (uint32_t)(lo >> 58) & 3, nreg = (uint32_t)(lo >> 60) & 15, i;
        if (nreg == 0) {
            nreg = 16;
        }
        p += 16;
        if (flg == 0) {
            for (i = 0; i < nloop * nreg; i++, p += 16) {
                if (p + 16 > end) {
                    return 0;
                }
                if ((rd32(d + p + 8) & 0xFF) == 0x52) {
                    *trxreg = (uint64_t)rd32(d + p) | (uint64_t)rd32(d + p + 4) << 32;
                }
            }
        } else if (flg == 2) {
            if (p + (size_t)nloop * 16 > end) {
                return 0;
            }
            *img = p;
            *imgN = (size_t)nloop * 16;
            return 1;
        } else {
            return 0;
        }
    }
    return 0;
}
static void model_free(Model *m) {
    int i;
    for (i = 0; i < m->nslot; i++) {
        free(m->slot[i].idx);
    }
    for (i = 0; i < m->nb; i++) {
        free(m->b[i].st);
    }
    free(m->b);
    memset(m, 0, sizeof(*m));
}
static size_t soff_(const size_t *o, const size_t *n, int segs, size_t i);
/* the strips of one mesh stream at [a, z) (DMA packets as the VIF sees them) */
static int walk_mesh(Model *m, int rec, size_t a, size_t z) {
    const uint8_t *d = m->d;
    size_t seg_o[64], seg_n[64], total = 0, i = 0;
    int segs = 0, nb = 0;
    size_t p = a;
    for (;;) {
        uint32_t tag, id;
        size_t len;
        if (p + 16 > z || segs + 2 > 64) {
            return 0;
        }
        tag = rd32(d + p);
        id = (tag >> 28) & 7;
        len = (size_t)(tag & 0xFFFF) * 16;
        if (p + 16 + len > z) {
            return 0;
        }
        seg_o[segs] = p + 8;
        seg_n[segs++] = 8;
        if (len) {
            seg_o[segs] = p + 16;
            seg_n[segs++] = len;
        }
        total += 8 + len;
        p += 16 + len;
        if (id != 1) {
            break;
        }
    }
#define SOFF(ii) soff_(seg_o, seg_n, segs, (ii))
    while (i + 4 <= total) {
        size_t o = SOFF(i);
        uint32_t w = rd32(d + o), cmd = (w >> 24) & 0x7F, num = (w >> 16) & 0xFF, imm = w & 0xFFFF, nn = num ? num : 256;
        if (cmd >= 0x60) {
            uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
            size_t len = vl == 3 ? (size_t)nn * 2 : (size_t)nn * (vn + 1) * (vl == 0 ? 4 : vl == 1 ? 2 : 1);
            len = (len + 3) & ~(size_t)3;
            if (i + 4 + len > total) {
                return 0;
            }
            if (cmd == 0x6C && (imm & 0x3FF) == 0 && nn == 5) {
                Batch *b;
                if (m->nb >= BATCH_MAX) {
                    return 0;
                }
                b = &m->b[m->nb++];
                memset(b, 0, sizeof(*b));
                b->rec = rec;
                b->nb = nb++;
                b->tex0 = SOFF(i + 4 + 16);
                b->tex0b = SOFF(i + 4 + 32);
                b->slot = -1;
            } else if (cmd == 0x6C && m->nb > 0 && (imm & 0x3FF) != 0 && nn % 3 == 0 && m->b[m->nb - 1].rec == rec) {
                Batch *b = &m->b[m->nb - 1];
                uint32_t v;
                size_t *q = realloc(b->st, sizeof(size_t) * (size_t)(b->nv + (int)nn / 3));
                if (q == NULL) {
                    return 0;
                }
                b->st = q;
                for (v = 0; v < nn / 3; v++) {
                    b->st[b->nv++] = SOFF(i + 4 + (size_t)(3 * v + 2) * 16);
                }
            }
            i += 4 + len;
        } else {
            i += cmd == 0x20 ? 8 : (cmd == 0x30 || cmd == 0x31) ? 20 : cmd == 0x4A ? 4 + (size_t)nn * 8 : (cmd == 0x50 || cmd == 0x51) ? 4 + (size_t)(imm ? imm : 65536) * 16 : 4;
        }
    }
#undef SOFF
    return 1;
}
static size_t soff_(const size_t *o, const size_t *n, int segs, size_t i) {
    int k;
    for (k = 0; k < segs; k++) {
        if (i < n[k]) {
            return o[k] + i;
        }
        i -= n[k];
    }
    return 0;
}
/* The textures and strips of a model file. 0 when it is not a character model this tool reads. */
static int model_read(Model *m, const uint8_t *d, size_t n) {
    size_t o, len, eo, i;
    uint32_t cnt;
    memset(m, 0, sizeof(*m));
    m->d = d;
    m->n = n;
    if (!ent(d, n, 0xC, &o, &len) || len < 16) {
        return 0;
    }
    cnt = rd32(d + o);
    eo = (size_t)rd32(d + o + 4) * 4;
    if (cnt < 1 || cnt > SLOTS_MAX || eo + (size_t)cnt * 0x40 > len) {
        return 0;
    }
    m->nslot = (int)cnt;
    for (i = 0; i < cnt; i++) {
        const uint8_t *r = d + o + eo + i * 0x40;
        Slot *s = &m->slot[i];
        size_t po = (size_t)rd32(r) * 4, co = (size_t)rd32(r + 4) * 4, ps = rd32(r + 8), cs = rd32(r + 12), ci, cn;
        uint64_t trx;
        s->tOfs = rd32(r + 0x20);
        s->cOfs = rd32(r + 0x24);
        if (po == 0 || co == 0 || po + ps > len || co + cs > len || ps < 32 || cs < 32) {
            continue;
        }
        if (!packet_image(d, o + po, o + po + ps, &trx, &s->img, &s->imgN) || !packet_image(d, o + co, o + co + cs, &trx, &ci, &cn) || cn != 64) {
            continue;
        }
        packet_image(d, o + po, o + po + ps, &trx, &s->img, &s->imgN);
        s->up_w = (int)(trx & 0xFFF);
        s->up_h = (int)((trx >> 32) & 0xFFF);
        if (s->up_w <= 0 || s->up_h <= 0 || (size_t)s->up_w * (size_t)s->up_h * 4 != s->imgN || s->up_w > 1024 || s->up_h > 1024) {
            continue;
        }
        s->pal = ci;
        s->tw = s->up_w * 2;
        s->th = s->up_h * 4;
        s->ok = 1;
    }
    /* the body mesh's strips */
    if (!ent(d, n, 3, &o, &len) || len < 0x70 || memcmp(d + o, "pmdl", 4) != 0) {
        return 0;
    }
    m->b = calloc(BATCH_MAX, sizeof(Batch));
    if (m->b == NULL) {
        return 0;
    }
    {
        size_t rb = rd32(d + o + 0x6C);
        int r, last = 0;
        for (r = 0; r < 4096 && !last; r++) {
            int32_t next;
            if (rb < 0x70 || rb + 0x60 > len) {
                return 0;
            }
            next = (int32_t)rd32(d + o + rb);
            last = (rd32(d + o + rb + 4) >> 16) != 0;
            if (next > 0x60) {
                int nb0 = m->nb, q;
                if (rb + (size_t)next > len || !walk_mesh(m, r, o + rb + 0x60, o + rb + (size_t)next)) {
                    return 0;
                }
                for (q = nb0; q < m->nb; q++) {
                    m->b[q].node = d[o + rb + 0x0A] | d[o + rb + 0x0B] << 8;
                }
            }
            if (!last) {
                if (next <= 0) {
                    return 0;
                }
                rb += (size_t)next;
            }
        }
        m->nrec = r;
    }
    for (i = 0; i < (size_t)m->nb; i++) {
        Batch *b = &m->b[i];
        uint32_t lo = rd32(d + b->tex0), hi = rd32(d + b->tex0 + 4), tbp = lo & 0x3FFF, cbp = (hi >> 5) & 0x3FFF;
        int k;
        for (k = 0; k < m->nslot; k++) {
            if (m->slot[k].ok && m->slot[k].tOfs == tbp && m->slot[k].cOfs == cbp) {
                b->slot = k;
                break;
            }
        }
    }
    return 1;
}
/* the indices of slot s, decoded once */
static const uint8_t *slot_idx(Model *m, int k) {
    Slot *s = &m->slot[k];
    uint32_t bw = (uint32_t)(s->up_w / 64 > 0 ? s->up_w / 64 : 1), bw4 = (uint32_t)(s->tw / 64 > 0 ? s->tw / 64 : 1), words, x, y;
    uint32_t *vram;
    if (s->idx != NULL || !s->ok) {
        return s->idx;
    }
    words = (uint32_t)(((s->up_w + 63) / 64) * ((s->up_h + 31) / 32)) * 2048u + 2048u;
    vram = calloc(words, 4);
    s->idx = malloc((size_t)s->tw * (size_t)s->th);
    if (vram == NULL || s->idx == NULL) {
        free(vram);
        free(s->idx);
        s->idx = NULL;
        return NULL;
    }
    for (y = 0; y < (uint32_t)s->up_h; y++) {
        for (x = 0; x < (uint32_t)s->up_w; x++) {
            uint32_t a = a32(bw, x, y);
            if (a < words) {
                vram[a] = rd32(m->d + s->img + ((size_t)y * (size_t)s->up_w + x) * 4);
            }
        }
    }
    for (y = 0; y < (uint32_t)s->th; y++) {
        for (x = 0; x < (uint32_t)s->tw; x++) {
            uint32_t a = a4(bw4, x, y);
            s->idx[(size_t)y * (size_t)s->tw + x] = (a >> 3) < words ? (uint8_t)((vram[a >> 3] >> ((a & 7) * 4)) & 15) : 0;
        }
    }
    free(vram);
    return s->idx;
}
/* writes indices `ix` (tw x th) and the palette into slot k of the file `out` (the same layout as m) */
static void slot_write(Model *m, int k, uint8_t *out, const uint8_t *ix, const uint8_t pal[64]) {
    Slot *s = &m->slot[k];
    uint32_t bw = (uint32_t)(s->up_w / 64 > 0 ? s->up_w / 64 : 1), bw4 = (uint32_t)(s->tw / 64 > 0 ? s->tw / 64 : 1), words, x, y;
    uint32_t *vram;
    words = (uint32_t)(((s->up_w + 63) / 64) * ((s->up_h + 31) / 32)) * 2048u + 2048u;
    vram = calloc(words, 4);
    if (vram == NULL) {
        return;
    }
    for (y = 0; y < (uint32_t)s->up_h; y++) { /* (the upload as it is first: words of the area that are not the texture stay) */
        for (x = 0; x < (uint32_t)s->up_w; x++) {
            uint32_t a = a32(bw, x, y);
            if (a < words) {
                vram[a] = rd32(out + s->img + ((size_t)y * (size_t)s->up_w + x) * 4);
            }
        }
    }
    for (y = 0; y < (uint32_t)s->th; y++) {
        for (x = 0; x < (uint32_t)s->tw; x++) {
            uint32_t a = a4(bw4, x, y);
            if ((a >> 3) < words) {
                vram[a >> 3] = (vram[a >> 3] & ~(15u << ((a & 7) * 4))) | (uint32_t)(ix[(size_t)y * (size_t)s->tw + x] & 15) << ((a & 7) * 4);
            }
        }
    }
    for (y = 0; y < (uint32_t)s->up_h; y++) {
        for (x = 0; x < (uint32_t)s->up_w; x++) {
            uint32_t a = a32(bw, x, y);
            if (a < words) {
                wr32(out + s->img + ((size_t)y * (size_t)s->up_w + x) * 4, vram[a]);
            }
        }
    }
    memcpy(out + s->pal, pal, 64);
    free(vram);
}
/* 1 when slot k shows exactly the picture `im` (its colours; the alpha the game sets by itself) */
static int slot_equals(Model *m, int k, const Img *im) {
    const Slot *s = &m->slot[k];
    const uint8_t *ix;
    size_t i;
    if (!s->ok || s->tw != im->w || s->th != im->h || (ix = slot_idx(m, k)) == NULL) {
        return 0;
    }
    for (i = 0; i < (size_t)s->tw * (size_t)s->th; i++) {
        if (memcmp(m->d + s->pal + ix[i] * 4, im->px + i * 4, 3) != 0) {
            return 0;
        }
    }
    return 1;
}
static int read_model(int id, uint8_t **d, size_t *n) {
    char rel[32];
    long s;
    snprintf(rel, sizeof(rel), "pzs3us1/%05d.bin", id - 1); /* (the character models: partition 1; the tool runs before the game has named its partitions) */
    s = Port_FileSize(rel);
    *d = NULL;
    *n = 0;
    if (s < 0x80 || s > MODEL_MAX || (*d = malloc((size_t)s)) == NULL) {
        return 0;
    }
    if (Port_FileReadAt(rel, 0, *d, (size_t)s) != (size_t)s) {
        free(*d);
        *d = NULL;
        return 0;
    }
    *n = (size_t)s;
    return 1;
}
static int file_id(int c, int k, int dmg) { return 0x590 + 10 * c + k + (dmg ? 4 : 0); }

/* ============================================================================================== quantization */
/* `im` to <= 16 colours: palette (RGBA, A = 0x80) and indices. A picture of 16 colours or fewer is exact; the
   index order follows `pref` (the slot's old indices) when every old index covers one colour, else the colours' first
   appearance. More colours: median cut (counted in the report). Returns the number of colours of the picture. */
static int quantize(const Img *im, const uint8_t *pref, uint8_t pal[64], uint8_t *ix) {
    size_t n = (size_t)im->w * (size_t)im->h, i;
    uint32_t col[16];
    int nc = 0, over = 0, k;
    for (i = 0; i < n && !over; i++) {
        uint32_t c = (uint32_t)im->px[i * 4] | (uint32_t)im->px[i * 4 + 1] << 8 | (uint32_t)im->px[i * 4 + 2] << 16;
        for (k = 0; k < nc && col[k] != c; k++) {
        }
        if (k == nc) {
            if (nc == 16) {
                over = 1;
                break;
            }
            col[nc++] = c;
        }
    }
    memset(pal, 0, 64);
    for (k = 0; k < 16; k++) {
        pal[k * 4 + 3] = 0x80;
    }
    if (!over) {
        int map[16], used[16] = {0}, byOld = pref != NULL;
        uint32_t oldc[16];
        int have[16] = {0};
        if (byOld) { /* the old index of every pixel covers one colour? */
            for (i = 0; i < n && byOld; i++) {
                uint32_t c = (uint32_t)im->px[i * 4] | (uint32_t)im->px[i * 4 + 1] << 8 | (uint32_t)im->px[i * 4 + 2] << 16;
                int o = pref[i] & 15;
                if (!have[o]) {
                    have[o] = 1;
                    oldc[o] = c;
                } else if (oldc[o] != c) {
                    byOld = 0;
                }
            }
        }
        if (byOld) {
            int next = 0;
            for (k = 0; k < 16; k++) {
                if (have[k]) {
                    pal[k * 4] = (uint8_t)oldc[k];
                    pal[k * 4 + 1] = (uint8_t)(oldc[k] >> 8);
                    pal[k * 4 + 2] = (uint8_t)(oldc[k] >> 16);
                }
            }
            (void)next;
            for (i = 0; i < n; i++) {
                ix[i] = pref[i] & 15;
            }
            return nc;
        }
        for (k = 0; k < nc; k++) {
            map[k] = k;
            used[k] = 1;
            pal[k * 4] = (uint8_t)col[k];
            pal[k * 4 + 1] = (uint8_t)(col[k] >> 8);
            pal[k * 4 + 2] = (uint8_t)(col[k] >> 16);
        }
        (void)used;
        for (i = 0; i < n; i++) {
            uint32_t c = (uint32_t)im->px[i * 4] | (uint32_t)im->px[i * 4 + 1] << 8 | (uint32_t)im->px[i * 4 + 2] << 16;
            for (k = 0; k < nc && col[k] != c; k++) {
            }
            ix[i] = (uint8_t)map[k < nc ? k : 0];
        }
        return nc;
    }
    {   /* median cut over the pixels (deterministic) */
        int box_lo[16], box_hi[16], nbox = 1, b2;
        uint32_t *v = malloc(n * sizeof(uint32_t));
        if (v == NULL) {
            return 0;
        }
        for (i = 0; i < n; i++) {
            v[i] = (uint32_t)im->px[i * 4] | (uint32_t)im->px[i * 4 + 1] << 8 | (uint32_t)im->px[i * 4 + 2] << 16;
        }
        box_lo[0] = 0;
        box_hi[0] = (int)n;
        while (nbox < 16) {
            int best = -1, bestR = 0, bestC = 0;
            for (b2 = 0; b2 < nbox; b2++) {
                int c;
                for (c = 0; c < 3; c++) {
                    int lo = 255, hi = 0, j;
                    for (j = box_lo[b2]; j < box_hi[b2]; j++) {
                        int x = (int)(v[j] >> (8 * c)) & 255;
                        lo = x < lo ? x : lo;
                        hi = x > hi ? x : hi;
                    }
                    if (box_hi[b2] - box_lo[b2] > 1 && hi - lo > bestR) {
                        bestR = hi - lo;
                        best = b2;
                        bestC = c;
                    }
                }
            }
            if (best < 0) {
                break;
            }
            {   /* sort the box by that channel (counting sort), split at the median */
                int cnt[256] = {0}, j, acc = 0, lo = box_lo[best], hi = box_hi[best];
                uint32_t *t = malloc((size_t)(hi - lo) * sizeof(uint32_t));
                if (t == NULL) {
                    break;
                }
                for (j = lo; j < hi; j++) {
                    cnt[(v[j] >> (8 * bestC)) & 255]++;
                }
                for (j = 0; j < 256; j++) {
                    int c = cnt[j];
                    cnt[j] = acc;
                    acc += c;
                }
                for (j = lo; j < hi; j++) {
                    t[cnt[(v[j] >> (8 * bestC)) & 255]++] = v[j];
                }
                memcpy(v + lo, t, (size_t)(hi - lo) * sizeof(uint32_t));
                free(t);
                box_lo[nbox] = (lo + hi) / 2;
                box_hi[nbox] = hi;
                box_hi[best] = (lo + hi) / 2;
                nbox++;
            }
        }
        for (b2 = 0; b2 < nbox; b2++) {
            uint64_t s[3] = {0, 0, 0};
            int j, cnt = box_hi[b2] - box_lo[b2];
            for (j = box_lo[b2]; j < box_hi[b2]; j++) {
                s[0] += v[j] & 255;
                s[1] += (v[j] >> 8) & 255;
                s[2] += (v[j] >> 16) & 255;
            }
            for (j = 0; j < 3; j++) {
                pal[b2 * 4 + j] = (uint8_t)(cnt ? (s[j] + (uint64_t)cnt / 2) / (uint64_t)cnt : 0);
            }
        }
        free(v);
        for (i = 0; i < n; i++) {
            int best = 0, bd = 1 << 30;
            for (b2 = 0; b2 < nbox; b2++) {
                int dr = im->px[i * 4] - pal[b2 * 4], dg = im->px[i * 4 + 1] - pal[b2 * 4 + 1], db = im->px[i * 4 + 2] - pal[b2 * 4 + 2];
                int dd = dr * dr + dg * dg + db * db;
                if (dd < bd) {
                    bd = dd;
                    best = b2;
                }
            }
            ix[i] = (uint8_t)best;
        }
        return 17;
    }
}

/* ============================================================================================================ glTF */
typedef struct Mat {
    char name[64];
    int texNo;     /* the NN of "tNN_..." (-1 none) */
    char png[260]; /* its picture's file, or "" (embedded: pngD) */
    const uint8_t *pngD;
    size_t pngN;
    Img img;
    int hasImg;
    int exactSlot; /* the disc's slot that shows it exactly, -1 none */
    int slot;      /* the slot it ends up in, -1 none */
    int nBatches;
} Mat;
typedef struct Gltf {
    J j;
    const uint8_t *bin;
    size_t binN;
    char name[260];
} Gltf;
static Mat sMat[MATS_MAX];
static int sNMat;

/* accessor `i` as floats (count x comp), NULL if it is not one this tool reads */
static float *accessor(Gltf *g, int i, int want, int *count) {
    J *a = jat(jget(&g->j, "accessors"), i), *bv;
    int comp, ct = jint(jget(a, "componentType"), 0), cnt = jint(jget(a, "count"), -1), k, c;
    const char *type = jtxt(jget(a, "type"));
    size_t base, stride, need;
    float *out;
    if (a == NULL || type == NULL || ct != 5126 || cnt < 0 || cnt > 1000000) {
        return NULL;
    }
    comp = strcmp(type, "VEC2") == 0 ? 2 : strcmp(type, "VEC3") == 0 ? 3 : strcmp(type, "VEC4") == 0 ? 4 : strcmp(type, "SCALAR") == 0 ? 1 : 0;
    if (comp != want) {
        return NULL;
    }
    bv = jat(jget(&g->j, "bufferViews"), jint(jget(a, "bufferView"), -1));
    if (bv == NULL || jint(jget(bv, "buffer"), 0) != 0 || g->bin == NULL) {
        return NULL;
    }
    base = (size_t)jint(jget(bv, "byteOffset"), 0) + (size_t)jint(jget(a, "byteOffset"), 0);
    stride = (size_t)jint(jget(bv, "byteStride"), 0);
    if (stride == 0) {
        stride = (size_t)comp * 4;
    }
    need = cnt ? base + stride * (size_t)(cnt - 1) + (size_t)comp * 4 : base;
    if (need > g->binN || need > (size_t)jint(jget(bv, "byteOffset"), 0) + (size_t)jint(jget(bv, "byteLength"), 0)) {
        return NULL;
    }
    out = malloc(sizeof(float) * (size_t)(cnt ? cnt : 1) * (size_t)comp);
    if (out == NULL) {
        return NULL;
    }
    for (k = 0; k < cnt; k++) {
        for (c = 0; c < comp; c++) {
            out[k * comp + c] = rdf(g->bin + base + stride * (size_t)k + (size_t)c * 4);
        }
    }
    *count = cnt;
    return out;
}

/* =========================================================================================================== result */
static char sReason[512];
static int fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(sReason, sizeof(sReason), fmt, ap);
    va_end(ap);
    return 0;
}

/* the .pak path: the disc's file `d` with only the drawn bytes of the .pak `s` */
static int from_pak(const uint8_t *d, size_t dn, const uint8_t *s, size_t sn, uint8_t *out) {
    unsigned char *mask = malloc(dn);
    char why[300];
    const char *w;
    uint32_t N, k;
    size_t o, l, so, sl, i, heads = 0, hdr = 0;
    int texT = 0, tex0 = 0, uv = 0, face = 0, other[5] = {0, 0, 0, 0, 0};
    if (mask == NULL) {
        return fail("sin memoria");
    }
    if ((w = Port_Skin_DrawnMask(d, dn, mask, why, sizeof(why))) != NULL) {
        free(mask);
        return fail("el modelo del disco no se puede leer: %s", w);
    }
    memcpy(out, d, dn);
    N = rd32(d);
    if (sn < 16 || rd32(s) != N) {
        free(mask);
        return fail("el .pak no tiene la misma lista de partes que el modelo del disco (no es un modelo de este personaje o esta danado)");
    }
    for (k = 1; k <= N; k++) {
        int dk = ent(d, dn, k, &o, &l), sk = ent(s, sn, k, &so, &sl);
        if (!dk) {
            continue;
        }
        if (!sk) {
            free(mask);
            return fail("el .pak esta cortado o danado (la parte 0x%02X no entra en el archivo)", (unsigned)k);
        }
        if (k == 3 || (k >= 4 && k <= 0x11)) {
            /* a drawn part: same length, the drawn bytes taken, the rest must be the disc's (geometry) except the node
               heads / boxes and the header, which are left out (counted) */
            size_t rb = 0, rn = 0;
            int r, last = 0;
            if (l == 0) {
                continue;
            }
            if (sl != l) {
                int texPart = mask[o] == PORT_SKIN_A_TEXTURE;
                free(mask);
                if (texPart) {
                    return fail("las texturas del .pak (parte 0x%02X) tienen otro tamano que las del disco: no se puede normalizar", (unsigned)k);
                }
                return fail("esta skin cambia la geometria del personaje (la parte 0x%02X tiene otro largo): no se puede normalizar", (unsigned)k);
            }
            if (k == 3) {
                rb = rd32(d + o + 0x6C);
            }
            for (i = 0; i < l; i++) {
                uint8_t a = d[o + i], b = s[so + i];
                int kind = mask[o + i], head = 0;
                if (a == b) {
                    continue;
                }
                if (k == 3 && kind == PORT_SKIN_A_LIGHT) { /* (part skincel13) the frontal light flag: only its bit 0 */
                    out[o + i] = (uint8_t)((a & ~1u) | (b & 1u));
                    if ((a ^ b) & ~1u) {
                        hdr++;
                    }
                    continue;
                }
                if (k == 3) {
                    if (i < 0x70 && kind == PORT_SKIN_A_NO) {
                        if (i >= 0x4D) {
                            free(mask);
                            return fail("la cabecera de la malla del .pak cambia los rangos / lugares de las texturas: no se puede normalizar");
                        }
                        hdr++;
                        continue;
                    }
                    /* inside a node record's first 0x60 bytes (node, bounds box)? */
                    for (r = 0, rn = rd32(d + o + 0x6C), last = 0; r < 4096 && !last; r++) {
                        int32_t next = (int32_t)rd32(d + o + rn);
                        last = (rd32(d + o + rn + 4) >> 16) != 0;
                        if (i >= rn && i < rn + 0x60) {
                            head = 1;
                            break;
                        }
                        if (i < rn || next <= 0) {
                            break;
                        }
                        rn += (size_t)next;
                    }
                }
                if (kind == PORT_SKIN_A_NO) {
                    if (head) {
                        heads++;
                        continue;
                    }
                    free(mask);
                    return fail("esta skin cambia la geometria del personaje (posiciones, pesos, normales o la estructura de las tiras en la parte 0x%02X): no se puede normalizar", (unsigned)k);
                }
                out[o + i] = b;
            }
            (void)rb;
        } else if (sl != l || memcmp(d + o, s + so, l) != 0) {
            other[k == 2 ? 0 : k == 0x2C ? 1 : (k >= 0x2D && k <= 0x34) ? 2 : k >= 0x35 ? 3 : 4]++;
        }
    }
    for (i = 0; i < dn; i += 4) { /* what was taken, counted by kind */
        if (memcmp(out + i, d + i, 4) != 0) {
            texT += mask[i] == PORT_SKIN_A_TEXTURE;
            tex0 += mask[i] == PORT_SKIN_A_TEX0;
            uv += mask[i] == PORT_SKIN_A_UV;
        }
    }
    ent(d, dn, 3, &o, &l);
    face = out[o + 0x4C] != d[o + 0x4C];
    say("SE CONSERVO de la skin:\n");
    say("  texturas: %d palabras de 32 bits cambiadas; palabras de textura (TEX0) de las tiras: %d; coordenadas UV: %d; textura de los ojos: %s\n", texT, tex0,
        uv, face ? "cambiada" : "igual");
    if ((out[o + 0x0F] ^ d[o + 0x0F]) & 1) { /* (part skincel13) */
        say("  luz del modelo: %s (byte 0x0F de la malla, bit 0)\n", (out[o + 0x0F] & 1) ? "frontal" : "lateral");
    }
    say("SE DESCARTO (se usa lo del disco):\n");
    say("  cajas / cabezas de nodo de la malla: %u bytes distintos%s\n", (unsigned)heads, heads ? " (no cambian como se ve)" : "");
    say("  cabecera de la malla (fuera del byte de los ojos): %u bytes distintos\n", (unsigned)hdr);
    say("  textos (0x2C): %s; nombres de tecnica (0x2D..0x34): %d partes distintas; pistas de labios: %d partes distintas\n", other[1] ? "distintos" : "iguales", other[2],
        other[3]);
    say("  volumenes de golpe (2): %s; otras partes (esqueleto, parametros, animaciones...): %d distintas\n", other[0] ? "distintos" : "iguales", other[4]);
    if (other[2] || other[3] || other[1]) {
        say("  (los textos, nombres de tecnica y labios del disco son los correctos para este juego: descartarlos no cambia como se ve)\n");
    }
    if (other[0] || other[4]) {
        WARN("la skin traia cambios en partes que no son de dibujo (%d); se descartaron: el personaje se mueve y pelea como el del disco\n", other[0] + other[4]);
    }
    free(mask);
    return 1;
}

/* ------------------------------------------------------------------------------------------------- the glTF path */
static int load_gltf(Gltf *g, PFile **chosen) {
    PFile *mapf = NULL, *pick = NULL;
    J mj;
    int k;
    memset(g, 0, sizeof(*g));
    for (k = 0; k < sNF; k++) { /* the map of the modder's tool: a .json with "objetos" */
        if (ends_with(sF[k].lname, ".json") && strstr((const char *)sF[k].d, "\"objetos\"") != NULL) {
            mapf = &sF[k];
            break;
        }
    }
    if (mapf != NULL && jparse((const char *)mapf->d, mapf->n, &mj)) {
        const char *ed = jtxt(jget(&mj, "editado"));
        if (ed != NULL) {
            pick = find_file(ed);
            if (pick == NULL) {
                say("  el mapa nombra el glTF editado \"%s\": no viene en el paquete\n", ed);
            }
        }
        jfree(&mj);
    }
    for (k = 0; pick == NULL && k < sNF; k++) {
        if (ends_with(sF[k].lname, ".gltf")) {
            pick = &sF[k];
        }
    }
    for (k = 0; pick == NULL && k < sNF; k++) {
        if (ends_with(sF[k].lname, ".glb") && strstr(sF[k].lname, "anterior") == NULL) {
            pick = &sF[k];
        }
    }
    for (k = 0; pick == NULL && k < sNF; k++) {
        if (ends_with(sF[k].lname, ".glb")) {
            pick = &sF[k];
        }
    }
    if (pick == NULL) {
        return fail("no hay ningun .gltf ni .glb en la entrada");
    }
    for (k = 0; k < sNF; k++) {
        if ((ends_with(sF[k].lname, ".gltf") || ends_with(sF[k].lname, ".glb")) && &sF[k] != pick) {
            say("  (no se usa: %s)\n", sF[k].name);
        }
        if (ends_with(sF[k].lname, ".pak")) { /* (the .pak the modder's tool made: not the input; the skin comes from the glTF) */
            say("  (no se usa: %s, el .pak que armo la herramienta del modder; la skin sale del glTF, sus PNG y el mapa)\n", sF[k].name);
        }
    }
    snprintf(g->name, sizeof(g->name), "%s", pick->name);
    *chosen = pick;
    if (ends_with(pick->lname, ".glb")) {
        uint32_t jl;
        if (pick->n < 28 || memcmp(pick->d, "glTF", 4) != 0 || (jl = rd32(pick->d + 12)) > pick->n - 20 || memcmp(pick->d + 16, "JSON", 4) != 0) {
            return fail("%s no es un .glb valido", pick->name);
        }
        {
            char *t = malloc(jl + 1);
            int ok;
            if (t == NULL) {
                return fail("sin memoria");
            }
            memcpy(t, pick->d + 20, jl);
            t[jl] = 0;
            ok = jparse(t, jl, &g->j);
            free(t);
            if (!ok) {
                return fail("%s: el JSON del .glb esta danado", pick->name);
            }
        }
        if (20 + (size_t)jl + 8 <= pick->n && memcmp(pick->d + 20 + jl + 4, "BIN", 3) == 0) {
            uint32_t bl = rd32(pick->d + 20 + jl);
            if (bl <= pick->n - 28 - jl) {
                g->bin = pick->d + 28 + jl;
                g->binN = bl;
            }
        }
    } else {
        const char *uri;
        if (!jparse((const char *)pick->d, pick->n, &g->j)) {
            return fail("%s: el JSON esta danado", pick->name);
        }
        uri = jtxt(jget(jat(jget(&g->j, "buffers"), 0), "uri"));
        if (uri != NULL && strncmp(uri, "data:", 5) != 0) {
            PFile *b = find_file(uri);
            if (b == NULL) {
                return fail("falta %s (los datos del glTF)", uri);
            }
            g->bin = b->d;
            g->binN = b->n;
        } else if (uri != NULL) {
            return fail("glTF con los datos dentro del texto (data:): esta version no lo lee; exportalo con un .bin aparte o como .glb");
        }
    }
    return 1;
}

/* the materials and their pictures */
static int load_materials(Gltf *g) {
    J *mats = jget(&g->j, "materials");
    int i;
    sNMat = 0;
    for (i = 0; mats != NULL && i < mats->n && i < MATS_MAX; i++) {
        J *m = &mats->kid[i];
        Mat *t = &sMat[sNMat++];
        const char *nm = jtxt(jget(m, "name"));
        int tex = jint(jget(jget(jget(m, "pbrMetallicRoughness"), "baseColorTexture"), "index"), -1);
        J *img = jat(jget(&g->j, "images"), jint(jget(jat(jget(&g->j, "textures"), tex), "source"), -1));
        memset(t, 0, sizeof(*t));
        snprintf(t->name, sizeof(t->name), "%s", nm ? nm : "");
        t->texNo = (nm && nm[0] == 't' && nm[1] >= '0' && nm[1] <= '9') ? atoi(nm + 1) : -1;
        t->exactSlot = t->slot = -1;
        if (img != NULL && jtxt(jget(img, "uri")) != NULL) {
            snprintf(t->png, sizeof(t->png), "%s", jtxt(jget(img, "uri")));
        } else if (img != NULL && jget(img, "bufferView") != NULL && g->bin != NULL) {
            J *bv = jat(jget(&g->j, "bufferViews"), jint(jget(img, "bufferView"), -1));
            size_t off = (size_t)jint(jget(bv, "byteOffset"), 0), len = (size_t)jint(jget(bv, "byteLength"), 0);
            if (bv != NULL && off + len <= g->binN) {
                t->pngD = g->bin + off;
                t->pngN = len;
            }
        } else if (t->texNo >= 0) { /* (a material without a picture: the map's convention, tex_NN.png) */
            snprintf(t->png, sizeof(t->png), "tex_%d.png", t->texNo);
        }
        if (t->png[0]) {
            PFile *f = find_file(t->png);
            if (f != NULL) {
                t->pngD = f->d;
                t->pngN = f->n;
            }
        }
        if (t->pngD != NULL) {
            const char *w = png_decode(t->pngD, t->pngN, &t->img);
            if (w != NULL) {
                return fail("la textura %s del material %s: %s", t->png[0] ? t->png : "(dentro del .glb)", t->name, w);
            }
            t->hasImg = 1;
        }
    }
    if (sNMat == 0) {
        return fail("el glTF no tiene materiales");
    }
    return 1;
}

/* which disc model: the one whose textures equal most of the package's pictures */
static int detect(int *id, int fixedId) {
    int c, k, best = -1, bestScore = 0, second = 0, i, candidates = 0;
    for (c = 0; c <= 160; c++) {
        for (k = 0; k < 8; k++) {
            int idd = file_id(c, k & 3, k >= 4), score = 0;
            uint8_t *d;
            size_t n;
            Model m;
            if (fixedId >= 0 && idd != fixedId) {
                continue;
            }
            if (!read_model(idd, &d, &n)) {
                continue;
            }
            if (model_read(&m, d, n)) {
                candidates++;
                for (i = 0; i < sNMat; i++) {
                    int s;
                    if (!sMat[i].hasImg) {
                        continue;
                    }
                    for (s = 0; s < m.nslot; s++) {
                        if (m.slot[s].ok && m.slot[s].tw == sMat[i].img.w && m.slot[s].th == sMat[i].img.h && slot_equals(&m, s, &sMat[i].img)) {
                            score++;
                            break;
                        }
                    }
                }
            }
            model_free(&m);
            free(d);
            if (score > bestScore) {
                second = bestScore;
                bestScore = score;
                best = idd;
            } else if (score == bestScore && score > 0) {
                second = score;
            }
        }
    }
    if (fixedId >= 0) {
        if (candidates == 0) {
            return fail("el modelo indicado (archivo %d) no esta en los datos del juego o no es un modelo de personaje", fixedId - 1);
        }
        *id = fixedId;
        return 1;
    }
    if (best < 0 || bestScore == 0) {
        return fail("no se pudo saber a que personaje / traje corresponde: ninguna textura del paquete es igual a una del disco (indicalo con BT3_SKIN_CHARA / BT3_SKIN_COSTUME)");
    }
    if (second == bestScore) {
        return fail("hay mas de un personaje / traje con las mismas texturas que el paquete: indicalo con BT3_SKIN_CHARA / BT3_SKIN_COSTUME");
    }
    *id = best;
    say("  modelo del disco: archivo pzs3us1/%05d.bin (personaje %d, traje %d%s), elegido porque %d texturas del paquete son iguales a las suyas\n", best - 1,
        (best - 0x590) / 10, (best - 0x590) % 10 & 3, (best - 0x590) % 10 >= 4 ? ", ropa rota" : "", bestScore);
    return 1;
}

/* strips -> material: the map's refs per object, else by UV */
static void assign_batches(Gltf *g, Model *m, int *bmat, J *mapj) {
    J *meshes = jget(&g->j, "meshes"), *objs = jget(mapj, "objetos");
    int i, k, viaRefs = 0, viaUv = 0, conflicts = 0;
    for (i = 0; i < m->nb; i++) {
        bmat[i] = -1;
    }
    for (k = 0; meshes != NULL && k < meshes->n; k++) {
        J *me = &meshes->kid[k], *prims = jget(me, "primitives"), *ob = NULL;
        const char *nm = jtxt(jget(me, "name"));
        int p, single = -1, mixed = 0;
        for (p = 0; prims != NULL && p < prims->n; p++) {
            int mt = jint(jget(&prims->kid[p], "material"), -1);
            if (single == -1) {
                single = mt;
            } else if (single != mt) {
                mixed = 1;
            }
        }
        for (p = 0; nm != NULL && objs != NULL && p < objs->n; p++) {
            const char *on = jtxt(jget(&objs->kid[p], "nombre"));
            if (on != NULL && strcmp(on, nm) == 0) {
                ob = &objs->kid[p];
            }
        }
        if (ob != NULL && !mixed && single >= 0 && single < sNMat) { /* every strip of the object: that material */
            J *refs = jget(ob, "refs");
            int r;
            for (r = 0; refs != NULL && r < refs->n; r++) {
                int rec = jint(jat(&refs->kid[r], 0), -1), nb = jint(jat(&refs->kid[r], 1), -1), b;
                for (b = 0; b < m->nb; b++) {
                    if (m->b[b].rec == rec && m->b[b].nb == nb) {
                        if (bmat[b] >= 0 && bmat[b] != single) {
                            conflicts++;
                        }
                        bmat[b] = single;
                        viaRefs++;
                    }
                }
            }
            continue;
        }
        for (p = 0; prims != NULL && p < prims->n; p++) { /* by UV: a strip whose vertices' UV are this primitive's */
            J *pr = &prims->kid[p];
            int mt = jint(jget(pr, "material"), -1), cnt = 0, b;
            float *uv = accessor(g, jint(jget(jget(pr, "attributes"), "TEXCOORD_0"), -1), 2, &cnt);
            if (uv == NULL || mt < 0 || mt >= sNMat) {
                free(uv);
                continue;
            }
            for (b = 0; b < m->nb; b++) {
                int v, hit = 0;
                if (bmat[b] >= 0 && viaRefs) {
                    continue;
                }
                for (v = 0; v < m->b[b].nv && hit * 2 <= m->b[b].nv; v++) {
                    float s = rdf(m->d + m->b[b].st[v]), t = rdf(m->d + m->b[b].st[v] + 4) + 1.0f;
                    int q;
                    for (q = 0; q < cnt; q++) {
                        if (fabsf(uv[q * 2] - s) < 1e-5f && fabsf(uv[q * 2 + 1] - t) < 1e-5f) {
                            hit++;
                            break;
                        }
                    }
                }
                if (m->b[b].nv > 0 && hit * 2 > m->b[b].nv && bmat[b] < 0) {
                    bmat[b] = mt;
                    viaUv++;
                }
            }
            free(uv);
        }
    }
    say("  tiras: %d con su material por el mapa del modder, %d por sus UV, %d sin material del glTF (quedan como en el disco)\n", viaRefs, viaUv,
        m->nb - viaRefs - viaUv < 0 ? 0 : m->nb - viaRefs - viaUv);
    if (conflicts) {
        WARN("%d tiras aparecen en dos objetos con materiales distintos (se usa el ultimo)\n", conflicts);
    }
}

/* the glTF's geometry and UV against the export (the map's vertices), when the map comes */
static void check_geometry(Gltf *g, J *mapj) {
    J *meshes = jget(&g->j, "meshes"), *objs = jget(mapj, "objetos");
    int k, moved = 0, uvd = 0, recount = 0, compared = 0, face = 0;
    if (objs == NULL) {
        say("  sin mapa del modder: la geometria y las UV del glTF no se comparan (se usan las del disco)\n");
        return;
    }
    for (k = 0; meshes != NULL && k < meshes->n; k++) {
        J *me = &meshes->kid[k], *ob = NULL, *verts;
        const char *nm = jtxt(jget(me, "name"));
        int p;
        for (p = 0; nm != NULL && p < objs->n; p++) {
            const char *on = jtxt(jget(&objs->kid[p], "nombre"));
            if (on != NULL && strcmp(on, nm) == 0) {
                ob = &objs->kid[p];
            }
        }
        verts = jget(ob, "verts");
        if (verts == NULL) {
            continue;
        }
        {
            J *pr = jat(jget(me, "primitives"), 0);
            int cp = 0, cu = 0, v;
            float *pos = accessor(g, jint(jget(jget(pr, "attributes"), "POSITION"), -1), 3, &cp);
            float *uv = accessor(g, jint(jget(jget(pr, "attributes"), "TEXCOORD_0"), -1), 2, &cu);
            if (pos == NULL || uv == NULL || jget(me, "primitives")->n != 1 || cp != verts->n || cu != verts->n) {
                if (jint(jat(jat(jget(ob, "refs"), 0), 0), 0) >= 200) {
                    face++; /* (the mouth / eye meshes of entries 4..0x11: the map numbers them 200 + the entry; not compared) */
                } else {
                    recount++;
                }
            } else {
                for (v = 0; v < cp; v++) {
                    J *vv = &verts->kid[v];
                    compared++;
                    if (fabs(pos[v * 3] - jnum(jat(vv, 0))) > 1e-3 || fabs(pos[v * 3 + 1] - jnum(jat(vv, 1))) > 1e-3 || fabs(pos[v * 3 + 2] - jnum(jat(vv, 2))) > 1e-3) {
                        moved++;
                    }
                    if (fabs(uv[v * 2] - jnum(jat(vv, 3))) > 1e-4 || fabs(uv[v * 2 + 1] - (jnum(jat(vv, 4)) + 1.0)) > 1e-4) {
                        uvd++;
                    }
                }
            }
            free(pos);
            free(uv);
        }
    }
    say("  geometria: %d vertices comparados con los exportados por el modder\n", compared);
    if (moved) {
        WARN("el glTF mueve %d vertices: la geometria del personaje no se puede cambiar con una skin; se usa la del disco\n", moved);
    }
    if (uvd) {
        WARN("el glTF cambia las UV de %d vertices: esta version no las toma (se usan las del disco): esas partes se veran con el mapeo original\n", uvd);
    }
    if (face) {
        say("  %d objetos de boca / ojos: su geometria y UV no se comparan (se usan las del disco)\n", face);
    }
    if (recount) {
        WARN("%d objetos del glTF tienen otra cantidad de vertices o varias partes (reexportados): su geometria y UV no se comparan ni se toman\n", recount);
    }
}

static int from_gltf(Gltf *g, Model *m, uint8_t *out, J *mapj) {
    int *bmat = malloc(sizeof(int) * (size_t)(m->nb ? m->nb : 1)), i, s, changedTex = 0, retex = 0, keepOld = 0, reduced = 0;
    int slotTaken[SLOTS_MAX];
    if (bmat == NULL) {
        return fail("sin memoria");
    }
    memcpy(out, m->d, m->n);
    memset(slotTaken, 0, sizeof(slotTaken));
    /* 1. pictures that are a disc texture as it is */
    for (i = 0; i < sNMat; i++) {
        if (!sMat[i].hasImg) {
            continue;
        }
        for (s = 0; s < m->nslot; s++) {
            if (slot_equals(m, s, &sMat[i].img)) {
                sMat[i].exactSlot = sMat[i].slot = s;
                slotTaken[s] = 1;
                break;
            }
        }
    }
    assign_batches(g, m, bmat, mapj);
    /* 2. the edited pictures: into the place their strips use, or a free one of the same size */
    for (i = 0; i < sNMat; i++) {
        int votes[SLOTS_MAX] = {0}, b, pick = -1;
        Mat *t = &sMat[i];
        if (!t->hasImg || t->exactSlot >= 0) {
            continue;
        }
        for (b = 0; b < m->nb; b++) {
            if (bmat[b] == i && m->b[b].slot >= 0) {
                votes[m->b[b].slot]++;
            }
        }
        for (s = 0; s < m->nslot; s++) {
            if (votes[s] && !slotTaken[s] && m->slot[s].ok && m->slot[s].tw == t->img.w && m->slot[s].th == t->img.h && (pick < 0 || votes[s] > votes[pick])) {
                pick = s;
            }
        }
        for (s = 0; pick < 0 && s < m->nslot; s++) {
            int usedByOthers = 0;
            if (slotTaken[s] || !m->slot[s].ok || m->slot[s].tw != t->img.w || m->slot[s].th != t->img.h) {
                continue;
            }
            for (b = 0; b < m->nb; b++) {
                usedByOthers |= m->b[b].slot == s && bmat[b] != i && bmat[b] >= 0;
            }
            if (!usedByOthers) {
                pick = s;
            }
        }
        if (pick < 0) {
            int any = 0;
            for (b = 0; b < m->nb; b++) {
                any |= bmat[b] == i;
            }
            if (!any) {
                say("  (la textura %s del material %s no la usa ninguna tira: se ignora)\n", t->png[0] ? t->png : "(dentro del .glb)", t->name);
                continue;
            }
            free(bmat);
            return fail("la textura editada %s (%dx%d) no entra: el modelo del disco no tiene un lugar libre del mismo tamano (una skin no puede agregar texturas "
                        "ni cambiar su tamano)",
                        t->png[0] ? t->png : t->name, t->img.w, t->img.h);
        }
        t->slot = pick;
        slotTaken[pick] = 1;
        {
            uint8_t pal[64], *ix = malloc((size_t)t->img.w * (size_t)t->img.h);
            int nc;
            if (ix == NULL) {
                free(bmat);
                return fail("sin memoria");
            }
            nc = quantize(&t->img, slot_idx(m, pick), pal, ix);
            if (nc > 16) {
                reduced++;
                WARN("la textura %s tiene mas de 16 colores: se redujo a 16 (el juego usa 16 por textura); puede verse algo distinta\n", t->png);
            }
            slot_write(m, pick, out, ix, pal);
            free(ix);
            changedTex++;
            say("  textura editada %s (%dx%d, %d colores) -> lugar %d del modelo\n", t->png[0] ? t->png : "(dentro del .glb)", t->img.w, t->img.h, nc > 16 ? 16 : nc,
                pick);
        }
    }
    /* 3. strips whose material is on another place: that place's TEX0 values */
    for (i = 0; i < m->nb; i++) {
        int mt = bmat[i], to;
        if (mt < 0 || (to = sMat[mt].slot) < 0 || to == m->b[i].slot) {
            if (mt >= 0 && sMat[mt].slot < 0 && sMat[mt].hasImg) {
                keepOld++;
            }
            continue;
        }
        {
            int tmpl = -1, b;
            uint32_t lo, hi;
            for (b = 0; b < m->nb; b++) {
                if (m->b[b].slot == to) {
                    tmpl = b;
                    break;
                }
            }
            lo = rd32(m->d + (tmpl >= 0 ? m->b[tmpl].tex0 : m->b[i].tex0));
            hi = rd32(m->d + (tmpl >= 0 ? m->b[tmpl].tex0 : m->b[i].tex0) + 4);
            if (tmpl < 0) { /* (no strip of the disc uses that place: its values made from the place) */
                const Slot *sl = &m->slot[to];
                uint32_t tw = 0, th = 0, tbw = (uint32_t)(sl->tw / 64);
                while ((1 << tw) < sl->tw) {
                    tw++;
                }
                while ((1 << th) < sl->th) {
                    th++;
                }
                lo = (lo & ~0x3FFFu & ~(0x3Fu << 14) & ~(0xFu << 26) & ~(3u << 30)) | (sl->tOfs & 0x3FFF) | tbw << 14 | tw << 26 | (th & 3) << 30;
                hi = (hi & ~3u & ~(0x3FFFu << 5)) | (th >> 2) | (sl->cOfs & 0x3FFF) << 5;
            }
            wr32(out + m->b[i].tex0, lo);
            wr32(out + m->b[i].tex0 + 4, hi);
            retex++;
        }
    }
    say("SE CONSERVO de la skin:\n");
    for (i = 0; i < sNMat; i++) {
        int n = 0, b;
        for (b = 0; b < m->nb; b++) {
            n += bmat[b] == i;
        }
        say("  material %-12s textura %-12s %-26s tiras %d\n", sMat[i].name, sMat[i].png[0] ? sMat[i].png : (sMat[i].hasImg ? "(en el .glb)" : "(ninguna)"),
            !sMat[i].hasImg ? "sin imagen" : sMat[i].exactSlot >= 0 ? "igual a la del disco" : sMat[i].slot >= 0 ? "EDITADA (tomada)" : "sin lugar", n);
    }
    say("  texturas editadas puestas: %d; tiras que cambian de textura: %d\n", changedTex, retex);
    if (keepOld) {
        WARN("%d tiras usan una textura editada que no se pudo poner: quedan con la del disco\n", keepOld);
    }
    (void)reduced;
    free(bmat);
    return 1;
}

/* ===================================================================================== the style (part skincel13) */
/* The "anime / cel" style (tagteam_pc_port/PARTE_reconskins13.md, F2.6): the game draws each material, then SUBTRACTS
   its shading ramp (ALPHA_2 = Cd - Cs; the ramp = the 256-colour CLUT of the second pass, TEX0_2) chosen by the light.
   A style rebuilds, from the skin's own colours, the ramps of the texture entry 0x0C (16x16 32-bit textures without a
   palette; the entry's other bytes stay) and, optionally, the material's glow byte (+0x2D of its record, the alpha the
   object glow reads) and a brighter base. Only image data and table bytes change: what plat_skin.c's check allows.
   Rules from the BT4 ISO measurements, tuned to the owner's captures (variant D of the in-game test):
     cel_dueno: indices 0..31 deep shadow (value x0.50, saturation +0.22, hue -14 / +12 deg), 32..127 shadow (x0.62,
                +0.15, -10 / +8 deg), 128..255 no shading; cel: 0..47 / 48..159 / 160..255 with x0.55 / x0.72.
     warm hues (< 70 or > 300 deg) go towards red, cool ones (150..300) towards violet, the rest +6 deg; whites and greys
     (saturation < 0.12) go to a blue grey (215 deg, saturation 0.18 / 0.26). The ramp holds base - shadow.
   A ramp that is all zero on the disc (an unshaded material) stays zero; a ramp that is already "cel" on the disc (at
   least 60 % of the light range unshaded and at most 2 tones: the Super Saiyan forms) is left as it is unless forced.
   Default "disco": nothing changes (the bytes and the sha256 of every skin made before stay the same). */
typedef struct Style {
    int shade;   /* 0 disco, 1 cel, 2 cel_dueno */
    int glow;    /* -1 none, else the byte for materials whose disc value is 0 */
    int bright;  /* 0..10: % added to the value of the base colours */
    int satur;   /* 0..50: % added to the saturation of the base colours (the owner's "B+": closer to BT4's colours) */
    int forceCel;
    int lateral; /* (part skincel13) BT3_SKIN_LUZ=lateral: the model's frontal light flag cleared (BT4's soft Super Saiyans) */
} Style;

static void rgb2hsv(const uint8_t c[3], double *h, double *s, double *v) {
    double r = c[0] / 255.0, g = c[1] / 255.0, b = c[2] / 255.0, mx = r > g ? (r > b ? r : b) : (g > b ? g : b),
           mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    *v = mx;
    *s = mx > 0 ? d / mx : 0;
    if (d <= 0) {
        *h = 0;
    } else if (mx == r) {
        double x = (g - b) / d;
        *h = (x < 0 ? x + 6.0 : x) / 6.0;
    } else if (mx == g) {
        *h = ((b - r) / d + 2.0) / 6.0;
    } else {
        *h = ((r - g) / d + 4.0) / 6.0;
    }
    if (*h < 0) {
        *h += 1.0;
    }
}
static int cl255(double x) {
    int v = x <= 0 ? 0 : (int)(x * 255.0 + 0.5); /* (no libm calls here: plain arithmetic only) */
    return v < 0 ? 0 : v > 255 ? 255 : v;
}
static void hsv2rgb(double h, double s, double v, uint8_t out[3]) {
    double f, p, q, t, r, g, b;
    int i;
    h -= (int)h;
    if (h < 0) {
        h += 1.0;
    }
    i = (int)(h * 6.0);
    f = h * 6.0 - i;
    p = v * (1 - s);
    q = v * (1 - s * f);
    t = v * (1 - s * (1 - f));
    switch (i % 6) {
    case 0: r = v, g = t, b = p; break;
    case 1: r = q, g = v, b = p; break;
    case 2: r = p, g = v, b = t; break;
    case 3: r = p, g = q, b = v; break;
    case 4: r = t, g = p, b = v; break;
    default: r = v, g = p, b = q; break;
    }
    out[0] = (uint8_t)cl255(r);
    out[1] = (uint8_t)cl255(g);
    out[2] = (uint8_t)cl255(b);
}
static void style_shadow(const uint8_t C[3], int deep, int dueno, uint8_t S[3]) {
    double h, s, v, deg, h2, s2;
    rgb2hsv(C, &h, &s, &v);
    if (s < 0.12) {
        h2 = 215.0 / 360.0;
        s2 = 0.18 + (deep ? 0.08 : 0);
    } else {
        deg = h * 360.0;
        if (deg < 70 || deg > 300) {
            deg -= deep ? 14 : 10;
            if (deg < 0) {
                deg += 360.0;
            }
        } else if (deg > 150) {
            deg += deep ? 12 : 8;
        } else {
            deg += 6;
        }
        h2 = deg / 360.0;
        s2 = s + (deep ? 0.22 : 0.15);
        if (s2 > 1) {
            s2 = 1;
        }
    }
    hsv2rgb(h2, s2, v * (dueno ? (deep ? 0.50 : 0.62) : (deep ? 0.55 : 0.72)), S);
}
static int ramp_pos(int e) { return (e & 0xE7) | ((e & 8) << 1) | ((e & 16) >> 1); } /* the GS order of a 256-colour CLUT */

/* Applies the style to `out` (a model file the layout of m, the disc's). Returns 0 on a file it cannot read (then nothing
   is changed). */
/* ======================================================================= the lateral light, BT4-like (part skincel13) */
/* The rules of tagteam_pc_port/GUIA_TEXTURAS_SKINS.md 11-13 (owner approved 2026-12-04; was bt4look.py): derived
   from BT4 Beta-8's own soft Super Saiyans (base colour -> shadow / deep shadow per kind of material), no BT4 data.
   The float steps are Python's colorsys / round() step by step, so the bytes are the Python recipe's. */
static double py_mod1(double x) { /* (x % 1.0) for |x| < 1 */
    return x < 0 ? x + 1.0 : x;
}
static double py_mod360(double x) { /* (x % 360) for -360 < x < 720 */
    if (x >= 360.0) {
        x -= 360.0;
    }
    if (x < 0) {
        x += 360.0;
    }
    return x;
}
static int py_round255(double x) { /* int(round(x * 255)), round half to even, x in [0, 1] */
    #pragma clang fp contract(off) /* (no fused multiply-add: the bytes must be the Python recipe's) */
    double y = x * 255.0, fl = (double)(int)y, f = y - fl;
    int r = (int)fl;
    if (f > 0.5 || (f == 0.5 && (r & 1))) {
        r++;
    }
    return (int)r;
}
static void py_rgb2hsv(const uint8_t c[3], double *h, double *s, double *v) { /* colorsys.rgb_to_hsv(c / 255) */
    #pragma clang fp contract(off) /* (no fused multiply-add: the bytes must be the Python recipe's) */
    double r = c[0] / 255.0, g = c[1] / 255.0, b = c[2] / 255.0, mx = r, mn = r, rc, gc, bc;
    if (g > mx) mx = g;
    if (b > mx) mx = b;
    if (g < mn) mn = g;
    if (b < mn) mn = b;
    *v = mx;
    if (mn == mx) {
        *h = 0.0;
        *s = 0.0;
        return;
    }
    *s = (mx - mn) / mx;
    rc = (mx - r) / (mx - mn);
    gc = (mx - g) / (mx - mn);
    bc = (mx - b) / (mx - mn);
    if (r == mx) {
        *h = bc - gc;
    } else if (g == mx) {
        *h = 2.0 + rc - bc;
    } else {
        *h = 4.0 + gc - rc;
    }
    *h = py_mod1(*h / 6.0);
}
static void py_rgb(double hdeg, double s, double v, uint8_t out[3]) { /* bt4look.py rgb(): hsv_to_rgb((h % 360) / 360, clamp s, clamp v) */
    #pragma clang fp contract(off) /* (no fused multiply-add: the bytes must be the Python recipe's) */
    double h = py_mod360(hdeg) / 360.0, f, p, q, t, rr, gg, bb;
    int i;
    s = s < 0 ? 0 : s > 1 ? 1 : s;
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    if (s == 0.0) {
        rr = gg = bb = v;
    } else {
        i = (int)(h * 6.0);
        f = (h * 6.0) - i;
        p = v * (1.0 - s);
        q = v * (1.0 - s * f);
        t = v * (1.0 - s * (1.0 - f));
        switch (i % 6) {
        case 0: rr = v; gg = t; bb = p; break;
        case 1: rr = q; gg = v; bb = p; break;
        case 2: rr = p; gg = v; bb = t; break;
        case 3: rr = p; gg = q; bb = v; break;
        case 4: rr = t; gg = p; bb = v; break;
        default: rr = v; gg = p; bb = q; break;
        }
    }
    out[0] = (uint8_t)py_round255(rr);
    out[1] = (uint8_t)py_round255(gg);
    out[2] = (uint8_t)py_round255(bb);
}
/* a record of a texture table: its palette's 16 colours (file offset), 0 when it has none / is not a 4-bit material */
static size_t tex_pal16(const uint8_t *d, size_t o, size_t len, const uint8_t *rec, int needMat) {
    size_t cpo = (size_t)rd32(rec + 4) * 4, cps = rd32(rec + 12), img, imgN;
    uint64_t trx, tex0 = (uint64_t)rd32(rec + 0x30) | (uint64_t)rd32(rec + 0x34) << 32;
    if (cpo == 0 || cpo + cps > len || !packet_image(d, o + cpo, o + cpo + cps, &trx, &img, &imgN) || imgN < 64) {
        return 0;
    }
    if (needMat && ((tex0 >> 20) & 63) != 0x14) {
        return 0;
    }
    return img;
}
typedef struct { uint32_t cb; long n; } CbCount;
static void bt4_shadows(const uint8_t C[3], int hair, int green, uint8_t S1[3], uint8_t S2[3]) {
    #pragma clang fp contract(off) /* (no fused multiply-add: the bytes must be the Python recipe's) */
    double h, s, v, hd;
    py_rgb2hsv(C, &h, &s, &v);
    hd = h * 360;
    if (hair && green) { py_rgb(hd + 11, 0.83, v * 0.83, S1); py_rgb(hd + 32, 0.72, v * 0.71, S2); return; }
    if (hair) { py_rgb(hd - 18, 0.75, v * 0.85, S1); py_rgb(hd - 20, 0.90, v * 0.78, S2); return; }
    if (v > 0.75 && (s < 0.12 || (s < 0.25 && hd >= 180 && hd <= 260)) && getenv("BT3_SKIN_SOMBRA_BLANCO") != NULL && strcmp(getenv("BT3_SKIN_SOMBRA_BLANCO"), "gris") == 0) {
        /* (owner 2026-12-04, Broly SSJ's white trousers, a bluish white #d4e0f6 that took the BLUE rule: 'prefiero que sea un gris
           oscuro las sombras') WHITES only (v > .75: s < .12, or bluish s < .25 hue 180..260; not the skin, not greys or blacks): neutral dark grey */
        py_rgb(220, 0.04, v * 0.60, S1);
        py_rgb(220, 0.05, v * 0.42, S2);
        return;
    }
    if (s < 0.12) { py_rgb(220, 0.22, v * 0.72, S1); py_rgb(220, 0.32, v * 0.50, S2); return; }
    if (15 <= hd && hd <= 40 && s <= 0.45) { py_rgb(hd - 14, s + 0.25, v * 0.78, S1); py_rgb(hd - 17, s + 0.33, v * 0.70, S2); return; }
    if (30 <= hd && hd <= 65) { py_rgb(hd - 28, 0.66, v * 0.67, S1); py_rgb(hd - 32, 0.67, v * 0.40, S2); return; }
    if (190 <= hd && hd <= 290) { py_rgb(hd + 12, 1.0, v * 0.57, S1); py_rgb(hd + 15, 1.0, v * 0.35, S2); return; }
    if ((hd < 15 || hd > 330) && s > 0.45) { py_rgb(hd, 1.0, v * 0.45, S1); py_rgb(hd, 1.0, v * 0.30, S2); return; }
    py_rgb(hd - 10, s + 0.2, v * 0.65, S1);
    py_rgb(hd - 12, s + 0.3, v * 0.45, S2);
}
static int bt4_look(uint8_t *out, size_t n) {
    #pragma clang fp contract(off)
    size_t o, len, eo, palOf[SLOTS_MAX];
    uint32_t cnt, k, cbpOf[SLOTS_MAX];
    int isMat[SLOTS_MAX], inUse[SLOTS_MAX], hair[SLOTS_MAX], nh = 0, green = 0, i, j, nramps = 0, nglow = 0;
    CbCount cbs[SLOTS_MAX][32];
    int ncb[SLOTS_MAX];
    long nodeAll[SLOTS_MAX], nodeHair[SLOTS_MAX];
    Model mo;
    struct { int set, hair, mat; long area; uint8_t C[3]; } own[SLOTS_MAX];
    /* (owner 2026-12-04, Vegeta SSJ / Vegeta 2nd form SSJ: 'la piel palida, deberia ser un poco rosa') BT3_SKIN_PIEL=rosada:
       the light skin tones hue -18 and saturation x .85 instead of -13 / x .6 */
    const char *pielEnv = getenv("BT3_SKIN_PIEL");
    int rosa = pielEnv != NULL && strcmp(pielEnv, "rosada") == 0;
    /* (owner 2026-12-04, 2nd round: Vegeta SSJ / Vegeta 2nd form SSJ still 'palida' / 'amarilla') BT3_SKIN_PIEL=rosa2: the lit
       skin at value 1 clipped red at 255 and the material glow pushed only green / blue up (rendered cream-yellow): the
       light skin tones hue -20, saturation x .87, value x .94 (2nd try; -22 / x1.15 / x.89 looked "demasiado roja"), so the lit skin renders peach-pink */
    int rosa2 = pielEnv != NULL && strcmp(pielEnv, "rosa2") == 0;
    double skH = rosa2 ? 20.0 : rosa ? 18.0 : 13.0, skS = rosa2 ? 0.87 : rosa ? 0.85 : 0.6, skV = rosa2 ? 0.94 : 1.0;

    if (!ent(out, n, 0xC, &o, &len) || len < 16) {
        return 0;
    }
    cnt = rd32(out + o);
    eo = (size_t)rd32(out + o + 4) * 4;
    if (cnt < 1 || cnt > SLOTS_MAX || eo + (size_t)cnt * 0x40 > len) {
        return 0;
    }
    if (!model_read(&mo, out, n)) {
        return 0;
    }
    memset(ncb, 0, sizeof(ncb));
    memset(nodeAll, 0, sizeof(nodeAll));
    memset(nodeHair, 0, sizeof(nodeHair));
    memset(inUse, 0, sizeof(inUse));
    for (k = 0; k < cnt; k++) {
        const uint8_t *rec = out + o + eo + k * 0x40;
        palOf[k] = tex_pal16(out, o, len, rec, 1);
        isMat[k] = palOf[k] != 0;
        cbpOf[k] = rd32(rec + 0x24);
    }
    /* each strip's material: the LAST material whose palette block is its TEX0_1's CLUT (as the dict of the recipe) */
    for (i = 0; i < mo.nb; i++) {
        const Batch *b = &mo.b[i];
        uint32_t cbp = (rd32(out + b->tex0 + 4) >> 5) & 0x3FFF, cb2 = (rd32(out + b->tex0b + 4) >> 5) & 0x3FFF;
        int m = -1, c;
        for (k = 0; k < cnt; k++) {
            if (isMat[k] && cbpOf[k] == cbp) {
                m = (int)k;
            }
        }
        if (m < 0) {
            continue;
        }
        inUse[m] = 1;
        nodeAll[m]++;
        if (b->node >= 79 && b->node <= 86) {
            nodeHair[m]++;
        }
        for (c = 0; c < ncb[m] && cbs[m][c].cb != cb2; c++) {
        }
        if (c == ncb[m] && c < 32) {
            cbs[m][c].cb = cb2;
            cbs[m][c].n = 0;
            ncb[m]++;
        }
        if (c < 32) {
            cbs[m][c].n++;
        }
    }
    for (k = 0; k < cnt; k++) {
        hair[k] = inUse[k] && nodeHair[k] * 2 >= nodeAll[k];
        /* (owner 2026-12-04, Goku End SSJ: 'los mechones de la frente tienen un color distinto') the bangs: a YELLOW material
           with a third or more of its strips on the hair's bones (the rest on the head, node 47) is hair too */
        if (!hair[k] && inUse[k] && isMat[k] && nodeHair[k] * 3 >= nodeAll[k] && mo.slot[k].ok) {
            const uint8_t *ix = slot_idx(&mo, (int)k);
            if (ix != NULL) {
                long c16[16];
                int bi = -1;
                size_t t, tn = (size_t)mo.slot[k].tw * (size_t)mo.slot[k].th;
                double h, s, v;
                memset(c16, 0, sizeof(c16));
                for (t = 0; t < tn; t++) c16[ix[t] & 15]++;
                for (t = 0; t < tn; t++) if (bi < 0 || c16[ix[t] & 15] > c16[bi]) bi = ix[t] & 15;
                py_rgb2hsv(out + palOf[k] + bi * 4, &h, &s, &v);
                hair[k] = 40 <= h * 360 && h * 360 <= 70 && s > 0.25;
            }
        }
        nh += hair[k];
    }
#define TOPCB(m) (cbs[m][0].cb) /* replaced below by the most common (first one on a tie) */
    /* the most used ramp of each material (Counter.most_common: on a tie the first seen) */
    {
        uint32_t top[SLOTS_MAX];
        int rampAt[SLOTS_MAX];
        for (k = 0; k < cnt; k++) {
            int c, best = -1;
            for (c = 0; c < ncb[k]; c++) {
                if (best < 0 || cbs[k][c].n > cbs[k][best].n) {
                    best = c;
                }
            }
            top[k] = best >= 0 ? cbs[k][best].cb : 0xFFFFFFFFu;
        }
        /* which record is the ramp of block cb (records without a palette, a 16 x 16 upload of 1024 bytes) */
        for (k = 0; k < cnt; k++) {
            uint32_t r;
            rampAt[k] = -1;
            if (top[k] == 0xFFFFFFFFu) {
                continue;
            }
            for (r = 0; r < cnt; r++) {
                const uint8_t *rec = out + o + eo + r * 0x40;
                size_t po = (size_t)rd32(rec) * 4, ps = rd32(rec + 8), img, imgN;
                uint64_t trx;
                if (po == 0 || rd32(rec + 4) != 0 || po + ps > len || !packet_image(out, o + po, o + po + ps, &trx, &img, &imgN) || imgN != 1024 ||
                    (trx & 0xFFF) != 16 || ((trx >> 32) & 0xFFF) != 16) {
                    continue;
                }
                if (rd32(rec + 0x20) == top[k]) {
                    rampAt[k] = (int)r;
                }
            }
        }
        /* green hair: the first hair material in use; its own ramp at index 60 greener (+8 deg, s > .3) than its yellow */
        for (k = 0; k < cnt; k++) {
            if (hair[k] && inUse[k]) {
                if (rampAt[k] >= 0 && mo.slot[k].ok) {
                    const uint8_t *ix = slot_idx(&mo, (int)k), *rec = out + o + eo + (size_t)rampAt[k] * 0x40;
                    size_t po = (size_t)rd32(rec) * 4, ps = rd32(rec + 8), img, imgN;
                    uint64_t trx;
                    if (ix != NULL && packet_image(out, o + po, o + po + ps, &trx, &img, &imgN)) {
                        long c16[16];
                        int bi = -1;
                        size_t t, tn = (size_t)mo.slot[k].tw * (size_t)mo.slot[k].th;
                        uint8_t C0[3], L60[3], sh[3];
                        double h0, s0, v0, h1, s1, v1;
                        memset(c16, 0, sizeof(c16));
                        for (t = 0; t < tn; t++) c16[ix[t] & 15]++;
                        for (t = 0; t < tn; t++) if (bi < 0 || c16[ix[t] & 15] > c16[bi]) bi = ix[t] & 15;
                        memcpy(C0, out + palOf[k] + bi * 4, 3);
                        memcpy(L60, out + img + (size_t)ramp_pos(60) * 4, 3);
                        if (L60[0] || L60[1] || L60[2]) {
                            for (j = 0; j < 3; j++) sh[j] = (uint8_t)(C0[j] > L60[j] ? C0[j] - L60[j] : 0);
                            py_rgb2hsv(C0, &h0, &s0, &v0);
                            py_rgb2hsv(sh, &h1, &s1, &v1);
                            if (40 <= h0 * 360 && h0 * 360 <= 70 && h1 * 360 - h0 * 360 > 8 && s1 > 0.3) {
                                green = 1;
                            }
                        }
                    }
                }
                break;
            }
        }
        /* palettes: hair -> cream (not a green hair); skin of the other materials; their yellow-orange clothes */
        for (k = 0; k < cnt; k++) {
            int c;
            if (!isMat[k]) continue;
            for (c = 0; c < 16; c++) {
                uint8_t *p = out + palOf[k] + c * 4;
                double h, s, v;
                py_rgb2hsv(p, &h, &s, &v);
                if (hair[k]) {
                    if (!green && 25 <= h * 360 && h * 360 <= 75 && s > 0.1) py_rgb(55, s < 0.22 ? s : 0.22, v * 1.05 < 1 ? v * 1.05 : 1, p);
                }
            }
        }
        for (k = 0; k < cnt; k++) {
            int c;
            if (!isMat[k] || hair[k]) continue;
            for (c = 0; c < 16; c++) {
                uint8_t *p = out + palOf[k] + c * 4;
                double h, s, v;
                py_rgb2hsv(p, &h, &s, &v);
                if (25 <= h * 360 && h * 360 <= 42 && 0.15 <= s && s <= 0.45 && v > 0.75) py_rgb(h * 360 - skH, s * skS < 0.6 ? s * skS : 0.6, v * skV, p);
            }
        }
        for (k = 0; k < cnt; k++) {
            int c;
            if (!isMat[k] || hair[k]) continue;
            for (c = 0; c < 16; c++) {
                uint8_t *p = out + palOf[k] + c * 4;
                double h, s, v;
                py_rgb2hsv(p, &h, &s, &v);
                if (28 <= h * 360 && h * 360 <= 46 && s > 0.55) py_rgb(h * 360 - 10, s, v, p);
            }
        }
        /* the alternate faces (texture tables of entries 0x0D..0x11): the same skin / eyebrows */
        {
            uint32_t ek;
            for (ek = 4; ek <= 0x11; ek++) {
                size_t o2, len2, eo2;
                uint32_t cnt2, q;
                if (ek == 0xC || !ent(out, n, ek, &o2, &len2) || len2 < 0x60) continue;
                cnt2 = rd32(out + o2);
                eo2 = (size_t)rd32(out + o2 + 4) * 4;
                if (cnt2 < 1 || cnt2 > 32 || eo2 != 0x20 || eo2 + (size_t)cnt2 * 0x40 > len2) continue;
                for (q = 0; q < cnt2; q++) {
                    size_t pal = tex_pal16(out, o2, len2, out + o2 + eo2 + q * 0x40, 0);
                    int c;
                    if (pal == 0) continue;
                    for (c = 0; c < 16; c++) {
                        uint8_t *p = out + pal + c * 4;
                        double h, s, v, hd;
                        py_rgb2hsv(p, &h, &s, &v);
                        hd = h * 360;
                        if (25 <= hd && hd <= 42 && 0.15 <= s && s <= 0.45 && v > 0.75) py_rgb(hd - skH, s * skS < 0.6 ? s * skS : 0.6, v * skV, p);
                        else if (43 <= hd && hd <= 75 && s > 0.1 && !green) py_rgb(55, s < 0.22 ? s : 0.22, v * 1.05 < 1 ? v * 1.05 : 1, p);
                    }
                }
            }
        }
        /* each ramp from its owner: hair first, then the largest texture (the first one on a tie) */
        memset(own, 0, sizeof(own));
        for (k = 0; k < cnt; k++) {
            const uint8_t *ix;
            long c16[16], area;
            int bi = -1, r = rampAt[k];
            size_t t, tn;
            if (!isMat[k] || !inUse[k] || r < 0 || !mo.slot[k].ok || (ix = slot_idx(&mo, (int)k)) == NULL) continue;
            tn = (size_t)mo.slot[k].tw * (size_t)mo.slot[k].th;
            area = (long)tn;
            memset(c16, 0, sizeof(c16));
            for (t = 0; t < tn; t++) c16[ix[t] & 15]++;
            for (t = 0; t < tn; t++) if (bi < 0 || c16[ix[t] & 15] > c16[bi]) bi = ix[t] & 15;
            if (!own[r].set || hair[k] > own[r].hair || (hair[k] == own[r].hair && area > own[r].area)) {
                own[r].set = 1;
                own[r].hair = hair[k];
                own[r].area = area;
                own[r].mat = (int)k;
                memcpy(own[r].C, out + palOf[k] + bi * 4, 3);
            }
        }
        for (k = 0; k < cnt; k++) {
            const uint8_t *rec = out + o + eo + k * 0x40;
            size_t po = (size_t)rd32(rec) * 4, ps = rd32(rec + 8), img, imgN;
            uint64_t trx;
            uint8_t S1[3], S2[3], d1[3], d2[3];
            int e, any = 0, deep;
            if (!own[k].set || !packet_image(out, o + po, o + po + ps, &trx, &img, &imgN)) continue;
            for (e = 0; e < 1024; e += 4) any |= out[img + e] | out[img + e + 1] | out[img + e + 2];
            if (!any) continue; /* an unshaded material stays unshaded */
            bt4_shadows(own[k].C, own[k].hair, green, S1, S2);
            for (j = 0; j < 3; j++) {
                d1[j] = (uint8_t)(own[k].C[j] > S1[j] ? own[k].C[j] - S1[j] : 0);
                d2[j] = (uint8_t)(own[k].C[j] > S2[j] ? own[k].C[j] - S2[j] : 0);
            }
            deep = own[k].hair ? 64 : 48;
            for (e = 0; e < 256; e++) {
                uint8_t *p = out + img + (size_t)ramp_pos(e) * 4;
                const uint8_t *dd = e < deep ? d2 : e < 160 ? d1 : NULL;
                p[0] = dd ? dd[0] : 0;
                p[1] = dd ? dd[1] : 0;
                p[2] = dd ? dd[2] : 0;
                p[3] = 0x80;
            }
            nramps++;
        }
    }
#undef TOPCB
    for (k = 0; k < cnt; k++) {
        uint8_t *g = out + o + eo + k * 0x40 + 0x2D;
        if (isMat[k] && *g) {
            *g = (uint8_t)(hair[k] ? 28 : 37);
            nglow++;
        }
    }
    say("  luz lateral BT4: pelo en %d materiales%s; %d rampas nuevas; brillo 28 / 37 en %d materiales\n", nh, green ? " (pelo VERDE: sus sombras verdes)" : "", nramps,
        nglow);
    model_free(&mo);
    return 1;
}

static int style_apply(const uint8_t *disc, uint8_t *out, size_t n, const Style *st) {
    size_t o, len, eo, i;
    uint32_t cnt;
    int ramps = 0, kept0 = 0, keptCel = 0, glows = 0, brights = 0, saturs = 0, altFaces = 0, r, k;
    struct {
        int ok;
        size_t img, rec;
        uint32_t tOfs;
        int slot;     /* the material that sets it */
        long area;
        int cel, zero;
        int litFrom;  /* the first index of the disc's unshaded top (256 - lit) */
    } rp[SLOTS_MAX];
    int nr = 0, slotRamp[SLOTS_MAX];
    long votes[SLOTS_MAX][SLOTS_MAX];
    Model mo;

    if (st->shade == 0 && st->glow < 0 && st->bright == 0 && st->satur == 0 && !st->lateral) {
        return 1;
    }
    if (st->lateral) { /* (part skincel13) the body mesh header's byte 0x0F bit 0 = the model flag 0x1000000: lit from the
                          camera (ObjDraw_SetLight). BT4 Beta-8 cleared it on its soft Super Saiyans; plat_skin.c lets a skin
                          change that one bit */
        size_t bo, bl;
        if (ent(out, n, 3, &bo, &bl) && bl > 0x10) {
            if (out[bo + 0x0F] & 1) {
                out[bo + 0x0F] &= (uint8_t)~1u;
                say("  luz lateral: la marca de luz frontal del modelo (byte 0x0F de la malla) quitada\n");
            } else {
                say("  luz lateral: el modelo no tiene luz frontal (nada que cambiar)\n");
            }
        }
    }
    if (!ent(out, n, 0xC, &o, &len) || len < 16) {
        return 0;
    }
    cnt = rd32(out + o);
    eo = (size_t)rd32(out + o + 4) * 4;
    if (cnt < 1 || cnt > SLOTS_MAX || eo + (size_t)cnt * 0x40 > len) {
        return 0;
    }
    /* the ramps: records with pixels, no palette, a 16 x 16 upload of 1024 bytes */
    for (i = 0; i < cnt; i++) {
        const uint8_t *rec = out + o + eo + i * 0x40;
        size_t po = (size_t)rd32(rec) * 4, ps = rd32(rec + 8), img, imgN;
        uint64_t trx;
        if (po == 0 || rd32(rec + 4) != 0 || po + ps > len || !packet_image(out, o + po, o + po + ps, &trx, &img, &imgN) || imgN != 1024 ||
            (trx & 0xFFF) != 16 || ((trx >> 32) & 0xFFF) != 16) {
            continue;
        }
        memset(&rp[nr], 0, sizeof(rp[nr]));
        rp[nr].ok = 1;
        rp[nr].img = img;
        rp[nr].rec = o + eo + i * 0x40;
        rp[nr].tOfs = rd32(rec + 0x20);
        rp[nr].slot = -1;
        {   /* on the disc: all zero, or already cel (>= 60 % unshaded at the lit end and <= 2 tones) */
            int e, lit = 0, tones = 0, nz = 0, zero = 1;
            uint32_t seen[256];
            for (e = 255; e >= 0; e--) {
                uint32_t c = rd32(disc + img + (size_t)ramp_pos(e) * 4) & 0xFFFFFF;
                if (c != 0) {
                    zero = 0;
                }
                if (c == 0 && nz == 0) {
                    lit++;
                } else if (c != 0) {
                    int t;
                    nz = 1;
                    for (t = 0; t < tones && seen[t] != c; t++) {
                    }
                    if (t == tones) {
                        seen[tones++] = c;
                    }
                }
            }
            rp[nr].zero = zero;
            rp[nr].cel = !zero && lit >= 154 && tones <= 2;
            rp[nr].litFrom = 256 - lit;
        }
        nr++;
    }
    /* which ramp each material uses (TEX0_2's CLUT = the ramp's block offset; the most batches win) */
    if (!model_read(&mo, out, n)) {
        return 0;
    }
    memset(votes, 0, sizeof(votes));
    for (i = 0; i < (size_t)mo.nb; i++) {
        const Batch *b = &mo.b[i];
        uint32_t hi = rd32(out + b->tex0b + 4), reg = rd32(out + b->tex0b + 8) & 0xFF, cbp2 = (hi >> 5) & 0x3FFF;
        if (b->slot < 0 || reg != 7) {
            continue;
        }
        for (r = 0; r < nr; r++) {
            if (rp[r].tOfs == cbp2) {
                votes[b->slot][r]++;
                break;
            }
        }
    }
    for (k = 0; k < mo.nslot; k++) {
        long best = 0;
        slotRamp[k] = -1;
        for (r = 0; r < nr; r++) {
            if (votes[k][r] > best) {
                best = votes[k][r];
                slotRamp[k] = r;
            }
        }
        if (slotRamp[k] >= 0 && mo.slot[k].ok) {
            /* (part skincel13, the owner's Vegeta SSJ4: a pale chest under a brown face) a ramp shared by a SKIN material
               and others takes the skin's colour as its base, so the same skin gets the same shadow on every ramp; else
               the largest material's. Skin: the most used colour with hue 10..45 deg, saturation 0.15..0.55, value > 0.75. */
            long area = (long)mo.slot[k].tw * mo.slot[k].th;
            const uint8_t *ix = slot_idx(&mo, k);
            if (ix != NULL) {
                long cnt[16];
                size_t t, tn = (size_t)mo.slot[k].tw * (size_t)mo.slot[k].th;
                int best = -1;
                double h, s, v;
                memset(cnt, 0, sizeof(cnt));
                for (t = 0; t < tn; t++) {
                    cnt[ix[t] & 15]++;
                }
                for (t = 0; t < tn; t++) {
                    if (best < 0 || cnt[ix[t] & 15] > cnt[best]) {
                        best = ix[t] & 15;
                    }
                }
                rgb2hsv(out + mo.slot[k].pal + best * 4, &h, &s, &v);
                if (h * 360 >= 10 && h * 360 <= 45 && s >= 0.15 && s <= 0.55 && v > 0.75) {
                    area += 1L << 30;
                }
            }
            if (rp[slotRamp[k]].slot < 0 || area > rp[slotRamp[k]].area) {
                rp[slotRamp[k]].slot = k;
                rp[slotRamp[k]].area = area;
            }
        }
    }
    /* brighter base colours (the materials' 16 colours, value + bright %) */
    if (st->bright > 0) {
        for (k = 0; k < mo.nslot; k++) {
            int c;
            if (slotRamp[k] < 0 || !mo.slot[k].ok) {
                continue;
            }
            for (c = 0; c < 16; c++) {
                uint8_t *p = out + mo.slot[k].pal + c * 4;
                int j;
                for (j = 0; j < 3; j++) {
                    int v = (int)(p[j] * (1.0 + st->bright / 100.0) + 0.5);
                    p[j] = (uint8_t)(v > 255 ? 255 : v);
                }
            }
            brights++;
        }
    }
    /* more saturated base colours (the 16 colours of every shaded material: saturation x (1 + satur %), hue and value
       kept; greys and the outline's near-black stay as they are) */
    if (st->satur > 0) {
        for (k = 0; k < mo.nslot; k++) {
            int c;
            if (slotRamp[k] < 0 || !mo.slot[k].ok || rp[slotRamp[k]].zero) {
                continue;
            }
            for (c = 0; c < 16; c++) {
                uint8_t *p = out + mo.slot[k].pal + c * 4;
                double h, s, v;
                rgb2hsv(p, &h, &s, &v);
                if (s < 0.08 || v < 0.12) {
                    continue;
                }
                s *= 1.0 + st->satur / 100.0;
                hsv2rgb(h, s > 1 ? 1 : s, v, p);
            }
            saturs++;
        }
    }
    /* (part skincel13, the owner's Golden Kid Buu "his face flickers back to its colour") the OTHER texture tables of
       entries 4..0x11 (0x0D, 0x0E, 0x0F: the alternate faces the game swaps in for a blink / an expression, drawn with
       the face's ramp): their 16-colour palettes get the same brighter / more saturated colours, so the face does not
       change colour when it changes expression */
    if (st->bright > 0 || st->satur > 0) {
        int ek;
        for (ek = 4; ek <= 0x11; ek++) {
            size_t o2, len2, eo2;
            uint32_t cnt2, q;
            if (ek == 0xC || !ent(out, n, ek, &o2, &len2) || len2 < 0x60) {
                continue;
            }
            cnt2 = rd32(out + o2);
            eo2 = (size_t)rd32(out + o2 + 4) * 4;
            if (cnt2 < 1 || cnt2 > 32 || eo2 != 0x20 || eo2 + (size_t)cnt2 * 0x40 > len2) {
                continue;
            }
            for (q = 0; q < cnt2; q++) {
                const uint8_t *rec = out + o2 + eo2 + q * 0x40;
                size_t cpo = (size_t)rd32(rec + 4) * 4, cps = rd32(rec + 12), img, imgN;
                uint64_t trx;
                int c;
                if (cpo == 0 || cpo + cps > len2 || !packet_image(out, o2 + cpo, o2 + cpo + cps, &trx, &img, &imgN) || imgN != 64) {
                    continue;
                }
                for (c = 0; c < 16; c++) {
                    uint8_t *p = out + img + c * 4;
                    int j;
                    if (st->bright > 0) {
                        for (j = 0; j < 3; j++) {
                            int v = (int)(p[j] * (1.0 + st->bright / 100.0) + 0.5);
                            p[j] = (uint8_t)(v > 255 ? 255 : v);
                        }
                    }
                    if (st->satur > 0) {
                        double h, s, v;
                        rgb2hsv(p, &h, &s, &v);
                        if (s >= 0.08 && v >= 0.12) {
                            s *= 1.0 + st->satur / 100.0;
                            hsv2rgb(h, s > 1 ? 1 : s, v, p);
                        }
                    }
                }
                altFaces++;
            }
        }
    }
    /* the ramps */
    if (st->shade > 0) {
        for (r = 0; r < nr; r++) {
            uint8_t C[3], S1[3], S2[3], d1[3], d2[3];
            const uint8_t *ix;
            long count[16];
            int best = -1, e, j, sl = rp[r].slot;
            size_t t, tn;
            if (rp[r].zero) {
                kept0++;
                continue;
            }
            if (rp[r].cel && !st->forceCel && !st->lateral) {
                keptCel++;
                say("  rampa %d: ya es de estilo cel en el disco (forma Super Saiyan o similar): se deja como esta\n", r);
                continue;
            }
            if (sl < 0 || (ix = slot_idx(&mo, sl)) == NULL) {
                WARN("la rampa %d no la usa ningun material legible: se deja como esta\n", r);
                continue;
            }
            memset(count, 0, sizeof(count));
            tn = (size_t)mo.slot[sl].tw * (size_t)mo.slot[sl].th;
            for (t = 0; t < tn; t++) {
                count[ix[t] & 15]++;
            }
            for (t = 0; t < tn; t++) { /* the most used colour; a tie goes to the one that appears first */
                int c = ix[t] & 15;
                if (best < 0 || count[c] > count[best]) {
                    best = c;
                }
            }
            memcpy(C, out + mo.slot[sl].pal + best * 4, 3);
            style_shadow(C, 0, st->shade == 2, S1);
            style_shadow(C, 1, st->shade == 2, S2);
            for (j = 0; j < 3; j++) {
                d1[j] = (uint8_t)(C[j] > S1[j] ? C[j] - S1[j] : 0);
                d2[j] = (uint8_t)(C[j] > S2[j] ? C[j] - S2[j] : 0);
            }
            for (e = 0; e < 256; e++) {
                int deepEnd = st->shade == 2 ? 32 : 48, litFrom = st->shade == 2 ? 128 : 160;
                if (rp[r].litFrom < litFrom && !st->lateral) { /* (with the lateral light: the base's bands, lit as a base form) */ /* (owner, Teen Gohan SSJ 'apagado') never shade more of the light range than the disc
                                    does: the Super Saiyan forms' disc ramps are lit from index 40..90 (2 or 3 tones), and
                                    the base forms' 48 / 160 put their whole body in shadow; the base forms (lit from ~208)
                                    keep 48 / 160. Deep shadow: the lowest 30 % of the disc's shaded range */
                    litFrom = rp[r].litFrom;
                    deepEnd = litFrom * 3 / 10;
                }
                const uint8_t *dd = e < deepEnd ? d2 : e < litFrom ? d1 : NULL;
                uint8_t *p = out + rp[r].img + (size_t)ramp_pos(e) * 4;
                p[0] = dd ? dd[0] : 0;
                p[1] = dd ? dd[1] : 0;
                p[2] = dd ? dd[2] : 0;
                p[3] = 0x80;
            }
            say("  rampa %d: color base #%02x%02x%02x (material %d) -> sombra #%02x%02x%02x, profunda #%02x%02x%02x\n", r, C[0], C[1], C[2], sl, S1[0],
                S1[1], S1[2], S2[0], S2[1], S2[2]);
            for (k = 0; k < mo.nslot; k++) { /* a ramp shared by very different colours: the same subtraction for all */
                if (k != sl && slotRamp[k] == r && mo.slot[k].ok) {
                    const uint8_t *ik = slot_idx(&mo, k);
                    long ck[16];
                    int bk = -1;
                    double h1, s1, v1, h2, s2, v2, dh;
                    if (ik == NULL) {
                        continue;
                    }
                    memset(ck, 0, sizeof(ck));
                    tn = (size_t)mo.slot[k].tw * (size_t)mo.slot[k].th;
                    for (t = 0; t < tn; t++) {
                        ck[ik[t] & 15]++;
                    }
                    for (t = 0; t < tn; t++) {
                        int c = ik[t] & 15;
                        if (bk < 0 || ck[c] > ck[bk]) {
                            bk = c;
                        }
                    }
                    rgb2hsv(C, &h1, &s1, &v1);
                    rgb2hsv(out + mo.slot[k].pal + bk * 4, &h2, &s2, &v2);
                    dh = (h1 > h2 ? h1 - h2 : h2 - h1) * 360.0;
                    if (dh > 180) {
                        dh = 360 - dh;
                    }
                    if (s1 > 0.15 && s2 > 0.15 && dh > 40) {
                        WARN("la rampa %d tambien la usa el material %d, de otro color (%.0f grados de diferencia): recibe la misma sombra\n", r, k, dh);
                    }
                }
            }
            ramps++;
        }
    }
    /* the glow byte of the materials that got a new ramp (or, with no shading change, of every shaded material) */
    if (st->glow >= 0) {
        for (k = 0; k < mo.nslot; k++) {
            uint8_t *g = out + o + eo + (size_t)k * 0x40 + 0x2D;
            int rr = slotRamp[k];
            if (rr < 0 || !mo.slot[k].ok || rp[rr].zero || (rp[rr].cel && !st->forceCel && !st->lateral) || disc[o + eo + (size_t)k * 0x40 + 0x2D] != 0) {
                continue;
            }
            *g = (uint8_t)st->glow;
            glows++;
        }
    }
    if (st->lateral && st->shade == 0 && !bt4_look(out, n)) { /* (part skincel13) the BT4-like lateral light recipe */
        WARN("luz lateral BT4: el modelo no se pudo leer: se deja solo sin la luz frontal\n");
    }
    say("ESTILO: sombra %s, brillo %s, base %+d%%, saturacion %+d%%: %d rampas nuevas, %d sin sombra en el disco (igual), %d ya cel (igual), brillo en %d materiales, %d paletas aclaradas, %d mas saturadas, %d caras alternativas (parpadeo / expresion) con los mismos colores\n",
        st->shade == 2 ? "cel_dueno" : st->shade == 1 ? "cel" : "disco", st->glow < 0 ? "no" : "si", st->bright, st->satur, ramps, kept0, keptCel, glows, brights, saturs, altFaces);
    model_free(&mo);
    return 1;
}

/* The style asked: BT3_SKIN_STYLE=disco|cel|cel_dueno, BT3_SKIN_GLOW=no|si|<0..127>, BT3_SKIN_BRIGHTEN=<0..10>,
   BT3_SKIN_SATURATE=<0..50>, BT3_SKIN_STYLE_SSJ=1 (also the forms already cel); or the "estilo" object of the modder's map ({"sombra",
   "brillo", "aclarar", "saturacion", "ssj"}); the variables win. Default: disco, no glow, +0 % (nothing changes). Brillo "si" = 0x30. */
static int style_read(J *mapj, Style *st) {
    J *es = jget(mapj, "estilo");
    const char *s = jtxt(jget(es, "sombra")), *g = NULL, *e;
    char gb[16];
    memset(st, 0, sizeof(*st));
    st->glow = -1;
    if ((e = getenv("BT3_SKIN_STYLE")) != NULL && e[0]) {
        s = e;
    }
    if (s != NULL) {
        if (strcmp(s, "cel_dueno") == 0) {
            st->shade = 2;
        } else if (strcmp(s, "cel") == 0) {
            st->shade = 1;
        } else if (strcmp(s, "disco") != 0) {
            return fail("estilo de sombra desconocido '%s' (disco, cel o cel_dueno)", s);
        }
    }
    if (jget(es, "brillo") != NULL) {
        J *b = jget(es, "brillo");
        if (b->t == 2) {
            snprintf(gb, sizeof(gb), "%d", (int)b->num);
            g = gb;
        } else if (b->t == 1) {
            g = b->num != 0 ? "si" : "no";
        } else {
            g = jtxt(b);
        }
    }
    if ((e = getenv("BT3_SKIN_GLOW")) != NULL && e[0]) {
        g = e;
    }
    if (g != NULL && strcmp(g, "no") != 0) {
        char *end;
        long v = strcmp(g, "si") == 0 ? 0x30 : strtol(g, &end, 0);
        if (strcmp(g, "si") != 0 && (*end != 0 || v < 0 || v > 127)) {
            return fail("brillo '%s' fuera de rango (no, si o 0..127)", g);
        }
        st->glow = (int)v;
    }
    st->bright = jint(jget(es, "aclarar"), 0);
    if ((e = getenv("BT3_SKIN_BRIGHTEN")) != NULL && e[0]) {
        st->bright = atoi(e);
    }
    if (st->bright < 0 || st->bright > 10) {
        return fail("aclarar %d%% fuera de rango (0..10)", st->bright);
    }
    st->satur = jint(jget(es, "saturacion"), 0);
    if ((e = getenv("BT3_SKIN_SATURATE")) != NULL && e[0]) {
        st->satur = atoi(e);
    }
    if (st->satur < 0 || st->satur > 50) {
        return fail("saturacion %d%% fuera de rango (0..50)", st->satur);
    }
    {   /* (part skincel13) BT3_SKIN_LUZ=frontal (default: as the disc) | lateral; "luz" in the map */
        const char *lz = jtxt(jget(es, "luz"));
        if ((e = getenv("BT3_SKIN_LUZ")) != NULL && e[0]) {
            lz = e;
        }
        if (lz != NULL && strcmp(lz, "lateral") == 0) {
            st->lateral = 1;
        } else if (lz != NULL && strcmp(lz, "frontal") != 0) {
            return fail("luz desconocida '%s' (frontal o lateral)", lz);
        }
    }
    st->forceCel = jint(jget(es, "ssj"), 0) != 0;
    if ((e = getenv("BT3_SKIN_STYLE_SSJ")) != NULL && e[0]) {
        st->forceCel = atoi(e) != 0;
    }
    return 1;
}

/* ============================================================================================================== main */
static void sha_hex(const uint8_t *d, size_t n, char out[65]) {
    uint8_t h[32];
    int i;
    Sign_Sha256(d, n, h);
    for (i = 0; i < 32; i++) {
        snprintf(out + i * 2, 3, "%02x", h[i]);
    }
}

int Port_Skin_ToolRun(const char *in, const char *outPath, const char *repPath, int chara, int costume, int damaged) {
    uint8_t *inD = NULL, *disc = NULL, *out = NULL;
    size_t inN = 0, discN = 0;
    int id = -1, ok = 0, isPak = 0, k;
    char lin[1024], note[200];
    Gltf g;
    Model m;
    J mapj;
    PFile *chosen = NULL;
    const char *w;
    FILE *f;

    col4_init();
    memset(&g, 0, sizeof(g));
    memset(&m, 0, sizeof(m));
    memset(&mapj, 0, sizeof(mapj));
    sRepN = 0;
    sWarn = 0;
    sReason[0] = 0;
    sNF = 0;
    say("NORMALIZADOR DE SKINS (Tag Team) - informe\n");
    say("Entrada: %s\n", in);
    snprintf(lin, sizeof(lin), "%s", in);
    lower(lin);
    if (ends_with(lin, ".bin")) { /* (a model file of the disc, or a glTF buffer: the model has its body mesh "pmdl" at entry 3) */
        size_t bn = 0, o3, l3;
        uint8_t *bd = read_file(in, &bn, MODEL_MAX);
        if (bd != NULL && ent(bd, bn, 3, &o3, &l3) && l3 >= 4 && memcmp(bd + o3, "pmdl", 4) == 0) {
            snprintf(lin, sizeof(lin), "x.pak");
        }
        free(bd);
    }
    if (ends_with(lin, ".pak")) {
        isPak = 1;
        inD = read_file(in, &inN, MODEL_MAX);
        if (inD == NULL) {
            fail("no se puede leer %s (o es mas grande que un modelo del juego)", in);
            goto done;
        }
        say("Tipo: skin .pak ya hecha\n");
    } else if (ends_with(lin, ".zip")) {
        uint8_t *z = read_file(in, &inN, 256u << 20);
        if (z == NULL || !load_zip(z, inN)) {
            free(z);
            fail("no se puede leer el .zip %s", in);
            goto done;
        }
        free(z);
        say("Tipo: paquete glTF en .zip (%d archivos utiles)\n", sNF);
    } else {
        char dir[1024];
        snprintf(dir, sizeof(dir), "%s", in);
        if (ends_with(lin, ".gltf") || ends_with(lin, ".glb")) {
            char *a = strrchr(dir, '/'), *b = strrchr(dir, '\\');
            char *cut = a > b ? a : b;
            if (cut != NULL) {
                *cut = 0;
            } else {
                snprintf(dir, sizeof(dir), ".");
            }
        }
        if (!load_dir(dir)) {
            fail("no se puede abrir la carpeta %s", dir);
            goto done;
        }
        say("Tipo: paquete glTF en carpeta (%d archivos utiles)\n", sNF);
        if (ends_with(lin, ".gltf") || ends_with(lin, ".glb")) { /* the one dropped wins */
            PFile *p = find_file(in);
            if (p != NULL && p != &sF[0]) {
                PFile t = sF[0];
                sF[0] = *p;
                *p = t;
            }
        }
    }

    if (isPak) {
        int best = -1, bestScore = -1, second = -1, c, kk;
        for (c = 0; c <= 160; c++) {
            for (kk = 0; kk < 8; kk++) {
                int idd = file_id(c, kk & 3, kk >= 4), score = 0;
                uint32_t e, N;
                uint8_t *d;
                size_t n;
                if ((chara >= 0 && idd != file_id(chara, costume, damaged)) || !read_model(idd, &d, &n)) {
                    continue;
                }
                N = rd32(d);
                if (inN >= 16 && rd32(inD) == N) {
                    for (e = 1; e <= N && e < 4096; e++) {
                        size_t o1, l1, o2, l2;
                        if (ent(d, n, e, &o1, &l1) && ent(inD, inN, e, &o2, &l2) && l1 == l2 && l1 && memcmp(d + o1, inD + o2, l1) == 0) {
                            score++;
                        }
                    }
                    {   /* (the drawn parts must have the same length: that tells the costume and the torn model apart) */
                        size_t o1, l1, o2, l2, o3, l3, o4, l4;
                        if (ent(d, n, 3, &o1, &l1) && ent(inD, inN, 3, &o2, &l2) && l1 == l2 && ent(d, n, 0xC, &o3, &l3) && ent(inD, inN, 0xC, &o4, &l4) && l3 == l4) {
                            score += 1000;
                        }
                    }
                }
                free(d);
                if (score > bestScore) {
                    second = bestScore;
                    bestScore = score;
                    best = idd;
                } else if (score == bestScore) {
                    second = score;
                }
            }
        }
        if (best < 0 || bestScore < 4 || (second == bestScore && chara < 0)) {
            fail("no se pudo saber a que personaje / traje corresponde el .pak (indicalo con BT3_SKIN_CHARA / BT3_SKIN_COSTUME)");
            goto done;
        }
        id = best;
        say("  modelo del disco: archivo pzs3us1/%05d.bin (personaje %d, traje %d%s): %d partes iguales al .pak\n", id - 1, (id - 0x590) / 10, (id - 0x590) % 10 & 3,
            (id - 0x590) % 10 >= 4 ? ", ropa rota" : "", bestScore % 1000);
        if (!read_model(id, &disc, &discN) || (out = malloc(discN)) == NULL) {
            fail("no se puede leer el modelo del disco");
            goto done;
        }
        if (!from_pak(disc, discN, inD, inN, out)) {
            goto done;
        }
    } else {
        PFile *mapf = NULL;
        say("Paquete:\n");
        if (!load_gltf(&g, &chosen)) {
            goto done;
        }
        say("  glTF usado: %s\n", g.name);
        for (k = 0; k < sNF; k++) {
            if (ends_with(sF[k].lname, ".json") && strstr((const char *)sF[k].d, "\"objetos\"") != NULL) {
                mapf = &sF[k];
                break;
            }
        }
        if (mapf != NULL && jparse((const char *)mapf->d, mapf->n, &mapj)) {
            say("  mapa del modder: %s\n", mapf->name);
        } else {
            say("  sin mapa del modder (.json con \"objetos\")\n");
        }
        if (!load_materials(&g)) {
            goto done;
        }
        if (!detect(&id, chara >= 0 ? file_id(chara, costume, damaged) : -1)) {
            goto done;
        }
        if (!read_model(id, &disc, &discN) || !model_read(&m, disc, discN) || (out = malloc(discN)) == NULL) {
            fail("el modelo del disco no se puede leer como modelo de personaje");
            goto done;
        }
        check_geometry(&g, &mapj);
        if (!from_gltf(&g, &m, out, &mapj)) {
            goto done;
        }
    }
    { /* (part skincel13) the style: shading ramps, glow, brighter base; "disco" (the default) changes nothing */
        Style st;
        if (!style_read(&mapj, &st)) {
            goto done;
        }
        if ((st.shade || st.glow >= 0 || st.bright || st.satur) && !style_apply(disc, out, discN, &st)) {
            fail("el modelo no se puede leer para aplicar el estilo");
            goto done;
        }
    }
    /* the game's own check */
    w = Port_Skin_CheckBytes(disc, discN, out, discN, note, sizeof(note));
    if (w != NULL) {
        fail("el resultado no pasa el chequeo del juego: %s", w);
        goto done;
    }
    say("CHEQUEO DEL JUEGO: aceptada (%s)\n", note);
    if (memcmp(out, disc, discN) == 0) {
        WARN("el resultado es igual al modelo del disco: la skin no cambia nada que se dibuje\n");
    }
    f = fopen(outPath, "wb");
    if (f == NULL || fwrite(out, 1, discN, f) != discN) {
        if (f != NULL) {
            fclose(f);
        }
        remove(outPath);
        fail("no se puede escribir %s", outPath);
        goto done;
    }
    if (fclose(f) != 0) {
        remove(outPath);
        fail("no se puede escribir %s", outPath);
        goto done;
    }
    {
        char h[65];
        sha_hex(out, discN, h);
        say("Salida: %s (%u bytes)\nsha256: %s\n", outPath, (unsigned)discN, h);
        say("Para el panel de la tienda: personaje %d, traje %d%s.\n", (id - 0x590) / 10, (id - 0x590) % 10 & 3, (id - 0x590) % 10 >= 4 ? " (ropa rota)" : "");
    }
    ok = 1;
done:
    if (!ok) {
        say("MOTIVO: %s\nNo se escribio ningun archivo de skin.\n", sReason[0] ? sReason : "error");
    }
    say("RESULTADO: %s%s\n", ok ? "OK" : "NO", ok && sWarn ? " (con advertencias: leelas arriba)" : "");
    f = repPath != NULL ? fopen(repPath, "wb") : NULL;
    if (f != NULL) {
        fwrite(sRep, 1, sRepN, f);
        fclose(f);
    }
    fwrite(sRep, 1, sRepN, stderr);
    for (k = 0; k < sNMat; k++) {
        free(sMat[k].img.px);
    }
    sNMat = 0;
    for (k = 0; k < sNF; k++) {
        free(sF[k].d);
    }
    sNF = 0;
    jfree(&g.j);
    jfree(&mapj);
    model_free(&m);
    free(inD);
    free(disc);
    free(out);
    (void)chosen;
    return ok ? 0 : 1;
}

/* BT3_SKIN_NORMALIZE=<input> (plat_mem.c, before the game starts) */
int Port_Skin_Tool(void) {
    const char *in = getenv("BT3_SKIN_NORMALIZE"), *o = getenv("BT3_SKIN_OUT"), *r = getenv("BT3_SKIN_REPORT");
    char outP[1024], repP[1024], base[1024];
    int chara = getenv("BT3_SKIN_CHARA") ? atoi(getenv("BT3_SKIN_CHARA")) : -1, costume = getenv("BT3_SKIN_COSTUME") ? atoi(getenv("BT3_SKIN_COSTUME")) : 0;
    int damaged = getenv("BT3_SKIN_DAMAGED") ? atoi(getenv("BT3_SKIN_DAMAGED")) != 0 : 0, rc;
    size_t n;
    if (in == NULL || in[0] == 0) {
        fprintf(stderr, "BT3_SKIN_NORMALIZE=<carpeta, .zip, .gltf, .glb o .pak de la skin>\n");
        return 2;
    }
    if (chara > 160 || costume < 0 || costume > 3) {
        fprintf(stderr, "BT3_SKIN_CHARA 0..160, BT3_SKIN_COSTUME 0..3\n");
        return 2;
    }
    snprintf(base, sizeof(base), "%s", in);
    n = strlen(base);
    while (n > 0 && (base[n - 1] == '\\' || base[n - 1] == '/')) {
        base[--n] = 0;
    }
    {
        char *dot = strrchr(base, '.'), *sl = strrchr(base, '/'), *bs = strrchr(base, '\\');
        char *s2 = sl > bs ? sl : bs;
        if (dot != NULL && (s2 == NULL || dot > s2)) {
            *dot = 0;
        }
    }
    snprintf(outP, sizeof(outP), "%s_skin.pak", base);
    snprintf(repP, sizeof(repP), "%s_informe.txt", base);
    if (o != NULL && o[0]) {
        snprintf(outP, sizeof(outP), "%s", o);
    }
    if (r != NULL && r[0]) {
        snprintf(repP, sizeof(repP), "%s", r);
    }
    if (strcmp(outP, in) == 0) {
        fprintf(stderr, "la salida no puede ser el archivo de entrada\n");
        return 2;
    }
    rc = Port_Skin_ToolRun(in, outP, repP, chara, costume, damaged);
    return rc;
}

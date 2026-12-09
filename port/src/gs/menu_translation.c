/* Runtime catalogs for the menu and battle texture labels. */
#include "menu_translation.h"
#include "menu_text.h"
#include "ui_text_extract.h"
#include "ui_text_translate.h"
#ifndef _WIN32
#include <dirent.h>
#else
#include <io.h>
#endif
#include <pthread.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h> /* GetModuleFileNameA */
#elif defined(__APPLE__)
#include <mach-o/dyld.h> /* _NSGetExecutablePath */
#endif

enum { TR_MAX_FILE = 1024 * 1024, TR_MAX_ROWS = 640, TR_MAX_GROUPS = 160 };
enum { TR_PORT_TEXT_COUNT = 32,TR_PORT_TEXT_MAX = 1024, TR_PORT_MAX_FILE = 1024 * 1024 };
/* The online menus' lines (ids "tbo/..."): looked up by their English text, as the menu draws them (MenuTranslation_Line).
   Any number up to TR_LINES_MAX; a table is made once per load and kept (the game's thread may be reading the last). */
enum { TR_LINES_MAX = 2048, TR_LINES_HASH = 4096 };
typedef struct TrLine { char *original, *text; } TrLine;
typedef struct TrLines { TrLine line[TR_LINES_MAX]; int count; short hash[TR_LINES_HASH]; } TrLines;
static TrLines *sLines;
/* (part idioma102) The settings window's lines (F1, gs/ui.cpp and the files of its tabs; ids "f1/..."), looked up by
   their English as the window draws them (MenuTranslation_F1): a table of their own, so an English line of F1 and the
   same English of a game menu can read differently. Made once per load and kept, as sLines. */
static TrLines *sF1;
static const struct { const char *id, *original; } kPortText[TR_PORT_TEXT_COUNT] = {
    {PORT_TEXT_QUIT_CONFIRM, "Close the game?\nUnsaved progress will be lost."},
    {PORT_TEXT_NET_CONNECTING, "Connecting to your rival..."},
    {PORT_TEXT_NET_RIVAL, "Your rival \"{name}\" is here! The match begins."},
    {PORT_TEXT_LOBBY_JOINED, "You are in the lobby. Its screen opens from the main menu (Tenkaichi Budokai Online)."},
    {PORT_TEXT_NET_RIVAL_FROM, "Your rival \"{name}\" from {region} is here! The match begins."},
    {PORT_TEXT_NET_ROUND_TRIP, "Round trip: ~{ms} ms"},
    {"region/NA", "North America"},
    {"region/SA", "South America"},
    {"region/EU", "Europe"},
    {"region/ME", "the Middle East"},
    {"region/AF", "Africa"},
    {"region/AS", "Asia"},
    {"region/OC", "Oceania"},
    {PORT_TEXT_UPDATE_AVAILABLE, "Update {version} available. F1 to update."},
    {PORT_TEXT_UPDATE_DOWNLOADING, "Downloading update {version}: {percent}%"},
    {PORT_TEXT_UPDATE_READY, "Update {version} is ready. F1 > Restart now."},
    {PORT_TEXT_UPDATE_DONE, "Updated to {version}."},
    {PORT_TEXT_UPDATE_ONLINE_OFF, "An update is being downloaded or installed: online play is off until it is done."},
    /* (part upd102) the update's notice over the menus (gs/ui.cpp update_box) */
    {PORT_TEXT_UPDATE_BOX_TITLE, "New version of the game"},
    {PORT_TEXT_UPDATE_BOX_OFFER, "Version {version} is available. Do you want to update now? Your saves and settings are kept."},
    {PORT_TEXT_UPDATE_BOX_PAGE, "Version {version} is available, but it cannot be installed from the game. Download it from its page."},
    {PORT_TEXT_UPDATE_BOX_DOWNLOADING, "Downloading version {version}: {percent}%"},
    {PORT_TEXT_UPDATE_BOX_READY, "Version {version} is downloaded and ready. Restart the game to start using it."},
    {PORT_TEXT_UPDATE_BOX_INSTALLING, "Installing version {version}..."},
    {PORT_TEXT_UPDATE_BOX_FAILED, "The update to version {version} could not be completed. Check your connection and try again."},
    {PORT_TEXT_UPDATE_BOX_KEYS, "Enter / A: choose     Esc / B: close"},
    {PORT_TEXT_UPDATE_BTN_UPDATE, "Update"},
    {PORT_TEXT_UPDATE_BTN_RESTART, "Restart now"},
    {PORT_TEXT_UPDATE_BTN_LATER, "Later"},
    {PORT_TEXT_UPDATE_BTN_RETRY, "Try again"},
    {PORT_TEXT_UPDATE_BTN_PAGE, "Open the page"},
    {PORT_TEXT_UPDATE_BTN_HIDE, "Hide"},
};
typedef struct TrPortCatalog {
    char text[TR_PORT_TEXT_COUNT][TR_PORT_TEXT_MAX];
    unsigned char present[TR_PORT_TEXT_COUNT];
    TrLines *lines; /* the "tbo/" lines read (NULL: none yet) */
    TrLines *f1;    /* (part idioma102) the "f1/" lines read (NULL: none yet) */
} TrPortCatalog;
typedef struct TrRow {
    char *id, *original, *text, *from;
    const char *resolved;
} TrRow;
typedef struct TrGroup { char *id, *text; } TrGroup;
typedef struct TrParser { const char *p, *end; } TrParser;

static TrRow sRows[TR_MAX_ROWS];
static TrGroup sGroups[TR_MAX_GROUPS];
static const char *sStage[36], *sSong[24], *sItem, *sItemOriginal;
static char sMain[1024], sMainOriginal[1024], sLocale[16];
static char sPortText[TR_PORT_TEXT_COUNT][TR_PORT_TEXT_MAX];
static int sNRows, sNGroups, sReady;
static int sBootChoiceMade;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
extern void Port_SettingText(const char *name, const char *def, char *out, int size);
extern int Port_Setting(const char *name, int def);
extern void Port_SettingSave(const char *name, int value);
extern void Port_SettingTextSave(const char *name, const char *value);
extern void Port_SettingsWrite(void);

static void tr_space(TrParser *p) {
    while (p->p < p->end && (*p->p == ' ' || *p->p == '\n' || *p->p == '\r' || *p->p == '\t')) p->p++;
}
static int tr_take(TrParser *p, char c) {
    tr_space(p);
    if (p->p >= p->end || *p->p != c) return 0;
    p->p++;
    return 1;
}
static int tr_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int tr_u4(TrParser *p, unsigned *out) {
    int i, h;
    *out = 0;
    for (i = 0; i < 4; i++) {
        if (p->p >= p->end || (h = tr_hex(*p->p++)) < 0) return 0;
        *out = (*out << 4) | (unsigned)h;
    }
    return 1;
}
static char *tr_string(TrParser *p) {
    char *out, *w;
    const char *q;
    if (!tr_take(p, '"')) return NULL;
    /* As much as the string can need: up to its closing quote (an escape keeps the next character from closing it;
       decoded, an escape is never longer than written). It was the rest of the file: with 20,000 lines kept, tens of
       gigabytes asked for in all. Linux and Wine give such memory only when it is written to; Windows counts all of
       it against memory and the page file, and on a machine with less of them the catalog was refused ("invalid UI
       translation catalog": the memory card box in English). */
    for (q = p->p; q < p->end && *q != '"'; q += *q == '\\' && q + 1 < p->end ? 2 : 1) {
    }
    out = malloc((size_t)(q - p->p) + 1);
    if (out == NULL) return NULL;
    w = out;
    while (p->p < p->end) {
        unsigned char c = (unsigned char)*p->p++;
        if (c == '"') { *w = 0; return out; }
        if (c < 32) break;
        if (c == '\\') {
            unsigned u, low;
            if (p->p >= p->end) break;
            c = (unsigned char)*p->p++;
            if (c == 'u') {
                if (!tr_u4(p, &u)) break;
                if (u >= 0xD800 && u <= 0xDBFF) {
                    if (p->end - p->p < 2 || p->p[0] != '\\' || p->p[1] != 'u') break;
                    p->p += 2;
                    if (!tr_u4(p, &low) || low < 0xDC00 || low > 0xDFFF) break;
                    u = 0x10000 + ((u - 0xD800) << 10) + low - 0xDC00;
                } else if (u >= 0xDC00 && u <= 0xDFFF) break;
                if (u == 0) break;
                if (u < 0x80) *w++ = (char)u;
                else if (u < 0x800) { *w++ = (char)(0xC0 | (u >> 6)); *w++ = (char)(0x80 | (u & 63)); }
                else if (u < 0x10000) { *w++ = (char)(0xE0 | (u >> 12)); *w++ = (char)(0x80 | ((u >> 6) & 63)); *w++ = (char)(0x80 | (u & 63)); }
                else { *w++ = (char)(0xF0 | (u >> 18)); *w++ = (char)(0x80 | ((u >> 12) & 63)); *w++ = (char)(0x80 | ((u >> 6) & 63)); *w++ = (char)(0x80 | (u & 63)); }
                continue;
            }
            if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
            else if (c == 'b') c = '\b';
            else if (c == 'f') c = '\f';
            else if (c != '"' && c != '\\' && c != '/') break;
        }
        *w++ = (char)c;
    }
    free(out);
    return NULL;
}

static int tr_skip(TrParser *p, int depth) {
    char *s;
    char close;
    if (depth > 16) return 0;
    tr_space(p);
    if (p->p >= p->end) return 0;
    if (*p->p == '"') { s = tr_string(p); if (s == NULL) return 0; free(s); return 1; }
    if (*p->p == '{' || *p->p == '[') {
        close = *p->p++ == '{' ? '}' : ']';
        if (tr_take(p, close)) return 1;
        do {
            if (close == '}') { s = tr_string(p); if (s == NULL || !tr_take(p, ':')) { free(s); return 0; } free(s); }
            if (!tr_skip(p, depth + 1)) return 0;
            if (tr_take(p, close)) return 1;
        } while (tr_take(p, ','));
        return 0;
    }
    while (p->p < p->end && *p->p != ',' && *p->p != '}' && *p->p != ']' && *p->p != ' ' && *p->p != '\n') p->p++;
    return 1;
}

static void tr_clear(void) {
    int i;
    for (i = 0; i < sNRows; i++) { free(sRows[i].id); free(sRows[i].original); free(sRows[i].text); free(sRows[i].from); }
    for (i = 0; i < sNGroups; i++) { free(sGroups[i].id); free(sGroups[i].text); }
    memset(sRows, 0, sizeof(sRows));
    memset(sGroups, 0, sizeof(sGroups));
    memset(sStage, 0, sizeof(sStage));
    memset(sSong, 0, sizeof(sSong));
    sNRows = sNGroups = 0;
    __atomic_store_n(&sReady, 0, __ATOMIC_RELEASE);
    sItem = sItemOriginal = NULL; sMain[0] = sMainOriginal[0] = 0; sLocale[0] = 0;
    memset(sPortText, 0, sizeof(sPortText));
}
static TrRow *tr_find(const char *id) {
    int i;
    for (i = 0; i < sNRows; i++) if (strcmp(sRows[i].id, id) == 0) return &sRows[i];
    return NULL;
}
static int tr_row(TrParser *p, char *id) {
    TrRow *r;
    char *key, *value;
    if (sNRows == TR_MAX_ROWS || tr_find(id) != NULL || !tr_take(p, '{')) return 0;
    r = &sRows[sNRows++]; r->id = id;
    do {
        key = tr_string(p);
        if (key == NULL || !tr_take(p, ':')) { free(key); return 0; }
        if (strcmp(key, "original") == 0 || strcmp(key, "text") == 0 || strcmp(key, "text_from") == 0) {
            value = tr_string(p);
            if (value == NULL) { free(key); return 0; }
            if (strcmp(key, "original") == 0) { free(r->original); r->original = value; }
            else if (strcmp(key, "text") == 0) { free(r->text); r->text = value; }
            else { free(r->from); r->from = value; }
        } else if (!tr_skip(p, 0)) { free(key); return 0; }
        free(key);
        if (tr_take(p, '}')) break;
    } while (tr_take(p, ','));
    return r->original != NULL && r->text != NULL && r->original[0] != 0;
}
static int tr_parse(const char *buf, size_t size, const char *locale) {
    TrParser p = {buf, buf + size};
    char *key, *id;
    int labels = 0, schema = 0, matching = 0;
    if (!tr_take(&p, '{')) return 0;
    do {
        key = tr_string(&p);
        if (key == NULL || !tr_take(&p, ':')) { free(key); return 0; }
        if (strcmp(key, "labels") == 0) {
            if (!tr_take(&p, '{')) { free(key); return 0; }
            if (!tr_take(&p, '}')) do {
                id = tr_string(&p);
                if (id == NULL || !tr_take(&p, ':')) { free(id); free(key); return 0; }
                if (!tr_row(&p, id)) { free(key); return 0; }
                if (tr_take(&p, '}')) break;
            } while (tr_take(&p, ','));
            labels = sNRows > 0;
        } else if (strcmp(key, "locale") == 0) {
            char *v = tr_string(&p);
            matching = v != NULL && strcmp(v, locale) == 0;
            free(v);
        } else if (strcmp(key, "schema_version") == 0) {
            tr_space(&p);
            schema = p.p < p.end && *p.p == '1';
            if (schema) p.p++;
        } else if (!tr_skip(&p, 0)) { free(key); return 0; }
        free(key);
        if (tr_take(&p, '}')) { tr_space(&p); return labels && schema && matching && p.p == p.end; }
    } while (tr_take(&p, ','));
    return 0;
}
/* A line's printf slots in their order (%d, %02d, %s, %u, %x, (part idioma102) %.1f: those the menus and F1 use) into out; -1 when the line
   has a % that is neither one of them nor %% ("100% Power" in a fighter's name is not a format: a line without
   any slot is never given to printf). */
static int tr_slots(const char *s, char *out, int size) {
    int n = 0, stray = 0;
    for (; *s; s++) {
        const char *t;
        if (*s != '%') continue;
        if (s[1] == '%') { s++; continue; }
        for (t = s + 1; *t && strchr("-+#0123456789.", *t); t++) {}
        if (*t == 'l') t++;
        if (*t && strchr("dsuxXf", *t) && n < size - 1) { out[n++] = *t; s = t; }
        else stray = 1;
    }
    out[n] = 0;
    return stray ? -1 : n;
}
/* What a line's translation has to keep of it: its printf slots in their order (the menu fills them in that order,
   so a slot left out or swapped would read the wrong thing; in such a line a lone % would reach printf too), and
   its {names} (moved freely). */
static int tr_slots_same(const char *a, const char *b) {
    char sa[32], sb[32];
    const char *s;
    int na = tr_slots(a, sa, sizeof(sa));
    if (na > 0) {
        if (tr_slots(b, sb, sizeof(sb)) != na || strcmp(sa, sb) != 0) return 0;
    } else {
        tr_slots(b, sb, sizeof(sb));
        if (sb[0] != 0) return 0; /* (a slot where the English has none would read what is not there) */
    }
    for (s = strchr(a, '{'); s != NULL; s = strchr(s + 1, '{')) { /* every {name} of the English is in the translation */
        const char *e = strchr(s, '}');
        char name[64];
        if (e == NULL || e - s >= (long)sizeof(name)) break;
        memcpy(name, s, (size_t)(e - s + 1));
        name[e - s + 1] = 0;
        if (strstr(b, name) == NULL) return 0;
    }
    return 1;
}
static unsigned tr_line_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}
static void tr_lines_free(TrLines *t) {
    int i;
    if (t == NULL) return;
    for (i = 0; i < t->count; i++) { free(t->line[i].original); free(t->line[i].text); }
    free(t);
}
/* Adds (or, for an English line already there, replaces) a translation of the online menus (into *table: the
   catalog's lines, or its F1 lines). */
static void tr_line_add(TrLines **table, const char *original, const char *text) {
    TrLines *t = *table;
    unsigned h;
    int i;
    if (t == NULL) {
        t = *table = calloc(1, sizeof(*t));
        if (t == NULL) return;
    }
    for (h = tr_line_hash(original) % TR_LINES_HASH; t->hash[h] != 0; h = (h + 1) % TR_LINES_HASH) {
        i = t->hash[h] - 1;
        if (strcmp(t->line[i].original, original) == 0) {
            char *copy = strdup(text);
            if (copy != NULL) { free(t->line[i].text); t->line[i].text = copy; }
            return;
        }
    }
    if (t->count >= TR_LINES_MAX) return;
    t->line[t->count].original = strdup(original);
    t->line[t->count].text = strdup(text);
    if (t->line[t->count].original == NULL || t->line[t->count].text == NULL) {
        free(t->line[t->count].original); free(t->line[t->count].text);
        return;
    }
    t->hash[h] = (short)(++t->count);
}
/* Port-owned strings use the same JSON shape as label translations, but have their own IDs and limits. */
static int tr_port_row(TrParser *p, const char *id, TrPortCatalog *catalog) {
    char *key, *original = NULL, *text = NULL;
    int closed = 0, i, ok = 0;
    if (!tr_take(p, '{')) return 0;
    if (tr_take(p, '}')) closed = 1;
    else do {
        key = tr_string(p);
        if (key == NULL || !tr_take(p, ':')) { free(key); goto done; }
        if (!strcmp(key, "original")) {
            free(original); original = tr_string(p);
            if (!original) { free(key); goto done; }
        } else if (!strcmp(key, "text")) {
            free(text); text = tr_string(p);
            if (!text) { free(key); goto done; }
        } else if (!tr_skip(p, 0)) { free(key); goto done; }
        free(key);
        if (tr_take(p, '}')) { closed = 1; break; }
    } while (tr_take(p, ','));
    if (!closed || !original || !text) goto done;
    if (strncmp(id, "training/", 9) == 0) {
        /* (part 227) the training menu's lines (src/menu/port_trainmenu.c kTrnText): looked up by their id (two lines
           with the same English, "Back" for instance, may read differently); a line left as its English, or empty, is
           not a translation: the menu shows its English */
        if (text[0] && strcmp(text, original) != 0 && strlen(text) < TR_PORT_TEXT_MAX) {
            tr_line_add(&catalog->lines, id, text);
        }
        ok = 1;
        goto done;
    }
    if (strncmp(id, "tbo/", 4) == 0 || strncmp(id, "f1/", 3) == 0) {
        /* (a line left as its English, or empty, is not a translation; one that lost a slot is not used: see
           tr_slots_same) (part idioma102) "f1/": the settings window's, into a table of their own */
        if (text[0] && strcmp(text, original) != 0 && strlen(text) < TR_PORT_TEXT_MAX) {
            if (tr_slots_same(original, text)) tr_line_add(id[0] == 'f' ? &catalog->f1 : &catalog->lines, original, text);
            else fprintf(stderr, "bt3: translation of \"%s\" not used: it has to keep the %%d, %%s and {name} parts\n", original);
        }
        ok = 1;
        goto done;
    }
    for (i = 0; i < TR_PORT_TEXT_COUNT; i++) {
        if (!strcmp(id, kPortText[i].id) && !strcmp(original, kPortText[i].original) &&
            text[0] && strlen(text) < TR_PORT_TEXT_MAX) {
            snprintf(catalog->text[i], TR_PORT_TEXT_MAX, "%s", text);
            catalog->present[i] = 1;
        }
    }
    ok = 1;
done:
    free(original); free(text);
    return ok;
}
static int tr_port_parse(const char *buf, size_t size, const char *locale, TrPortCatalog *catalog) {
    TrParser p = {buf, buf + size};
    char *key, *id;
    int schema = 0, matching = 0, labels = 0, closed;
    memset(catalog, 0, sizeof(*catalog));
    if (!tr_take(&p, '{')) return 0;
    do {
        key = tr_string(&p);
        if (!key || !tr_take(&p, ':')) { free(key); return 0; }
        if (!strcmp(key, "labels")) {
            if (!tr_take(&p, '{')) { free(key); return 0; }
            closed = tr_take(&p, '}');
            if (!closed) do {
                id = tr_string(&p);
                if (!id || !tr_take(&p, ':')) { free(id); free(key); return 0; }
                { int rowOk = tr_port_row(&p, id, catalog);
                  if (!rowOk) { free(id); free(key); return 0; } }
                free(id);
                if (tr_take(&p, '}')) { closed = 1; break; }
            } while (tr_take(&p, ','));
            if (!closed) { free(key); return 0; }
            labels = 1;
        } else if (!strcmp(key, "locale")) {
            char *value = tr_string(&p);
            matching = value && !strcmp(value, locale);
            free(value);
        } else if (!strcmp(key, "schema_version")) {
            tr_space(&p);
            schema = p.p < p.end && *p.p == '1';
            if (schema) p.p++; else { free(key); return 0; }
        } else if (!tr_skip(&p, 0)) { free(key); return 0; }
        free(key);
        if (tr_take(&p, '}')) { tr_space(&p); return schema && matching && labels && p.p == p.end; }
    } while (tr_take(&p, ','));
    return 0;
}
static int tr_port_read(const char *outDir, const char *locale, TrPortCatalog *catalog) {
    char path[1200], *data;
    FILE *fp;
    long size;
    int ok;
    if (snprintf(path, sizeof(path), "%s/translations/port/%s.json", outDir, locale) >= (int)sizeof(path)) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fseek(fp, 0, SEEK_END) || (size = ftell(fp)) < 1 || size > TR_PORT_MAX_FILE || fseek(fp, 0, SEEK_SET)) { fclose(fp); return 0; }
    data = malloc((size_t)size + 1);
    if (!data) { fclose(fp); return 0; }
    ok = fread(data, 1, (size_t)size, fp) == (size_t)size;
    fclose(fp);
    if (ok) { data[size] = 0; ok = tr_port_parse(data, (size_t)size, locale, catalog); }
    free(data);
    return ok;
}
static void tr_port_load(const char *outDir, const char *locale) {
    static TrPortCatalog catalog; /* (big: not on the stack) */
    int i;
    if (tr_port_read(outDir, "en", &catalog)) {
        for (i = 0; i < TR_PORT_TEXT_COUNT; i++) if (catalog.present[i])
            snprintf(sPortText[i], sizeof(sPortText[i]), "%s", catalog.text[i]);
    }
    tr_lines_free(catalog.lines); /* (English lines are the menu's own: none are kept) */
    tr_lines_free(catalog.f1);
    catalog.lines = catalog.f1 = NULL;
    if (strcmp(locale, "en") && tr_port_read(outDir, locale, &catalog)) {
        for (i = 0; i < TR_PORT_TEXT_COUNT; i++) if (catalog.present[i])
            snprintf(sPortText[i], sizeof(sPortText[i]), "%s", catalog.text[i]);
        if (catalog.lines != NULL) {
            fprintf(stderr, "bt3: %d lines of the online menus in %s\n", catalog.lines->count, locale);
        }
        if (catalog.f1 != NULL) {
            fprintf(stderr, "bt3: %d lines of the settings window (F1) in %s\n", catalog.f1->count, locale);
        }
        __atomic_store_n(&sLines, catalog.lines, __ATOMIC_RELEASE); /* (the table before is kept: it may be in use) */
        __atomic_store_n(&sF1, catalog.f1, __ATOMIC_RELEASE);
    } else {
        tr_lines_free(catalog.lines);
        tr_lines_free(catalog.f1);
        __atomic_store_n(&sLines, (TrLines *)NULL, __ATOMIC_RELEASE);
        __atomic_store_n(&sF1, (TrLines *)NULL, __ATOMIC_RELEASE);
    }
    catalog.lines = catalog.f1 = NULL;
}
static const char *tr_resolve(TrRow *r, int depth) {
    TrRow *src;
    if (r == NULL || depth > 8) return NULL;
    if (r->resolved != NULL) return r->resolved;
    src = r->from != NULL ? tr_find(r->from) : NULL;
    return r->resolved = r->from != NULL ? tr_resolve(src, depth + 1) :
                         r->text[0] != 0 ? r->text : r->original;
}
static int tr_prepare(void) {
    int i, j, max;
    char id[96];
    for (i = 0; i < sNRows; i++) {
        TrRow *r = &sRows[i];
        if (tr_resolve(r, 0) == NULL || strlen(r->resolved) > 255 || strchr(r->resolved, '|') != NULL ||
            strlen(r->original) > 255 || strchr(r->original, '|') != NULL) return 0;
        for (j = 0; j < sNGroups; j++) if (strncmp(r->id, sGroups[j].id, strlen(sGroups[j].id)) == 0 && r->id[strlen(sGroups[j].id)] == '/') break;
        if (j == sNGroups) {
            const char *slash = strchr(r->id, '/');
            if (slash == NULL || sNGroups == TR_MAX_GROUPS) return 0;
            sGroups[sNGroups].id = malloc((size_t)(slash - r->id) + 1);
            if (sGroups[sNGroups].id == NULL) return 0;
            memcpy(sGroups[sNGroups].id, r->id, (size_t)(slash - r->id));
            sGroups[sNGroups].id[slash - r->id] = 0;
            sNGroups++;
        }
    }
    for (i = 0; i < sNGroups; i++) {
        size_t bytes = 1;
        max = -1;
        for (j = 0; j < sNRows; j++) {
            int t, row, n = 0;
            if (sscanf(sRows[j].id, "%95[^/]/%d/%d%n", id, &t, &row, &n) == 3 && n == (int)strlen(sRows[j].id) && strcmp(id, sGroups[i].id) == 0 && t == 0 && row >= 0 && row < 40) {
                if (row > max) max = row;
                bytes += strlen(sRows[j].original) + 1;
            }
        }
        if (max < 0) return 0;
        sGroups[i].text = calloc(bytes + (size_t)max + 1, 1);
        if (sGroups[i].text == NULL) return 0;
        for (j = 0; j <= max; j++) {
            TrRow *r;
            snprintf(id, sizeof(id), "%s/0/%d", sGroups[i].id, j);
            r = tr_find(id);
            if (j != 0) strcat(sGroups[i].text, "|");
            if (r != NULL) strcat(sGroups[i].text, r->original);
        }
    }
    for (i = 0; i < 36; i++) {
        snprintf(id, sizeof(id), "stage/%d/%d", i / 4, i % 4);
        if (tr_find(id) == NULL) return 0;
        sStage[i] = tr_find(id)->original;
    }
    for (i = 0; i < 24; i++) {
        snprintf(id, sizeof(id), "song/%d/%d", i / 8, i % 8);
        if (tr_find(id) == NULL) return 0;
        sSong[i] = tr_find(id)->original;
    }
    if (tr_find("timer-white/0/10") == NULL || tr_find("win-counter/0/0") == NULL ||
        tr_find("combo-hits/0/0") == NULL) return 0;
    sMain[0] = sMainOriginal[0] = 0;
    for (i = 0; i < 12; i++) {
        TrRow *r;
        snprintf(id, sizeof(id), "main-6/%d/%d", i / 8, i % 8);
        r = tr_find(id);
        if (r == NULL) return 0;
        if (i == 11) { sItem = r->resolved; sItemOriginal = r->original; }
        else {
            if (strlen(sMain) + strlen(r->resolved) + 2 >= sizeof(sMain) ||
                strlen(sMainOriginal) + strlen(r->original) + 2 >= sizeof(sMainOriginal)) return 0;
            if (i != 0) { strcat(sMain, "|"); strcat(sMainOriginal, "|"); }
            strcat(sMain, r->resolved);
            strcat(sMainOriginal, r->original);
        }
    }
    return 1;
}
static int tr_read(const char *path, const char *locale) {
    FILE *fp = fopen(path, "rb");
    long n;
    char *buf;
    int ok;
    if (fp == NULL) return 0;
    if (fseek(fp, 0, SEEK_END) != 0 || (n = ftell(fp)) < 1 || n > TR_MAX_FILE || fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return 0; }
    buf = malloc((size_t)n + 1);
    if (buf == NULL) { fclose(fp); return 0; }
    ok = fread(buf, 1, (size_t)n, fp) == (size_t)n;
    fclose(fp);
    if (ok) { buf[n] = 0; ok = tr_parse(buf, (size_t)n, locale) && tr_prepare(); }
    free(buf);
    return ok;
}
static int tr_locale_name(const char *name, char *locale, size_t cap) {
    size_t n = strlen(name), i, first;
    if (n < 7 || strcmp(name + n - 5, ".json") != 0 || n - 5 >= cap) return 0;
    first = n - 5;
    for (i = 0; i < first && name[i] >= 'a' && name[i] <= 'z'; i++) {}
    if (i < 2 || i > 3) return 0;
    if (i < first) {
        size_t j;
        if (name[i++] != '-' || first - i < 2 || first - i > 3) return 0;
        for (j = i; j < first; j++) if (!((name[j] >= 'A' && name[j] <= 'Z') || (name[j] >= 'a' && name[j] <= 'z'))) return 0;
    }
    memcpy(locale, name, first);
    locale[first] = 0;
    return 1;
}
static int tr_copy_one(const char *source, const char *destination) {
    FILE *in, *out;
    struct stat st;
    char tmp[1300], buf[8192];
    size_t n;
    int ok = 1;
    if (stat(destination, &st) == 0) return 1;
    in = fopen(source, "rb");
    if (in == NULL) return 0;
    snprintf(tmp, sizeof(tmp), "%s.%ld.part", destination, (long)getpid());
    out = fopen(tmp, "wb");
    if (out == NULL) { fclose(in); return 0; }
    while ((n = fread(buf, 1, sizeof(buf), in)) != 0) if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (ok) ok = rename(tmp, destination) == 0;
    if (!ok) unlink(tmp);
    return ok;
}
/* ---- (part int102) the lines a newer game brings, added to the player's copy of a catalog ----
   The catalogs are copied into the game's text folder once (tr_copy_one: never over a copy that is there, which the
   player may have edited). So a line added by a later release (the update's notice, a new menu line) never reached a
   player who already had the copy: it read in English. Now, once a run, each bundled labels/ and port/ catalog is
   compared with the player's copy by entry id, and the entries the copy lacks are written into it, at the end of its
   "labels", as the bundled file has them. Nothing the copy has is changed: its entries (texts and edits), their order,
   its other keys, its line ends; "labels_count" is raised by as many only when it was the copy's count. A copy that
   does not read as a catalog of the same locale is left alone. A copy that has everything is not written. The disc's
   text catalogs (ui/) are not touched (they are made from the player's disc). */
typedef struct TrEntry { char *id; size_t from, to; } TrEntry; /* an entry of "labels": its id, its text's bytes */
typedef struct TrDoc {
    TrEntry *entry;
    int count, cap;
    size_t open, close;             /* the labels object's '{' and '}' */
    size_t countFrom, countTo;      /* "labels_count"'s digits (countTo 0: none) */
    long countValue;
    char *locale;
} TrDoc;
enum { TR_MERGE_MAX_FILE = 4 * 1024 * 1024 };
static void tr_doc_free(TrDoc *d) {
    int i;
    for (i = 0; i < d->count; i++) free(d->entry[i].id);
    free(d->entry);
    free(d->locale);
    memset(d, 0, sizeof(*d));
}
static int tr_doc_add(TrDoc *d, char *id, size_t from, size_t to) {
    if (d->count == d->cap) {
        int cap = d->cap != 0 ? d->cap * 2 : 256;
        TrEntry *grown = realloc(d->entry, (size_t)cap * sizeof(*grown));
        if (grown == NULL) return 0;
        d->entry = grown; d->cap = cap;
    }
    d->entry[d->count].id = id; d->entry[d->count].from = from; d->entry[d->count].to = to;
    d->count++;
    return 1;
}
/* Reads a catalog's shape: where each entry of "labels" is, its closing brace, labels_count, locale. 0: not a catalog. */
static int tr_doc_parse(const char *buf, size_t size, TrDoc *d) {
    TrParser p = {buf, buf + size};
    char *key;
    int labels = 0;
    memset(d, 0, sizeof(*d));
    if (!tr_take(&p, '{')) return 0;
    do {
        key = tr_string(&p);
        if (key == NULL || !tr_take(&p, ':')) { free(key); goto fail; }
        if (!strcmp(key, "labels")) {
            tr_space(&p);
            if (p.p >= p.end || *p.p != '{') { free(key); goto fail; }
            d->open = (size_t)(p.p - buf);
            p.p++;
            tr_space(&p);
            if (p.p < p.end && *p.p == '}') { d->close = (size_t)(p.p - buf); p.p++; labels = 1; }
            else do {
                const char *from;
                char *id;
                tr_space(&p);
                from = p.p;
                id = tr_string(&p);
                if (id == NULL || !tr_take(&p, ':') || !tr_skip(&p, 0) || !tr_doc_add(d, id, (size_t)(from - buf), (size_t)(p.p - buf))) {
                    free(id); free(key); goto fail;
                }
                tr_space(&p);
                if (p.p < p.end && *p.p == '}') { d->close = (size_t)(p.p - buf); p.p++; labels = 1; break; }
            } while (tr_take(&p, ','));
            if (!labels) { free(key); goto fail; }
        } else if (!strcmp(key, "labels_count")) {
            tr_space(&p);
            d->countFrom = (size_t)(p.p - buf);
            d->countValue = 0;
            while (p.p < p.end && *p.p >= '0' && *p.p <= '9' && d->countValue < 100000000L) d->countValue = d->countValue * 10 + (*p.p++ - '0');
            d->countTo = (size_t)(p.p - buf);
            if (d->countTo == d->countFrom) { free(key); goto fail; }
        } else if (!strcmp(key, "locale")) {
            free(d->locale);
            d->locale = tr_string(&p);
            if (d->locale == NULL) { free(key); goto fail; }
        } else if (!tr_skip(&p, 0)) { free(key); goto fail; }
        free(key);
        if (tr_take(&p, '}')) { tr_space(&p); if (labels && d->locale != NULL && p.p == p.end) return 1; goto fail; }
    } while (tr_take(&p, ','));
fail:
    tr_doc_free(d);
    return 0;
}
static char *tr_slurp(const char *path, size_t *size) {
    FILE *fp = fopen(path, "rb");
    long n;
    char *buf;
    if (fp == NULL) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0 || (n = ftell(fp)) < 1 || n > TR_MERGE_MAX_FILE || fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
    buf = malloc((size_t)n + 1);
    if (buf != NULL && fread(buf, 1, (size_t)n, fp) != (size_t)n) { free(buf); buf = NULL; }
    fclose(fp);
    if (buf != NULL) { buf[n] = 0; *size = (size_t)n; }
    return buf;
}
static int tr_id_cmp(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
typedef struct TrOut { char *buf; size_t len, cap; int failed; } TrOut;
static void tr_put(TrOut *o, const char *s, size_t n) {
    if (o->failed) return;
    if (o->len + n + 1 > o->cap) {
        size_t cap = (o->len + n + 1) * 2;
        char *grown = realloc(o->buf, cap);
        if (grown == NULL) { o->failed = 1; return; }
        o->buf = grown; o->cap = cap;
    }
    memcpy(o->buf + o->len, s, n);
    o->len += n;
    o->buf[o->len] = 0;
}
/* Text of the bundled file put with the copy's line ends (crlf: "\r\n", else "\n"). */
static void tr_put_eol(TrOut *o, const char *s, size_t n, int crlf) {
    size_t i, start = 0;
    for (i = 0; i < n; i++) {
        if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n') { tr_put(o, s + start, i - start); start = i + 1; continue; }
        if (s[i] == '\n') { tr_put(o, s + start, i - start); tr_put(o, crlf ? "\r\n" : "\n", crlf ? 2 : 1); start = i + 1; }
    }
    tr_put(o, s + start, n - start);
}
/* Replaces path with data (a temporary file beside it, then renamed over it). */
static int tr_write_over(const char *path, const char *data, size_t size) {
    char tmp[1300];
    FILE *out;
    int ok;
    if (snprintf(tmp, sizeof(tmp), "%s.%ld.part", path, (long)getpid()) >= (int)sizeof(tmp)) return 0;
    out = fopen(tmp, "wb");
    if (out == NULL) return 0;
    ok = fwrite(data, 1, size, out) == size;
    if (fclose(out) != 0) ok = 0;
#ifdef _WIN32
    if (ok) ok = MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (ok) ok = rename(tmp, path) == 0;
#endif
    if (!ok) unlink(tmp);
    return ok;
}
/* The entries of `source` (the bundled catalog) that `destination` (the player's copy) lacks, added to it. The number
   added (0: nothing written), or -1 when the copy was left alone (not readable as a catalog of the same locale, ...). */
static int tr_merge_one(const char *source, const char *destination) {
    char *src = NULL, *dst = NULL;
    const char **have = NULL;
    size_t srcSize = 0, dstSize = 0, at;
    TrDoc s, d;
    TrOut o = {0};
    int i, added = 0, crlf, result = -1;
    memset(&s, 0, sizeof(s)); memset(&d, 0, sizeof(d));
    if ((src = tr_slurp(source, &srcSize)) == NULL || (dst = tr_slurp(destination, &dstSize)) == NULL ||
        !tr_doc_parse(src, srcSize, &s) || !tr_doc_parse(dst, dstSize, &d) || strcmp(s.locale, d.locale) != 0) goto done;
    have = malloc(((size_t)d.count + 1) * sizeof(*have));
    if (have == NULL) goto done;
    for (i = 0; i < d.count; i++) have[i] = d.entry[i].id;
    qsort(have, (size_t)d.count, sizeof(*have), tr_id_cmp);
    crlf = strstr(dst, "\r\n") != NULL;
    /* the copy up to its last entry's end (or the labels' '{'), then each missing entry on its own line with the
       copy's indent (the whitespace before its first entry; else the bundled file's), then the rest of the copy */
    at = d.count > 0 ? d.entry[d.count - 1].to : d.open + 1;
    for (i = 0; i < s.count; i++) {
        const char *id = s.entry[i].id;
        if (bsearch(&id, have, (size_t)d.count, sizeof(*have), tr_id_cmp) == NULL) added++;
    }
    if (added == 0) { result = 0; goto done; }
    {
        const char *base = d.count > 0 ? dst : src;
        size_t first = d.count > 0 ? d.entry[0].from : s.entry[0].from, ws = first;
        int recount = d.countTo != 0 && d.countValue == d.count, wrote = 0;
        char number[24];
        while (ws > 0 && (base[ws - 1] == ' ' || base[ws - 1] == '\t' || base[ws - 1] == '\r' || base[ws - 1] == '\n')) ws--;
        snprintf(number, sizeof(number), "%ld", d.countValue + added);
        /* (labels_count may be before or after "labels": the two edits in the file's order) */
        if (recount && d.countFrom < at) {
            tr_put(&o, dst, d.countFrom);
            tr_put(&o, number, strlen(number));
            tr_put(&o, dst + d.countTo, at - d.countTo);
        } else {
            tr_put(&o, dst, at);
        }
        for (i = 0; i < s.count; i++) {
            const char *id = s.entry[i].id;
            if (bsearch(&id, have, (size_t)d.count, sizeof(*have), tr_id_cmp) != NULL) continue;
            if (d.count > 0 || wrote) tr_put(&o, ",", 1);
            if (first > ws) tr_put_eol(&o, base + ws, first - ws, crlf);
            else tr_put(&o, " ", 1);
            tr_put_eol(&o, src + s.entry[i].from, s.entry[i].to - s.entry[i].from, crlf);
            wrote = 1;
        }
        if (recount && d.countFrom >= at) {
            tr_put(&o, dst + at, d.countFrom - at);
            tr_put(&o, number, strlen(number));
            tr_put(&o, dst + d.countTo, dstSize - d.countTo);
        } else {
            tr_put(&o, dst + at, dstSize - at);
        }
    }
    if (o.failed || o.len > TR_MAX_FILE) {
        fprintf(stderr, "bt3: translations: %s not completed (%s)\n", destination, o.failed ? "no memory" : "it would be too big");
        goto done;
    }
    { /* (what is written has to read back as the same catalog with every entry) */
        TrDoc check;
        int ok = tr_doc_parse(o.buf, o.len, &check) && check.count == d.count + added;
        if (ok) tr_doc_free(&check);
        if (!ok) { fprintf(stderr, "bt3: translations: %s not completed (the result did not read back)\n", destination); goto done; }
    }
    if (!tr_write_over(destination, o.buf, o.len)) {
        fprintf(stderr, "bt3: translations: %s could not be written\n", destination);
        goto done;
    }
    fprintf(stderr, "bt3: translations: %d new line%s added to %s (its own lines kept)\n", added, added == 1 ? "" : "s", destination);
    result = added;
done:
    tr_doc_free(&s); tr_doc_free(&d);
    free(have); free(src); free(dst); free(o.buf);
    return result;
}
static void tr_copy_catalogs(const char *root, const char *kind, const char *destinationDir, int merge) {
    char source[1200], destination[1200], sourceDir[1200], locale[16];
    if (snprintf(sourceDir, sizeof(sourceDir), "%s/%s", root, kind) >= (int)sizeof(sourceDir)) return;
#ifdef _WIN32
    {
        struct _finddata_t entry;
        intptr_t handle;
        if (snprintf(source, sizeof(source), "%s/*.json", sourceDir) >= (int)sizeof(source)) return;
        handle = _findfirst(source, &entry);
        if (handle == -1) return;
        do {
            if (!tr_locale_name(entry.name, locale, sizeof(locale))) continue;
            if (snprintf(source, sizeof(source), "%s/%s", sourceDir, entry.name) >= (int)sizeof(source) ||
                snprintf(destination, sizeof(destination), "%s/%s", destinationDir, entry.name) >= (int)sizeof(destination)) continue;
            if (!merge || access(destination, 0) != 0) tr_copy_one(source, destination);
            else tr_merge_one(source, destination);
        } while (_findnext(handle, &entry) == 0);
        _findclose(handle);
    }
#else
    {
        DIR *dir = opendir(sourceDir);
        struct dirent *entry;
        if (!dir) return;
        while ((entry = readdir(dir)) != NULL) {
            if (!tr_locale_name(entry->d_name, locale, sizeof(locale))) continue;
            if (snprintf(source, sizeof(source), "%s/%s", sourceDir, entry->d_name) >= (int)sizeof(source) ||
                snprintf(destination, sizeof(destination), "%s/%s", destinationDir, entry->d_name) >= (int)sizeof(destination)) continue;
            if (!merge || access(destination, 0) != 0) tr_copy_one(source, destination);
            else tr_merge_one(source, destination);
        }
        closedir(dir);
    }
#endif
}
/* The folder of the bundled catalogs: from the working folder (a source checkout's port/translations, a release's
   translations), or else from the program's own folder (a release started from elsewhere: a shortcut, a terminal in
   another folder; a checkout's port/build/<program>), as the fonts are found (menu_text.c). 0: none. */
static int tr_bundled_dir(char *out, size_t size) {
    static const char *const kHere[] = {"port/translations", "translations"};
    static const char *const kByProgram[] = {"translations", "../translations"};
    char exe[1024], path[1300], *slash;
    long n;
    int i;
    for (i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%s/labels/en.json", kHere[i]);
        if (access(path, 0) == 0) { snprintf(out, size, "%s", kHere[i]); return 1; }
    }
#ifdef _WIN32
    n = (long)GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
#elif defined(__APPLE__)
    { uint32_t cap = sizeof(exe) - 1; n = _NSGetExecutablePath(exe, &cap) == 0 ? (long)strlen(exe) : -1; }
#else
    n = (long)readlink("/proc/self/exe", exe, sizeof(exe) - 1);
#endif
    if (n <= 0 || n >= (long)sizeof(exe) - 1) return 0;
    exe[n] = 0;
    slash = strrchr(exe, '/');
#ifdef _WIN32
    if (strrchr(exe, '\\') > slash) slash = strrchr(exe, '\\');
#endif
    if (slash == NULL) return 0;
    slash[1] = 0;
    for (i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%s%s/labels/en.json", exe, kByProgram[i]);
        if (access(path, 0) == 0) { snprintf(out, size, "%s%s", exe, kByProgram[i]); return 1; }
    }
    return 0;
}
/* (part int102) one at a time (the language list, the catalog's load and the menu text may ask from their threads), and
   the new lines added once a run for a folder (tr_merge_one; later calls only copy what is missing, as before) */
static pthread_mutex_t sCopyLock = PTHREAD_MUTEX_INITIALIZER;
static char sMergedFor[1200];
static void tr_copy_all(const char *outDir, const char *labelsDir) {
    const char *src = NULL;
    char catalogDir[1200], bundled[1100];
    int i, merge;
    static const char *const extraCatalogs[] = {"ui", "port"};
    if (tr_bundled_dir(bundled, sizeof(bundled))) src = bundled;
    if (src == NULL) return;
    pthread_mutex_lock(&sCopyLock);
    merge = strcmp(sMergedFor, outDir) != 0;
    if (merge) snprintf(sMergedFor, sizeof(sMergedFor), "%s", outDir);
    tr_copy_catalogs(src, "labels", labelsDir, merge);
    for (i = 0; i < (int)(sizeof(extraCatalogs) / sizeof(extraCatalogs[0])); i++) {
        if (snprintf(catalogDir, sizeof(catalogDir), "%s/translations/%s", outDir, extraCatalogs[i]) >= (int)sizeof(catalogDir)) continue;
#ifdef _WIN32
        _mkdir(catalogDir);
#else
        mkdir(catalogDir, 0755);
#endif
        /* (ui/: the disc's text, made from the player's disc: copied when missing only, as before) */
        tr_copy_catalogs(src, extraCatalogs[i], catalogDir, merge && strcmp(extraCatalogs[i], "ui") != 0);
    }
    pthread_mutex_unlock(&sCopyLock);
}
static int tr_translation_dir(const char *outDir, char *dir, size_t size) {
    char parent[1200];
    if (snprintf(parent, sizeof(parent), "%s/translations", outDir) >= (int)sizeof(parent) ||
        snprintf(dir, size, "%s/labels", parent) >= (int)size) return 0;
#ifdef _WIN32
    _mkdir(outDir);
    _mkdir(parent);
    _mkdir(dir);
#else
    mkdir(outDir, 0755);
    mkdir(parent, 0755);
    mkdir(dir, 0755);
#endif
    return 1;
}
/* Move catalogs from an older folder without replacing user edits in translations/labels. */
static void tr_migrate(const char *outDir, const char *dir) {
    char oldPath[1200], newPath[1200], locale[16];
#ifdef _WIN32
    struct _finddata_t entry;
    intptr_t handle;
    if (snprintf(oldPath, sizeof(oldPath), "%s/*.json", outDir) >= (int)sizeof(oldPath)) return;
    handle = _findfirst(oldPath, &entry);
    if (handle == -1) return;
    do {
        if (!tr_locale_name(entry.name, locale, sizeof(locale))) continue;
        if (snprintf(oldPath, sizeof(oldPath), "%s/%s", outDir, entry.name) >= (int)sizeof(oldPath) ||
            snprintf(newPath, sizeof(newPath), "%s/%s", dir, entry.name) >= (int)sizeof(newPath)) continue;
        if (access(newPath, 0) != 0) rename(oldPath, newPath);
    } while (_findnext(handle, &entry) == 0);
    _findclose(handle);
#else
    DIR *folder = opendir(outDir);
    struct dirent *entry;
    if (folder == NULL) return;
    while ((entry = readdir(folder)) != NULL) {
        if (!tr_locale_name(entry->d_name, locale, sizeof(locale))) continue;
        if (snprintf(oldPath, sizeof(oldPath), "%s/%s", outDir, entry->d_name) >= (int)sizeof(oldPath) ||
            snprintf(newPath, sizeof(newPath), "%s/%s", dir, entry->d_name) >= (int)sizeof(newPath)) continue;
        if (access(newPath, 0) != 0) rename(oldPath, newPath);
    }
    closedir(folder);
#endif
}
static void tr_migrate_all(const char *outDir, const char *labelsDir) {
    char oldDir[1200];
    /* translations/ui now holds disc UI/dialog text, not legacy label catalogs. */
    if (snprintf(oldDir, sizeof(oldDir), "%s/translations", outDir) < (int)sizeof(oldDir))
        tr_migrate(oldDir, labelsDir);
    tr_migrate(outDir, labelsDir);
}
static int tr_order(TrParser *p, int *out) {
    int value = 0;
    tr_space(p);
    if (p->p >= p->end || *p->p < '0' || *p->p > '9') return 0;
    do {
        int digit = *p->p++ - '0';
        if (value > (INT_MAX - digit) / 10) return 0;
        value = value * 10 + digit;
    } while (p->p < p->end && *p->p >= '0' && *p->p <= '9');
    *out = value;
    return 1;
}

static int tr_metadata(const char *path, const char *locale, MenuTranslationOption *out) {
    FILE *fp = fopen(path, "rb");
    TrParser p;
    char *buf, *key, *value;
    long bytes;
    int schema = 0, matching = 0, named = 0, labels = 0, ok = 0;
    if (fp == NULL) return 0;
    if (fseek(fp, 0, SEEK_END) != 0 || (bytes = ftell(fp)) < 1 || bytes > TR_MAX_FILE || fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return 0; }
    buf = malloc((size_t)bytes + 1);
    if (buf == NULL) { fclose(fp); return 0; }
    if (fread(buf, 1, (size_t)bytes, fp) != (size_t)bytes) { fclose(fp); free(buf); return 0; }
    fclose(fp);
    p.p = buf; p.end = buf + bytes;
    if (tr_take(&p, '{')) do {
        key = tr_string(&p);
        if (key == NULL || !tr_take(&p, ':')) { free(key); break; }
        if (strcmp(key, "name") == 0 || strcmp(key, "locale") == 0) {
            value = tr_string(&p);
            if (value == NULL) { free(key); break; }
            if (strcmp(key, "name") == 0 && value[0] != 0 && strlen(value) < sizeof(out->name)) {
                snprintf(out->name, sizeof(out->name), "%s", value); named = 1;
            }
            if (strcmp(key, "locale") == 0) matching = strcmp(value, locale) == 0;
            free(value);
        } else if (strcmp(key, "order") == 0) {
            if (!tr_order(&p, &out->order)) { free(key); break; }
        } else if (strcmp(key, "schema_version") == 0) {
            tr_space(&p);
            schema = p.p < p.end && *p.p == '1';
            if (schema) p.p++; else { free(key); break; }
        } else {
            if (strcmp(key, "labels") == 0) labels = 1;
            if (!tr_skip(&p, 0)) { free(key); break; }
        }
        free(key);
        if (tr_take(&p, '}')) { tr_space(&p); ok = schema && matching && named && labels && p.p == p.end; break; }
    } while (tr_take(&p, ','));
    free(buf);
    return ok;
}
static int tr_option(const char *dir, const char *name, MenuTranslationOption *out) {
    char path[1200], locale[16];
    if (!tr_locale_name(name, locale, sizeof(locale)) || snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path)) return 0;
    memset(out, 0, sizeof(*out));
    out->order = INT_MAX;
    if (!tr_metadata(path, locale, out)) return 0;
    snprintf(out->locale, sizeof(out->locale), "%s", locale);
    return 1;
}
/* The UI catalog is much larger than a label catalog. Its locale metadata is before "labels",
   so the language list can read just the header rather than every translated line. */
static int tr_ui_option(const char *dir, const char *name, MenuTranslationOption *out) {
    char path[1200], locale[16], buf[4096], *key, *value;
    TrParser p;
    FILE *fp;
    size_t n;
    int schema = 0, matching = 0, named = 0, labels = 0;
    if (!tr_locale_name(name, locale, sizeof(locale)) || snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path)) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    n = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    p.p = buf; p.end = buf + n;
    memset(out, 0, sizeof(*out)); out->order = INT_MAX;
    if (!tr_take(&p, '{')) return 0;
    do {
        key = tr_string(&p);
        if (!key || !tr_take(&p, ':')) { free(key); return 0; }
        if (!strcmp(key, "labels")) { labels = tr_take(&p, '{'); free(key); break; }
        if (!strcmp(key, "name") || !strcmp(key, "locale")) {
            value = tr_string(&p);
            if (!value) { free(key); return 0; }
            if (!strcmp(key, "name") && value[0] && strlen(value) < sizeof(out->name)) {
                snprintf(out->name, sizeof(out->name), "%s", value); named = 1;
            }
            if (!strcmp(key, "locale")) matching = !strcmp(value, locale);
            free(value);
        } else if (!strcmp(key, "order")) {
            if (!tr_order(&p, &out->order)) { free(key); return 0; }
        } else if (!strcmp(key, "schema_version")) {
            tr_space(&p); schema = p.p < p.end && *p.p == '1';
            if (schema) p.p++; else { free(key); return 0; }
        } else if (!tr_skip(&p, 0)) { free(key); return 0; }
        free(key);
        if (tr_take(&p, '}')) break;
    } while (tr_take(&p, ','));
    if (!schema || !matching || !named || !labels) return 0;
    snprintf(out->locale, sizeof(out->locale), "%s", locale);
    return 1;
}
static void tr_list_extra(const char *dirPath, MenuTranslationOption *out, int capacity, int *count, int large) {
#ifdef _WIN32
    struct _finddata_t entry;
    intptr_t handle;
    char pattern[1200];
    if (snprintf(pattern, sizeof(pattern), "%s/*.json", dirPath) >= (int)sizeof(pattern) ||
        (handle = _findfirst(pattern, &entry)) == -1) return;
    do {
        MenuTranslationOption option;
        int i;
        if (!(large ? tr_ui_option(dirPath, entry.name, &option) : tr_option(dirPath, entry.name, &option))) continue;
        for (i = 0; i < *count && strcmp(out[i].locale, option.locale) != 0; i++) {}
        if (i == *count && *count < capacity) out[(*count)++] = option;
    } while (_findnext(handle, &entry) == 0);
    _findclose(handle);
#else
    DIR *dir = opendir(dirPath);
    struct dirent *entry;
    if (!dir) return;
    while ((entry = readdir(dir)) != NULL) {
        MenuTranslationOption option;
        int i;
        if (!(large ? tr_ui_option(dirPath, entry->d_name, &option) : tr_option(dirPath, entry->d_name, &option))) continue;
        for (i = 0; i < *count && strcmp(out[i].locale, option.locale) != 0; i++) {}
        if (i == *count && *count < capacity) out[(*count)++] = option;
    }
    closedir(dir);
#endif
}
int MenuTranslation_List(const char *outDir, MenuTranslationOption *out, int capacity) {
    char dirPath[1200], extraDir[1200];
    int count = 0, i, j;
    if (outDir == NULL || out == NULL || capacity <= 0) return 0;
    if (!tr_translation_dir(outDir, dirPath, sizeof(dirPath))) return 0;
    tr_migrate_all(outDir, dirPath);
    tr_copy_all(outDir, dirPath);
    UiText_ExtractOnStartup(outDir);
#ifdef _WIN32
    {
        struct _finddata_t entry;
        intptr_t handle;
        char pattern[1200];
        snprintf(pattern, sizeof(pattern), "%s/*.json", dirPath);
        handle = _findfirst(pattern, &entry);
        if (handle != -1) {
            do { if (count < capacity && tr_option(dirPath, entry.name, &out[count])) count++; }
            while (_findnext(handle, &entry) == 0);
            _findclose(handle);
        }
    }
#else
    {
        DIR *dir = opendir(dirPath);
        struct dirent *entry;
        if (dir != NULL) {
            while ((entry = readdir(dir)) != NULL) if (count < capacity && tr_option(dirPath, entry->d_name, &out[count])) count++;
            closedir(dir);
        }
    }
#endif
    if (snprintf(extraDir, sizeof(extraDir), "%s/translations/ui", outDir) < (int)sizeof(extraDir))
        tr_list_extra(extraDir, out, capacity, &count, 1);
    if (snprintf(extraDir, sizeof(extraDir), "%s/translations/port", outDir) < (int)sizeof(extraDir))
        tr_list_extra(extraDir, out, capacity, &count, 0);
    /* Explicit order first, then name and locale for missing or duplicate order values. */
    for (i = 0; i < count; i++) for (j = i + 1; j < count; j++) {
        int byName = strcmp(out[j].name, out[i].name);
        if (out[j].order < out[i].order ||
            (out[j].order == out[i].order &&
             (byName < 0 || (byName == 0 && strcmp(out[j].locale, out[i].locale) < 0)))) {
            MenuTranslationOption swap = out[i]; out[i] = out[j]; out[j] = swap;
        }
    }
    return count;
}
/* (part int102) The last list of languages made (MenuTranslation_Available), for MenuTranslation_BootPending: that one
   is asked every frame by the update's notice (gs/ui.cpp box_place), and making the list reads, copies and parses the
   catalogs (and makes folders): file work on the drawing thread, every frame. The list is remembered instead; every
   new Available (the first start's language list, F1's) refreshes it. */
enum { TR_BOOT_OPTIONS = 256 };
static MenuTranslationOption sBootOptions[TR_BOOT_OPTIONS];
static int sBootCount = -1; /* -1: no list made yet */
static pthread_mutex_t sBootLock = PTHREAD_MUTEX_INITIALIZER;
int MenuTranslation_Available(MenuTranslationOption *out, int capacity) {
    const char *data = getenv("BT3_DATA"), *folder = getenv("BT3_MENU_FONT");
    char path[1200];
    int count;
    if (folder == NULL || folder[0] == '\0') {
        snprintf(path, sizeof(path), "%s/game-text", data != NULL ? data : "gamedata");
        folder = path;
    }
    count = MenuTranslation_List(folder, out, capacity);
    if (out != NULL && count >= 0) {
        int n = count < TR_BOOT_OPTIONS ? count : TR_BOOT_OPTIONS;
        pthread_mutex_lock(&sBootLock);
        memcpy(sBootOptions, out, (size_t)n * sizeof(*out));
        sBootCount = n;
        pthread_mutex_unlock(&sBootLock);
    }
    return count;
}
extern int Port_NetSession(void); /* gs/net.c: an online session (begun without starting the program again too) */
/* ---- (part idioma102) The first language of a new install: the system's ----
   A player with no menu_lang saved (a new install: the release's starting settings have none since 1.0.2) is not
   asked any more: Spanish when the system's first preferred language is Spanish (es, es-AR, es-ES...) and this install
   has Spanish, else English (also for German, French...: only es / en for now). It is saved as menu_lang, as a choice
   in the language list would be, and the Menu / Battle fonts move off "Original" as MenuTranslation_SaveChoice does.
   A saved menu_lang (en too: there is no knowing whether it was chosen) is never changed; BT3_MENU_LANG and
   "Show language selector at startup" are as before. The system's language: Port_SystemLanguage (gs/a11y.c, SDL);
   BT3_TEST_SYSTEM_LANG=<code> stands for it (testing).
   Two steps, because the first can be reached with menu_text.c's lock held (menu_text_dirs > BootPending >
   ShouldPrompt), where no font function may be called: tr_system_decide saves menu_lang only; the fonts follow at
   MenuTranslation_SystemDefault (F1's start, the first start's language screen), where no such lock is held. */
extern int Port_SystemLanguage(char *out, int size); /* gs/a11y.c: the language of the system's first locale ("es"), 0 none */
static pthread_mutex_t sSysLock = PTHREAD_MUTEX_INITIALIZER;
static int sSysState;     /* 0 not decided yet; 1 decided and saved, the fonts not done; 2 nothing more to do */
static char sSysChoice[16];
static void tr_choice_fonts(const char *locale, int apply);
static int tr_offers(const MenuTranslationOption *options, int count, const char *outDir, const char *locale) {
    int i;
    if (options != NULL) {
        for (i = 0; i < count; i++) if (strcmp(options[i].locale, locale) == 0) return 1;
        return 0;
    }
    if (outDir != NULL) { /* (no list at hand: a catalog of any of the three kinds) */
        static const char *const kinds[] = {"labels", "port", "ui"};
        char path[1200];
        for (i = 0; i < 3; i++) {
            if (snprintf(path, sizeof(path), "%s/translations/%s/%s.json", outDir, kinds[i], locale) < (int)sizeof(path) &&
                access(path, 0) == 0) return 1;
        }
    }
    return 0;
}
/* Decides and saves the first language when none is saved. 1: it was decided now or before (no list to show). */
static int tr_system_decide(const MenuTranslationOption *options, int count, const char *outDir) {
    char saved[16], system[16];
    const char *override = getenv("BT3_MENU_LANG");
    int decided;
    if (getenv("BT3_NET_SESSION") != NULL || Port_NetSession() || getenv("BT3_PAD_PLAY") != NULL ||
        getenv("BT3_PAD_TABLE") != NULL || getenv("BT3_SYNCTEST") != NULL) return 0; /* (sessions, recorded runs: English, as before) */
    pthread_mutex_lock(&sSysLock);
    if (sSysState == 0) {
        Port_SettingText("menu_lang", "", saved, sizeof(saved));
        if ((override != NULL && override[0] != '\0') || saved[0] != '\0') {
            sSysState = 2;
        } else {
            const char *test = getenv("BT3_TEST_SYSTEM_LANG");
            const char *pick = "en";
            system[0] = 0;
            if (test != NULL) {
                size_t n = strcspn(test, "-_.");
                snprintf(system, sizeof(system), "%.*s", (int)(n < sizeof(system) ? n : sizeof(system) - 1), test);
            } else if (!Port_SystemLanguage(system, sizeof(system))) {
                system[0] = 0;
            }
            if ((strcmp(system, "es") == 0 || strcmp(system, "ES") == 0) && tr_offers(options, count, outDir, "es")) pick = "es";
            snprintf(sSysChoice, sizeof(sSysChoice), "%s", pick);
            Port_SettingTextSave("menu_lang", pick);
            Port_SettingsWrite();
            __atomic_store_n(&sBootChoiceMade, 1, __ATOMIC_RELEASE);
            sSysState = 1;
            fprintf(stderr, "bt3: language: none saved yet: %s, from the system's language (%s%s)\n", pick,
                    system[0] != 0 ? system : "unknown", test != NULL ? ", BT3_TEST_SYSTEM_LANG" : "");
        }
    }
    decided = sSysChoice[0] != 0;
    pthread_mutex_unlock(&sSysLock);
    return decided;
}
void MenuTranslation_SystemDefault(const MenuTranslationOption *options, int count) {
    char choice[16];
    if (options == NULL || count <= 1 || getenv("BT3_NET_SESSION") != NULL || Port_NetSession() ||
        getenv("BT3_PAD_PLAY") != NULL || getenv("BT3_PAD_TABLE") != NULL || getenv("BT3_SYNCTEST") != NULL ||
        Port_Setting("language_prompt_always", 0) != 0) return; /* (as MenuTranslation_ShouldPrompt) */
    tr_system_decide(options, count, NULL);
    pthread_mutex_lock(&sSysLock);
    choice[0] = 0;
    if (sSysState == 1) {
        sSysState = 2;
        snprintf(choice, sizeof(choice), "%s", sSysChoice);
    }
    pthread_mutex_unlock(&sSysLock);
    if (choice[0] != 0 && strcmp(choice, "en") != 0) {
        tr_choice_fonts(choice, 1);
        Port_SettingsWrite();
    }
}
int MenuTranslation_ShouldPrompt(const MenuTranslationOption *options, int count) {
    char saved[16];
    int i;
    const char *override = getenv("BT3_MENU_LANG");
    if (count <= 1 || options == NULL || (override != NULL && override[0] != '\0') ||
        getenv("BT3_NET_SESSION") != NULL || Port_NetSession() || getenv("BT3_PAD_PLAY") != NULL ||
        getenv("BT3_PAD_TABLE") != NULL || getenv("BT3_SYNCTEST") != NULL) return 0;
    if (__atomic_load_n(&sBootChoiceMade, __ATOMIC_ACQUIRE)) return 0;
    if (Port_Setting("language_prompt_always", 0) != 0) return 1;
    Port_SettingText("menu_lang", "", saved, sizeof(saved));
    for (i = 0; i < count; i++) if (strcmp(options[i].locale, saved) == 0) return 0;
    if (saved[0] == '\0' && tr_system_decide(options, count, NULL)) return 0; /* (part idioma102: no list, the system's) */
    return 1;
}
/* Whether the first start's language list is still due. (part int102) The list of languages is made once (the first
   call, or any Available since); after that this is only the remembered list against the settings: no file work. */
int MenuTranslation_BootPending(void) {
    int pending;
    pthread_mutex_lock(&sBootLock);
    if (sBootCount < 0) {
        MenuTranslationOption options[TR_BOOT_OPTIONS];
        pthread_mutex_unlock(&sBootLock);
        MenuTranslation_Available(options, TR_BOOT_OPTIONS); /* (it remembers the list) */
        pthread_mutex_lock(&sBootLock);
    }
    pending = MenuTranslation_ShouldPrompt(sBootOptions, sBootCount < 0 ? 0 : sBootCount);
    pthread_mutex_unlock(&sBootLock);
    return pending;
}
/* ("Original" cannot draw translated labels: for a language other than English the Menu / Battle font that is
   "Original" is saved as the default font, DejaVu Sans Condensed Bold / Anton (the owner, 2026-11-27; the list's first
   one only when the list lacks it). apply (part idioma102, the system's first language): also put in use now. */
static void tr_choice_fonts(const char *locale, int apply) {
    static const char *const keys[] = {"menu_font_id", "battle_font_id"};
    static const int settings[] = {MENU_TEXT_MENU, MENU_TEXT_BATTLE};
    int k;
    if (strcmp(locale, "en") == 0) return;
    for (k = 0; k < 2; k++) {
        if (MenuText_SavedFontId(keys[k], settings[k]) == 0) {
            int id = MenuText_DefaultFontId(settings[k]);
            id = id != 0 ? id : MenuText_FirstFontId(settings[k]);
            Port_SettingSave(keys[k], id);
            if (apply && id != 0) {
                if (k == 0) MenuText_SetFontId(id);
                else MenuText_SetBattleFontId(id);
            }
        }
    }
}
void MenuTranslation_SaveChoice(const char *locale) {
    if (locale == NULL || locale[0] == '\0') return;
    Port_SettingTextSave("menu_lang", locale);
    __atomic_store_n(&sBootChoiceMade, 1, __ATOMIC_RELEASE);
    tr_choice_fonts(locale, 0);
    Port_SettingsWrite();
}
int MenuTranslation_Load(const char *outDir, char *why, size_t whyLen) {
    const char *wanted = getenv("BT3_MENU_LANG");
    char saved[16];
    char path[1200], dirPath[1200], filename[32], locale[16], uiPath[1200], portPath[1200];
    int ok = 0;
    if (wanted == NULL || wanted[0] == 0) {
        Port_SettingText("menu_lang", "", saved, sizeof(saved));
        if (saved[0] == 0 && outDir != NULL && outDir[0] != 0) { /* (part idioma102: none saved yet: the system's) */
            tr_system_decide(NULL, 0, outDir);
            pthread_mutex_lock(&sSysLock);
            snprintf(saved, sizeof(saved), "%s", sSysChoice);
            pthread_mutex_unlock(&sSysLock);
        }
        if (saved[0] == 0) snprintf(saved, sizeof(saved), "en");
        wanted = saved;
    }
    if (snprintf(filename, sizeof(filename), "%s.json", wanted) >= (int)sizeof(filename) ||
        !tr_locale_name(filename, locale, sizeof(locale))) {
        if (why != NULL) snprintf(why, whyLen, "invalid menu language code");
        return 0;
    }
    if (outDir == NULL || outDir[0] == 0 || !tr_translation_dir(outDir, dirPath, sizeof(dirPath)) ||
        snprintf(path, sizeof(path), "%s/%s", dirPath, filename) >= (int)sizeof(path)) return 0;
    pthread_mutex_lock(&sLock);
    /* Text pointers are used by the renderer, so keep the first loaded catalog for this run. */
    if (__atomic_load_n(&sReady, __ATOMIC_ACQUIRE)) { ok = 1; goto done; }
    tr_clear();
    tr_migrate_all(outDir, dirPath);
    tr_copy_all(outDir, dirPath);
    if (!tr_read(path, locale)) {
        int hasUi = snprintf(uiPath, sizeof(uiPath), "%s/translations/ui/%s.json", outDir, locale) < (int)sizeof(uiPath) && access(uiPath, 0) == 0;
        int hasPort = snprintf(portPath, sizeof(portPath), "%s/translations/port/%s.json", outDir, locale) < (int)sizeof(portPath) && access(portPath, 0) == 0;
        /* A language can supply UI or port text alone; its menu labels use English. (part modos14) A language with no
           file at all (menu_lang names one this install does not have: a game folder without translations/port/es.json)
           is English too: without any catalog no label was drawn (the main menu's Tag Team row empty, the disc's old
           "Tenkaichi Budokai Online" art) and the Menu / Battle font settings were stuck on "Original". */
        int english = 0;
        tr_clear();
        if (!hasUi && !hasPort && strcmp(locale, "en") != 0) {
            fprintf(stderr, "bt3: menu translation: no %s text in this install (translations/labels, ui, port): English\n", locale);
            snprintf(locale, sizeof(locale), "en");
            english = 1;
        }
        if ((!strcmp(locale, "en") && !english) ||
            snprintf(path, sizeof(path), "%s/en.json", dirPath) >= (int)sizeof(path) || !tr_read(path, "en")) {
            if (why != NULL) snprintf(why, whyLen, "%s is missing or is not a valid label catalog", path);
            tr_clear();
            goto done;
        }
    }
    UiText_Load(outDir, locale);
    tr_port_load(outDir, locale);
    snprintf(sLocale, sizeof(sLocale), "%s", locale);
    __atomic_store_n(&sReady, 1, __ATOMIC_RELEASE);
    ok = 1;
done:
    pthread_mutex_unlock(&sLock);
    return ok;
}
int MenuTranslation_Ensure(void) {
    const char *dir = getenv("BT3_MENU_FONT"), *root = getenv("BT3_DATA");
    char path[1200];
    if (__atomic_load_n(&sReady, __ATOMIC_ACQUIRE)) return 1;
    if (dir == NULL) {
        snprintf(path, sizeof(path), "%s/game-text", root != NULL ? root : "gamedata");
        dir = path;
    }
    return MenuTranslation_Load(dir, NULL, 0);
}
const char *MenuTranslation_Locale(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sLocale : NULL; }
const char *MenuTranslation_Text(const char *id) { TrRow *r = __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? tr_find(id) : NULL; return r != NULL ? r->resolved : NULL; }
/* The translation of a line of the online menus (`original`: its English, as the menu has it), or NULL. */
static const char *tr_lines_find(const TrLines *t, const char *original) {
    unsigned h;
    if (t == NULL || original == NULL || original[0] == 0) return NULL;
    for (h = tr_line_hash(original) % TR_LINES_HASH; t->hash[h] != 0; h = (h + 1) % TR_LINES_HASH) {
        const TrLine *l = &t->line[t->hash[h] - 1];
        if (strcmp(l->original, original) == 0) return l->text;
    }
    return NULL;
}
const char *MenuTranslation_Line(const char *original) {
    return tr_lines_find(__atomic_load_n(&sLines, __ATOMIC_ACQUIRE), original);
}
/* (part idioma102) A line of the settings window (F1) in the chosen language, or NULL (English, or none). */
const char *MenuTranslation_F1(const char *original) {
    return tr_lines_find(__atomic_load_n(&sF1, __ATOMIC_ACQUIRE), original);
}
int MenuTranslation_F1Count(void) {
    const TrLines *t = __atomic_load_n(&sF1, __ATOMIC_ACQUIRE);
    return t != NULL ? t->count : 0;
}
/* For the game's code (menu/port_screen.c): the translation copied into out (size bytes), 1; or 0 when there is none. */
int Port_TrLine(const char *original, char *out, int size) {
    const char *t = MenuTranslation_Line(original);
    if (t == NULL || out == NULL || size <= 0) return 0;
    snprintf(out, (size_t)size, "%s", t);
    return 1;
}
const char *MenuTranslation_PortText(const char *id) {
    int i;
    if (!__atomic_load_n(&sReady, __ATOMIC_ACQUIRE) || !id) return NULL;
    for (i = 0; i < TR_PORT_TEXT_COUNT; i++) if (!strcmp(id, kPortText[i].id))
        return sPortText[i][0] ? sPortText[i] : NULL;
    return NULL;
}
const char *MenuTranslation_Original(const char *id) { TrRow *r = __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? tr_find(id) : NULL; return r != NULL ? r->original : NULL; }
const char *MenuTranslation_Group(const char *id) { int i; if (!__atomic_load_n(&sReady, __ATOMIC_ACQUIRE)) return NULL; for (i = 0; i < sNGroups; i++) if (strcmp(sGroups[i].id, id) == 0) return sGroups[i].text; return NULL; }
const char *const *MenuTranslation_StageNames(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sStage : NULL; }
const char *const *MenuTranslation_SongNames(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sSong : NULL; }
const char *MenuTranslation_Main(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sMain : NULL; }
const char *MenuTranslation_Item(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sItem : NULL; }
const char *MenuTranslation_MainOriginal(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sMainOriginal : NULL; }
const char *MenuTranslation_ItemOriginal(void) { return __atomic_load_n(&sReady, __ATOMIC_ACQUIRE) ? sItemOriginal : NULL; }

/* The game's own catalog readers (port/src/gs/menu_translation.c, ui_text_translate.c), unchanged, on a folder of
 * translation catalogs: for port/tests/translations/test_kit.py, which builds and runs this when a C compiler is there
 * (CC, else cc / gcc), to show that the files the translator kit writes are the files the game takes.
 *
 *   cc -std=gnu99 -Iport/src/gs port/tests/translations/reader.c port/src/gs/menu_translation.c \
 *      port/src/gs/ui_text_translate.c -lpthread -o reader
 *   reader <game-text folder> <locale> <queries file>
 *
 * The folder is the game's `gamedata/game-text` (translations/{labels,ui,port}/<locale>.json). The language is loaded as
 * the game loads it at start (MenuTranslation_Load with BT3_MENU_LANG=<locale>). Queries, one a line (text in hex UTF-8):
 *   U <n>      a table of the disc with n lines follows, one a line (as the game's tables: a count, offsets, UTF-16 lines)
 *   L <i>      line i of the last table as the game would draw it (UiText_TranslateLine)
 *   P <hex>    an online-menu line, or a "training/<key>" id, as the menus look it up (MenuTranslation_Line)
 *   F <id>     a fixed port text (MenuTranslation_PortText)
 *   S <hex>    a line of the settings window, F1 (MenuTranslation_F1)
 * Each L / P / F / S prints one line: the result in hex UTF-8, or "-" for none. Nothing else is printed on stdout. */
#include "menu_translation.h"
#include "ui_text_translate.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What menu_translation.c needs of the rest of the game: the settings (none saved), no online session, no extraction. */
void Port_SettingText(const char *name, const char *def, char *out, int size) { (void)name; snprintf(out, (size_t)size, "%s", def); }
int Port_Setting(const char *name, int def) { (void)name; return def; }
void Port_SettingSave(const char *name, int value) { (void)name; (void)value; }
void Port_SettingTextSave(const char *name, const char *value) { (void)name; (void)value; }
void Port_SettingsWrite(void) {}
int Port_NetSession(void) { return 0; }
void UiText_ExtractOnStartup(const char *gameTextDir) { (void)gameTextDir; }
int MenuText_SavedFontId(const char *key, int setting) { (void)key; (void)setting; return 1; }
int MenuText_DefaultFontId(int setting) { (void)setting; return 1; }
int MenuText_FirstFontId(int setting) { (void)setting; return 1; }
void MenuText_SetFontId(int id) { (void)id; }
void MenuText_SetBattleFontId(int id) { (void)id; }
int Port_SystemLanguage(char *out, int size) { (void)size; out[0] = 0; return 0; }

static size_t unhex(const char *s, char *out, size_t cap) {
    size_t n = 0;
    while (s[0] && s[1] && n + 1 < cap) {
        unsigned v;
        if (sscanf(s, "%2x", &v) != 1) break;
        out[n++] = (char)v;
        s += 2;
    }
    out[n] = 0;
    return n;
}
static void put_hex(const char *s) {
    if (s == NULL) { puts("-"); return; }
    for (; *s; s++) printf("%02x", (unsigned char)*s);
    putchar('\n');
}
/* UTF-8 <-> the game's UTF-16 (a line starts with U+FEFF, as on the disc) */
static size_t to16(const char *s, uint16_t *out, size_t cap) {
    const unsigned char *p = (const unsigned char *)s;
    size_t n = 0;
    out[n++] = 0xFEFF;
    while (*p && n + 2 < cap) {
        uint32_t c;
        if (*p < 0x80) c = *p++;
        else if ((*p & 0xE0) == 0xC0) { c = (uint32_t)(*p++ & 0x1F) << 6; c |= *p++ & 0x3F; }
        else if ((*p & 0xF0) == 0xE0) { c = (uint32_t)(*p++ & 0x0F) << 12; c |= (uint32_t)(*p++ & 0x3F) << 6; c |= *p++ & 0x3F; }
        else { c = (uint32_t)(*p++ & 0x07) << 18; c |= (uint32_t)(*p++ & 0x3F) << 12; c |= (uint32_t)(*p++ & 0x3F) << 6; c |= *p++ & 0x3F; }
        if (c >= 0x10000) { c -= 0x10000; out[n++] = (uint16_t)(0xD800 | (c >> 10)); out[n++] = (uint16_t)(0xDC00 | (c & 0x3FF)); }
        else out[n++] = (uint16_t)c;
    }
    out[n++] = 0;
    return n;
}
static void put16(const uint16_t *s) {
    char buf[20000];
    size_t n = 0;
    if (s == NULL) { puts("-"); return; }
    if (*s == 0xFEFF) s++;
    for (; *s && n + 5 < sizeof(buf); s++) {
        uint32_t c = *s;
        if (c >= 0xD800 && c <= 0xDBFF && s[1] >= 0xDC00 && s[1] <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (s[1] - 0xDC00); s++; }
        if (c < 0x80) buf[n++] = (char)c;
        else if (c < 0x800) { buf[n++] = (char)(0xC0 | (c >> 6)); buf[n++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { buf[n++] = (char)(0xE0 | (c >> 12)); buf[n++] = (char)(0x80 | ((c >> 6) & 63)); buf[n++] = (char)(0x80 | (c & 63)); }
        else { buf[n++] = (char)(0xF0 | (c >> 18)); buf[n++] = (char)(0x80 | ((c >> 12) & 63)); buf[n++] = (char)(0x80 | ((c >> 6) & 63)); buf[n++] = (char)(0x80 | (c & 63)); }
    }
    buf[n] = 0;
    put_hex(buf);
}

int main(int argc, char **argv) {
    static char line[40000], text[20000];
    static uint16_t one[10000];
    uint8_t *table = NULL;
    uint32_t *words;
    char why[256] = "";
    FILE *fp;
    if (argc != 4) { fprintf(stderr, "usage: reader <game-text folder> <locale> <queries>\n"); return 2; }
    setenv("BT3_MENU_LANG", argv[2], 1);
    if (!MenuTranslation_Load(argv[1], why, sizeof(why))) { fprintf(stderr, "reader: not loaded: %s\n", why); return 1; }
    fp = fopen(argv[3], "r");
    if (fp == NULL) return 2;
    while (fgets(line, sizeof(line), fp)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 'U') {
            int n = atoi(line + 2), i;
            size_t size = 4 + 4 * (size_t)n, at;
            long start = ftell(fp);
            for (i = 0; i < n && fgets(line, sizeof(line), fp); i++) { /* first pass: the size */
                line[strcspn(line, "\r\n")] = 0;
                unhex(line, text, sizeof(text));
                size += ((to16(text, one, 10000) * 2) + 3) & ~(size_t)3;
            }
            fseek(fp, start, SEEK_SET);
            free(table);
            table = calloc(1, size);
            if (table == NULL) return 1;
            words = (uint32_t *)table;
            words[0] = (uint32_t)n;
            at = 4 + 4 * (size_t)n;
            for (i = 0; i < n && fgets(line, sizeof(line), fp); i++) {
                size_t units;
                line[strcspn(line, "\r\n")] = 0;
                unhex(line, text, sizeof(text));
                units = to16(text, one, 10000);
                words[i + 1] = (uint32_t)at;
                memcpy(table + at, one, units * 2);
                at += (units * 2 + 3) & ~(size_t)3;
            }
        } else if (line[0] == 'L' && table != NULL) {
            int i = atoi(line + 2);
            const uint32_t *w = (const uint32_t *)table;
            put16(UiText_TranslateLine(w, i, (const uint16_t *)(table + w[i + 1])));
        } else if (line[0] == 'P') {
            unhex(line + 2, text, sizeof(text));
            put_hex(MenuTranslation_Line(text));
        } else if (line[0] == 'F') {
            put_hex(MenuTranslation_PortText(line + 2));
        } else if (line[0] == 'S') { /* (part idioma102) a line of the settings window (F1), as F1 looks it up */
            unhex(line + 2, text, sizeof(text));
            put_hex(MenuTranslation_F1(text));
        }
    }
    fclose(fp);
    free(table);
    return 0;
}

/* (part idioma102) The first language of a new install against a language chosen by hand: port/src/gs/menu_translation.c,
 * unchanged, with the settings kept in memory and the Menu / Battle font functions of menu_text.c stood in for. A new
 * install whose system is Spanish (BT3_TEST_SYSTEM_LANG=es-AR, no menu_lang) has to end with the same settings
 * (menu_lang, menu_font_id, battle_font_id, text_font_id) and the same fonts in use as Spanish chosen in the language
 * list (MenuTranslation_SaveChoice) from the same settings, and without the list being shown. Built and run by
 * test_kit.py when a C compiler is there:
 *
 *   cc -std=gnu99 -Iport/src/gs port/tests/translations/lang_default.c port/src/gs/menu_translation.c \
 *      port/src/gs/ui_text_translate.c -lpthread -o lang_default && ./lang_default
 *
 *   ./lang_default <case 0..2>     (one case a process: the first language is decided once a run)
 *
 * Prints one line, "PASS ..." with exit code 0, or what differs with exit code 1. */
#include "menu_translation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MENU_ID = 1679501520, BATTLE_ID = 1542341325, TEXT_ID = 1530704984 };
static struct { char name[32]; char text[64]; int value, isText; } sSet[32];
static int sCount, sWrites, sMenuInUse, sBattleInUse;

static int find(const char *name) {
    int i;
    for (i = 0; i < sCount; i++) if (strcmp(sSet[i].name, name) == 0) return i;
    return -1;
}
void Port_SettingText(const char *name, const char *def, char *out, int size) {
    int i = find(name);
    snprintf(out, (size_t)size, "%s", i >= 0 && sSet[i].isText ? sSet[i].text : def);
}
int Port_Setting(const char *name, int def) { int i = find(name); return i >= 0 && !sSet[i].isText ? sSet[i].value : def; }
void Port_SettingSave(const char *name, int value) {
    int i = find(name);
    if (i < 0) { i = sCount++; snprintf(sSet[i].name, sizeof(sSet[i].name), "%s", name); }
    sSet[i].value = value; sSet[i].isText = 0;
}
void Port_SettingTextSave(const char *name, const char *value) {
    int i = find(name);
    if (i < 0) { i = sCount++; snprintf(sSet[i].name, sizeof(sSet[i].name), "%s", name); }
    snprintf(sSet[i].text, sizeof(sSet[i].text), "%s", value); sSet[i].isText = 1;
}
void Port_SettingsWrite(void) { sWrites++; }
int Port_NetSession(void) { return 0; }
void UiText_ExtractOnStartup(const char *gameTextDir) { (void)gameTextDir; }
/* menu_text.c as the game has it: a key that is not in the settings is the default font; a written 0 stays 0 */
int MenuText_DefaultFontId(int setting) { return setting == 0 ? MENU_ID : setting == 1 ? TEXT_ID : BATTLE_ID; }
int MenuText_FirstFontId(int setting) { return MenuText_DefaultFontId(setting); }
int MenuText_SavedFontId(const char *key, int setting) { int i = find(key); return i >= 0 ? sSet[i].value : MenuText_DefaultFontId(setting); }
void MenuText_SetFontId(int id) { sMenuInUse = id; }
void MenuText_SetBattleFontId(int id) { sBattleInUse = id; }
int Port_SystemLanguage(char *out, int size) { snprintf(out, (size_t)size, "en"); return 1; }

typedef struct { char settings[512]; int menu, battle, prompted; } Result;
static void start(const char *const *names, const int *values, int n, const char *lang) {
    int i;
    sCount = 0; sWrites = 0;
    sMenuInUse = sBattleInUse = -1;
    for (i = 0; i < n; i++) {
        if (values[i] < 0) Port_SettingTextSave(names[i], lang);
        else Port_SettingSave(names[i], values[i]);
    }
    /* the fonts the game puts in use at start (gs_draw.c backend_started) */
    sMenuInUse = MenuText_SavedFontId("menu_font_id", 0);
    sBattleInUse = MenuText_SavedFontId("battle_font_id", 2);
}
static void snapshot(Result *r) {
    static const char *const keys[] = {"menu_lang", "menu_font_id", "battle_font_id", "text_font_id"};
    size_t k;
    r->settings[0] = 0;
    for (k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        int i = find(keys[k]);
        char one[96];
        if (i < 0) snprintf(one, sizeof(one), "%s=(none) ", keys[k]);
        else if (sSet[i].isText) snprintf(one, sizeof(one), "%s=\"%s\" ", keys[k], sSet[i].text);
        else snprintf(one, sizeof(one), "%s=%d ", keys[k], sSet[i].value);
        strcat(r->settings, one);
    }
    /* what a next start puts in use (the default for a key that is not there) */
    r->menu = MenuText_SavedFontId("menu_font_id", 0);
    r->battle = MenuText_SavedFontId("battle_font_id", 2);
}

int main(int argc, char **argv) {
    static const MenuTranslationOption options[2] = {{"en", "English", 1}, {"es", "Español", 2}};
    /* the settings each case starts from (-1: a text, menu_lang) */
    static const char *const kFresh[] = {"render_thread"};
    static const int kFreshV[] = {1};
    static const char *const kOriginal[] = {"render_thread", "menu_font_id", "battle_font_id"};
    static const int kOriginalV[] = {1, 0, 0};
    static const char *const kChosen[] = {"render_thread", "menu_font_id", "battle_font_id", "text_font_id"};
    static const int kChosenV[] = {1, MENU_ID, BATTLE_ID, TEXT_ID};
    struct { const char *what; const char *const *names; const int *values; int n; } cases[] = {
        {"new install (release settings: render_thread only)", kFresh, kFreshV, 1},
        {"settings with Menu / Battle font on Original", kOriginal, kOriginalV, 3},
        {"settings with every font written (F1 touched)", kChosen, kChosenV, 4},
    };
    int c = argc > 1 ? atoi(argv[1]) : 0, failed = 0;
    if (c < 0 || c > 2) return 2;
    setenv("BT3_TEST_SYSTEM_LANG", "es-AR", 1);
    {
        Result system, manual;
        /* (a) the system's language: the first start's language list is asked for, then F1 starts */
        start(cases[c].names, cases[c].values, cases[c].n, "");
        system.prompted = MenuTranslation_ShouldPrompt(options, 2);
        MenuTranslation_SystemDefault(options, 2);
        snapshot(&system);
        /* (b) the same settings, Spanish chosen in the list (SaveChoice keeps nothing but the settings) */
        start(cases[c].names, cases[c].values, cases[c].n, "");
        MenuTranslation_SaveChoice("es");
        snapshot(&manual);
        manual.prompted = 0;
        if (system.prompted || strcmp(system.settings, manual.settings) != 0 || system.menu != manual.menu || system.battle != manual.battle) {
            printf("FAIL %s\n  system: %s(prompted %d, next start menu %d battle %d)\n  manual: %s(next start menu %d battle %d)\n",
                   cases[c].what, system.settings, system.prompted, system.menu, system.battle, manual.settings, manual.menu, manual.battle);
            failed = 1;
        } else {
            printf("PASS %s: %s\n", cases[c].what, system.settings);
        }
    }
    return failed;
}

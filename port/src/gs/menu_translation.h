/* Menu and battle text loaded from a locale JSON in game-text. */
#ifndef BT3_MENU_TRANSLATION_H
#define BT3_MENU_TRANSLATION_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct MenuTranslationOption {
    char locale[16];
    char name[64];
    int order; /* smaller numbers appear first; missing order sorts after numbered languages */
} MenuTranslationOption;

#define PORT_TEXT_QUIT_CONFIRM "quit/confirm"
/* The start of an online match (gs/net.c): before the other player is there, and once they are ({name}: theirs). */
#define PORT_TEXT_NET_CONNECTING "net/connecting"
#define PORT_TEXT_NET_RIVAL "net/rival_here"
/* ... a quick match's rival, with where the matchmaking service placed them ({region}: one of region/NA, SA, EU, ME,
   AF, AS, OC), and the round trip once measured ({ms}, a line under it). */
#define PORT_TEXT_NET_RIVAL_FROM "net/rival_from"
#define PORT_TEXT_NET_ROUND_TRIP "net/round_trip"
/* Dragon Net Battle's Join tab found a lobby (gs/ui.cpp): its screen is in Tenkaichi Budokai Online. */
#define PORT_TEXT_LOBBY_JOINED "net/lobby_joined"
/* The automatic update (gs/update.c, gs/ui.cpp): the line over the main menu and the online screens ({version}: the
   new release's number; {percent}: how much is downloaded), and what the game says after it installed one. */
#define PORT_TEXT_UPDATE_AVAILABLE "update/available"
#define PORT_TEXT_UPDATE_DOWNLOADING "update/downloading"
#define PORT_TEXT_UPDATE_READY "update/ready"
#define PORT_TEXT_UPDATE_DONE "update/done"
#define PORT_TEXT_UPDATE_ONLINE_OFF "update/online_off"
/* (part upd102) The update's notice over the menus (gs/ui.cpp update_box): its title, its line for each step and its
   buttons ({version}, {percent} as above). */
#define PORT_TEXT_UPDATE_BOX_TITLE "update/box_title"
#define PORT_TEXT_UPDATE_BOX_OFFER "update/box_offer"
#define PORT_TEXT_UPDATE_BOX_PAGE "update/box_page"
#define PORT_TEXT_UPDATE_BOX_DOWNLOADING "update/box_downloading"
#define PORT_TEXT_UPDATE_BOX_READY "update/box_ready"
#define PORT_TEXT_UPDATE_BOX_INSTALLING "update/box_installing"
#define PORT_TEXT_UPDATE_BOX_FAILED "update/box_failed"
#define PORT_TEXT_UPDATE_BOX_KEYS "update/box_keys"
#define PORT_TEXT_UPDATE_BTN_UPDATE "update/btn_update"
#define PORT_TEXT_UPDATE_BTN_RESTART "update/btn_restart"
#define PORT_TEXT_UPDATE_BTN_LATER "update/btn_later"
#define PORT_TEXT_UPDATE_BTN_RETRY "update/btn_retry"
#define PORT_TEXT_UPDATE_BTN_PAGE "update/btn_page"
#define PORT_TEXT_UPDATE_BTN_HIDE "update/btn_hide"

/* Copies bundled label and port catalogs without replacing local edits, then loads
   BT3_MENU_LANG or the saved menu_lang setting (English if neither is set). */
int MenuTranslation_Load(const char *outDir, char *why, size_t whyLen);
int MenuTranslation_Ensure(void);
int MenuTranslation_List(const char *outDir, MenuTranslationOption *out, int capacity);
int MenuTranslation_Available(MenuTranslationOption *out, int capacity);
int MenuTranslation_ShouldPrompt(const MenuTranslationOption *options, int count);
int MenuTranslation_BootPending(void);
void MenuTranslation_SaveChoice(const char *locale);
const char *MenuTranslation_Locale(void);
const char *MenuTranslation_Text(const char *id);
/* Port-owned UI text, decoded from translations/port/<locale>.json; NULL uses the built-in English string. */
const char *MenuTranslation_PortText(const char *id);
/* A line of the online menus in the chosen language (ids "tbo/..." of that file, looked up by their English); NULL: as it is. */
const char *MenuTranslation_Line(const char *original);
/* (part idioma102) A line of the settings window (F1) in the chosen language (ids "f1/..." of the port file, looked up
   by their English); NULL: as it is (English, or not translated). F1Count: how many there are (0: English). */
const char *MenuTranslation_F1(const char *original);
int MenuTranslation_F1Count(void);
/* (part idioma102) A string of the settings window that is not shown where it is written (a table's): marks it for
   port/tools/tbo_strings.py, which collects the "f1/" lines from N_("..."), T("...") and TL("...") (gs/ui.cpp). */
#ifndef N_
#define N_(s) s
#endif
/* (part idioma102) No language saved yet (a new install): the system's (Spanish when it is Spanish, else English),
   saved as menu_lang, with the fonts MenuTranslation_SaveChoice sets; nothing when one is saved. Call where
   menu_text.c's lock is not held (F1's start, the first start's language screen). */
void MenuTranslation_SystemDefault(const MenuTranslationOption *options, int count);
const char *MenuTranslation_Original(const char *id);
const char *MenuTranslation_Group(const char *id);
const char *const *MenuTranslation_StageNames(void); /* 36 entries */
const char *const *MenuTranslation_SongNames(void);  /* 24 entries */
const char *MenuTranslation_Main(void);              /* first 11 main menu items, separated by | */
const char *MenuTranslation_Item(void);              /* the PC's twelfth item */
const char *MenuTranslation_MainOriginal(void);      /* wording painted on the disc */
const char *MenuTranslation_ItemOriginal(void);

#ifdef __cplusplus
}
#endif
#endif

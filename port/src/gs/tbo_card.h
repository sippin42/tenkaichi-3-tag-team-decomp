/* The shop's card pictures in the menus (part G4 of the shop client): tbo_card.c. See include/menu/tbo_card.h.
 *
 * A card is a PNG of the shop (a preview, not encrypted: at most 512 KB and 1024 x 1024; online_cache p/<sha256>.png)
 * decoded here with SDL's own PNG reader (the one the screens' pictures already use, gs_draw.c tbo_texture) into one of
 * TBO_CARD_SLOTS places, made at most 512 px a side (halved, averaged), kept by a key (its sha256). The renderer makes
 * the texture of a place when it changes (TboCard_Pixels, the way it does the lines of letters) and drops it when the
 * place is emptied; the game's side draws place TBO_CARD_BASE + n with Ps_CardFit (src/menu/port_cards.c), its shape
 * kept. With every place in use, a new card takes the place least recently asked for (PortCard_Find each frame it is
 * drawn keeps it).
 *
 * BT3_TEST_CARDS=<folder> (testing): before the game's boot, a screen of its own shows the first 8 PNGs of the folder
 * in the shop's 4 x 2 grid (src/menu/port_cards.c PortCards_TestRun); Cross / Circle / Start goes on with the game.
 * Without it nothing of this runs. Any thread; nothing here is the game's state. */
#ifndef TBO_CARD_PORT_H
#define TBO_CARD_PORT_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define TBO_CARD_PNG_MAX (512u * 1024u)
#define TBO_CARD_SIDE_MAX 1024 /* the PNG's own size at most */
#define TBO_CARD_KEEP_SIDE 512 /* what is kept in memory at most */

/* Decodes `png` and keeps it under `key` (1..64 characters [0-9a-zA-Z_.-], e.g. its sha256): the picture's number
   (TBO_CARD_BASE + place), or -1 (why: not a PNG, too large, no memory). The same key again: the place it has. */
int PortCard_Put(const char *key, const void *png, size_t len, char *why, size_t whySize);
/* The number of the card kept under `key`, or -1. Marks it used (it is not the next to go). */
int PortCard_Find(const char *key);
/* (w << 16) | h of the picture in place `id` (a number PortCard_Put gave), 0 when empty. The game's side's call. */
int PortCard_Size(int id);
/* Empties the place of `key` / every place. */
void PortCard_Drop(const char *key);
void PortCard_DropAll(void);

/* the renderer's (gs_draw.c): what place `id` holds now, and its pixels (RGBA, the GS's alpha: 0x80 opaque; malloc'd,
   the renderer's to free; NULL when the place is empty) */
uint32_t TboCard_Version(uint32_t id);
uint32_t *TboCard_Pixels(uint32_t id, uint32_t *version, uint32_t *w, uint32_t *h);

/* BT3_TEST_CARDS: the game's side's calls (src/menu/port_cards.c). Load: -1 when the variable is not set (nothing else
   happens), else how many PNGs were taken (0..8). Id / Name: card i's number (-1 if none) / its file name. */
int PortCards_TestLoad(void);
int PortCards_TestId(int i);
int PortCards_TestName(int i, char *out, int size);

#ifdef __cplusplus
}
#endif
#endif

/* The shop's card pictures (part G4 of the shop client, SHOP_CLIENT_RECON.md 4.4): PNGs downloaded by hash, decoded by
   the port (port/src/gs/tbo_card.c) into a few places, drawn by the game's side as the screens' other pictures (TBO_PSM,
   the number in CBP: include/menu/tbo_art.h), at the picture's own resolution. Plain C, no other headers: both sides
   include it. */
#ifndef TBO_CARD_H
#define TBO_CARD_H

#define TBO_CARD_BASE 0x300 /* (after the lines of letters 0x100.. and the language selector's art 0x200..) */
#define TBO_CARD_SLOTS 16   /* two pages of the shop's 4 x 2 grid; the least recently used goes for a new one */

#endif

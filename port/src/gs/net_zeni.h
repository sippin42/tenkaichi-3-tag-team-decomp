/* (part zeni15; the owner 2026-12-05: "mostrar los zeni ganados, las monedas del juego y también obviamente mostrar los
 * bonus por separado en pantalla") This player's online Zeni of a Ranked fight, for the end menu (src/menu/port_netend.c):
 * what the fight gave (with its sign), each concept of it apart (the base and every bonus that paid something), what the
 * 50,000 cap took and the balance after it.
 *
 * Where the numbers come from (tools/relay/PROTOCOL.md, "zeni"; bto-back TAGTEAM_API.md section 7): the meeting point
 * sends each copy ITS OWN entry of the backend's answer to the fight's result: {"t":"zeni","n","applied","delta",
 * "capLost","balanceAfter","breakdown"}. delta = what the wallet really took (the cap and the floor 0 applied), capLost =
 * what the cap took, balanceAfter = the balance after it (null when nothing moved), breakdown = what each concept asked
 * for ({"base":100,"perfect":50,...}; null when the fight gave this player no Zeni; an older meeting point may leave it
 * out). Nothing here is made up and nothing here is the game's state.
 * Thread: the relay's reader thread calls SetStart / Took; the game's thread Last (a spin lock between them). */
#ifndef NET_ZENI_H
#define NET_ZENI_H

/* The concepts, in the order they are shown (bto-back src/tagteam/tt-zeni.ts: base + ZENI_BONUS_KEYS); OTHER = the sum
   of any key this game does not know (a newer backend), so that the lines still add up. */
enum {
    PORT_ZENI_BASE,
    PORT_ZENI_PERFECT,
    PORT_ZENI_MECH,
    PORT_ZENI_DODGE,
    PORT_ZENI_REVIVE,
    PORT_ZENI_RANDOM,
    PORT_ZENI_WIN1V2,
    PORT_ZENI_NOREVIVE,
    PORT_ZENI_OTHER,
    PORT_ZENI_KEYS
};

/* breakdown's kind in the message */
enum {
    PORT_ZENI_BD_ABSENT, /* not in the message (an older meeting point): the total and the balance only */
    PORT_ZENI_BD_NULL,   /* null: the fight gave this player no Zeni */
    PORT_ZENI_BD_OK,     /* an object, read: has[] / amount[] */
    PORT_ZENI_BD_BAD     /* anything else, or an object that is not {"key": whole number, ...}: shown as ABSENT */
};

typedef struct PortZeniView {
    int n;          /* the fight (the game's number, as "points") */
    int applied;    /* the fight gave Zeni (ranked, a result, not annulled, under the fights' cap, no dev match) */
    int delta;      /* what the wallet took (may be < 0: No revive) */
    int capLost;    /* what the 50,000 cap took (>= 0) */
    int balance;    /* the balance after it; -1 = not said (null) */
    int bdKind;     /* PORT_ZENI_BD_* */
    int has[PORT_ZENI_KEYS];
    int amount[PORT_ZENI_KEYS];
} PortZeniView;

/* (the relay's thread) a Ranked session of the matchmaker began: the last set's Zeni is forgotten. */
void Port_Zeni_SetStart(void);
/* (the relay's thread) a "zeni" message; bd / bdLen = the breakdown's JSON text when bdKind is PORT_ZENI_BD_OK (checked
   here again: at most 16 keys of [A-Za-z0-9_]{1,32}, whole numbers within +-1,000,000; else BAD). */
void Port_Zeni_Took(int n, int applied, int delta, int capLost, int balance, int bdKind, const char *bd, int bdLen);
/* (the end menu) 0 = no "zeni" yet in this set; else *v is the last one. */
int Port_Zeni_Last(PortZeniView *v);

#endif

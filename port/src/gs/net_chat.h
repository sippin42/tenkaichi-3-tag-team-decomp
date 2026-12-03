/* Text between the players of an online match (net_chat.c): what was said, kept for the overlay (ui.cpp), and
   what waits to go out (net.c, T_CHAT, a 2-copy match; or (part chat13) the meeting point's room of a session of 4,
   gs/net_relay4.c). C and C++. */
#ifndef NET_CHAT_H
#define NET_CHAT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CHAT_TEXT 160     /* bytes of a line, without its terminator (whole UTF-8 characters) */
#define CHAT_ROOM_CHARS 100 /* (part chat13) characters of a line in a session's room (the owner's cap; the Worker's too) */
#define CHAT_ROOM_BYTES 420 /* ... in bytes (100 characters of up to 4 bytes) */

typedef struct PortChatLine {
    char text[CHAT_ROOM_BYTES + 1];
    char sender[48];
    uint64_t atMs; /* SDL_GetTicks() when it was said or heard */
    int mine;      /* 1 = this player said it */
    /* (part chat13) a session's room */
    int team;      /* 1 = the partner channel ("team"), 0 = everybody */
    int from;      /* the meeting point's place of who said it (-1: a 2-copy match, or a notice) */
    int notice;    /* 1 = not a line of a player: a notice of the chat itself (wait, read only...) */
    int rival;     /* 1 = said by a player of the other team */
} PortChatLine;

/* The overlay (render thread). */
int PortChat_Say(const char *text); /* cleans it, keeps it and sends it. 0 = nothing to send, or said too soon after the last */
unsigned PortChat_Count(void);      /* lines kept since the start (the newest is Count - 1) */
int PortChat_Line(unsigned index, PortChatLine *out); /* 0 = no longer kept */
int PortChat_Enabled(void);         /* setting "chat" (on by default) */
void PortChat_EnabledSet(int on);
int PortChat_Muted(void);           /* the other player's lines are not kept (until the program ends) */
void PortChat_MutedSet(int on);
void PortChat_Reset(void);          /* clears all lines, outbox, and sequence tracking for a new session */

/* The connection (game thread, net.c). */
int PortChat_Outgoing(uint32_t nowMs, uint32_t *seq, char *text); /* a line due to be sent now: its length, -1 = none */
void PortChat_Heard(uint32_t seq, const char *text, int len);     /* a line of the other player came in */

/* ---- (part chat13) the chat of a session's room (TAREA_chat13.md; the Worker's PROTOCOL.md section 20) ----
   The lines go through the meeting point (gs/net_relay4.c): a line said is sent there and shown when it comes back
   (the Worker's "chat" to everybody, the writer too), with the grave words as *** and its channel. */
/* The room's chat for the overlay: 0 no room (this copy is not in a lobby / session of the meeting point: the chat of a
   2-copy match, if any, is the old one), 1 read only (a spectator, the watching leader), 2 read and write.
   *mm: 1 a matchmaker's room (ranked / quick: the rivals' switch applies). */
int PortChat_Room(int *mm);
/* Says a line in the room: team 1 = the partner channel. 1 = sent to the meeting point (it comes back as a line, or a
   notice says why not); 0 = nothing to send, too soon (a notice says so), or no room. */
int PortChat_RoomSay(int team, const char *text);
/* gs/net_relay4.c, the WebSocket thread: a line of the room came in (`mine`: this copy's place said it; `rival`: the
   other team's player, in a matchmaker's room), and a notice of the meeting point ("wait" with the time left, "readonly",
   "no_team", "bad_chat"). */
void PortChat_RoomHeard(int from, const char *nick, int team, const char *text, int mine, int rival);
void PortChat_RoomNotice(const char *code, int retryMs);
/* A notice of the overlay's own (already in the player's language). */
void PortChat_Notice(const char *text);
/* Per player mute, by nick, until the program ends (a rematch / another room with him: still muted). */
int PortChat_NickMuted(const char *nick);
void PortChat_NickMuteSet(const char *nick, int on);
/* Setting "chat_rivals" (on by default): in Ranked / Quick Match, the rivals' lines are shown and the "everybody" channel
   can be used; off, only the partner's. */
int PortChat_Rivals(void);
void PortChat_RivalsSet(int on);

#ifdef __cplusplus
}
#endif
#endif

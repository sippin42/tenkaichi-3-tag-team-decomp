/* PC only (parts G1, G2, G3 of the shop client): the online menu's Shop, Inventory and Customize pages and the item
   view with Square (src/menu/port_shop.c), opened from the online menu (src/menu/online_menu.c, its page OM_STORE).
   The data: port/src/gs/net_shop.h. */
#ifndef PORT_SHOP_H
#define PORT_SHOP_H
#include "common.h"
#include "sys/pad.h"

/* which page an entry of the online menu opens */
enum { PORT_SHOP_CUSTOMIZE, PORT_SHOP_SHOP, PORT_SHOP_INVENTORY };

void PortShop_Open(s32 which, s32 fav, s32 favLook); /* (part menus12: favLook the favourite's costume 0..3, + 4 its battle-damaged version: Customize starts on it) */
s32 PortShop_Input(Pad *pad);                 /* 0 = back to the online menu's first page */
void PortShop_Draw(s32 frames);               /* the page (under the lower box) */
void PortShop_DrawPop(void);                  /* its message window (over everything but the prompts) */
void PortShop_Title(char *out);               /* the page's title, 40 bytes */
void PortShop_Help(char *out);                /* the lower box's line, 400 bytes */
s32 PortShop_Model(s32 fav, s32 *chara, s32 *look); /* 1 = the model shows (chara, look) on this page */
void PortShop_ScriptCursor(s32 n);            /* (testing) the page's cursor */
/* (part G3) once a frame: the menu model's pieces on / off. (part menus12) Off the store, chara >= 0 = the model shown (the
   favourite, or Profile's drafts) in `costume` (0..3): it wears what is SAVED for it (skin and accessories); returns the
   look the viewer must show (the skin's look once its file is checked), else `look` as it came. */
s32 PortShop_Frame(s32 onStore, s32 chara, s32 look);
s32 PortShop_TauntOk(void);                    /* (part menus12) 1 = L1 is the model's taunt here (Customize, the item view; not the Inventory / Shop tabs) */
s32 PortShop_ScriptState(void);               /* (testing) page * 16 + pop, for the test's log */

/* the online menu's drawing pieces (src/menu/online_menu.c), so these pages look the same */
void PortOm_Panel9(f32 x0, f32 y0, f32 x1, f32 y1, s32 a);
void PortOm_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a);
f32 PortOm_Row(f32 x, f32 mid, const char *s, f32 k, f32 width, s32 style);
void PortOm_Bug(f32 x0, f32 y0, f32 x1, f32 y1);
void PortOm_FsLine(f32 x, f32 y, const char *s, f32 scale, s32 align, s32 dim);
void PortOm_FsBox(const char *s, f32 x0, f32 y, f32 x1, f32 scale, f32 step, s32 dim);
void PortOm_Num(char *out, s32 v, s32 digits, s32 dots);
void PortOm_Zeni(f32 x0, f32 y0, f32 x1, f32 y1);
void PortOm_FullPanel(f32 p);

#endif

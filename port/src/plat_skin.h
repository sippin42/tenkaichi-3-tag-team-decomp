/*
 * Skins per fighter (part S1, tagteam_pc_port/SKIN_TEST_RECON.md "Parte S1"): the game's side of port/src/plat_skin.c.
 *
 * A fighter wears its skin on its OWN copy of the model (each fighter reads its model into its own buffer): the bytes
 * are put in place just before the object first binds that copy (btl_obj.c BtlObj_Setup). The file the game opens is
 * never changed, so the gameplay fingerprint and Port_NetDigest are the same with or without skins.
 * The game, at the start of a fight's load (Battle_Load): Port_Skin_Freeze copies the pending table into the ACTIVE one,
 * which nothing changes until the fight is unloaded (Battle_Unload: Port_Skin_Thaw); "fight again" keeps it.
 * None of this is part of the game's saved state (port/tools/make_state.py lists the files that are).
 */
#ifndef PLAT_SKIN_H
#define PLAT_SKIN_H

#include <stddef.h>

enum { PORT_SKIN_FIGHTERS = 6, PORT_SKIN_FILES = 16 };

/* The check alone (nothing assigned): NULL when `data` is a skin of that model file (character, costume 0..3, torn
   clothes), else why not. It reads the game's own file (the disc's, or mods/). */
const char *Port_Skin_Check(int chara, int costume, int damaged, const void *data, size_t size, char *why, size_t whySize);

/* The game's side (fight load / unload; btl_obj.c; battle_load.c). */
void Port_Skin_Freeze(void);
void Port_Skin_Thaw(void);
int Port_Skin_Active(void); /* 1 while a frozen table has a skin */
void Port_Skin_Apply(int fighter, int fileId, void *buf, int size);
void Port_Skin_SetObjectOwner(int fighter); /* the fusion partner object about to be made: whose skins it wears (-1 none) */
int Port_Skin_ObjectOwner(void);

#endif

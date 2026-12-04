/*
 * Skins per fighter (part S1, tagteam_pc_port/SKIN_TEST_RECON.md "Parte S1"): the interface of port/src/plat_skin.c.
 *
 * A skin only changes how a fighter LOOKS. It is a model file of the disc (pzs3us1, file id 0x590 + 10 * character +
 * costume, its torn-clothes model + 4) in which only the drawn parts differ: the textures (entry 0x0C, and the texture
 * entries of 4..0x11), the two TEX0 words of each batch header and the s / t of each vertex of the meshes (entry 3 and
 * the mesh entries of 4..0x11), and byte 0x4C of the body mesh's header (the texture the eyes take their alpha from).
 * Everything else must be the disc's byte for byte (size, entry table, geometry, skeleton, node boxes, parameters,
 * technique names, texts, lip tracks); a skin that differs anywhere else is refused WHOLE (that fighter wears the base
 * costume) and the reason is logged. The check reads the file the game itself would load (the disc's, or mods/).
 *
 * A fighter wears its skin on its OWN copy of the model (each fighter reads its model into its own buffer): the bytes
 * are put in place just before the object first binds that copy (btl_obj.c BtlObj_Setup). The file the game opens is
 * never changed, so the gameplay fingerprint and Port_NetDigest are the same with or without skins: each copy of an
 * online session may draw different skins (or none) and stays in sync.
 *
 * Who calls what:
 *   - the cosmetics client (S3) / the relay manifest (S4), any thread, at any time: Port_Skin_AssignFighter /
 *     Port_Skin_ClearFighter / Port_Skin_ClearAll. They fill the PENDING table.
 *   - the game, at the start of a fight's load (Battle_Load): Port_Skin_Freeze copies the pending table into the
 *     ACTIVE one, which no call changes until the fight is unloaded (Battle_Unload: Port_Skin_Thaw). A skin assigned
 *     during the fight (a download that finished late) is for the next fight; "fight again" keeps the same table.
 *   - testing: BT3_FIGHT_SKINS (see plat_skin.c) assigns local files at the first freeze.
 * None of this is part of the game's saved state (port/tools/make_state.py lists the files that are).
 */
#ifndef PLAT_SKIN_H
#define PLAT_SKIN_H

#include <stddef.h>

enum { PORT_SKIN_FIGHTERS = 6, PORT_SKIN_FILES = 16 };

/* One model file of a skin. A form (Super Saiyan, a fusion's result...) is a character of its own, so a skin for
   "character 14, costume 0" that also dresses its forms brings one file per form. */
typedef struct PortSkinFile {
    int chara;        /* 0..160, the character of THIS file (the base or one of its forms) */
    int costume;      /* 0..3 */
    int damaged;      /* 1 = its torn-clothes model (file id + 4) */
    const void *data; /* the skin file's bytes (already decrypted and its sha256 checked by the caller); copied */
    size_t size;
} PortSkinFile;

/* Fighter `fighter` (0..5: the fight's fighter index, Bt3Match's slot order) wears this skin from the next freeze on;
   it replaces what that fighter had. `baseChara` / `baseCostume` name the skin (the costume slot it was bought for:
   logs and the caller's bookkeeping; the files say which model files they dress). Each file is checked against the
   game's own file now (it reads it); a refused file is left out (the base model for that file) with its reason in
   `report` (may be NULL). Returns how many files were accepted (0: the fighter wears the base costume). */
int Port_Skin_AssignFighter(int fighter, int baseChara, int baseCostume, const PortSkinFile *files, int count, const char *label,
                            char *report, size_t reportSize);
void Port_Skin_ClearFighter(int fighter);
void Port_Skin_ClearAll(void);

/* The check alone (nothing assigned): NULL when `data` is a skin of that model file, else why not. */
const char *Port_Skin_Check(int chara, int costume, int damaged, const void *data, size_t size, char *why, size_t whySize);

/* The game's side (fight load / unload; btl_obj.c; battle_load.c). */
void Port_Skin_Freeze(void);
void Port_Skin_Thaw(void);
int Port_Skin_Active(void); /* 1 while a frozen table has a skin */
void Port_Skin_Apply(int fighter, int fileId, void *buf, int size);
void Port_Skin_SetObjectOwner(int fighter); /* the fusion partner object about to be made: whose skins it wears (-1 none) */
int Port_Skin_ObjectOwner(void);

/* (part S1b) For the skin tool (plat_skin_tool.c): the same check on bytes in memory (NULL = accepted, `note` says what
   differs), and the map of the game's file: per byte one of PORT_SKIN_A_* (what a skin may change there). */
enum { PORT_SKIN_A_NO, PORT_SKIN_A_TEXTURE, PORT_SKIN_A_TEX0, PORT_SKIN_A_UV, PORT_SKIN_A_FACE, PORT_SKIN_A_LIGHT /* bit 0 only */ };
const char *Port_Skin_CheckBytes(const void *base, size_t baseSize, const void *skin, size_t skinSize, char *note, size_t noteSize);
const char *Port_Skin_DrawnMask(const void *base, size_t baseSize, unsigned char *mask, char *why, size_t whySize);
int Port_Skin_Tool(void); /* BT3_SKIN_NORMALIZE=<input>: the skin tool instead of the game (plat_mem.c) */

#endif

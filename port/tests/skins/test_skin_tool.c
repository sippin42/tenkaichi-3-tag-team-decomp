/* The skin tool (port/src/plat_skin_tool.c, part S1b) without the game, under ASan / UBSan:
 *   cc -g -O1 -fsanitize=address,undefined -Iport/src port/tests/skins/test_skin_tool.c port/src/plat_skin.c port/src/plat_skin_tool.c port/src/gs/net_sign.c -lm -o skin_tool
 *   ./skin_tool <game data folder> <glTF folder | .zip | .gltf | .glb | .pak> <out .pak> <report .txt> [chara costume damaged]
 * Exit 0 = a skin was made (and passed the game's check), 1 = refused (the report says why). */
#define MINIZ_NO_ARCHIVE_WRITING_APIS
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "../../third_party/miniz/miniz.h"
#include "../../third_party/miniz/miniz.c"
#include <stdio.h>
#include <stdlib.h>
unsigned gPortVBlanks;
static const char *gData;
long Port_FileSize(const char *rel) {
    char p[600]; FILE *f; long s;
    snprintf(p, sizeof(p), "%s/%s", gData, rel);
    if ((f = fopen(p, "rb")) == NULL) return -1;
    fseek(f, 0, SEEK_END); s = ftell(f); fclose(f); return s;
}
size_t Port_FileReadAt(const char *rel, long offset, void *buf, size_t bytes) {
    char p[600]; FILE *f; size_t got;
    snprintf(p, sizeof(p), "%s/%s", gData, rel);
    if ((f = fopen(p, "rb")) == NULL) return 0;
    fseek(f, offset, SEEK_SET); got = fread(buf, 1, bytes, f); fclose(f); return got;
}
extern int Port_Skin_ToolRun(const char *in, const char *outPath, const char *repPath, int chara, int costume, int damaged);
int main(int argc, char **argv) {
    gData = argv[1];
    return Port_Skin_ToolRun(argv[2], argv[3], argv[4], argc > 5 ? atoi(argv[5]) : -1, argc > 6 ? atoi(argv[6]) : 0, argc > 7 ? atoi(argv[7]) : 0);
}
/* (plat_skin.c's own reads, for Port_Skin_Check: not used by the tool) */
long Port_GameFileSize(int id) { char r[32]; snprintf(r, sizeof(r), "pzs3us1/%05d.bin", id - 1); return Port_FileSize(r); }
int Port_GameFileReadAt(int id, long offset, void *buf, int bytes) { char r[32]; snprintf(r, sizeof(r), "pzs3us1/%05d.bin", id - 1); return (int)Port_FileReadAt(r, offset, buf, (size_t)bytes); }
void Port_Cosm_FightBegin(void) {} /* (part T3: the cosmetics manager's hooks in plat_skin.c, gs/net_cosm.c; not used by the tool) */
void Port_Cosm_FightEnd(void) {}

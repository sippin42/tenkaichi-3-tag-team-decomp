/*
 * The player's settings, kept between runs in a small text file of `name=number` lines:
 *
 *     bt3_settings.txt in the current directory, or the path in $BT3_SETTINGS (an empty $BT3_SETTINGS: no file)
 *
 * The settings overlay (port/src/gs/gs_gpu.c) writes it whenever a setting changes. At start an environment
 * variable (BT3_SCALE, BT3_ASPECT, ...) still wins over the file, so a single run can be started differently.
 * Names: scale, aspect_milli, fullscreen, fx_off, glow, music, effects, voices, stage_sounds, hud_layout, game_speed, music_follows_speed, display; the bindings of port/src/gs/gs_input.c
 * (key_p1_cross = an SDL scancode, pad_p1_cross = a controller button, padslot_p1 = which controller,
 * deadzone_p1_ls / deadzone_p1_rs = a stick's deadzone, vibration_p1 and vibration_p1_strength).
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SETTINGS 320 /* (part 200: was 200; the Lab keys add 7 names to the ~190 a file can already hold) */
static struct { char name[24]; int value; } sSet[MAX_SETTINGS];
/* The few settings that are text (online name, menu language): `name="text"` in the file, after the numbers. A
   release from before these reads past such a line. */
#define MAX_TEXTS 8
static struct { char name[24]; char value[64]; } sText[MAX_TEXTS];
static int sTextCount;
static int sDirty;
static int sCount;
static pthread_once_t sOnce = PTHREAD_ONCE_INIT;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
/* (part 188, Lab savestates anywhere: tagteam_pc_port/TAS_SAVESTATES_RECON.md section 13) The settings a Lab slot puts
   back when it is loaded (Port_SettingsLabImport): what the game's menus and fights read of the settings (the Tag Team
   menu's remembered choices tt_*, TAG TEAM OPTIONS, the Tech rules, the partners...), as they were when the slot was
   saved. They are TEMPORARY: never written to the file (Port_SettingsWrite writes the player's own values), dropped one
   by one when the setting is stored again (Port_SettingSave: the player or the game changed it), all replaced at the
   next load, gone when the game ends. Only a load with the Lab tools on makes any. */
#define MAX_OVER 160
static struct { char name[24]; int value, present; } sOver[MAX_OVER]; /* present 0: "not in the file" (the default) */
static int sOverCount;
/* (part 195, a Lab movie played: TAS_SAVESTATES_RECON.md "Parte 195") While a Lab movie plays (sHold), a setting of
   lab_name the game stores becomes an override (the game reads it back the same), not a change of the player's own
   value: the movie's menu choices never reach the player's file. The overrides of before the movie are kept (sKeep) and
   put back exactly when the game goes back to the state of before it (Port_SettingsLabBack). */
static int sHold, sKeepOn, sKeepCount;
static struct { char name[24]; int value, present; } sKeep[MAX_OVER];

/* The names a Lab slot keeps and puts back (see above). Not the picture, sound, controls, online or Lab settings. */
static int lab_name(const char *n) {
    static const char *const kNames[] = {"tagteam", "new_mechanics", "revive", "fusion", "fusion_time", "fusion_buffs", "lone_buffs",
                                         "assist_cpu", "partner_hud", "tech_zcounter2", "tech_bombardment", "save_quick"};
    size_t k;
    for (k = 0; k < sizeof(kNames) / sizeof(kNames[0]); k++) {
        if (strcmp(n, kNames[k]) == 0) {
            return 1;
        }
    }
    return strncmp(n, "tt_", 3) == 0 || strncmp(n, "tagteam_", 8) == 0 || strncmp(n, "test_pad_actor", 14) == 0;
}

/* (with sLock held) the override of name, -1 none */
static int over_find(const char *name) {
    int i;
    for (i = 0; i < sOverCount; i++) {
        if (strcmp(sOver[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static const char *path(void) {
    const char *p = getenv("BT3_SETTINGS");
    return p == NULL ? "bt3_settings.txt" : p[0] == '\0' ? NULL : p;
}

static void load(void) {
    char line[128], name[24];
    int value;
    FILE *fp = path() != NULL ? fopen(path(), "r") : NULL;

    while (fp != NULL && fgets(line, sizeof(line), fp) != NULL && sCount < MAX_SETTINGS) {
        char text[64];
        if (sscanf(line, " %23[a-z0-9_]=\"%63[^\"\n]", name, text) == 2) {
            if (sTextCount < MAX_TEXTS) {
                strcpy(sText[sTextCount].name, name);
                strcpy(sText[sTextCount++].value, text);
            }
        } else if (sscanf(line, " %23[a-z0-9_]=%d", name, &value) == 2) {
            strcpy(sSet[sCount].name, name);
            sSet[sCount++].value = value;
        }
    }
    if (fp != NULL) {
        fclose(fp);
    }
}

/* (part entren15, the owner: "el menu de entrenamiento debe forzar durante el entrenamiento la configuración") While a
   technique of the training menu runs (its page, WATCH and the practice: src/menu/port_trainmenu.c turns this on in
   PortTrn_Leave and off in PortTrn_AfterBattle), the settings that enter a training clip's key (bt3_ttrec.c
   TtRec_ConfigKeyEx: its setting lines but the volumes, the pace, frame_skip, new_mechanics and tagteam) read as the
   clips were recorded with (match_tests\trainer_p222\settings_p222.txt: only fx_off=0; every other line absent, so its
   reader's default): a player's own values in them would refuse every clip and change the fight. Nothing is stored:
   the file and Port_SettingSave are untouched, and once the technique is left every read is the player's own again.
   Not game state (a setting read, as the file's). */
static const struct { const char *name; int present, value; } kTrainForce[] = {
    {"revive", 0, 0}, {"fusion", 0, 0}, {"fusion_time", 0, 0}, {"fusion_buffs", 0, 0}, {"lone_buffs", 0, 0},
    {"assist_cpu", 0, 0}, {"tt_time", 0, 0}, {"tech_zcounter2", 0, 0}, {"tech_bombardment", 0, 0},
    {"clash_square", 0, 0}, {"clash_square_x", 0, 0}, {"fx_off", 1, 0}, {"late_input", 0, 0},
};
static volatile int sTrainForce;
void Port_SettingsTrainingForce(int on) {
    sTrainForce = on != 0;
}
int Port_SettingsTrainingForced(void) {
    return sTrainForce;
}

/* The saved value of a setting, or `def` when the file does not have it. */
int Port_Setting(const char *name, int def) {
    int i, v = def;
    extern int Port_NetMeshCopies(void); /* gs/net.c (part 186) */

    if (sTrainForce) { /* (part entren15) a training technique: the clips' values */
        size_t k;
        for (k = 0; k < sizeof(kTrainForce) / sizeof(kTrainForce[0]); k++) {
            if (strcmp(name, kTrainForce[k].name) == 0) {
                return kTrainForce[k].present ? kTrainForce[k].value : def;
            }
        }
    }

    /* A copy of a session of 4 (BT3_NET_PEERS=4, testing): the Tag Team menu's remembered choices (tt_*: each member's
       grid cursor, form, colour; the stage, the music, the time, the branch / mode) are not this player's but their
       defaults, so the four copies open the select in the same state. */
    if (strncmp(name, "tt_", 3) == 0 && Port_NetMeshCopies()) {
        extern int Port_NetSessionRule(int which); /* gs/net.c (part 237) */
        if (strcmp(name, "tt_time") == 0 && Port_NetSessionRule(6) >= 0) {
            return Port_NetSessionRule(6); /* (part 237) the session's time, the same on all four (before: each copy's save) */
        }
        return def;
    }
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    for (i = 0; i < sCount; i++) {
        if (strcmp(sSet[i].name, name) == 0) {
            v = sSet[i].value;
        }
    }
    if (sOverCount > 0 && (i = over_find(name)) >= 0) { /* (part 188: a Lab slot's value, after a load) */
        v = sOver[i].present ? sOver[i].value : def;
    }
    pthread_mutex_unlock(&sLock);
    return v;
}

/* Stores a setting; Port_SettingsWrite puts the changes into the file. */
void Port_SettingSave(const char *name, int value) {
    int i;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    if (sHold && lab_name(name)) { /* (part 195) a Lab movie plays: an override, the player's value untouched */
        i = over_find(name);
        if (i < 0 && sOverCount < MAX_OVER) {
            i = sOverCount++;
            snprintf(sOver[i].name, sizeof(sOver[0].name), "%s", name);
        }
        if (i >= 0) {
            sOver[i].value = value;
            sOver[i].present = 1;
            pthread_mutex_unlock(&sLock);
            return;
        }
    }
    if (sOverCount > 0 && (i = over_find(name)) >= 0) { /* (part 188: stored again = no longer the Lab slot's) */
        sOver[i] = sOver[--sOverCount];
    }
    for (i = 0; i < sCount && strcmp(sSet[i].name, name) != 0; i++) {
    }
    if (i < MAX_SETTINGS) {
        if (i == sCount) {
            snprintf(sSet[sCount++].name, sizeof(sSet[0].name), "%s", name);
            sDirty = 1;
        }
        if (sSet[i].value != value) {
            sSet[i].value = value;
            sDirty = 1;
        }
    }
    pthread_mutex_unlock(&sLock);
}

/* (part 175) A setting renamed: `from` becomes `to` in its place in the file (dropped if `to` is there already).
   1 = there was a `from`. Port_SettingsWrite puts the change into the file. */
int Port_SettingMove(const char *from, const char *to) {
    int i, j, found = 0, have = 0;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    for (i = 0; i < sCount; i++) {
        have = have || strcmp(sSet[i].name, to) == 0;
    }
    for (i = 0; i < sCount; i++) {
        if (strcmp(sSet[i].name, from) != 0) {
            continue;
        }
        found = 1;
        sDirty = 1;
        if (!have) {
            snprintf(sSet[i].name, sizeof(sSet[0].name), "%s", to);
            have = 1;
        } else {
            for (j = i; j + 1 < sCount; j++) {
                sSet[j] = sSet[j + 1];
            }
            sCount--;
            i--;
        }
    }
    pthread_mutex_unlock(&sLock);
    return found;
}

/* A saved text setting copied into out (size bytes), or `def` when the file does not have it. */
void Port_SettingText(const char *name, const char *def, char *out, int size) {
    int i;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    snprintf(out, (size_t)size, "%s", def);
    for (i = 0; i < sTextCount; i++) {
        if (strcmp(sText[i].name, name) == 0) {
            snprintf(out, (size_t)size, "%s", sText[i].value);
        }
    }
    pthread_mutex_unlock(&sLock);
}

/* Stores a text setting (a double quote or a line break in it becomes an apostrophe or a space: the file's form). */
void Port_SettingTextSave(const char *name, const char *value) {
    char clean[64];
    int i;

    snprintf(clean, sizeof(clean), "%s", value);
    for (i = 0; clean[i] != '\0'; i++) {
        clean[i] = clean[i] == '"' ? '\'' : clean[i] == '\n' || clean[i] == '\r' ? ' ' : clean[i];
    }
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    for (i = 0; i < sTextCount && strcmp(sText[i].name, name) != 0; i++) {
    }
    if (i < MAX_TEXTS) {
        if (i == sTextCount) {
            snprintf(sText[i].name, sizeof(sText[i].name), "%s", name);
            sText[i].value[0] = '\0';
            sTextCount++;
            sDirty = 1;
        }
        if (strcmp(sText[i].value, clean) != 0) {
            strcpy(sText[i].value, clean);
            sDirty = 1;
        }
    }
    pthread_mutex_unlock(&sLock);
}

void Port_SettingsWrite(void) {
    FILE *fp;
    int i;

    pthread_mutex_lock(&sLock);
    fp = sDirty && path() != NULL ? fopen(path(), "w") : NULL;
    if (fp != NULL) {
        for (i = 0; i < sCount; i++) {
            fprintf(fp, "%s=%d\n", sSet[i].name, sSet[i].value);
        }
        for (i = 0; i < sTextCount; i++) {
            fprintf(fp, "%s=\"%s\"\n", sText[i].name, sText[i].value);
        }
        fclose(fp);
    }
    sDirty = 0;
    pthread_mutex_unlock(&sLock);
}

/* (part 188) A Lab slot's save: the settings of lab_name as the game sees them now (overrides included), one
   `name=value` line each, into out (size bytes, ended by a 0). Its length. Any thread. */
int Port_SettingsLabExport(char *out, int size) {
    int i, n = 0, j;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    out[0] = '\0';
    for (i = 0; i < sCount && n < size - 48; i++) {
        if (!lab_name(sSet[i].name)) {
            continue;
        }
        j = over_find(sSet[i].name);
        if (j >= 0 && !sOver[j].present) {
            continue;
        }
        n += snprintf(out + n, (size_t)(size - n), "%s=%d\n", sSet[i].name, j >= 0 ? sOver[j].value : sSet[i].value);
    }
    for (j = 0; j < sOverCount && n < size - 48; j++) { /* (an override of a name the file does not have) */
        for (i = 0; i < sCount && strcmp(sSet[i].name, sOver[j].name) != 0; i++) {
        }
        if (i == sCount && sOver[j].present) {
            n += snprintf(out + n, (size_t)(size - n), "%s=%d\n", sOver[j].name, sOver[j].value);
        }
    }
    pthread_mutex_unlock(&sLock);
    return n;
}

/* (part 188) A Lab slot's load: the settings of lab_name become exactly those of the text (Port_SettingsLabExport's),
   as temporary overrides: a name the text has reads its value, one it has not reads as not set (its default). The file
   is not touched. Any thread. */
void Port_SettingsLabImport(const char *text) {
    int i;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    sOverCount = 0;
    while (text != NULL && *text != '\0' && sOverCount < MAX_OVER) {
        char name[24];
        int value, used = 0;
        if (sscanf(text, "%23[a-z0-9_]=%d%n", name, &value, &used) == 2 && lab_name(name) && over_find(name) < 0) {
            snprintf(sOver[sOverCount].name, sizeof(sOver[0].name), "%s", name);
            sOver[sOverCount].value = value;
            sOver[sOverCount++].present = 1;
        }
        text = strchr(text + used, '\n');
        text = text != NULL ? text + 1 : NULL;
    }
    for (i = 0; i < sCount && sOverCount < MAX_OVER; i++) { /* (a name of the file the slot did not have: not set) */
        if (lab_name(sSet[i].name) && over_find(sSet[i].name) < 0) {
            snprintf(sOver[sOverCount].name, sizeof(sOver[0].name), "%s", sSet[i].name);
            sOver[sOverCount].value = 0;
            sOver[sOverCount++].present = 0;
        }
    }
    pthread_mutex_unlock(&sLock);
}

/* (part 195) A Lab movie starts (on = 1: the overrides of now are kept, the game's stores become overrides) or ends
   (on = 0: stores work as before again; the kept overrides stay for Port_SettingsLabBack). Any thread. */
void Port_SettingsLabHold(int on) {
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    if (on) {
        memcpy(sKeep, sOver, sizeof(sOver));
        sKeepCount = sOverCount;
        sKeepOn = 1;
    }
    sHold = on != 0;
    pthread_mutex_unlock(&sLock);
}

/* (part 195) Back to the state of before a Lab movie: the overrides exactly as they were before it (none if there
   were none), the hold ended. */
void Port_SettingsLabBack(void) {
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    if (sKeepOn) {
        memcpy(sOver, sKeep, sizeof(sOver));
        sOverCount = sKeepCount;
        sKeepOn = 0;
    }
    sHold = 0;
    pthread_mutex_unlock(&sLock);
}

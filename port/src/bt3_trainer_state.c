/* Training menu, part T2 (part 213): the scenario runner's GAME STATE (port/src/bt3_trainer.c, TRAINING_MENU_RECON.md
 * "T2 / parte 213"). Listed in port/tools/make_state.py PORT_STATE: saved, restored and compared with the game (SYNCTEST,
 * rollback, the trainer's own snapshot, TAS slots), because it decides which input a fighter gets. Everything else of the
 * trainer (the T1 validator, the clip read from its file, the snapshot, the cycle count, the verdicts) is in
 * bt3_trainer.c, which is not game state. Only written while a scenario is played or recorded; all zero otherwise. */
typedef struct {
    int tick;       /* the clip tick of this iteration: 0 = the fight's first Fight tick; -1 before it (roster not started) */
    int isTick;     /* this battle iteration is a clip tick (Fight state, roster started, not paused) */
    int sampled[6]; /* input records built for fighter f in this tick (a second one = the fresh sample after a freeze) */
    /* the twister as the clip had it at the last tick's top (as bt3_ttrec.c's playback shadow, but game state here: a
       rollback or the trainer's snapshot brings it back with the rest); drawing draws from the twister as many times as
       views are shown, so a clip's tick top gets the clip's draws, never what this run's pictures took */
    unsigned int mt[624];
    int mtIdx;
    unsigned int mtDraws, mtBase;
} Bt3TrainerState;

Bt3TrainerState gBt3TrainerState;

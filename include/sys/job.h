#ifndef SYS_JOB_H
#define SYS_JOB_H

#include "types.h"
#include "sys/queue.h"

#ifdef PORT
/* (part 92, the user's recording: after "fight again" Krillin kept his torn clothes when all four Tag Team fighters had a
   changed costume: the restart queues the stage reload and one reload per fighter -- five jobs -- and the queue held 4:
   the last fighter's reload was dropped (Queue_Push fails silently). Room for every fighter's reload and more.) */
#define JOB_MAX 8
#else
#define JOB_MAX 4
#endif

/* A queued job: any object whose second word is its step function. */
typedef struct Job {
    /* 0x00 */ s32 unk0;
    /* 0x04 */ s32 (*step)(struct Job *job); /* called once per frame; returns 1 when the job is finished */
} Job;

extern Queue *gJobQueue;

void Job_Clear(void);
void Job_Init(void);
void Job_Destroy(void);
s32 Job_Run(void);
s32 Job_Push(Job *job);
s32 Job_GetCount(void);

#endif

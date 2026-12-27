#include "worker.h"

#include <3ds.h>

#define WORKER_STACK (128 * 1024) /* image decoding uses some stack */
#define FILES_STACK  (64 * 1024)

/* One thread at a time, for one kind of work. */
typedef struct {
    Thread        thread;
    volatile bool running;
    void        (*job)(void *);
    void         *arg;
} Lane;

static Lane s_worker; /* slow work */
static Lane s_files;  /* small reads and saves */
static Lane s_songs;  /* the next song being opened (audio.c) */
static Lane s_pictures; /* the visualizers' pictures (ui.c) */

static void run(void *arg)
{
    Lane *lane = arg;
    lane->job(lane->arg);
    lane->running = false;
}

static void lane_wait(Lane *lane)
{
    if (lane->thread) {
        threadJoin(lane->thread, U64_MAX);
        threadFree(lane->thread);
        lane->thread = NULL;
        lane->running = false;
    }
}

/* A finished thread is joined and freed before the next one starts. */
static bool lane_busy(Lane *lane)
{
    if (lane->thread && !lane->running)
        lane_wait(lane);
    return lane->thread != NULL;
}

static bool lane_start(Lane *lane, void (*job)(void *arg), void *arg, size_t stack, int below)
{
    if (lane_busy(lane))
        return false;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    lane->job = job;
    lane->arg = arg;
    lane->running = true;
    /*
     * Below the main thread, so drawing and input stay smooth; any core. Threads of
     * the same priority don't share time, so small reads go before long work.
     */
    priority = priority + below < 0x3F ? priority + below : 0x3F;
    lane->thread = threadCreate(run, lane, stack, priority, -1, false);
    if (!lane->thread) {
        lane->running = false;
        return false;
    }
    return true;
}

bool worker_start(void (*job)(void *arg), void *arg)
{
    return lane_start(&s_worker, job, arg, WORKER_STACK, 2);
}

bool worker_busy(void)
{
    return lane_busy(&s_worker);
}

void worker_wait(void)
{
    lane_wait(&s_worker);
}

bool files_start(void (*job)(void *arg), void *arg)
{
    return lane_start(&s_files, job, arg, FILES_STACK, 1);
}

bool files_busy(void)
{
    return lane_busy(&s_files);
}

void files_wait(void)
{
    lane_wait(&s_files);
}

bool pictures_start(void (*job)(void *arg), void *arg)
{
    return lane_start(&s_pictures, job, arg, WORKER_STACK, 2);
}

bool pictures_busy(void)
{
    return lane_busy(&s_pictures);
}

void pictures_wait(void)
{
    lane_wait(&s_pictures);
}

bool songs_start(void (*job)(void *arg), void *arg)
{
    return lane_start(&s_songs, job, arg, WORKER_STACK, 2); /* started by the audio thread, just above the main one */
}

bool songs_busy(void)
{
    return lane_busy(&s_songs);
}

void songs_wait(void)
{
    lane_wait(&s_songs);
}

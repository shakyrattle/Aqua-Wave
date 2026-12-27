#ifndef WORKER_H
#define WORKER_H

/*
 * One background job at a time (3DS only), for slow work such as rewriting a
 * song file or decoding cover art, so the screens keep responding.
 */

#include <stdbool.h>

/* Starts `job(arg)` on the worker thread. False if a job is still running or no thread could start. */
bool worker_start(void (*job)(void *arg), void *arg);

/* True while the job runs. Once it returns false, the job's results can be read. */
bool worker_busy(void);

/* Waits for a running job to finish (at exit). */
void worker_wait(void);

/*
 * The same on a second thread, for small reads and saves (a song's lyrics, the
 * session, the play counts). The SD card can take a second to answer while a
 * song is being opened, so the main thread must not wait for it, and these must
 * not wait for a cover being decoded either.
 */
bool files_start(void (*job)(void *arg), void *arg);
bool files_busy(void);
void files_wait(void);

/* And on a third, for the visualizers' pictures (ui.c), built in or from a theme on the SD card. */
bool pictures_start(void (*job)(void *arg), void *arg);
bool pictures_busy(void);
void pictures_wait(void);

/* And on a fourth, for opening the next song ahead of time: used by the audio thread only. */
bool songs_start(void (*job)(void *arg), void *arg);
bool songs_busy(void);
void songs_wait(void);

#endif

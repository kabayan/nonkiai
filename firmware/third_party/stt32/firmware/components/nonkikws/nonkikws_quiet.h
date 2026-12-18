#pragma once

/* The free-or-busy tracker behind nonkikws_quiet_ms() (DLS-1154). Pure C, no RTOS, host-testable (like nonkikws_policy.h).
 *
 * Feed it every 20 ms chunk of the session in order: the chunk's mean square and how far the number receiver says a number
 * sounded (dtmf_rx_sounding_until). It keeps the 20 ms mean squares of the last NONKIKWS_QUIET_BG_MS (3 s) in two orders (arrival
 * order and sorted: one remove and one insert per chunk, no sort of the whole window), takes their lower
 * NONKIKWS_QUIET_BG_PERCENT (10 %) as the background (floored at NONKIKWS_QUIET_BG_FLOOR_MS), and calls a chunk a voice
 * when its mean square is above the background + NONKIKWS_QUIET_VOICE_DB (12 dB). The first judgement waits for
 * NONKIKWS_QUIET_MIN_MS (1 s) of history. All of these are the measured / provisional values of DLS-1154 and meant to be tuned
 * here (each can also be given on the compiler command line, for a measurement). */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NONKIKWS_QUIET_BG_MS
#define NONKIKWS_QUIET_BG_MS 3000                                  /* the background window */
#endif
#define NONKIKWS_QUIET_CHUNK_MS 20                                 /* one step */
#define NONKIKWS_QUIET_BG_CHUNKS (NONKIKWS_QUIET_BG_MS / NONKIKWS_QUIET_CHUNK_MS) /* 150 */
#ifndef NONKIKWS_QUIET_BG_PERCENT
#define NONKIKWS_QUIET_BG_PERCENT 10                               /* lower percentile taken as the background */
#endif
#ifndef NONKIKWS_QUIET_BG_FLOOR_MS
#define NONKIKWS_QUIET_BG_FLOOR_MS 4u                              /* floor of the background mean square (rms 2), as the window onset */
#endif
#ifndef NONKIKWS_QUIET_VOICE_DB
#define NONKIKWS_QUIET_VOICE_DB 12.0                               /* a chunk this far above the background is a voice */
#endif
#ifndef NONKIKWS_QUIET_MIN_MS
#define NONKIKWS_QUIET_MIN_MS 1000                                 /* the first judgement waits for this much history */
#endif
#define NONKIKWS_QUIET_MIN_CHUNKS (NONKIKWS_QUIET_MIN_MS / NONKIKWS_QUIET_CHUNK_MS)
#define NONKIKWS_QUIET_SAMPLES_PER_CHUNK 320                       /* 16 kHz */

typedef struct {
    int64_t samples;       /* fed since the reset, 320 per step */
    int64_t last_busy;     /* sample until which a voice or a number was heard */
    int hist_n;            /* values in the window */
    int hist_pos;          /* oldest entry of ring once the window is full */
    uint64_t voice_x100;   /* 10^(NONKIKWS_QUIET_VOICE_DB / 10) * 100 */
    uint32_t ring[NONKIKWS_QUIET_BG_CHUNKS];   /* arrival order */
    uint32_t sorted[NONKIKWS_QUIET_BG_CHUNKS]; /* the same values, ascending */
} nonkikws_quiet_t;

/* Start over: no history, nothing heard. The next 1 s answers 0. */
void nonkikws_quiet_reset(nonkikws_quiet_t *q);

/* One 20 ms chunk. mean_square = its mean square (sum of squares / 320), sounding_until = dtmf_rx_sounding_until() of the receiver
 * after it was fed this chunk (samples counted from the reset; < 0: none). Returns quiet_ms: 0 while the history is shorter than
 * NONKIKWS_QUIET_MIN_MS, otherwise the time since the last voice / sounding number (counted from the end of the first second
 * until one is heard). *voice_out (may be NULL) tells whether this chunk was a voice. */
uint32_t nonkikws_quiet_step(nonkikws_quiet_t *q, uint32_t mean_square, int64_t sounding_until, bool *voice_out);

/* A number was confirmed (the receiver handed it out): it counts as heard up to the end of the chunk fed last, so quiet_ms is 0
 * from now (inside the callback that delivers it) and counts again from the next chunk. Returns the value to publish (0). */
uint32_t nonkikws_quiet_note_heard(nonkikws_quiet_t *q);

#ifdef __cplusplus
}
#endif

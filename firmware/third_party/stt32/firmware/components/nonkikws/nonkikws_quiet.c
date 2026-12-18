/* See nonkikws_quiet.h. */
#include "nonkikws_quiet.h"

#include <math.h>
#include <string.h>

void nonkikws_quiet_reset(nonkikws_quiet_t *q) {
    memset(q, 0, sizeof(*q));
    q->voice_x100 = (uint64_t)(pow(10.0, NONKIKWS_QUIET_VOICE_DB / 10.0) * 100.0 + 0.5);
}

/* First index in a[0..n) holding a value >= v. */
static int lower_bound(const uint32_t *a, int n, uint32_t v) {
    int lo = 0, hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (a[mid] < v) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* Nearest-rank lower percentile of the window (like the window onset's background), floored. */
static uint32_t background_ms(const nonkikws_quiet_t *q) {
    const uint32_t bg = q->sorted[(q->hist_n * NONKIKWS_QUIET_BG_PERCENT + 99) / 100 - 1];
    return bg > NONKIKWS_QUIET_BG_FLOOR_MS ? bg : NONKIKWS_QUIET_BG_FLOOR_MS;
}

/* Keep the last NONKIKWS_QUIET_BG_CHUNKS values in both orders: remove the oldest from `sorted`, insert the new one. */
static void history_push(nonkikws_quiet_t *q, uint32_t ms) {
    if (q->hist_n == NONKIKWS_QUIET_BG_CHUNKS) {
        const int at = lower_bound(q->sorted, q->hist_n, q->ring[q->hist_pos]);
        memmove(&q->sorted[at], &q->sorted[at + 1], (size_t)(q->hist_n - 1 - at) * sizeof(uint32_t));
        q->hist_n--;
        q->ring[q->hist_pos] = ms;
        q->hist_pos = (q->hist_pos + 1) % NONKIKWS_QUIET_BG_CHUNKS;
    } else {
        q->ring[q->hist_n] = ms; /* hist_pos stays 0 until the window is full */
    }
    const int at = lower_bound(q->sorted, q->hist_n, ms);
    memmove(&q->sorted[at + 1], &q->sorted[at], (size_t)(q->hist_n - at) * sizeof(uint32_t));
    q->sorted[at] = ms;
    q->hist_n++;
}

uint32_t nonkikws_quiet_step(nonkikws_quiet_t *q, uint32_t mean_square, int64_t sounding_until, bool *voice_out) {
    q->samples += NONKIKWS_QUIET_SAMPLES_PER_CHUNK;
    /* Voice: this chunk against the window before it, once there is 1 s of it. */
    const bool armed = q->hist_n >= NONKIKWS_QUIET_MIN_CHUNKS;
    const bool voice = armed && (uint64_t)mean_square * 100 > (uint64_t)background_ms(q) * q->voice_x100;
    if (voice_out != NULL) {
        *voice_out = voice;
    }
    if (voice) {
        q->last_busy = q->samples;
    }
    history_push(q, mean_square);
    if (!armed && q->hist_n >= NONKIKWS_QUIET_MIN_CHUNKS) {
        q->last_busy = q->samples; /* the 1 s of background is complete: count from here */
    }
    if (sounding_until > q->last_busy) {
        q->last_busy = sounding_until;
    }
    if (q->hist_n < NONKIKWS_QUIET_MIN_CHUNKS) {
        return 0;
    }
    const int64_t quiet = (q->samples - q->last_busy) / (NONKIKWS_QUIET_SAMPLES_PER_CHUNK / NONKIKWS_QUIET_CHUNK_MS);
    return quiet <= 0 ? 0 : quiet > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)quiet;
}

uint32_t nonkikws_quiet_note_heard(nonkikws_quiet_t *q) {
    if (q->last_busy < q->samples) {
        q->last_busy = q->samples;
    }
    return 0;
}

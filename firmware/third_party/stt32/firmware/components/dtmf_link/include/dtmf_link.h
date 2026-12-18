#pragma once
/*
 * DTMF-style number link (DLS-1148). One message = 9 payload characters + 1 check character + '#' = 11 tones of
 * 50 ms (800 samples at 16 kHz), no gap, 8800 samples. One tone = one low-group + one high-group sine, 32-sample linear
 * fade at both ends. The key layout is 123A, 456B, 789C, *0#D (rows); payload and check use "0123456789*" ('*' has the value 10).
 *
 *   check = "0123456789*"[ (sum_{i=0..8} (i+1) * value(payload[i])) mod 11 ]
 *
 * Counted from '#' (index 0), the even tones (including '#', so also the first payload character) use the standard
 * frequencies (low 697/770/852/941, high 1209/1336/1477/1633) and the odd tones use another set (low 1800/1960/2130/2310,
 * high 2520/2730/2960/3200), so a reverberation tail of the previous tone does not sit on the next tone's frequencies.
 *
 * The standard set's low group is sent 10 dB stronger than its high group (a small speaker plays 15-19 dB less below 1 kHz);
 * the sum's peak is still the peak asked for. The other set has two equal sines.
 *
 * Receiver: Hamming window of 704 samples, hop of 80 samples (one "frame" = one hop). For each of the two frequency sets the
 * complex amplitudes of its 8 frequencies are solved together (weighted least squares: windowed Goertzel sums times the
 * inverse of the 8x8 Gram matrix, computed at init). contrast = mean over the low and the high group of
 * 10*log10(strongest / second strongest), or -1 if |low max / high max| exceeds 25 dB. A message is received when the
 * '#' frame h has contrast > 4.5 (and is a '#'), and the 10 frames h-10k (k = 1..10, set by the parity of k) all have
 * contrast > 4.5, read characters from "0123456789*" and a matching check. Candidates less than 40 frames apart are merged
 * into the one with the largest mean contrast, so an event comes out 39 frames (0.2 s) after its '#' frame.
 * The same procedure with the same constants as the Python reference (dtmf_half.py decode(kind='hard', T=4.5)).
 *
 * dBFS values are the peak amplitude of one sine against 32768 (for a peak of P: the other set's sines are P-6 dB each; the standard
 * set's low sine is P-2.4 dB and its high sine P-12.4 dB).
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DTMF_FS 16000
#define DTMF_PAYLOAD_LEN 9
#define DTMF_TONES 11                /* 9 payload + check + '#' */
#define DTMF_TONE_SAMPLES 800
#define DTMF_MSG_SAMPLES (DTMF_TONES * DTMF_TONE_SAMPLES) /* 8800 */
#define DTMF_WIN_SAMPLES 704
#define DTMF_HOP_SAMPLES 80
#define DTMF_CONTRAST_MIN 4.5f
#define DTMF_MERGE_FRAMES 40
/* Frequency bands (the two sets of 8 frequencies; everything else is the same):
 *   DTMF_BAND_STD  standard set 697/770/852/941 + 1209/1336/1477/1633 (low group sent +10 dB), other set 1800.. / 2520..3200
 *   DTMF_BAND_MID  even tones low 1200/1300/1400/1500 + high 2000/2100/2200/2300, odd tones low 1600/1700/1800/1900 + high
 *                  2400/2500/2600/2700; both groups of both sets with the same amplitude
 * Sender and receiver must use the same band; a message of the other band is not received. */
#define DTMF_BAND_STD 0
#define DTMF_BAND_MID 1
#define DTMF_BANDS 2

#define DTMF_AMP_MIN_DBFS (-60.0f)   /* peak of the two-sine sum */
#define DTMF_AMP_MAX_DBFS (-0.1f)    /* below this the sum cannot saturate (each sine is half the peak) */

#define DTMF_OK 0
#define DTMF_ERR_ARG (-1)
#define DTMF_ERR_LEN (-2)            /* payload is not 9 characters */
#define DTMF_ERR_CHAR (-3)           /* a payload character is not in "0123456789*" */
#define DTMF_ERR_AMP (-4)            /* amplitude outside [DTMF_AMP_MIN_DBFS, DTMF_AMP_MAX_DBFS] */
#define DTMF_ERR_CAP (-5)            /* output buffer shorter than DTMF_MSG_SAMPLES */

/* Check character of 9 payload characters; 0 if the length is not 9 or a character is not allowed. */
char dtmf_check_char(const char *payload9);

/* Writes DTMF_MSG_SAMPLES samples to out. payload = NUL-terminated string of 9 characters from "0123456789*".
 * peak_dbfs = peak of the two-sine sum. Returns DTMF_OK or an error (out is untouched on error). */
int dtmf_encode(const char *payload, int band, float peak_dbfs, int16_t *out, size_t cap);

/* ---- receiver -------------------------------------------------------------------------------------------------- */

enum { DTMF_EVENT_RX = 1, DTMF_EVENT_NEAR = 2 };
enum { DTMF_REASON_WEAK = 1, DTMF_REASON_CHARS = 2, DTMF_REASON_CHECK = 4 };

typedef struct {
    int kind;                         /* DTMF_EVENT_RX or DTMF_EVENT_NEAR */
    char payload[DTMF_PAYLOAD_LEN + 1]; /* RX: the 9 characters (NUL-terminated). NEAR: the first 9 characters read, '.' = not read */
    char check;                       /* RX: the check character. NEAR: the 10th character read or '.' */
    char text[DTMF_PAYLOAD_LEN + 2];  /* payload + check, NUL-terminated (10 characters) */
    uint64_t pos_sample;              /* stream sample number of the first sample of the window of the '#' frame */
    int64_t start_sample;             /* estimated first sample of the message (pos_sample - 8048, may be negative) */
    float contrast[DTMF_TONES];       /* per tone, first payload character ... check, '#' (the tone's own frequency set) */
    float low_dbfs[DTMF_TONES];       /* strongest low-group component, dBFS (peak of that sine) */
    float high_dbfs[DTMF_TONES];      /* strongest high-group component, dBFS */
    float mean_contrast;              /* mean of the 11 contrasts */
    float bg_dbfs;                    /* background: 10th percentile of 20 ms block mean squares in the 0.5 s before start_sample */
    int band;                         /* the band this was received under */
    int strong;                       /* tones (of 11) with contrast > DTMF_CONTRAST_MIN */
    unsigned reason;                  /* NEAR: DTMF_REASON_* bits */
} dtmf_event_t;

typedef struct dtmf_rx dtmf_rx_t;

/* The receiver's per-band tables (the inverse Gram matrices etc.). Building them is slow (about 0.1 s on an ESP32-S3), applying is a copy. */
typedef struct {
    int band;
    float gc2[16], ger[16], gei[16], gpr[16], gpi[16];
    float ginv_re[2][8][8], ginv_im[2][8][8];
} dtmf_tables_t;
int dtmf_tables_build(int band, dtmf_tables_t *out);   /* DTMF_OK or DTMF_ERR_ARG; touches no receiver, call it from any task */
/* Switch a receiver to other tables (fast, from the task that feeds it): emits a message already decoded, drops the other candidates
 * and the history (as dtmf_rx_discard). Counters and the sample numbering go on. */
void dtmf_rx_apply_tables(dtmf_rx_t *rx, const dtmf_tables_t *t);
int dtmf_rx_set_band(dtmf_rx_t *rx, int band);         /* build + apply in one (slow) */
int dtmf_rx_band(const dtmf_rx_t *rx);

size_t dtmf_rx_size(void);                      /* bytes of one receiver (about 20 KB) */
dtmf_rx_t *dtmf_rx_init(void *mem, int band);             /* mem: dtmf_rx_size() bytes, 8-byte aligned; computes the tables; returns mem or NULL */
dtmf_rx_t *dtmf_rx_create(int band);                /* calloc + dtmf_rx_init */
void dtmf_rx_destroy(dtmf_rx_t *rx);            /* only for dtmf_rx_create */
void dtmf_rx_reset(dtmf_rx_t *rx);              /* forget the stream (tables stay) */

/* Any number of samples. Events are queued (capacity 8, extra ones are counted in dtmf_rx_dropped). Never allocates. */
void dtmf_rx_feed(dtmf_rx_t *rx, const int16_t *pcm, size_t n);
/* Emits the candidates still waiting for their 39 (near miss: 99) frames (end of a test stream). */
void dtmf_rx_flush(dtmf_rx_t *rx);
/* Samples were lost before the next ones fed: no sequence may span the gap. Messages already decoded are emitted, the other
 * candidates and the near-miss holder are dropped, and frames whose window holds samples from before the call are not used
 * for a message. Counters and the sample numbering are kept. */
void dtmf_rx_discard(dtmf_rx_t *rx);
/* Near misses are off by default. */
void dtmf_rx_set_near(dtmf_rx_t *rx, int on);
int dtmf_rx_pop(dtmf_rx_t *rx, dtmf_event_t *ev);   /* 1 if an event was returned, else 0 */

uint64_t dtmf_rx_samples(const dtmf_rx_t *rx);      /* samples fed so far */
uint32_t dtmf_rx_received(const dtmf_rx_t *rx);     /* RX events generated */
uint32_t dtmf_rx_near_misses(const dtmf_rx_t *rx);  /* NEAR events generated */
uint32_t dtmf_rx_dropped(const dtmf_rx_t *rx);      /* events lost because the queue was full */
/* Number sounding (DLS-1158). The last sample (stream numbering, as dtmf_rx_samples()) up to which a number was taken to be
 * sounding, or -1 if none was since the stream began (init / dtmf_rx_reset). Never above dtmf_rx_samples().
 *  - While a number is being received (4 frames in a row of one tone, with the other frequency set 10 frames = one tone earlier;
 *    contrast above 9 dB, "D_T9_m4"), it is the end of the window of the latest such frame, so it follows the stream by at most
 *    one window (704 samples); only tones read with the frames after the last gap are used. A weak or short number is not seen.
 *  - A message decoded completely (a candidate waiting for its 39 frames of confirmation, 0.2 s) counts as sounding now:
 *    the current sample number is returned until the event is queued.
 *  - When the event is queued (also by dtmf_rx_discard / dtmf_rx_flush, which queue a decoded candidate at once) the value
 *    becomes the end of its '#' tone (event.pos_sample + 752, clamped to the samples fed) and stays there, so a caller that
 *    waits for the event is not told "silent" before it. That is lower than the current sample number returned while it was
 *    pending: the value is NOT monotonic, a caller that wants the last sounding keeps the maximum of what it has read.
 *  - dtmf_rx_discard and dtmf_rx_apply_tables keep the value (the sample numbering goes on; sound that was heard before the gap
 *    was heard); only the frames before the gap are not used for new detections. dtmf_rx_reset sets it to -1.
 * The caller turns it into a duration with its own sample count: quiet samples = (samples fed) - value. */
int64_t dtmf_rx_sounding_until(const dtmf_rx_t *rx);
/* Background now: 10th percentile of the block mean squares of the last 0.5 s, dBFS (-120 before the first block). */
float dtmf_rx_background_dbfs(const dtmf_rx_t *rx);

#ifdef __cplusplus
}
#endif

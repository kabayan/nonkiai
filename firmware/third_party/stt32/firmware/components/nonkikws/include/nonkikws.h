#pragma once

/*
 * nonkikws recognition service (DLS-179 contract, DLS-239 implementation).
 *
 * The host application owns the audio hardware (I2S / codec / amp) and hands
 * 16 kHz mono signed 16-bit PCM to nonkikws through read_pcm. nonkikws keeps a short
 * PCM ring, cuts a fixed 3 s window (after the 300 ms start guard for the
 * one-shot modes, 0.5 s before an RMS onset for CONTINUOUS), runs the backend
 * (log-mel, INT8 inference) on it, applies the score/margin decision, and
 * reports every window through on_result. There is no AFE and no VAD. It owns
 * no FSM and no playback. The wake word (NONKIKWS_LISTEN_WAKE) is judged by the same model:
 * the probability of the 18th class (のんきちゃん, DLS-251 / DLS-1082); nonkikws only notifies it.
 *
 * Contract: docs/nonkikws_notif_integration_interface.md
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* Number of IDs addressable by nonkikws_listen_options_t.intent_mask. */
#define NONKIKWS_MAX_CLASSES 32

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NONKIKWS_STATE_UNINITIALIZED = 0,
    NONKIKWS_STATE_READY,
    NONKIKWS_STATE_LISTENING,
    NONKIKWS_STATE_STOPPING,
    NONKIKWS_STATE_ERROR,
} nonkikws_state_t;

typedef enum {
    NONKIKWS_LISTEN_CONTINUOUS = 0,
    NONKIKWS_LISTEN_ONE_COMMAND,
    NONKIKWS_LISTEN_ONE_UTTERANCE,
    /* Wait for the wake word only (DLS-251 / DLS-1082). Windows are cut like CONTINUOUS (0.5 s before an
     * RMS onset, 3 s). A window whose wake-word probability (class NONKIKWS_INTENT_NONKICHAN) is >=
     * nonkikws_config_t.wake_thresholds.min_score (and, when nonkikws_config_t.wake_max_rank > 0, whose rank among
     * the classes is <= wake_max_rank) is accepted and reported once with event = NONKIKWS_EVENT_WAKE;
     * every other window is not reported. nonkikws_listen_start returns ESP_ERR_NOT_SUPPORTED when the model has
     * no such class (17 classes). */
    NONKIKWS_LISTEN_WAKE,
} nonkikws_listen_mode_t;

/* What happens after the wake word was accepted (mode == NONKIKWS_LISTEN_WAKE only). */
typedef enum {
    NONKIKWS_AFTER_WAKE_STOP = 0,   /* stop listening, then report WAKE with listening_stopped = true (default) */
    NONKIKWS_AFTER_WAKE_UTTERANCE,  /* report WAKE with listening_stopped = false and judge the next utterance of
                                  * the same session as a command (stops after that one result, like
                                  * ONE_UTTERANCE) with the intent_mask / accept_rule of the options */
} nonkikws_after_wake_t;

/* What a result is about. */
typedef enum {
    NONKIKWS_EVENT_UTTERANCE = 0, /* the result of a command utterance (every result before WAKE existed) */
    NONKIKWS_EVENT_WAKE,          /* the wake word was accepted */
} nonkikws_event_t;

typedef enum {
    NONKIKWS_REJECTED = 0,
    NONKIKWS_SEMANTIC_ONLY,
    NONKIKWS_EXPRESSION_CONFIRMED,
} nonkikws_decision_t;

typedef enum {
    NONKIKWS_REJECT_NONE = 0,
    NONKIKWS_REJECT_LOW_SCORE,
    NONKIKWS_REJECT_LOW_MARGIN,
    NONKIKWS_REJECT_TOO_SHORT,
    NONKIKWS_REJECT_INFERENCE_ERROR,
    NONKIKWS_REJECT_OUT_OF_SET, /* accept_rule TOP1_IN_SET: the top-1 class of the whole model is not in intent_mask */
    NONKIKWS_REJECT_LOW_RANK,   /* WAKE: the wake word's probability is enough but its rank is worse than wake_max_rank */
} nonkikws_reject_reason_t;

/* Stable ids: semantic_id is a nonkikws_intent_t (0..17, nonkikws_intents.h, DLS-240 / DLS-1082),
 * never the model's softmax index. */
typedef uint16_t nonkikws_semantic_id_t;
typedef uint16_t nonkikws_expression_id_t;

#define NONKIKWS_SEMANTIC_ID_INVALID UINT16_MAX
#define NONKIKWS_EXPRESSION_ID_INVALID UINT16_MAX

/* How a window is accepted against the candidate set (nonkikws_listen_options_t.intent_mask). The probabilities
 * are never renormalised over the set (DLS-003): a score is always the model's own softmax output. */
typedef enum {
    /* 0: as before. semantic_thresholds (min_score, then min_margin) on the top-1 class of the whole model;
     * intent_mask is NOT used. */
    NONKIKWS_ACCEPT_THRESHOLDS = 0,
    /* Accept when the top-1 class of the whole model is in intent_mask. Otherwise REJECTED /
     * NONKIKWS_REJECT_OUT_OF_SET. semantic_thresholds are not used. */
    NONKIKWS_ACCEPT_TOP1_IN_SET,
    /* Accept when the largest probability inside intent_mask is >= set_min_score. Otherwise REJECTED /
     * NONKIKWS_REJECT_LOW_SCORE. semantic_thresholds are not used. */
    NONKIKWS_ACCEPT_SET_MAX_SCORE,
} nonkikws_accept_rule_t;

/* A zeroed struct (or options == NULL) behaves exactly as before the fields below existed. */
typedef struct {
    nonkikws_listen_mode_t mode;
    /* mode == NONKIKWS_LISTEN_WAKE only. */
    nonkikws_after_wake_t after_wake;
    /* Candidate set: bit i = nonkikws_intent_t i. 0 = all classes. Used by accept_rule TOP1_IN_SET and
     * SET_MAX_SCORE (and by the command of AFTER_WAKE_UTTERANCE); ignored by NONKIKWS_ACCEPT_THRESHOLDS. */
    uint32_t intent_mask;
    nonkikws_accept_rule_t accept_rule;
    /* NONKIKWS_ACCEPT_SET_MAX_SCORE: the threshold on the largest in-set probability. */
    float set_min_score;
    /* End detection (DLS-1091). 0 (default) = off: every window is the fixed 3 s. > 0: once the window has an onset,
     * a 20 ms chunk whose mean square is at or below (background * 10^(end_margin_db / 10)) for end_hold_ms
     * (rounded down to 20 ms, at least 20) in a row closes the window there, and it is inferred with its shorter
     * length; the longest stays 3 s. The end counts only after 200 ms (10 chunks) in total of non-quiet chunks since
     * the onset (a click is not a word); until then the window runs on, to 3 s at most. The background is the one
     * the onset was judged against. WAKE and CONTINUOUS have the onset of their window; ONE_UTTERANCE / ONE_COMMAND
     * judge the end only after a chunk of the window exceeded background + 12 dB; their background comes from the
     * start guard (first window) or the quiet end of the previous window, then the window's own chunks (a window with
     * no voice runs the full 3 s). A window that ends while the previous one is still in inference is not dropped: it
     * keeps recording and is handed over when the model is free, with the length found (still busy at 3 s: dropped with a warning).
     * Valid: end_hold_ms 0..2000; end_margin_db 0 <= x < 12 (checked only when end_hold_ms > 0; the onset is
     * background + 12 dB). Reference values from the PC evaluation: 500 ms / 6 dB. */
    uint16_t end_hold_ms;
    float end_margin_db;
    /* Also listen for numbers sent by another terminal (dtmf_link, DLS-1153 / DLS-1148). Only for mode == NONKIKWS_LISTEN_WAKE
     * and only when nonkikws_config_t.on_number is set: anything else is ESP_ERR_INVALID_ARG. false (default): the receiver
     * is not touched at all. Numbers are heard for the whole session, including the 300 ms start guard (the guard is not fed
     * to the recognition, only to the number receiver) and the command window that follows the wake word
     * (NONKIKWS_AFTER_WAKE_UTTERANCE); NONKIKWS_AFTER_WAKE_STOP ends the session, and the listening for numbers with it.
     * It also makes nonkikws_quiet_ms() meaningful. Added at the end: a zeroed struct is as before. */
    bool number_rx;
} nonkikws_listen_options_t;

typedef struct {
    nonkikws_event_t event; /* first field; 0 = a command result */
    uint32_t session_id;
    uint32_t utterance_id;
    nonkikws_decision_t decision;
    nonkikws_reject_reason_t reject_reason;

    nonkikws_semantic_id_t semantic_id;
    nonkikws_expression_id_t expression_id;
    /* Top-1 softmax score and top-1 minus top-2, filled for rejections too
     * (0 when the utterance never reached the model). With intent_mask and accept_rule TOP1_IN_SET /
     * SET_MAX_SCORE: semantic_id is the largest in-set intent, semantic_score its raw probability and
     * semantic_margin the in-set top-1 minus the in-set top-2 (a one-member set: minus 0). For a
     * TOP1_IN_SET rejection they are the model's overall top-1 and margin. event == WAKE: semantic_id is
     * INVALID, semantic_score the wake-word probability, semantic_margin that minus the largest other class. */
    float semantic_score;
    float semantic_margin;
    float expression_score;
    float expression_margin;

    bool listening_stopped;
    int64_t speech_end_us;
    int64_t result_us;
} nonkikws_result_t;

typedef void (*nonkikws_result_callback_t)(void *context, const nonkikws_result_t *result);

/* A number received from another terminal (DLS-1153), reported separately from the intent results. */
typedef struct {
    uint32_t session_id;          /* the session (nonkikws_listen_start) that heard it */
    char number[10];              /* the 9 payload characters of "0123456789*" + NUL; the check character is verified, not included */
    /* The first sample of the message and the end of its '#' tone, as esp_timer time (the same clock as speech_end_us /
     * result_us), estimated from the number of samples read since the last chunk read_pcm returned successfully (so a read_pcm
     * that is slow to fail does not delay them): accurate to the read chunking (20 ms) and the microphone's own buffering, not
     * to the sample. */
    int64_t start_us, end_us;
    /* Strength of the number: the mean over its 11 tones of the dBFS of the stronger of the tone's two sines (the peak of
     * that sine against 32768), so one number's two sines at -12 dBFS peak of the sum are about -18 dBFS each. */
    float level_dbfs;
    /* The strongest single sine of the number: the maximum over its 11 tones and their 2 sines of the same dBFS. The strength
     * this is the figure to compare with a level threshold (DLS-1155 revisits the coordination with the intent recognition when one
     * sine reaches -15 dBFS). */
    float level_max_dbfs;
    /* The background: the 10th percentile of the 20 ms mean squares in the 0.5 s before the number, dBFS. */
    float background_dbfs;
} nonkikws_number_t;

/* Called from the task that reads the microphone (not the infer task that calls on_result), once per number, as soon as the
 * receiver confirms it (0.2 s after the '#'). Short and non-blocking: the microphone is not read meanwhile. It holds no
 * nonkikws lock, but the lifecycle calls (nonkikws_listen_start / stop / deinit) fail with ESP_ERR_INVALID_STATE from it, as
 * from on_result. After nonkikws_listen_stop() returned ESP_OK it is not called again for that session (the stop waits for the
 * microphone task to park); a number being received when the session stops is dropped and does not leak into the next session. */
typedef void (*nonkikws_number_callback_t)(void *context, const nonkikws_number_t *number);

/* Brackets every backend inference: busy = true just before it starts, false
 * right after it returns (before on_result for that window). Always called as
 * a true/false pair; not called when no window is inferred. Called on the
 * infer task: keep it short and do not block. */
typedef void (*nonkikws_busy_callback_t)(void *context, bool busy);

/* Fill exactly sample_count samples (blocking). Return ESP_OK on success. */
typedef esp_err_t (*nonkikws_pcm_read_t)(void *context, int16_t *samples, size_t sample_count);

/* Drop PCM buffered on the host side (called while stopping). */
typedef esp_err_t (*nonkikws_pcm_flush_t)(void *context);

/* Semantic acceptance: top-1 score >= min_score, then top-1 minus top-2 >=
 * min_margin (same order as common/src/recognition_filter.cpp). The values are
 * model-specific and are not calibrated for an FSM-free whole-vocabulary use;
 * the host chooses them. */
typedef struct {
    float min_score;
    float min_margin;
} nonkikws_thresholds_t;

/* DEFAULT (0, a zeroed config) is treated as GRU. */
typedef enum {
    NONKIKWS_WEIGHTS_COPY_DEFAULT = 0,
    NONKIKWS_WEIGHTS_COPY_NONE, /* read flash directly */
    NONKIKWS_WEIGHTS_COPY_GRU,  /* the 2-layer bidirectional GRU weights only (614,400 B) */
    NONKIKWS_WEIGHTS_COPY_ALL,  /* the whole weight blob */
} nonkikws_weights_copy_t;

typedef struct {
    nonkikws_pcm_read_t read_pcm;
    nonkikws_pcm_flush_t flush_pcm;
    void *pcm_context;
    nonkikws_result_callback_t on_result;
    void *callback_context;
    nonkikws_thresholds_t semantic_thresholds;

    /* Everything below: 0 / NULL selects the default. */
    /* heap_caps flags for the PCM ring, the window buffer and the backend's
     * work buffers. Default MALLOC_CAP_SPIRAM; ignored on the linux target. */
    uint32_t work_caps;
    /* Inference task (runs on_result). Default core 0, priority 5. */
    int infer_core;
    int infer_priority;
    /* Second compute task of the backend; nonkikws only passes it on. Default
     * core 1, priority 6 (so core 0 cannot be requested explicitly). */
    int worker_core;
    int worker_priority;
    /* Partition label holding the model weights; NULL: linked into .rodata. */
    const char *weights_partition;
    /* Which model weights init() copies from flash into work_caps memory (the GRU re-reads
     * its weights every step and the flash cache thrashes). 0 = NONKIKWS_WEIGHTS_COPY_GRU.
     * init fails with ESP_ERR_NO_MEM if the copy does not fit. */
    nonkikws_weights_copy_t weights_copy;
    /* Inference start / end notification; NULL (default) = none. Receives
     * callback_context, runs on the infer task: short, non-blocking. */
    nonkikws_busy_callback_t on_busy;
    /* Wake-word acceptance (NONKIKWS_LISTEN_WAKE): min_score only (min_margin is not used). Compared with the
     * probability of NONKIKWS_INTENT_NONKICHAN with >=, so a zeroed value accepts every window that has speech:
     * the host must set it. */
    nonkikws_thresholds_t wake_thresholds;
    /* Wake-word rank limit (NONKIKWS_LISTEN_WAKE): 0 = the rank is not looked at (default). n > 0: the window is
     * accepted only if the rank of NONKIKWS_INTENT_NONKICHAN is <= n as well as its probability >= min_score.
     * rank = 1 + the number of classes whose probability is strictly greater than the wake word's (a tie
     * favours the wake word). Valid 0..NONKIKWS_MAX_CLASSES; more: nonkikws_init returns ESP_ERR_INVALID_ARG. A
     * window rejected for its rank is not reported (like any non-accepted WAKE window). */
    uint32_t wake_max_rank;
    /* Numbers from other terminals (DLS-1153): NULL (default) = no receiver is created, nothing more is allocated and the
     * microphone task keeps its 4096-byte stack. Set: nonkikws_init creates one receiver (dtmf_link, band DTMF_BAND_MID,
     * dtmf_rx_size() = about 15.8 KB, plus a 1.3 KB tracker of the background), the microphone task gets 6144 bytes, and
     * sessions started with number_rx = true feed it. Receives callback_context. */
    nonkikws_number_callback_t on_number;
    /* heap_caps flags of the receiver and its tracker (two allocations, 15.8 KB and 1.3 KB, so even internal RAM keeps
     * every request of the service at 16 KB or less). 0 = work_caps (PSRAM by default). Pass
     * MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT for internal RAM (about 17 KB of it). Ignored when on_number is NULL. */
    uint32_t number_caps;
} nonkikws_config_t;

esp_err_t nonkikws_init(const nonkikws_config_t *config);

esp_err_t nonkikws_listen_start(const nonkikws_listen_options_t *options, uint32_t *session_id_out);

esp_err_t nonkikws_listen_stop(uint32_t timeout_ms);

nonkikws_state_t nonkikws_get_state(void);

/* How long, in ms, nothing but background has been heard (DLS-1154): the time since the last 20 ms in which a voice (the mean
 * square more than 12 dB above the 10th percentile of the last 3 s) or a number (being received, or just received) was heard.
 * For the sender of a number to ask "is the room free?".
 * Callable from any task at any time; takes no lock and does not wait. Counted in the samples read from the microphone, not by
 * a clock, so it does not grow when the microphone stops delivering. The microphone task refreshes it every 20 ms.
 * It is 0 (= cannot tell, treat as busy) when the service is not listening, when the session was not started with number_rx,
 * in the first 1 s of a session (the background is being measured), after a read_pcm failure (until 1 s of samples were
 * read again) and while the service is stopping. From the first 1 s on it counts from the end of that second until the first
 * voice or number is heard. The whole 3 s background window includes voices, so a noise that goes on for seconds becomes
 * the background and the room is "free" again. A confirmed number counts as heard up to the chunk that confirmed it, so inside
 * on_number this is 0. An unreliable value (0) never says "free". */
uint32_t nonkikws_quiet_ms(void);

esp_err_t nonkikws_deinit(void);

#ifdef __cplusplus
}
#endif

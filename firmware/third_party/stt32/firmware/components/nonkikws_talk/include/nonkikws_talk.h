#pragma once
/*
 * nonkikws_talk (DLS-1166): terminals chat with each other through a script pack, talking only with the 9-digit numbers of dtmf_link.
 * This component manages the chat: which line and which terminal next, when to send, when to listen, when to leave. The application
 * (nonkiai) reads the script pack from its partition, plays the sounds and the voices, and calls nonkikws_talk_start() when "開始" was
 * heard. The pack format: docs/nonkikws_talk_pack.md. The rules: talk_core.h. The contract with notif: docs/nonkikws_notif_integration_interface.md
 * §3.2 / §9 ("会話モード").
 *
 * While a talk runs, this component owns the listening: it calls nonkikws_listen_start() / nonkikws_listen_stop() (the application does
 * not), in the voice transaction of §9: nonkikws_listen_stop -> speak(tone, text) -> nonkikws_listen_start. The application hands the
 * two callbacks below to nonkikws_init() (on_number, on_result) or calls them from its own callbacks; they only queue the event to the
 * talk task and return, so they are safe to call from the nonkikws callbacks. Outside a talk they do nothing.
 *
 * Not callable from a nonkikws callback (nonkikws_listen_start / stop fail there) nor from on_event / speak of this component:
 * nonkikws_talk_start(), nonkikws_talk_stop().
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "nonkikws.h"
#include "talk_core.h" /* TALK_LEAVE_*, TALK_NUM_ERR_* */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NONKIKWS_TALK_EVT_START = 1,     /* the talk began (listening, random wait to open) */
    NONKIKWS_TALK_EVT_HEARD,         /* a number of another terminal was accepted: node, sender, next, len_ds */
    NONKIKWS_TALK_EVT_SPEAK,         /* this terminal spoke (its number and speech have been played): node, next, len_ds */
    NONKIKWS_TALK_EVT_DROPPED,       /* a number was dropped (another script version, an id outside the pack, ...): drop_reason */
    NONKIKWS_TALK_EVT_ID_CHANGED,    /* another terminal used our number: self_id is the new one; that number was taken as a reception (HEARD comes first, DLS-1171) */
    NONKIKWS_TALK_EVT_MISS,          /* the named terminal did not reply */
    NONKIKWS_TALK_EVT_SPEAK_FAILED,  /* the number or the speech could not be played (dtmf_encode / speak failed); not sent, counted as a miss */
    NONKIKWS_TALK_EVT_ID_EXHAUSTED,  /* another terminal uses our number but no other number is free: the number was kept and the received number was dropped */
    NONKIKWS_TALK_EVT_END,           /* the talk is over: reason (TALK_LEAVE_*); the application may listen again */
    NONKIKWS_TALK_EVT_GAVE_UP,       /* named, but the turn's deadline passed (TALK_GRACE_MS): not sent. The room was usually not free before it, but the deadline is checked
                                        first, so quiet_ms (its value at the deadline) may be long enough (DLS-1180) */
    NONKIKWS_TALK_EVT_BUSY,          /* the room was not free at the check: a new random wait; quiet_ms (DLS-1180) */
    NONKIKWS_TALK_EVT_IGNORED_WAKE,  /* a weak wake word was ignored (below TALK_WAKE_STRONG, inside the other's speech + TALK_WAKE_VOICE_MS); score (DLS-1180) */
} nonkikws_talk_event_type_t;

typedef struct {
    int type;                        /* nonkikws_talk_event_type_t */
    uint32_t now_ms;
    uint16_t node;                   /* the line */
    uint8_t sender, next, len_ds;    /* the number: sender and next speaker (0 = anyone), length of the speech in 0.1 s (rounded up) */
    uint8_t self_id;
    int reason;                      /* EVT_END: TALK_LEAVE_WAKE / NO_REPLY / IDLE / ERROR (talk_core.h) */
    int drop_reason;                 /* EVT_DROPPED: TALK_NUM_ERR_* (talk_core.h) */
    const char *text;                /* EVT_HEARD / EVT_SPEAK: the line, inside the pack */
    uint32_t quiet_ms;               /* EVT_GAVE_UP / EVT_BUSY: nonkikws_quiet_ms() the decision used (ms) */
    float score;                     /* EVT_IGNORED_WAKE: the wake-word probability of the ignored window */
} nonkikws_talk_event_t;

typedef struct {
    const void *pack;                /* the script pack the application read from its partition; it must stay readable until the talk ends */
    size_t pack_len;
    uint8_t self_id;                 /* 1..8; 0 = from the MAC (lower 3 bits + 1) */
    float tone_dbfs;                 /* peak of the number's sound, dBFS (DLS-1151, the application decides); 0 = -12 (DLS-1150); else DTMF_AMP_MIN_DBFS..DTMF_AMP_MAX_DBFS */
    /* Length of the speech of a line in ms, asked before the number is sent (it becomes the 2 digits of the number). NULL: 200 ms per character. */
    uint32_t (*speech_ms)(const char *text, void *user);
    /* Plays the number's sound (n samples, 16 kHz, 16-bit mono; DTMF_MSG_SAMPLES) and then the voice of text; returns when both ended.
     * Called from the talk task with the listening stopped (§9). A failure is logged and the talk goes on (the named terminal will not reply).
     * The number's sound must be written after the amplifier has started (the start-up time depends on the board; atoms3r_echo loses the first ~170 ms). */
    esp_err_t (*speak)(const int16_t *tone16k, size_t n, const char *text, void *user);
    void (*on_event)(const nonkikws_talk_event_t *e, void *user);   /* the talk task; short. May be NULL */
    void *user;
    /* nonkikws_listen_start options of the listening of the talk (mode NONKIKWS_LISTEN_WAKE, number_rx = true are set by the component; the
     * rest is yours, e.g. end detection). NULL = zeroed. */
    const nonkikws_listen_options_t *listen_options;
} nonkikws_talk_config_t;

/* Hand these to nonkikws_init() as on_number / on_result (callback_context may be anything; it is not used), or call them from your own callbacks. */
void nonkikws_talk_on_number(void *context, const nonkikws_number_t *number);
void nonkikws_talk_on_result(void *context, const nonkikws_result_t *result);

/* Defaults of the talk (talk_core.h): the random wait before sending is 0..7 steps of 0.3 s (TALK_SLOT_MS), the first one starts 1.3 s
 * after the listening began (quiet_ms is 0 in the first second); the room is free at quiet_ms >= 0.3 s; the talk is left at the 3rd
 * reply missed in a row (TALK_MAX_MISSES) or after 30 s without a number, or at the wake word (inside the other terminal's speech + TALK_WAKE_VOICE_MS only at semantic_score >= TALK_WAKE_STRONG, DLS-1179).
 * The times of the other terminal's speech and of the wake word are the times of the sound (nonkikws_number_t.end_us,
 * nonkikws_result_t.speech_end_us), not of the queue.
 *
 * Starts a talk: checks the pack, starts the listening (WAKE + numbers), starts the task. The application's own listening must be stopped.
 * ESP_ERR_INVALID_ARG (no pack / speak, tone_dbfs out of range, pack refused: logged), ESP_ERR_INVALID_STATE (running, or called from the talk task), ESP_ERR_NO_MEM,
 * or the error of nonkikws_listen_start. */
esp_err_t nonkikws_talk_start(const nonkikws_talk_config_t *cfg);
/* Ends the talk at the caller's request: stops the task and the listening (on_event(END) is not called: the caller knows). ESP_OK when no
 * talk runs; ESP_ERR_TIMEOUT when the task did not stop in 7 s; the error of nonkikws_listen_stop when the listening did not stop (the talk is
 * over, but the listening may still run). start / stop are serialized: a stop called while a start is running waits for it and then stops. */
esp_err_t nonkikws_talk_stop(void);
bool nonkikws_talk_running(void);

#ifdef __cplusplus
}
#endif

/* nonkikws_talk glue (DLS-1166): one task feeds the core (talk_core.c) with the numbers and the wake word that the nonkikws callbacks
 * queued, with the time and with nonkikws_quiet_ms(), and carries out what the core says: play a number and a line (voice transaction),
 * leave. See include/nonkikws_talk.h.
 *
 * Lifecycle: start() and stop() are serialized by s_lock. state: IDLE -> STARTING -> RUNNING -> (the task) IDLE. The task sets IDLE only after
 * it has released everything it owns (tone buffer, task handle); the queue lives for ever (created once, reset at each start), so that a
 * nonkikws callback that is still running after listen_stop failed can never touch freed memory. */
#include "nonkikws_talk.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "dtmf_link.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "talk_core.h"

static const char *TAG = "nonkikws_talk";

#define TALK_TICK_MS 20            /* the core's clock: one tick per 20 ms (nonkikws_quiet_ms() is refreshed every 20 ms) */
/* nonkikws_listen_stop waits for a running wake-word inference to end. Measured 2026-12-16: AtomS3R 167 inferences, median 357 ms, max 1473 ms
 * (5 over 1 s); Stackchan 50, median 322 ms, max 1068 ms (1 over 1 s). 1000 ms timed out (ESP_ERR_TIMEOUT -> ERROR state), so wait up to 3000 ms.
 * The talk task may call listen_stop twice (inside speak_line, then at its end), so nonkikws_talk_stop waits longer than 2 * TALK_LISTEN_STOP_MS. */
#define TALK_LISTEN_STOP_MS 3000
#define TALK_STOP_TIMEOUT_MS 7000
_Static_assert(TALK_STOP_TIMEOUT_MS > 2 * TALK_LISTEN_STOP_MS, "the stop must outlast the task's listen_stop waits");
#define TALK_FIRST_WAIT_BASE_MS 1300 /* quiet_ms is 0 for the first second of a listening session (nonkikws.h) */
#define TALK_DEFAULT_DBFS (-12.0f)
#define TALK_TASK_STACK 5120
#define TALK_TASK_PRIORITY 4

enum { ITEM_NUMBER = 1, ITEM_WAKE };
typedef struct {
    uint8_t type;
    char number[TALK_NUMBER_DIGITS + 1];
    int64_t at_us;                  /* esp_timer time of the sound (0 = unknown) */
    float score;                    /* ITEM_WAKE: nonkikws_result_t.semantic_score */
} item_t;

enum { ST_IDLE = 0, ST_STARTING, ST_RUNNING };
enum { SPOKE_OK = 0, SPOKE_FAILED, SPOKE_FATAL };

typedef struct {
    volatile int state;
    volatile bool stop_req;
    volatile bool accepting;        /* the callbacks queue events */
    esp_err_t end_err;              /* listen_stop error of the end of the talk */
    nonkikws_talk_config_t cfg;
    nonkikws_listen_options_t opts;
    talk_t core;
    QueueHandle_t queue;            /* created once, never deleted */
    SemaphoreHandle_t done;         /* binary, created once */
    SemaphoreHandle_t lock;         /* mutex of start / stop, created once */
    TaskHandle_t task;
    int16_t *tone;
} state_t;

static state_t s;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

bool nonkikws_talk_running(void) { return s.state != ST_IDLE; }

void nonkikws_talk_on_number(void *context, const nonkikws_number_t *number) {
    (void)context;
    if (!s.accepting || !s.queue || !number) return;
    item_t it = {ITEM_NUMBER, {0}, number->end_us, 0.0f};
    memcpy(it.number, number->number, TALK_NUMBER_DIGITS);
    xQueueSend(s.queue, &it, 0);
}

void nonkikws_talk_on_result(void *context, const nonkikws_result_t *result) {
    (void)context;
    if (!s.accepting || !s.queue || !result || result->event != NONKIKWS_EVENT_WAKE) return;
    item_t it = {ITEM_WAKE, {0}, result->speech_end_us, result->semantic_score};
    xQueueSend(s.queue, &it, 0);
}

static void emit(int type, const talk_action_t *a, int reason, int drop, uint32_t quiet_ms, float score) {
    if (!s.cfg.on_event) return;
    nonkikws_talk_event_t e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.now_ms = now_ms();
    e.self_id = s.core.self_id;
    e.reason = reason;
    e.drop_reason = drop;
    e.quiet_ms = quiet_ms;
    e.score = score;
    if (a) {
        e.node = a->node;
        e.sender = a->sender;
        e.next = a->next;
        e.len_ds = a->len_ds;
        e.text = a->text ? a->text : (a->node < s.core.pack.count ? talk_pack_node(&s.core.pack, a->node)->text : NULL);
    }
    s.cfg.on_event(&e, s.cfg.user);
}

static esp_err_t listen_begin(void) {
    uint32_t sid = 0;
    return nonkikws_listen_start(&s.opts, &sid);
}

/* The voice transaction of §9 around one number + line. The playback needs the listening stopped: when it did not stop (listen_stop failed) nothing is
 * played and the talk is over (SPOKE_FATAL), as it is when the listening cannot be restarted. A failed playback is SPOKE_FAILED (the listening is back). */
static int speak_line(const talk_action_t *a) {
    const int64_t stop_t0_us = esp_timer_get_time();
    esp_err_t err = nonkikws_listen_stop(TALK_LISTEN_STOP_MS);
    const int stop_ms = (int)((esp_timer_get_time() - stop_t0_us) / 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "listen_stop before speaking: %s (took %d ms)", esp_err_to_name(err), stop_ms);
        return SPOKE_FATAL;
    }
    if (stop_ms >= 200) {
        ESP_LOGW(TAG, "listen_stop took %d ms before speaking node %d", stop_ms, (int)a->node);
    }
    int result = SPOKE_OK;
    int rc = dtmf_encode(a->number, DTMF_BAND_MID, s.cfg.tone_dbfs, s.tone, DTMF_MSG_SAMPLES);
    if (rc != DTMF_OK) {
        ESP_LOGE(TAG, "dtmf_encode(%s): %d", a->number, rc);
        result = SPOKE_FAILED;
    } else {
        err = s.cfg.speak(s.tone, DTMF_MSG_SAMPLES, a->text, s.cfg.user);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "speak: %s", esp_err_to_name(err));
            result = SPOKE_FAILED;
        }
    }
    err = listen_begin(); /* whatever happened above: the listening comes back */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "listen_start after speaking: %s", esp_err_to_name(err));
        return SPOKE_FATAL;
    }
    return result;
}

/* What a step of the core reported. */
static void process(const talk_action_t *a, const talk_event_t *ev, int *reason, bool *left) {
    if (a->flags & TALK_F_HEARD) emit(NONKIKWS_TALK_EVT_HEARD, a, 0, 0, 0, 0.0f);
    if (a->flags & TALK_F_DROPPED) emit(NONKIKWS_TALK_EVT_DROPPED, NULL, 0, -(int)s.core.last_drop, 0, 0.0f);
    if (a->flags & TALK_F_ID_CHANGED) emit(NONKIKWS_TALK_EVT_ID_CHANGED, NULL, 0, 0, 0, 0.0f);
    if (a->flags & TALK_F_ID_EXHAUSTED) emit(NONKIKWS_TALK_EVT_ID_EXHAUSTED, NULL, 0, 0, 0, 0.0f);
    if ((a->flags & TALK_F_MISS) && !(a->flags & TALK_F_SPEAK_FAILED)) emit(NONKIKWS_TALK_EVT_MISS, NULL, 0, 0, 0, 0.0f);
    if (a->flags & TALK_F_GAVE_UP) emit(NONKIKWS_TALK_EVT_GAVE_UP, NULL, 0, 0, ev->quiet_ms, 0.0f);
    if (a->flags & TALK_F_BUSY) emit(NONKIKWS_TALK_EVT_BUSY, NULL, 0, 0, ev->quiet_ms, 0.0f);
    if (a->flags & TALK_F_IGNORED_WAKE) {
        emit(NONKIKWS_TALK_EVT_IGNORED_WAKE, NULL, 0, 0, 0, ev->score); /* before the listening is stopped and started again */
        /* the wake word ended the session (AFTER_WAKE_STOP) but it was weak and inside the other terminal's line (+ TALK_WAKE_VOICE_MS): listen again */
        if (nonkikws_listen_stop(TALK_LISTEN_STOP_MS) != ESP_OK || listen_begin() != ESP_OK) {
            *reason = TALK_LEAVE_ERROR;
            *left = true;
        }
    }
    if (a->type == TALK_ACT_LEAVE) {
        *reason = a->leave;
        *left = true;
    }
}

static void task_main(void *arg) {
    (void)arg;
    int reason = TALK_LEAVE_NONE;
    bool left = false;
    talk_event_t ev;
    talk_action_t a;
    memset(&ev, 0, sizeof ev);
    ev.type = TALK_EV_START;
    ev.now_ms = now_ms();
    talk_step(&s.core, &ev, &a);
    emit(NONKIKWS_TALK_EVT_START, NULL, 0, 0, 0, 0.0f);
    while (!s.stop_req && !left) {
        item_t it;
        const bool got = xQueueReceive(s.queue, &it, pdMS_TO_TICKS(TALK_TICK_MS)) == pdTRUE;
        for (int pass = 0; pass < 2 && !s.stop_req && !left; pass++) {
            memset(&ev, 0, sizeof ev);
            ev.now_ms = now_ms();
            ev.quiet_ms = nonkikws_quiet_ms(); /* outside the callbacks, and 0 in the first second of a session */
            if (pass == 0) {
                if (!got) continue;
                ev.type = it.type == ITEM_NUMBER ? TALK_EV_NUMBER : TALK_EV_WAKE;
                memcpy(ev.number, it.number, sizeof ev.number);
                ev.score = it.score;
                if (it.at_us > 0) {
                    ev.has_at = true;
                    ev.at_ms = (uint32_t)(it.at_us / 1000);
                }
            } else {
                ev.type = TALK_EV_TICK;
            }
            talk_step(&s.core, &ev, &a);
            process(&a, &ev, &reason, &left);
            if (left || a.type != TALK_ACT_SPEAK) continue;
            const int r = speak_line(&a);
            if (r == SPOKE_FATAL) {
                reason = TALK_LEAVE_ERROR;
                left = true;
                break;
            }
            memset(&ev, 0, sizeof ev);
            ev.now_ms = now_ms();
            if (r == SPOKE_OK) {
                emit(NONKIKWS_TALK_EVT_SPEAK, &a, 0, 0, 0, 0.0f);
                ev.type = TALK_EV_SPOKEN;
            } else {
                emit(NONKIKWS_TALK_EVT_SPEAK_FAILED, &a, 0, 0, 0, 0.0f);
                ev.type = TALK_EV_SPEAK_FAILED;
            }
            talk_step(&s.core, &ev, &a);
            process(&a, &ev, &reason, &left);
        }
    }
    const bool by_stop = s.stop_req && !left;
    s.accepting = false;
    s.end_err = nonkikws_listen_stop(TALK_LISTEN_STOP_MS);
    if (s.end_err != ESP_OK) ESP_LOGE(TAG, "listen_stop at the end: %s (the queue stays allocated)", esp_err_to_name(s.end_err));
    nonkikws_talk_config_t cfg = s.cfg;
    const int self_id = s.core.self_id;
    heap_caps_free(s.tone);
    s.tone = NULL;
    s.task = NULL;
    SemaphoreHandle_t done = s.done;
    s.state = ST_IDLE; /* last: from here on a new start may run, the callback below uses local copies only */
    if (done) xSemaphoreGive(done);
    if (!by_stop && cfg.on_event) {
        nonkikws_talk_event_t e;
        memset(&e, 0, sizeof e);
        e.type = NONKIKWS_TALK_EVT_END;
        e.now_ms = now_ms();
        e.self_id = (uint8_t)self_id;
        e.reason = reason;
        cfg.on_event(&e, cfg.user);
    }
    vTaskDelete(NULL);
}

static bool init_once(void) {
    bool ok;
    portENTER_CRITICAL(&s_mux);
    ok = s.lock != NULL;
    portEXIT_CRITICAL(&s_mux);
    if (ok) return true;
    SemaphoreHandle_t lock = xSemaphoreCreateMutex();
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    QueueHandle_t q = xQueueCreate(8, sizeof(item_t));
    if (!lock || !done || !q) {
        if (lock) vSemaphoreDelete(lock);
        if (done) vSemaphoreDelete(done);
        if (q) vQueueDelete(q);
        return false;
    }
    portENTER_CRITICAL(&s_mux);
    if (!s.lock) {
        s.lock = lock; s.done = done; s.queue = q;
        lock = NULL; done = NULL; q = NULL;
    }
    portEXIT_CRITICAL(&s_mux);
    if (lock) vSemaphoreDelete(lock);
    if (done) vSemaphoreDelete(done);
    if (q) vQueueDelete(q);
    return true;
}

esp_err_t nonkikws_talk_start(const nonkikws_talk_config_t *cfg) {
    if (!cfg || !cfg->pack || !cfg->speak) return ESP_ERR_INVALID_ARG;
    if (s.task && xTaskGetCurrentTaskHandle() == s.task) return ESP_ERR_INVALID_STATE;
    float dbfs = cfg->tone_dbfs == 0.0f ? TALK_DEFAULT_DBFS : cfg->tone_dbfs;
    if (!(dbfs >= DTMF_AMP_MIN_DBFS && dbfs <= DTMF_AMP_MAX_DBFS)) { /* also false for NaN */
        ESP_LOGE(TAG, "tone_dbfs %.1f outside %.1f..%.1f", (double)dbfs, (double)DTMF_AMP_MIN_DBFS, (double)DTMF_AMP_MAX_DBFS);
        return ESP_ERR_INVALID_ARG;
    }
    talk_pack_t pack;
    int rc = talk_pack_check(cfg->pack, cfg->pack_len, &pack);
    if (rc != TALK_PACK_OK) {
        ESP_LOGE(TAG, "script pack refused: %s", talk_pack_err_name(rc));
        return ESP_ERR_INVALID_ARG;
    }
    if (!init_once()) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s.lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (s.state != ST_IDLE) {
        xSemaphoreGive(s.lock);
        return ESP_ERR_INVALID_STATE;
    }
    s.state = ST_STARTING;
    xSemaphoreTake(s.done, 0);
    s.cfg = *cfg;
    s.cfg.tone_dbfs = dbfs;
    memset(&s.opts, 0, sizeof s.opts);
    if (cfg->listen_options) s.opts = *cfg->listen_options;
    s.opts.mode = NONKIKWS_LISTEN_WAKE;
    s.opts.after_wake = NONKIKWS_AFTER_WAKE_STOP;
    s.opts.number_rx = true;
    uint8_t id = cfg->self_id;
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (id < 1 || id > TALK_MAX_PEERS) id = (uint8_t)((mac[5] & 7) + 1);
    const uint32_t seed = esp_random() ^ ((uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5]);
    talk_init(&s.core, &pack, id, seed);
    s.core.first_wait_base_ms = TALK_FIRST_WAIT_BASE_MS;
    s.core.speech_ms = cfg->speech_ms;
    s.core.user = cfg->user;
    s.stop_req = false;
    s.end_err = ESP_OK;
    s.tone = (int16_t *)heap_caps_malloc(DTMF_MSG_SAMPLES * sizeof(int16_t), MALLOC_CAP_8BIT);
    if (!s.tone) {
        s.state = ST_IDLE;
        xSemaphoreGive(s.lock);
        return ESP_ERR_NO_MEM;
    }
    xQueueReset(s.queue);
    s.accepting = true; /* before the listening starts: its first numbers are kept */
    err = listen_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "listen_start: %s", esp_err_to_name(err));
        s.accepting = false;
        heap_caps_free(s.tone);
        s.tone = NULL;
        s.state = ST_IDLE;
        xSemaphoreGive(s.lock);
        return err;
    }
    s.state = ST_RUNNING;
    if (xTaskCreate(task_main, "nonkikws_talk", TALK_TASK_STACK, NULL, TALK_TASK_PRIORITY, &s.task) != pdPASS) {
        s.accepting = false;
        nonkikws_listen_stop(TALK_LISTEN_STOP_MS);
        heap_caps_free(s.tone);
        s.tone = NULL;
        s.task = NULL;
        s.state = ST_IDLE;
        xSemaphoreGive(s.lock);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "talk started: self_id %u, %u lines (%u openings), version digit %u", (unsigned)id, (unsigned)pack.count, (unsigned)pack.roots,
             (unsigned)pack.version_digit);
    xSemaphoreGive(s.lock);
    return ESP_OK;
}

esp_err_t nonkikws_talk_stop(void) {
    if (s.task && xTaskGetCurrentTaskHandle() == s.task) return ESP_ERR_INVALID_STATE;
    if (!init_once()) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s.lock, portMAX_DELAY); /* a start in progress finishes first */
    esp_err_t ret = ESP_OK;
    if (s.state != ST_IDLE) {
        s.stop_req = true;
        if (xSemaphoreTake(s.done, pdMS_TO_TICKS(TALK_STOP_TIMEOUT_MS)) != pdTRUE) {
            ESP_LOGE(TAG, "the talk task did not stop in %d ms", TALK_STOP_TIMEOUT_MS);
            ret = ESP_ERR_TIMEOUT;
        } else {
            ret = s.end_err;
        }
    }
    xSemaphoreGive(s.lock);
    return ret;
}

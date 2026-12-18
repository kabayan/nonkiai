#pragma once
/*
 * nonkikws_talk core (DLS-1166): the management of a script-driven chat between small terminals that talk to each other only
 * with the 9-digit numbers of dtmf_link. No ESP-IDF dependency: the host gcc/g++ builds it (tests/unit/test_nonkikws_talk.cpp,
 * tools/talk_sim). Everything is a function of its arguments; the time is the millisecond argument of the event.
 *
 *  - script pack (docs/nonkikws_talk_pack.md): talk_pack_check()
 *  - 9-digit number: talk_number_encode() / talk_number_decode()
 *  - choice of the line and of the next speaker: talk_choose() / talk_opening() / talk_peers_winner()
 *    (the rules and the random numbers of ESP32Chat's chat::choose / chat::opening / Peers::winner / Random::pick)
 *  - timing: talk_t, talk_step(event) -> action
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- script pack ----------------------------------------------------------------------------------------------- */
#define TALK_PACK_HEADER_BYTES 16
#define TALK_NODE_BYTES 168
#define TALK_PACK_VERSION 1
#define TALK_MAX_NODES 10000        /* a line id is 4 digits */
#define TALK_MAX_EDGES 16
#define TALK_TEXT_BYTES 98          /* text[97] is always NUL: 97 bytes of UTF-8 at most */
#define TALK_EDGE_MISSING 65535u

#if defined(__GNUC__)
#define TALK_PACKED __attribute__((packed))
#else
#error "talk_core needs a compiler with __attribute__((packed))"
#endif

typedef struct TALK_PACKED {
    uint16_t id;
    uint8_t call;
    uint8_t weight;
} talk_edge_t;

typedef struct TALK_PACKED {
    uint16_t id;
    uint8_t call, role, emotion, count;
    talk_edge_t edges[TALK_MAX_EDGES];
    char text[TALK_TEXT_BYTES];
} talk_node_t;

#ifdef __cplusplus
static_assert(sizeof(talk_node_t) == TALK_NODE_BYTES, "node is 168 bytes");
static_assert(sizeof(talk_edge_t) == 4, "edge is 4 bytes");
#else
_Static_assert(sizeof(talk_node_t) == TALK_NODE_BYTES, "node is 168 bytes");
_Static_assert(sizeof(talk_edge_t) == 4, "edge is 4 bytes");
#endif

typedef enum {
    TALK_PACK_OK = 0,
    TALK_PACK_ERR_ARG = -1,       /* NULL or shorter than the header */
    TALK_PACK_ERR_MAGIC = -2,
    TALK_PACK_ERR_FORMAT = -3,    /* format_version != 1 or reserved bytes not 0 */
    TALK_PACK_ERR_COUNT = -4,     /* node_count 0 or above 10000, or root_count not in 1..node_count */
    TALK_PACK_ERR_LENGTH = -5,    /* length != 16 + 168 * node_count */
    TALK_PACK_ERR_CRC = -6,
    TALK_PACK_ERR_ID = -7,        /* node i has an id other than i */
    TALK_PACK_ERR_NODE = -8,      /* count 0 or above 16, call/role/emotion out of range, empty text */
    TALK_PACK_ERR_EDGE = -9,      /* a used edge: id out of range, call above 1, weight outside 1..100; an unused edge with id != 65535 */
    TALK_PACK_ERR_TEXT = -10,     /* text[97] != 0 */
} talk_pack_err_t;

typedef struct {
    const uint8_t *data;          /* the whole pack (not copied; keep it mapped while the talk runs) */
    size_t len;
    uint16_t count;               /* node_count */
    uint16_t roots;               /* nodes 0..roots-1 are the openings */
    uint32_t crc;                 /* pack_crc32 */
    uint8_t version_digit;        /* flow_crc % 10 (not crc % 10: the line texts and emotions do not count) */
    uint32_t flow_crc;            /* CRC-32 of node_count, root_count and, per node, bytes 0..3 and 5..69 (no emotion, no text) */
} talk_pack_t;

/* Checks the whole pack (docs/nonkikws_talk_pack.md "検査"). On TALK_PACK_OK fills *out (when not NULL); on an error *out is untouched. */
int talk_pack_check(const void *buf, size_t len, talk_pack_t *out);
const char *talk_pack_err_name(int err);
uint32_t talk_crc32(const void *data, size_t n);   /* the same function as chat::crc32 (previous = 0) */
/* Node i (0 <= i < count) of a checked pack. */
const talk_node_t *talk_pack_node(const talk_pack_t *p, uint16_t i);

/* ---- the 9-digit number ---------------------------------------------------------------------------------------- */
#define TALK_MAX_PEERS 8
#define TALK_NUMBER_DIGITS 9

typedef struct {
    uint16_t node;                /* digits 1-4: line id 0000-9999 */
    uint8_t sender;               /* digit 5: 1..8 */
    uint8_t next;                 /* digit 6: 0..8 (0 = anyone) */
    uint8_t len_ds;               /* digits 7-8: length of the speech in 0.1 s, rounded up, 00..99 */
    uint8_t version;              /* digit 9: version digit of the pack */
} talk_number_t;

typedef enum {
    TALK_NUM_OK = 0,
    TALK_NUM_ERR_ARG = -1,
    TALK_NUM_ERR_CHAR = -2,       /* not nine characters of '0'..'9' */
    TALK_NUM_ERR_VERSION = -3,    /* the flow version digit (flow_crc % 10) differs */
    TALK_NUM_ERR_NODE = -4,       /* line id outside the pack */
    TALK_NUM_ERR_SENDER = -5,     /* sender 0 or 9 */
    TALK_NUM_ERR_NEXT = -6,       /* next 9, or next == sender */
    TALK_NUM_ERR_FIELD = -7,      /* encode: a field outside its range */
} talk_num_err_t;

int talk_number_encode(const talk_number_t *n, char out[TALK_NUMBER_DIGITS + 1]);
/* pack == NULL: only the digits and the ranges that need no pack (version and node are not checked). */
int talk_number_decode(const char *digits, const talk_pack_t *pack, talk_number_t *out);

/* ---- random numbers, history, choice --------------------------------------------------------------------------- */
typedef struct { uint32_t seed; } talk_rng_t;
uint32_t talk_rng_pick(talk_rng_t *r, uint32_t limit);   /* xorshift32 (13, 17, 5), seed % limit: chat::Random::pick */

#define TALK_HISTORY_DEPTH 50
typedef struct {
    uint16_t ids[TALK_HISTORY_DEPTH];
    uint8_t used;
} talk_history_t;
bool talk_history_contains(const talk_history_t *h, uint16_t id);
void talk_history_push(talk_history_t *h, uint16_t id);

/* An opening: one of the nodes 0..roots-1 that is not in the history; else one of the replies (roots..count-1) not in the
 * history; else TALK_EDGE_MISSING (chat::opening). */
uint16_t talk_opening(const talk_pack_t *p, const talk_history_t *h, talk_rng_t *rng);
/* The next line after node n: a weighted draw over the edges that are not in the history; no edge left: an opening
 * (*fallback = true, call 1, weight 100). chat::choose without the booth and script rules (docs: "写さなかった規則"). */
talk_edge_t talk_choose(const talk_pack_t *p, const talk_node_t *n, const talk_history_t *h, talk_rng_t *rng, bool *fallback);

typedef struct {
    uint32_t seen[TALK_MAX_PEERS + 1];     /* when its number was last heard (ms) */
    uint32_t spoken[TALK_MAX_PEERS + 1];   /* when it last spoke (ms) */
    bool known[TALK_MAX_PEERS + 1];
} talk_peers_t;
#define TALK_PEER_LIVE_MS 30000u
bool talk_peers_live(const talk_peers_t *ps, uint8_t id, uint32_t now);
/* chat::Peers::winner: target if it is live and not `last`; else the live peer (not `last`) with the highest
 * (now - spoken) / 500 + (role matches ? 3 : 0) + pick(3); 0 when nobody is live. Pass target = 0 for "no wish". */
uint8_t talk_peers_winner(const talk_peers_t *ps, uint8_t last, uint8_t target, uint8_t role, uint32_t now, talk_rng_t *rng);

/* ---- timing: events in, an action out -------------------------------------------------------------------------- */
#define TALK_SLOT_MS 300u             /* default width of one step of the random wait (talk_t.slot_ms) */
#define TALK_SLOTS 8u                 /* steps (0..7) of the answer / continue waits (TALK_WK_ANSWER, TALK_WK_CONTINUE) */
#define TALK_OPEN_SLOTS 16u           /* steps (0..15) of the opening wait (TALK_WK_OPEN), also when it is re-armed because the room is busy.
                                         Not used for the answer: 16 steps would not fit TALK_REPLY_MARGIN_MS (DLS-1174) */
#define TALK_FREE_MS 300u             /* nonkikws_quiet_ms() at or above this = the room is free (two steps) */
#define TALK_TONE_MS 550u             /* the number's sound: 8800 samples at 16 kHz */
#define TALK_REPLY_MARGIN_MS 3400u    /* a designated terminal must send its number within (length + this). Keep TALK_REPLY_MARGIN_MS - TALK_TURN_GUARD_MS >= 3000:
                                         when TALK_TURN_GUARD_MS is lengthened, lengthen this by the same amount. Below about 2.9 s of margin minus guard the
                                         simulation shows a sudden rise of chats that are left without a reply (2026-12-16, DLS-1170) */
#define TALK_TURN_GUARD_MS 200u       /* a reply (designated or to "anyone") is sounded no earlier than this after the other's voice ends (busy_until):
                                         the terminal that just spoke needs it to listen again and read the number from its head (DLS-1170) */
#define TALK_GRACE_MS 1500u           /* a designated terminal gives its turn up this long after the speaker's length is over */
#define TALK_WAKE_STRONG 0.20f        /* a wake word whose sound is inside or just after the other terminal's voice leaves only at this probability
                                         (nonkikws_result_t.semantic_score) or above. Measured 2026-12-16: the highest of 701 windows of real talks was 0.1975 (no
                                         recording, the source of each is inferred); one short line reached 0.42 in a PC simulation (DLS-1179) */
#define TALK_WAKE_VOICE_MS 2500u      /* ...up to this long after the other's voice ends (busy_until): a window closes 2.5 s after the sound begins, so a
                                         window that closes before busy_until + this was opened while the other was still speaking (DLS-1179) */
#define TALK_IDLE_MS 30000u           /* no number for this long: leave */
#define TALK_MAX_MISSES 3

typedef enum {
    TALK_EV_START = 1,                /* the talk begins ("開始"): a random wait, then the opening */
    TALK_EV_NUMBER,                   /* a number was received (number[9]) */
    TALK_EV_WAKE,                     /* the wake word was heard */
    TALK_EV_SPOKEN,                   /* the number and the speech this terminal played have ended (listening is back) */
    TALK_EV_SPEAK_FAILED,             /* the number or the speech could not be played (listening is back): not sent, counts as a miss */
    TALK_EV_TICK,                     /* time passes; quiet_ms is read with it */
} talk_event_type_t;

typedef struct {
    int type;
    uint32_t now_ms;                  /* any monotonic millisecond clock, wraps handled by unsigned subtraction */
    uint32_t quiet_ms;                /* nonkikws_quiet_ms() read just before the event (0 = cannot tell = not free); any event type */
    bool has_at;                      /* at_ms is valid (TALK_EV_NUMBER, TALK_EV_WAKE) */
    uint32_t at_ms;                   /* when the sound happened, on the same clock as now_ms: the end of the number's '#' tone (nonkikws_number_t.end_us),
                                         the end of the speech of the wake word (nonkikws_result_t.speech_end_us). The events may reach the core late
                                         (the queue); the other terminal's speech length is counted from the number, and a wake word is judged by its
                                         own time, not by the time it was processed (see TALK_WAKE_STRONG) */
    char number[TALK_NUMBER_DIGITS + 1];   /* TALK_EV_NUMBER */
    float score;                      /* TALK_EV_WAKE: the wake-word probability (nonkikws_result_t.semantic_score). 0 = unknown = weak; NaN is weak too */
} talk_event_t;

typedef enum {
    TALK_ACT_NONE = 0,
    TALK_ACT_WAIT,                    /* a random wait began or restarted: wait_until_ms */
    TALK_ACT_SPEAK,                   /* play number (the 9 payload characters), then the speech text, then send TALK_EV_SPOKEN */
    TALK_ACT_LEAVE,                   /* the talk is over: reason */
} talk_action_type_t;

typedef enum {
    TALK_LEAVE_NONE = 0,
    TALK_LEAVE_WAKE = 1,              /* the wake word: after the other terminal's speech + TALK_WAKE_VOICE_MS, or at TALK_WAKE_STRONG or above, or when no number was heard yet / the sound is after our own line that followed the other's voice */
    TALK_LEAVE_NO_REPLY = 2,          /* no reply twice in a row */
    TALK_LEAVE_IDLE = 3,              /* no number for 30 s */
    TALK_LEAVE_ERROR = 4,             /* no pack */
} talk_leave_t;

/* Flags of an action (any action type; they report what the step did). */
enum {
    TALK_F_HEARD = 1,                 /* a valid number of another terminal was accepted */
    TALK_F_DROPPED = 2,               /* a number was dropped (version, id, sender...): see talk_t.last_drop */
    TALK_F_ID_CHANGED = 4,            /* the own number was re-rolled (talk_t.self_id); the number that showed the clash is then handled as a reception (TALK_F_HEARD too, DLS-1171) */
    TALK_F_MISS = 8,                  /* the designated terminal did not reply (talk_t.misses) */
    TALK_F_IGNORED_WAKE = 16,         /* the wake word was weak (below TALK_WAKE_STRONG) and its sound was before the other terminal's speech end + TALK_WAKE_VOICE_MS */
    TALK_F_GAVE_UP = 32,              /* designated, but the room did not become free: this turn is not sent */
    TALK_F_BUSY = 64,                 /* the room was not free at the check: a new random wait */
    TALK_F_ID_EXHAUSTED = 128,        /* another terminal uses our number but no other number is free: it was kept and the received number was dropped */
    TALK_F_SPEAK_FAILED = 256,        /* TALK_EV_SPEAK_FAILED was taken: the line was not sent */
};

typedef struct {
    int type;
    int leave;                        /* TALK_LEAVE_* for TALK_ACT_LEAVE */
    unsigned flags;
    uint32_t wait_until_ms;           /* TALK_ACT_WAIT */
    uint16_t node;                    /* TALK_ACT_SPEAK, and the node of the number heard (TALK_F_HEARD) */
    uint8_t sender;                   /* sender of the number heard / spoken */
    uint8_t next;                     /* the next speaker named (heard / spoken) */
    uint8_t len_ds;
    char number[TALK_NUMBER_DIGITS + 1];   /* TALK_ACT_SPEAK */
    const char *text;                 /* TALK_ACT_SPEAK: the line (inside the pack) */
} talk_action_t;

typedef enum {
    TALK_PH_IDLE = 0,                 /* not started, or left */
    TALK_PH_WAIT,                     /* a random wait, then the free check, then speak (wait_kind) */
    TALK_PH_LISTEN,                   /* only listening */
    TALK_PH_DESIGNATED,               /* named by the speaker: speak after its length, once the room is free */
    TALK_PH_SPEAKING,                 /* the number and the speech are playing */
    TALK_PH_AWAIT,                    /* spoke, waiting for the named terminal's number */
} talk_phase_t;

typedef enum { TALK_WK_OPEN = 0, TALK_WK_ANSWER, TALK_WK_CONTINUE } talk_wait_kind_t;

typedef struct {
    /* settings (talk_init) */
    talk_pack_t pack;
    uint8_t self_id;
    uint32_t first_wait_base_ms;      /* added to the first wait only: the quiet_ms of a new listening session is 0 for 1 s */
    uint16_t slot_ms;                 /* width of one step of the random wait (talk_init: TALK_SLOT_MS) */
    uint8_t max_misses;               /* replies missed in a row before leaving (talk_init: TALK_MAX_MISSES = 3) */
    uint32_t (*speech_ms)(const char *text, void *user);   /* NULL: 200 ms per character (3 bytes of UTF-8) */
    void *user;
    /* state */
    int phase, wait_kind;
    talk_rng_t rng;
    talk_history_t history;
    talk_peers_t peers;
    uint32_t wait_until, busy_until, give_up_at, reply_deadline, last_activity;
    uint8_t awaiting;                 /* the named terminal we wait for (0 = anyone) */
    uint8_t misses;
    uint8_t last_drop;                /* talk_num_err_t of the last dropped number */
    bool heard_voice;                 /* the other terminal's voice was heard at least once in this talk (false after START only) */
    uint32_t voice_until;             /* the end of the other terminal's last voice (set by its number) */
    bool spoken_since;                /* our own line ended after that voice (busy_until is then the end of our line): a sound after it is not the other's voice */
    uint16_t last_node;               /* the line spoken last (by anyone) */
    bool have_last;
    uint16_t prev_last_node;          /* last_node / have_last before our own line (TALK_EV_SPEAK_FAILED puts them back) */
    bool prev_have_last;
} talk_t;

/* seed 0 is replaced by a fixed nonzero value. self_id 0 or above 8 = 1. */
void talk_init(talk_t *t, const talk_pack_t *pack, uint8_t self_id, uint32_t seed);
/* One step. Always fills *act (type NONE when nothing happens). */
void talk_step(talk_t *t, const talk_event_t *ev, talk_action_t *act);
const char *talk_leave_name(int reason);

#ifdef __cplusplus
}
#endif

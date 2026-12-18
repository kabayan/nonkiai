/* nonkikws_talk core (DLS-1166). See include/talk_core.h and docs/nonkikws_talk_pack.md. No ESP-IDF dependency. */
#include "talk_core.h"

#include <string.h>

/* ---- script pack ------------------------------------------------------------------------------------------------ */
/* CRC-32 (zlib) continued from a running state: start with ~0u, feed the parts, finish with ~state. */
static uint32_t crc32_feed(uint32_t v, const void *data, size_t n) {
    const uint8_t *p = (const uint8_t *)data;
    while (n--) {
        v ^= *p++;
        for (int i = 0; i < 8; i++) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
    }
    return v;
}

uint32_t talk_crc32(const void *data, size_t n) { return ~crc32_feed(~0u, data, n); }

/* flow_crc32: the CRC-32 of node_count, root_count (u16 LE each) and, node by node, bytes 0..3 and 5..69 of every node
 * (not emotion at 4, not the text at 70..167). docs/nonkikws_talk_pack.md "台本の版の桁". */
static uint32_t flow_crc32(const uint8_t *d, uint16_t count, uint16_t roots) {
    const uint8_t head[4] = {(uint8_t)(count & 0xff), (uint8_t)(count >> 8), (uint8_t)(roots & 0xff), (uint8_t)(roots >> 8)};
    uint32_t v = crc32_feed(~0u, head, sizeof head);
    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *n = d + TALK_PACK_HEADER_BYTES + (size_t)i * TALK_NODE_BYTES;
        v = crc32_feed(v, n, 4);
        v = crc32_feed(v, n + 5, 65);
    }
    return ~v;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

const char *talk_pack_err_name(int err) {
    switch (err) {
        case TALK_PACK_OK: return "ok";
        case TALK_PACK_ERR_ARG: return "arg";
        case TALK_PACK_ERR_MAGIC: return "magic";
        case TALK_PACK_ERR_FORMAT: return "format";
        case TALK_PACK_ERR_COUNT: return "count";
        case TALK_PACK_ERR_LENGTH: return "length";
        case TALK_PACK_ERR_CRC: return "crc";
        case TALK_PACK_ERR_ID: return "id";
        case TALK_PACK_ERR_NODE: return "node";
        case TALK_PACK_ERR_EDGE: return "edge";
        case TALK_PACK_ERR_TEXT: return "text";
        default: return "?";
    }
}

const talk_node_t *talk_pack_node(const talk_pack_t *p, uint16_t i) {
    return (const talk_node_t *)(p->data + TALK_PACK_HEADER_BYTES + (size_t)i * TALK_NODE_BYTES);
}

int talk_pack_check(const void *buf, size_t len, talk_pack_t *out) {
    const uint8_t *d = (const uint8_t *)buf;
    if (!d || len < TALK_PACK_HEADER_BYTES) return TALK_PACK_ERR_ARG;
    if (memcmp(d, "NKTP", 4) != 0) return TALK_PACK_ERR_MAGIC;
    if (rd16(d + 4) != TALK_PACK_VERSION || rd16(d + 14) != 0) return TALK_PACK_ERR_FORMAT;
    const uint16_t count = rd16(d + 6), roots = rd16(d + 12);
    if (count < 1 || count > TALK_MAX_NODES || roots < 1 || roots > count) return TALK_PACK_ERR_COUNT;
    if (len != TALK_PACK_HEADER_BYTES + (size_t)count * TALK_NODE_BYTES) return TALK_PACK_ERR_LENGTH;
    const uint32_t crc = rd32(d + 8);
    if (talk_crc32(d + TALK_PACK_HEADER_BYTES, len - TALK_PACK_HEADER_BYTES) != crc) return TALK_PACK_ERR_CRC;
    const uint32_t flow = flow_crc32(d, count, roots);
    talk_pack_t p = {d, len, count, roots, crc, (uint8_t)(flow % 10u), flow};
    for (uint16_t i = 0; i < count; i++) {
        const talk_node_t *n = talk_pack_node(&p, i);
        if (n->id != i) return TALK_PACK_ERR_ID;
        if (n->text[TALK_TEXT_BYTES - 1] != 0) return TALK_PACK_ERR_TEXT;
        if (n->count < 1 || n->count > TALK_MAX_EDGES || n->call > 1 || n->role > 2 || n->emotion > 2 || !n->text[0])
            return TALK_PACK_ERR_NODE;
        for (int k = 0; k < TALK_MAX_EDGES; k++) {
            const talk_edge_t e = n->edges[k];
            if (k < n->count) {
                if (e.id >= count || e.call > 1 || e.weight < 1 || e.weight > 100) return TALK_PACK_ERR_EDGE;
            } else if (e.id != TALK_EDGE_MISSING) {
                return TALK_PACK_ERR_EDGE;
            }
        }
    }
    if (out) *out = p;
    return TALK_PACK_OK;
}

/* ---- the 9-digit number ------------------------------------------------------------------------------------------ */
int talk_number_encode(const talk_number_t *n, char out[TALK_NUMBER_DIGITS + 1]) {
    if (!n || !out) return TALK_NUM_ERR_ARG;
    if (n->node > 9999 || n->sender < 1 || n->sender > TALK_MAX_PEERS || n->next > TALK_MAX_PEERS || n->len_ds > 99 ||
        n->version > 9 || n->next == n->sender)
        return TALK_NUM_ERR_FIELD;
    out[0] = (char)('0' + n->node / 1000);
    out[1] = (char)('0' + n->node / 100 % 10);
    out[2] = (char)('0' + n->node / 10 % 10);
    out[3] = (char)('0' + n->node % 10);
    out[4] = (char)('0' + n->sender);
    out[5] = (char)('0' + n->next);
    out[6] = (char)('0' + n->len_ds / 10);
    out[7] = (char)('0' + n->len_ds % 10);
    out[8] = (char)('0' + n->version);
    out[9] = 0;
    return TALK_NUM_OK;
}

int talk_number_decode(const char *s, const talk_pack_t *pack, talk_number_t *out) {
    if (!s || !out) return TALK_NUM_ERR_ARG;
    int v[TALK_NUMBER_DIGITS];
    for (int i = 0; i < TALK_NUMBER_DIGITS; i++) {
        if (s[i] < '0' || s[i] > '9') return TALK_NUM_ERR_CHAR;
        v[i] = s[i] - '0';
    }
    talk_number_t n;
    n.node = (uint16_t)(v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3]);
    n.sender = (uint8_t)v[4];
    n.next = (uint8_t)v[5];
    n.len_ds = (uint8_t)(v[6] * 10 + v[7]);
    n.version = (uint8_t)v[8];
    if (pack && n.version != pack->version_digit) return TALK_NUM_ERR_VERSION;
    if (pack && n.node >= pack->count) return TALK_NUM_ERR_NODE;
    if (n.sender < 1 || n.sender > TALK_MAX_PEERS) return TALK_NUM_ERR_SENDER;
    if (n.next > TALK_MAX_PEERS || n.next == n.sender) return TALK_NUM_ERR_NEXT;
    *out = n;
    return TALK_NUM_OK;
}

/* ---- random numbers, history, choice ----------------------------------------------------------------------------- */
uint32_t talk_rng_pick(talk_rng_t *r, uint32_t limit) {
    r->seed ^= r->seed << 13;
    r->seed ^= r->seed >> 17;
    r->seed ^= r->seed << 5;
    return limit ? r->seed % limit : 0;
}

bool talk_history_contains(const talk_history_t *h, uint16_t id) {
    for (int i = 0; i < h->used; i++)
        if (h->ids[i] == id) return true;
    return false;
}

void talk_history_push(talk_history_t *h, uint16_t id) {
    if (h->used < TALK_HISTORY_DEPTH) ++h->used;
    memmove(h->ids + 1, h->ids, (size_t)(h->used - 1) * sizeof(uint16_t));
    h->ids[0] = id;
}

uint16_t talk_opening(const talk_pack_t *p, const talk_history_t *h, talk_rng_t *rng) {
    const uint16_t size = p->roots;
    const uint16_t index = (uint16_t)talk_rng_pick(rng, size);
    for (uint16_t i = 0; i < size; i++) {
        const uint16_t id = (uint16_t)((index + i) % size);
        if (!talk_history_contains(h, id)) return id;
    }
    for (uint16_t id = p->roots; id < p->count; id++)
        if (!talk_history_contains(h, id)) return id;
    return TALK_EDGE_MISSING;
}

talk_edge_t talk_choose(const talk_pack_t *p, const talk_node_t *n, const talk_history_t *h, talk_rng_t *rng, bool *fallback) {
    uint16_t weights[TALK_MAX_EDGES];
    memset(weights, 0, sizeof weights);
    uint32_t total = 0;
    *fallback = false;
    for (int i = 0; i < n->count && i < TALK_MAX_EDGES; i++) {
        const talk_edge_t e = n->edges[i];
        if (talk_history_contains(h, e.id)) continue;
        total += (weights[i] = e.weight);
    }
    if (total) {
        uint32_t draw = talk_rng_pick(rng, total);
        for (int i = 0; i < n->count && i < TALK_MAX_EDGES; i++) {
            if (draw < weights[i]) return n->edges[i];
            draw -= weights[i];
        }
    }
    *fallback = true;
    talk_edge_t e = {talk_opening(p, h, rng), 1, 100};
    return e;
}

bool talk_peers_live(const talk_peers_t *ps, uint8_t id, uint32_t now) {
    return id >= 1 && id <= TALK_MAX_PEERS && ps->known[id] && (uint32_t)(now - ps->seen[id]) < TALK_PEER_LIVE_MS;
}

uint8_t talk_peers_winner(const talk_peers_t *ps, uint8_t last, uint8_t target, uint8_t role, uint32_t now, talk_rng_t *rng) {
    if (target != last && talk_peers_live(ps, target, now)) return target;
    uint8_t best = 0;
    uint32_t score = 0;
    for (int i = 1; i <= TALK_MAX_PEERS; i++) {
        if (i == last || !talk_peers_live(ps, (uint8_t)i, now)) continue;
        const uint32_t priority =
            (uint32_t)(now - ps->spoken[i]) / 500 + (role && role == 1 + i % 2 ? 3 : 0) + talk_rng_pick(rng, 3);
        if (!best || priority > score) {
            best = (uint8_t)i;
            score = priority;
        }
    }
    return best;
}

/* ---- timing ------------------------------------------------------------------------------------------------------ */
static bool reached(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

const char *talk_leave_name(int r) {
    switch (r) {
        case TALK_LEAVE_WAKE: return "wake";
        case TALK_LEAVE_NO_REPLY: return "no_reply";
        case TALK_LEAVE_IDLE: return "idle";
        case TALK_LEAVE_ERROR: return "error";
        default: return "none";
    }
}

void talk_init(talk_t *t, const talk_pack_t *pack, uint8_t self_id, uint32_t seed) {
    memset(t, 0, sizeof *t);
    if (pack) t->pack = *pack;
    t->self_id = (self_id >= 1 && self_id <= TALK_MAX_PEERS) ? self_id : 1;
    t->rng.seed = seed ? seed : 0x9e3779b9u;
    t->max_misses = TALK_MAX_MISSES;
    t->slot_ms = TALK_SLOT_MS;
    t->phase = TALK_PH_IDLE;
}

static void arm_wait(talk_t *t, int kind, uint32_t base, uint32_t extra, talk_action_t *a) {
    t->phase = TALK_PH_WAIT;
    t->wait_kind = kind;
    t->wait_until = base + extra + talk_rng_pick(&t->rng, kind == TALK_WK_OPEN ? TALK_OPEN_SLOTS : TALK_SLOTS) * t->slot_ms;
    a->type = TALK_ACT_WAIT;
    a->wait_until_ms = t->wait_until;
}

static void leave(talk_t *t, int reason, talk_action_t *a) {
    t->phase = TALK_PH_IDLE;
    a->type = TALK_ACT_LEAVE;
    a->leave = reason;
}

static void do_speak(talk_t *t, uint32_t now, int kind, talk_action_t *a) {
    uint16_t node;
    if (kind == TALK_WK_OPEN || !t->have_last) {
        node = talk_opening(&t->pack, &t->history, &t->rng);
        if (node == TALK_EDGE_MISSING) { /* the history holds every line: start it over */
            memset(&t->history, 0, sizeof t->history);
            node = talk_opening(&t->pack, &t->history, &t->rng);
        }
    } else {
        bool fb;
        node = talk_choose(&t->pack, talk_pack_node(&t->pack, t->last_node), &t->history, &t->rng, &fb).id;
        if (node == TALK_EDGE_MISSING) {
            memset(&t->history, 0, sizeof t->history);
            node = talk_opening(&t->pack, &t->history, &t->rng);
        }
    }
    if (node == TALK_EDGE_MISSING || node >= t->pack.count) {
        leave(t, TALK_LEAVE_ERROR, a);
        return;
    }
    const talk_node_t *n = talk_pack_node(&t->pack, node);
    const uint8_t next = talk_peers_winner(&t->peers, t->self_id, 0, n->role, now, &t->rng);
    uint32_t ms = t->speech_ms ? t->speech_ms(n->text, t->user) : (uint32_t)strlen(n->text) * 200u / 3u;
    uint32_t ds = (ms + 99) / 100; /* rounded UP: announcing less than the voice lasts would shorten the other's gap (DLS-1170) */
    if (ds > 99) ds = 99;
    talk_number_t num = {node, t->self_id, next, (uint8_t)ds, t->pack.version_digit};
    a->type = TALK_ACT_SPEAK;
    talk_number_encode(&num, a->number);
    a->node = node;
    a->sender = t->self_id;
    a->next = next;
    a->len_ds = (uint8_t)ds;
    a->text = n->text;
    talk_history_push(&t->history, node);
    t->prev_last_node = t->last_node;
    t->prev_have_last = t->have_last;
    t->last_node = node;
    t->have_last = true;
    t->awaiting = next;
    t->last_activity = now;
    t->phase = TALK_PH_SPEAKING;
}

/* Another terminal uses our number: take one of the numbers that are free (not ours, not a live peer's, not `avoid` = the
 * number that line named as the next speaker, which would be taken for a designation of us), at random. false when none is free. */
static bool reroll_id(talk_t *t, uint32_t now, uint8_t avoid) {
    uint8_t free_ids[TALK_MAX_PEERS];
    unsigned n = 0;
    for (uint8_t id = 1; id <= TALK_MAX_PEERS; id++)
        if (id != t->self_id && id != avoid && !talk_peers_live(&t->peers, id, now)) free_ids[n++] = id;
    if (!n) return false;
    t->self_id = free_ids[talk_rng_pick(&t->rng, n)];
    return true;
}

static void on_number(talk_t *t, const talk_event_t *ev, talk_action_t *a) {
    if (t->phase == TALK_PH_IDLE || t->phase == TALK_PH_SPEAKING) return;
    char digits[TALK_NUMBER_DIGITS + 1];
    memcpy(digits, ev->number, TALK_NUMBER_DIGITS);
    digits[TALK_NUMBER_DIGITS] = 0;
    talk_number_t n;
    const int err = talk_number_decode(digits, &t->pack, &n);
    if (err) {
        t->last_drop = (uint8_t)-err;
        a->flags |= TALK_F_DROPPED;
        return;
    }
    const uint32_t now = ev->now_ms;
    if (n.sender == t->self_id) { /* another terminal uses our number: take another one and go on as a reception of that line;
                                     * no number left: the number is dropped */
        if (!reroll_id(t, now, n.next)) {
            a->flags |= TALK_F_ID_EXHAUSTED;
            return;
        }
        a->flags |= TALK_F_ID_CHANGED;
    }
    t->peers.known[n.sender] = true;
    t->peers.seen[n.sender] = now;
    t->peers.spoken[n.sender] = now;
    talk_history_push(&t->history, n.node);
    t->last_node = n.node;
    t->have_last = true;
    t->last_activity = now;
    t->misses = 0;
    uint32_t heard_at = ev->has_at && (int32_t)(ev->at_ms - now) <= 0 ? ev->at_ms : now; /* the speech follows the number's end */
    t->busy_until = heard_at + (uint32_t)n.len_ds * 100u;
    t->heard_voice = true;
    t->voice_until = t->busy_until;
    t->spoken_since = false;
    t->awaiting = 0;
    a->flags |= TALK_F_HEARD;
    a->node = n.node;
    a->sender = n.sender;
    a->next = n.next;
    a->len_ds = n.len_ds;
    if (n.next == t->self_id) {
        t->phase = TALK_PH_DESIGNATED;
        t->give_up_at = t->busy_until + TALK_GRACE_MS;
    } else if (n.next == 0) {
        arm_wait(t, TALK_WK_ANSWER, t->busy_until + TALK_TURN_GUARD_MS, 0, a); /* a gap after the other's voice */
    } else {
        t->phase = TALK_PH_LISTEN;
    }
}

void talk_step(talk_t *t, const talk_event_t *ev, talk_action_t *a) {
    memset(a, 0, sizeof *a);
    const uint32_t now = ev->now_ms;
    const bool free_room = ev->quiet_ms >= TALK_FREE_MS;
    switch (ev->type) {
        case TALK_EV_START:
            if (!t->pack.data || !t->pack.count) {
                leave(t, TALK_LEAVE_ERROR, a);
                return;
            }
            memset(&t->history, 0, sizeof t->history);
            memset(&t->peers, 0, sizeof t->peers);
            t->misses = 0;
            t->awaiting = 0;
            t->have_last = false;
            t->busy_until = now;
            t->heard_voice = false;
            t->spoken_since = false;
            t->voice_until = now;
            t->last_activity = now;
            arm_wait(t, TALK_WK_OPEN, now, t->first_wait_base_ms, a);
            return;
        case TALK_EV_NUMBER:
            on_number(t, ev, a);
            return;
        case TALK_EV_WAKE:
            if (t->phase == TALK_PH_IDLE || t->phase == TALK_PH_SPEAKING) return;
            /* a window that closes before the other's voice end + TALK_WAKE_VOICE_MS may hold its voice: it leaves only when strong (DLS-1179).
             * `!(score >= x)` is true for NaN too. Before any voice was heard, and for a sound after our own line that followed the voice
             * (a wake word queued before our line is processed after it: its own time decides), any wake word leaves */
            {
                const uint32_t at = ev->has_at && (int32_t)(ev->at_ms - now) <= 0 ? ev->at_ms : now;
                if (t->heard_voice && !reached(at, t->voice_until + TALK_WAKE_VOICE_MS) && !(t->spoken_since && reached(at, t->busy_until)) &&
                    !(ev->score >= TALK_WAKE_STRONG)) {
                    a->flags |= TALK_F_IGNORED_WAKE;
                    return;
                }
            }
            leave(t, TALK_LEAVE_WAKE, a);
            return;
        case TALK_EV_SPOKEN:
            if (t->phase != TALK_PH_SPEAKING) return;
            t->phase = TALK_PH_AWAIT;
            t->reply_deadline = now + TALK_REPLY_MARGIN_MS;
            t->last_activity = now;
            t->busy_until = now;
            t->spoken_since = true;
            return;
        case TALK_EV_SPEAK_FAILED:
            if (t->phase != TALK_PH_SPEAKING) return;
            a->flags |= TALK_F_SPEAK_FAILED | TALK_F_MISS;
            if (t->history.used && t->history.ids[0] == t->last_node) { /* the line was not sent: take it back */
                memmove(t->history.ids, t->history.ids + 1, (size_t)(t->history.used - 1) * sizeof(uint16_t));
                --t->history.used;
            }
            t->last_node = t->prev_last_node;
            t->have_last = t->prev_have_last;
            t->awaiting = 0;
            if (++t->misses >= t->max_misses)
                leave(t, TALK_LEAVE_ERROR, a);
            else
                arm_wait(t, TALK_WK_CONTINUE, now, 0, a);
            return;
        case TALK_EV_TICK:
            break;
        default:
            return;
    }
    if (t->phase == TALK_PH_IDLE || t->phase == TALK_PH_SPEAKING) return;
    if ((uint32_t)(now - t->last_activity) >= TALK_IDLE_MS) {
        leave(t, TALK_LEAVE_IDLE, a);
        return;
    }
    switch (t->phase) {
        case TALK_PH_WAIT:
            if (!reached(now, t->wait_until)) return;
            if (free_room)
                do_speak(t, now, t->wait_kind, a);
            else {
                arm_wait(t, t->wait_kind, now, 0, a); /* this round is not sent; a new random wait */
                a->flags |= TALK_F_BUSY;
            }
            return;
        case TALK_PH_DESIGNATED:
            if (!reached(now, t->busy_until + TALK_TURN_GUARD_MS)) return; /* a gap after the other's voice (the deadline is not moved) */
            if (reached(now, t->give_up_at)) { /* the deadline first: a late turn is not sent, free room or not */
                t->phase = TALK_PH_LISTEN;
                a->flags |= TALK_F_GAVE_UP;
            } else if (free_room)
                do_speak(t, now, TALK_WK_ANSWER, a);
            return;
        case TALK_PH_AWAIT:
            if (!reached(now, t->reply_deadline)) return;
            ++t->misses;
            a->flags |= TALK_F_MISS;
            if (t->awaiting) t->peers.known[t->awaiting] = false;
            t->awaiting = 0;
            if (t->misses >= t->max_misses)
                leave(t, TALK_LEAVE_NO_REPLY, a);
            else
                arm_wait(t, TALK_WK_CONTINUE, now, 0, a);
            return;
        default:
            return;
    }
}

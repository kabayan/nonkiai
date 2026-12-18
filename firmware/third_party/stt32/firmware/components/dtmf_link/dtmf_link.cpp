/* DTMF-style number link, encoder and streaming receiver (DLS-1148). See include/dtmf_link.h for the method. */
#include "dtmf_link.h"

#include <complex>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <utility>

#ifndef DTMF_REAL
#define DTMF_REAL float /* the arithmetic of the per-frame work; -DDTMF_REAL=double only for comparing precision on the host */
#endif
typedef DTMF_REAL real;

namespace {

const char kKeys[] = "123A456B789C*0#D";
const char kAlphabet[] = "0123456789*"; /* value = index */
/* [band][set][low 4, high 4]; set 0 = the even tones counted from '#' (including '#' and the first payload character), set 1 = the odd ones */
const int kFreq[2][2][8] = {
    {{697, 770, 852, 941, 1209, 1336, 1477, 1633}, {1800, 1960, 2130, 2310, 2520, 2730, 2960, 3200}}, /* std */
    {{1200, 1300, 1400, 1500, 2000, 2100, 2200, 2300}, {1600, 1700, 1800, 1900, 2400, 2500, 2600, 2700}}, /* mid */
};
/* encoder: how much stronger the low group is than the high group, [band][set] (dB) */
const float kLowBoostDb[2][2] = {{10.0f, 0.0f}, {0.0f, 0.0f}};

const int WIN = DTMF_WIN_SAMPLES;
const int HOP = DTMF_HOP_SAMPLES;
const int RING = 1024;           /* samples (power of two >= WIN) */
const int HIST = 128;            /* frames kept per set (>= 100 + 1) */
const int BLOCK = 320;           /* 20 ms energy blocks for the background */
const int BLOCKS = 128;          /* kept blocks (2.56 s) */
const int BG_BLOCKS = 25;        /* 0.5 s */
const int QCAP = 8;
const int NEAR_SPAN = 100;       /* frames of one message (11 tones x 10): a near miss this close to a received message is part of it */
const double kPi = 3.14159265358979323846;
const float kContrastMax = 316.22776601683793f; /* 25 dB as a power ratio (a small speaker's low group is 15-19 dB under the high group) */
const float kPeakToDbfs = -84.28790f;           /* 10 log10(4 / 32768^2): |a|^2 of a complex amplitude -> dBFS of the sine's peak */
const float kMsToDbfs = -90.30900f;             /* 10 log10(1 / 32768^2) */
/* Number sounding while the message is still being received (DLS-1158; "D_T9_m4" of the PC measurement, flags() of
 * dtmf_pc_20261215/busy/common.py): a frequency set "holds" at frame h when the 4 frames h-3..h all have contrast > kSoundContrastDb (dB, the
 * same unit as DTMF_CONTRAST_MIN) and the same label; a number sounds at frame h when set 0 holds at h and set 1 holds at h-10 (one tone
 * earlier), or set 1 at h and set 0 at h-10. The oldest frame read is h-13. */
const float kSoundContrastDb = 9.0f;
const int SOUND_RUN = 4;
const int SOUND_TONE_FRAMES = DTMF_TONE_SAMPLES / DTMF_HOP_SAMPLES; /* 10 */
const int SOUND_OLDEST = SOUND_TONE_FRAMES + SOUND_RUN - 1;         /* 13 */
const int HASH_END_AFTER_WINDOW_START = 752;                        /* the '#' tone ends 752 samples after the window start of its frame */
static_assert(HIST > SOUND_OLDEST, "the history must hold the frames the sounding detection reads");

struct Frame {
    int8_t label;
    float contrast, plow, phigh;
};

struct Cand {
    bool valid;
    int64_t h;       /* frame index of the '#' (for NEAR: the best candidate) */
    int64_t last;    /* NEAR: the latest candidate frame seen in the group */
    float score;     /* RX: mean contrast. NEAR: strong * 1000 + mean contrast */
    dtmf_event_t ev;
};

int index_of_key(char c) {
    for (int i = 0; kKeys[i]; ++i) {
        if (kKeys[i] == c) return i;
    }
    return -1;
}

int alphabet_value(char c) {
    if (c == 0) return -1;
    for (int i = 0; kAlphabet[i]; ++i) {
        if (kAlphabet[i] == c) return i;
    }
    return -1;
}

float db_of_power(float p) { return 10.0f * log10f(p) + kPeakToDbfs; }

} // namespace

struct dtmf_rx {
    float win[WIN];
    real y[WIN];
    /* per frequency (set * 8 + i): 2 cos w, e^{jw}, e^{-jwN} */
    dtmf_tables_t tab;
    int16_t ring[RING];
    uint64_t nsamp;
    uint64_t next_frame_at;
    uint64_t nframes;
    uint64_t barrier_sample; /* frames whose window starts before this contain samples from before a gap */
    bool near_on;
    Frame hist[2][HIST];
    float blk[BLOCKS];
    float blk_acc;
    int blk_fill;
    uint64_t nblk;
    Cand rx;
    Cand near_;
    bool have_last_rx;
    int64_t last_rx_h;
    int64_t sound_until; /* DLS-1158: last sample a number was taken to be sounding (stream numbering), -1: none */
    dtmf_event_t q[QCAP];
    int qhead, qcount;
    uint32_t n_rx, n_near, n_dropped;
};

namespace {

void note_sound(dtmf_rx *r, int64_t until) {
    if (until > r->sound_until) r->sound_until = until;
}

void push_event(dtmf_rx *r, const dtmf_event_t &e) {
    if (e.kind == DTMF_EVENT_RX) note_sound(r, (int64_t)e.pos_sample + HASH_END_AFTER_WINDOW_START); /* announced: it sounded until the end of its '#' */
    if (r->qcount >= QCAP) {
        ++r->n_dropped;
        return;
    }
    r->q[(r->qhead + r->qcount) % QCAP] = e;
    ++r->qcount;
}

/* 10th percentile of the block mean squares in blocks [b_end - BG_BLOCKS, b_end), dBFS; -120 when there is none. */
float background_dbfs(const dtmf_rx *r, int64_t b_end) {
    int64_t hi = b_end;
    if (hi > (int64_t)r->nblk) hi = (int64_t)r->nblk;
    int64_t lo = hi - BG_BLOCKS;
    if (lo < 0) lo = 0;
    if (lo < (int64_t)r->nblk - BLOCKS) lo = (int64_t)r->nblk - BLOCKS;
    const int n = (int)(hi - lo);
    if (n <= 0) return -120.0f;
    float v[BG_BLOCKS];
    for (int i = 0; i < n; ++i) v[i] = r->blk[(lo + i) % BLOCKS];
    for (int i = 1; i < n; ++i) { /* insertion sort, n <= 25 */
        const float t = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > t) {
            v[j + 1] = v[j];
            --j;
        }
        v[j + 1] = t;
    }
    float ms = v[n / 10];
    if (ms < 1.0f) ms = 1.0f;
    return 10.0f * log10f(ms) + kMsToDbfs;
}

/* Frequency set s "holds" at frame h: frames h-3..h are all above kSoundContrastDb with the label of h. */
bool sound_holds(const dtmf_rx *r, int s, int64_t h) {
    const Frame &f = r->hist[s][h % HIST];
    if (!(f.contrast > kSoundContrastDb)) return false;
    for (int j = 1; j < SOUND_RUN; ++j) {
        const Frame &g = r->hist[s][(h - j) % HIST];
        if (!(g.contrast > kSoundContrastDb) || g.label != f.label) return false;
    }
    return true;
}

/* A number is sounding at frame h (its window is complete). Frames whose window starts before the last gap are not read. */
bool number_sounds(const dtmf_rx *r, int64_t h) {
    const int64_t oldest = h - SOUND_OLDEST;
    if (oldest < 0 || (uint64_t)oldest * HOP < r->barrier_sample) return false;
    return (sound_holds(r, 0, h) && sound_holds(r, 1, h - SOUND_TONE_FRAMES)) ||
           (sound_holds(r, 1, h) && sound_holds(r, 0, h - SOUND_TONE_FRAMES));
}

void compute_frame(dtmf_rx *r) {
    const uint64_t start = r->nsamp - WIN;
    for (int n = 0; n < WIN; ++n) r->y[n] = (real)r->win[n] * (real)r->ring[(start + n) & (RING - 1)];

    real xr[16], xi[16];
    for (int g = 0; g < 16; g += 4) { /* four independent recursions at a time */
        real c0 = r->tab.gc2[g], c1 = r->tab.gc2[g + 1], c2 = r->tab.gc2[g + 2], c3 = r->tab.gc2[g + 3];
        real a1 = 0, a2 = 0, b1 = 0, b2 = 0, d1 = 0, d2 = 0, e1 = 0, e2 = 0;
        for (int n = 0; n < WIN; ++n) {
            const real v = r->y[n];
            const real ta = v + c0 * a1 - a2;
            a2 = a1;
            a1 = ta;
            const real tb = v + c1 * b1 - b2;
            b2 = b1;
            b1 = tb;
            const real td = v + c2 * d1 - d2;
            d2 = d1;
            d1 = td;
            const real te = v + c3 * e1 - e2;
            e2 = e1;
            e1 = te;
        }
        const real s1[4] = {a1, b1, d1, e1}, s2[4] = {a2, b2, d2, e2};
        for (int k = 0; k < 4; ++k) {
            const int f = g + k;
            const real yr = s1[k] * r->tab.ger[f] - s2[k];
            const real yi = s1[k] * r->tab.gei[f];
            xr[f] = yr * r->tab.gpr[f] - yi * r->tab.gpi[f];
            xi[f] = yr * r->tab.gpi[f] + yi * r->tab.gpr[f];
        }
    }

    const uint64_t fi = r->nframes;
    for (int s = 0; s < 2; ++s) {
        real p[8];
        for (int i = 0; i < 8; ++i) {
            real ar = 0, ai = 0;
            for (int j = 0; j < 8; ++j) {
                const real gr = r->tab.ginv_re[s][i][j], gi = r->tab.ginv_im[s][i][j];
                ar += gr * xr[s * 8 + j] - gi * xi[s * 8 + j];
                ai += gr * xi[s * 8 + j] + gi * xr[s * 8 + j];
            }
            p[i] = ar * ar + ai * ai + (real)1e-9;
        }
        int ri = 0, ci = 0;
        for (int i = 1; i < 4; ++i) {
            if (p[i] > p[ri]) ri = i;
            if (p[4 + i] > p[4 + ci]) ci = i;
        }
        real r2 = 0, c2 = 0;
        for (int i = 0; i < 4; ++i) {
            if (i != ri && p[i] > r2) r2 = p[i];
            if (i != ci && p[4 + i] > c2) c2 = p[4 + i];
        }
        const real rp = p[ri], cp = p[4 + ci];
        Frame &f = r->hist[s][fi % HIST];
        f.label = (int8_t)(ri * 4 + ci);
        f.plow = (float)rp;
        f.phigh = (float)cp;
        const real ratio = rp / cp;
        if (ratio > (real)kContrastMax || ratio < (real)1 / (real)kContrastMax) {
            f.contrast = -1.0f;
        } else {
            f.contrast = (float)(5.0 * log10((double)((rp / r2) * (cp / c2))));
        }
    }
}

void fill_tones(const dtmf_rx *r, int64_t h, dtmf_event_t *ev, char *chars, bool *strong_flags) {
    for (int j = 0; j < DTMF_TONES; ++j) {
        const int k = DTMF_TONES - 1 - j;           /* 10 .. 0 */
        const int set = (k % 2 == 0) ? 0 : 1;
        const Frame &f = r->hist[set][(h - 10 * k) % HIST];
        ev->contrast[j] = f.contrast;
        ev->low_dbfs[j] = db_of_power(f.plow);
        ev->high_dbfs[j] = db_of_power(f.phigh);
        chars[j] = kKeys[f.label];
        strong_flags[j] = f.contrast > DTMF_CONTRAST_MIN;
    }
}

void handle_candidate(dtmf_rx *r, int64_t h) {
    dtmf_event_t ev;
    memset(&ev, 0, sizeof ev);
    char chars[DTMF_TONES];
    bool strong[DTMF_TONES];
    fill_tones(r, h, &ev, chars, strong);
    int nstrong = 0;
    float sum = 0;
    for (int j = 0; j < DTMF_TONES; ++j) {
        nstrong += strong[j] ? 1 : 0;
        sum += ev.contrast[j];
    }
    ev.strong = nstrong;
    ev.band = r->tab.band;
    ev.mean_contrast = sum / (float)DTMF_TONES;
    ev.pos_sample = (uint64_t)h * HOP;
    ev.start_sample = (int64_t)ev.pos_sample - 8048;
    const int64_t b_end = ev.start_sample > 0 ? ev.start_sample / BLOCK : 0;
    ev.bg_dbfs = background_dbfs(r, b_end);

    bool any_weak = false, any_bad = false;
    for (int j = 0; j < DTMF_PAYLOAD_LEN + 1; ++j) {
        if (!strong[j]) any_weak = true;
        else if (alphabet_value(chars[j]) < 0) any_bad = true;
    }
    bool check_ok = false;
    if (!any_weak && !any_bad) {
        int s = 0;
        for (int i = 0; i < DTMF_PAYLOAD_LEN; ++i) s += (i + 1) * alphabet_value(chars[i]);
        check_ok = kAlphabet[s % 11] == chars[DTMF_PAYLOAD_LEN];
    }

    if (check_ok) {
        ev.kind = DTMF_EVENT_RX;
        memcpy(ev.payload, chars, DTMF_PAYLOAD_LEN);
        ev.payload[DTMF_PAYLOAD_LEN] = 0;
        ev.check = chars[DTMF_PAYLOAD_LEN];
        memcpy(ev.text, chars, DTMF_PAYLOAD_LEN + 1);
        ev.text[DTMF_PAYLOAD_LEN + 1] = 0;
        r->have_last_rx = true;
        r->last_rx_h = h;
        if (r->near_.valid && h - r->near_.last < NEAR_SPAN) r->near_.valid = false; /* received in the same message: not a near miss */
        Cand &c = r->rx;
        if (c.valid && h - c.h < DTMF_MERGE_FRAMES) {
            if (ev.mean_contrast > c.score) {
                c.ev = ev;
                c.h = h;
                c.score = ev.mean_contrast;
            }
        } else {
            if (c.valid) {
                push_event(r, c.ev);
                ++r->n_rx;
            }
            c.valid = true;
            c.h = h;
            c.score = ev.mean_contrast;
            c.ev = ev;
        }
        return;
    }

    if (!r->near_on || nstrong < 8) return;
    if (r->rx.valid && h - r->rx.h < NEAR_SPAN) return;
    if (r->have_last_rx && h - r->last_rx_h < NEAR_SPAN) return;
    ev.kind = DTMF_EVENT_NEAR;
    for (int j = 0; j < DTMF_PAYLOAD_LEN + 1; ++j) ev.text[j] = strong[j] ? chars[j] : '.';
    ev.text[DTMF_PAYLOAD_LEN + 1] = 0;
    memcpy(ev.payload, ev.text, DTMF_PAYLOAD_LEN);
    ev.payload[DTMF_PAYLOAD_LEN] = 0;
    ev.check = ev.text[DTMF_PAYLOAD_LEN];
    ev.reason = 0;
    if (any_weak) ev.reason |= DTMF_REASON_WEAK;
    if (any_bad) ev.reason |= DTMF_REASON_CHARS;
    if (!any_weak && !any_bad) ev.reason |= DTMF_REASON_CHECK;
    const float score = (float)nstrong * 1000.0f + ev.mean_contrast;
    Cand &c = r->near_;
    if (c.valid && h - c.last < DTMF_MERGE_FRAMES) {
        c.last = h;
        if (score > c.score) {
            c.ev = ev;
            c.h = h;
            c.score = score;
        }
    } else {
        if (c.valid) {
            push_event(r, c.ev);
            ++r->n_near;
        }
        c.valid = true;
        c.h = h;
        c.last = h;
        c.score = score;
        c.ev = ev;
    }
}

void emit_due(dtmf_rx *r, int64_t frame) {
    if (r->rx.valid && frame - r->rx.h >= DTMF_MERGE_FRAMES - 1) {
        push_event(r, r->rx.ev);
        ++r->n_rx;
        r->rx.valid = false;
    }
    if (r->near_.valid && frame - r->near_.last >= NEAR_SPAN - 1) { /* held long enough for a message to be received after it */
        push_event(r, r->near_.ev);
        ++r->n_near;
        r->near_.valid = false;
    }
}

void make_window(float *win) {
    for (int n = 0; n < WIN; ++n) win[n] = (float)(0.54 - 0.46 * cos(2.0 * kPi * n / (WIN - 1))); /* np.hamming(704); also what the Gram sums use */
}

/* About 0.1 s on an ESP32-S3 (soft double): not for a task that must keep reading the microphone.
 * win = the Hamming window (make_window). A receiver passes its own, so the init does not need a second 2.8 KB on the stack. */
void build_tables(int band, dtmf_tables_t *t, const float *win) {
    typedef std::complex<double> cd;
    t->band = band;
    for (int s = 0; s < 2; ++s) {
        double om[8];
        for (int i = 0; i < 8; ++i) {
            om[i] = 2.0 * kPi * kFreq[band][s][i] / DTMF_FS;
            const int f = s * 8 + i;
            t->gc2[f] = (float)(2.0 * cos(om[i]));
            t->ger[f] = (float)cos(om[i]);
            t->gei[f] = (float)sin(om[i]);
            t->gpr[f] = (float)cos(om[i] * WIN);
            t->gpi[f] = (float)(-sin(om[i] * WIN));
        }
        /* Gram matrix G[f][g] = sum_n w_n exp(j (om_g - om_f) n), then its inverse (Gauss-Jordan, partial pivoting) in double */
        cd a[8][16];
        memset(a, 0, sizeof a);
        for (int f = 0; f < 8; ++f) {
            for (int g = f; g < 8; ++g) {
                const double d = om[g] - om[f];
                const cd rot(cos(d), sin(d));
                cd p(1.0, 0.0), sum(0.0, 0.0);
                for (int n = 0; n < WIN; ++n) {
                    sum += (double)win[n] * p;
                    p *= rot;
                    if ((n & 63) == 63) p /= std::abs(p); /* keep the phasor on the unit circle */
                }
                a[f][g] = sum;
                a[g][f] = std::conj(sum);
            }
            a[f][8 + f] = 1.0;
        }
        for (int c = 0; c < 8; ++c) {
            int piv = c;
            for (int i = c + 1; i < 8; ++i) {
                if (std::abs(a[i][c]) > std::abs(a[piv][c])) piv = i;
            }
            if (piv != c) {
                for (int j = 0; j < 16; ++j) std::swap(a[c][j], a[piv][j]);
            }
            const cd inv = 1.0 / a[c][c];
            for (int j = 0; j < 16; ++j) a[c][j] *= inv;
            for (int i = 0; i < 8; ++i) {
                if (i == c) continue;
                const cd m = a[i][c];
                if (m == cd(0.0, 0.0)) continue;
                for (int j = 0; j < 16; ++j) a[i][j] -= m * a[c][j];
            }
        }
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 8; ++j) {
                t->ginv_re[s][i][j] = (float)a[i][8 + j].real();
                t->ginv_im[s][i][j] = (float)a[i][8 + j].imag();
            }
        }
    }
}

void reset_stream(dtmf_rx *r) {
    memset(r->ring, 0, sizeof r->ring);
    memset(r->hist, 0, sizeof r->hist);
    memset(r->blk, 0, sizeof r->blk);
    r->nsamp = 0;
    r->next_frame_at = WIN;
    r->nframes = 0;
    r->barrier_sample = 0;
    r->blk_acc = 0;
    r->blk_fill = 0;
    r->nblk = 0;
    r->rx.valid = false;
    r->near_.valid = false;
    r->have_last_rx = false;
    r->last_rx_h = 0;
    r->sound_until = -1;
    r->qhead = r->qcount = 0;
    r->n_rx = r->n_near = r->n_dropped = 0;
}

} // namespace

/* ---- encoder --------------------------------------------------------------------------------------------------- */

extern "C" char dtmf_check_char(const char *payload9) {
    if (payload9 == nullptr || strlen(payload9) != DTMF_PAYLOAD_LEN) return 0;
    int s = 0;
    for (int i = 0; i < DTMF_PAYLOAD_LEN; ++i) {
        const int v = alphabet_value(payload9[i]);
        if (v < 0) return 0;
        s += (i + 1) * v;
    }
    return kAlphabet[s % 11];
}

extern "C" int dtmf_encode(const char *payload, int band, float peak_dbfs, int16_t *out, size_t cap) {
    if (payload == nullptr || out == nullptr || band < 0 || band >= DTMF_BANDS) return DTMF_ERR_ARG;
    if (strlen(payload) != DTMF_PAYLOAD_LEN) return DTMF_ERR_LEN;
    const char chk = dtmf_check_char(payload);
    if (chk == 0) return DTMF_ERR_CHAR;
    if (!(peak_dbfs >= DTMF_AMP_MIN_DBFS && peak_dbfs <= DTMF_AMP_MAX_DBFS)) return DTMF_ERR_AMP; /* also rejects NaN */
    if (cap < (size_t)DTMF_MSG_SAMPLES) return DTMF_ERR_CAP;
    char seq[DTMF_TONES];
    memcpy(seq, payload, DTMF_PAYLOAD_LEN);
    seq[DTMF_PAYLOAD_LEN] = chk;
    seq[DTMF_PAYLOAD_LEN + 1] = '#';
    const float peak = 32768.0f * powf(10.0f, peak_dbfs / 20.0f);
    float amp_lo[2], amp_hi[2];
    for (int k = 0; k < 2; ++k) {
        const float q = powf(10.0f, kLowBoostDb[band][k] / 20.0f);
        amp_lo[k] = peak * q / (1.0f + q); /* the sum's peak stays `peak` */
        amp_hi[k] = peak / (1.0f + q);
    }
    for (int j = 0; j < DTMF_TONES; ++j) {
        const int set = (j % 2 == 0) ? 0 : 1; /* '#' is j = 10 (even): the standard set; j = 0 as well */
        const int p = index_of_key(seq[j]);
        const int f1 = kFreq[band][set][p / 4], f2 = kFreq[band][set][4 + p % 4];
        const float a1 = amp_lo[set], a2 = amp_hi[set];
        for (int n = 0; n < DTMF_TONE_SAMPLES; ++n) {
            const int m = n < DTMF_TONE_SAMPLES - 1 - n ? n : DTMF_TONE_SAMPLES - 1 - n;
            const float env = m >= 32 ? 1.0f : (float)m / 32.0f;
            const float ph1 = 2.0f * (float)kPi * (float)((f1 * n) % DTMF_FS) / (float)DTMF_FS;
            const float ph2 = 2.0f * (float)kPi * (float)((f2 * n) % DTMF_FS) / (float)DTMF_FS;
            out[j * DTMF_TONE_SAMPLES + n] = (int16_t)lrintf(env * (a1 * sinf(ph1) + a2 * sinf(ph2)));
        }
    }
    return DTMF_OK;
}

/* ---- receiver -------------------------------------------------------------------------------------------------- */

extern "C" size_t dtmf_rx_size(void) { return sizeof(dtmf_rx); }

extern "C" int dtmf_tables_build(int band, dtmf_tables_t *out) {
    if (out == nullptr || band < 0 || band >= DTMF_BANDS) return DTMF_ERR_ARG;
    float win[WIN]; /* no receiver to borrow the window from */
    make_window(win);
    build_tables(band, out, win);
    return DTMF_OK;
}

extern "C" dtmf_rx_t *dtmf_rx_init(void *mem, int band) {
    if (mem == nullptr || band < 0 || band >= DTMF_BANDS) return nullptr;
    dtmf_rx *r = (dtmf_rx *)mem;
    memset(r, 0, sizeof *r);
    make_window(r->win);
    build_tables(band, &r->tab, r->win);
    reset_stream(r);
    return r;
}

extern "C" dtmf_rx_t *dtmf_rx_create(int band) {
    void *m = calloc(1, sizeof(dtmf_rx));
    dtmf_rx_t *r = m ? dtmf_rx_init(m, band) : nullptr;
    if (r == nullptr) free(m);
    return r;
}

extern "C" void dtmf_rx_discard(dtmf_rx_t *rx);
extern "C" void dtmf_rx_apply_tables(dtmf_rx_t *rx, const dtmf_tables_t *t) {
    dtmf_rx_discard(rx); /* a message decoded completely under the old band is emitted, nothing may span the change */
    rx->near_.valid = false;
    rx->rx.valid = false;
    rx->tab = *t;
}

extern "C" int dtmf_rx_set_band(dtmf_rx_t *rx, int band) {
    dtmf_tables_t t;
    const int rc = dtmf_tables_build(band, &t);
    if (rc == DTMF_OK) dtmf_rx_apply_tables(rx, &t);
    return rc;
}

extern "C" int dtmf_rx_band(const dtmf_rx_t *rx) { return rx->tab.band; }

extern "C" void dtmf_rx_destroy(dtmf_rx_t *rx) { free(rx); }

extern "C" void dtmf_rx_reset(dtmf_rx_t *rx) {
    if (rx) reset_stream(rx);
}

extern "C" void dtmf_rx_feed(dtmf_rx_t *rx, const int16_t *pcm, size_t n) {
    dtmf_rx *r = rx;
    for (size_t i = 0; i < n; ++i) {
        const int16_t x = pcm[i];
        r->ring[r->nsamp & (RING - 1)] = x;
        ++r->nsamp;
        r->blk_acc += (float)x * (float)x;
        if (++r->blk_fill == BLOCK) {
            r->blk[r->nblk % BLOCKS] = r->blk_acc / (float)BLOCK;
            ++r->nblk;
            r->blk_acc = 0;
            r->blk_fill = 0;
        }
        if (r->nsamp == r->next_frame_at) {
            r->next_frame_at += HOP;
            compute_frame(r);
            const int64_t h = (int64_t)r->nframes;
            const Frame &f = r->hist[0][h % HIST];
            /* all 101 frames read must start after the last gap (h - 100 is the oldest) */
            if (h >= 100 && (uint64_t)(h - 100) * HOP >= r->barrier_sample && f.label == 14 && f.contrast > DTMF_CONTRAST_MIN) handle_candidate(r, h);
            if (number_sounds(r, h)) note_sound(r, (int64_t)r->nsamp); /* the end of this frame's window */
            emit_due(r, h);
            ++r->nframes;
        }
    }
}

extern "C" void dtmf_rx_flush(dtmf_rx_t *rx) {
    dtmf_rx *r = rx;
    if (r->rx.valid) {
        push_event(r, r->rx.ev);
        ++r->n_rx;
        r->rx.valid = false;
    }
    if (r->near_.valid) {
        push_event(r, r->near_.ev);
        ++r->n_near;
        r->near_.valid = false;
    }
}

extern "C" void dtmf_rx_discard(dtmf_rx_t *rx) {
    dtmf_rx *r = rx;
    if (r->rx.valid) { /* a message decoded completely before the gap is still a message */
        push_event(r, r->rx.ev);
        ++r->n_rx;
        r->rx.valid = false;
    }
    r->near_.valid = false;
    r->have_last_rx = false;
    r->barrier_sample = r->nsamp;
}

extern "C" void dtmf_rx_set_near(dtmf_rx_t *rx, int on) {
    rx->near_on = on != 0;
    if (!rx->near_on) rx->near_.valid = false;
}

extern "C" int dtmf_rx_pop(dtmf_rx_t *rx, dtmf_event_t *ev) {
    dtmf_rx *r = rx;
    if (r->qcount == 0) return 0;
    *ev = r->q[r->qhead];
    r->qhead = (r->qhead + 1) % QCAP;
    --r->qcount;
    return 1;
}

extern "C" int64_t dtmf_rx_sounding_until(const dtmf_rx_t *rx) {
    const int64_t now = (int64_t)rx->nsamp;
    if (rx->rx.valid) return now; /* read completely, waiting for its 39 frames of confirmation: still sounding */
    return rx->sound_until > now ? now : rx->sound_until; /* the '#' end may be 48 samples ahead of the fed samples */
}

extern "C" uint64_t dtmf_rx_samples(const dtmf_rx_t *rx) { return rx->nsamp; }
extern "C" uint32_t dtmf_rx_received(const dtmf_rx_t *rx) { return rx->n_rx; }
extern "C" uint32_t dtmf_rx_near_misses(const dtmf_rx_t *rx) { return rx->n_near; }
extern "C" uint32_t dtmf_rx_dropped(const dtmf_rx_t *rx) { return rx->n_dropped; }
extern "C" float dtmf_rx_background_dbfs(const dtmf_rx_t *rx) { return background_dbfs(rx, (int64_t)rx->nblk); }

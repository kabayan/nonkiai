/* nk_sing.h の実装。PC の試作 server/tools/nonki/nonki_sing.py（plan / level）と server/song.py・kana.py を C に移したもの。
 * どちらかを変えたら、もう片方も直す（PC の道具 sing_host で、python の版と同じ音になることを確かめる）。 */
#include "nk_sing.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* nonkiTTS のコアに patch_core.py が足す入口 */
extern const float *nonki_sing_f0; extern int32_t nonki_sing_f0_n;
extern int32_t nonki_sing_pos_hold, nonki_sing_pos_lo;
extern void (*nonki_sing_plan_cb)(void *ctx, const int32_t *ids, int32_t n_ids, int32_t *d_hat); extern void *nonki_sing_plan_ctx;
extern const nonki_mora_f0 *nonki_sing_mora; extern int nonki_sing_mora_n;

#define SEG_SR 16000.0            /* server/song.py と同じ刻み（長さを 1/16000 秒に丸める） */
#define TAIL_FRAC 0.25
#define TAIL_MAX_S 0.15
#define FR ((double)NONKI_HOP / (double)NONKI_SR)
#define PRE_MAX_FRAC 0.5          /* 子音は前の音の長さの半分まで */
#define GLIDE 0.5
#define VIB_DEPTH 0.012
#define VIB_RATE 5.5
#define VIB_DELAY 0.25
#define LEVEL_MAX 5.0f
#define LEVEL_FLOOR 0.7f

static int fail(char *err, size_t n, const char *msg, int line) {
    if (err && n) snprintf(err, n, "%d 行目: %s", line, msg);
    return NK_SING_ERR_SYNTAX;
}

/* UTF-8 の 1 文字を読む（かなは 3 バイト）。読めなければ 0 */
static int u8_next(const char **p, const char *end, uint32_t *cp) {
    const unsigned char *s = (const unsigned char *)*p;
    if (*p >= end) return 0;
    if (s[0] < 0x80) { *cp = s[0]; *p += 1; return 1; }
    if ((s[0] & 0xF0) == 0xE0 && *p + 3 <= end) { *cp = ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F); *p += 3; return 1; }
    return 0;
}
static void u8_put3(char *o, uint32_t cp) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); }
static int is_small(uint32_t c) { return c == 0x3041 || c == 0x3043 || c == 0x3045 || c == 0x3047 || c == 0x3049 || c == 0x3083 || c == 0x3085 || c == 0x3087 || c == 0x308E; }

static int note_to_midi(const char *s, size_t n, int *midi) {
    static const int semi_of[7] = { 9, 11, 0, 2, 4, 5, 7 };   /* A B C D E F G */
    if (n < 2) return 0;
    char c = s[0]; if (c >= 'a' && c <= 'g') c = (char)(c - 32);
    if (c < 'A' || c > 'G') return 0;
    int semi = semi_of[c - 'A']; size_t i = 1;
    if (s[i] == '#') { semi += 1; ++i; } else if (s[i] == 'b') { semi -= 1; ++i; }
    if (i >= n) return 0;
    int sign = 1, oct = 0; if (s[i] == '-') { sign = -1; ++i; }
    if (i >= n) return 0;
    for (; i < n; ++i) { if (s[i] < '0' || s[i] > '9') return 0; oct = oct * 10 + (s[i] - '0'); }
    *midi = 12 * (sign * oct + 1) + semi;
    return 1;
}

/* 句を閉じる。開いていなければ何もしない */
static void close_phrase(nk_sing_song *g, int *open) {
    if (!*open) return;
    g->text[g->text_used++] = '\0';
    g->n_phrases++;
    *open = 0;
}

int nk_sing_parse(const char *score, int key, nk_sing_song *g, char *err, size_t err_n) {
    memset(g, 0, sizeof *g);
    g->bpm = 120.0f;
    g->key = key; g->hold = -1;
    long t16 = 0;                 /* 曲の頭からの時間（1/16000 秒） */
    int open = 0, line_no = 0;
    const char *p = score;
    while (*p) {
        const char *le = p; while (*le && *le != '\n') ++le;
        const char *ce = p;                                           /* 行の頭か空白の後の # 以降はコメント（C#4 の # は音名） */
        while (ce < le && !(*ce == '#' && (ce == p || ce[-1] == ' ' || ce[-1] == '\t'))) ++ce;
        ++line_no;
        const char *q = p;
        while (q < ce && (*q == ' ' || *q == '\t' || *q == '\r')) ++q;
        if (ce - q >= 4 && (strncmp(q, "bpm=", 4) == 0 || strncmp(q, "BPM=", 4) == 0)) {
            g->bpm = (float)atof(q + 4);
            if (!(g->bpm >= 20.0f && g->bpm <= 400.0f)) return fail(err, err_n, "bpm は 20〜400", line_no);
        } else if (ce - q >= 10 && strncmp(q, "transpose=", 10) == 0) {
            g->transpose = atoi(q + 10);
        } else if (ce - q >= 6 && strncmp(q, "title=", 6) == 0) {
            /* 曲名。歌には使わない（nk_sing_title が読む） */
        } else if (ce - q >= 4 && strncmp(q, "key=", 4) == 0) {
            if (g->n_units) return fail(err, err_n, "key= は音符より前に書いてください", line_no);
            g->key = atoi(q + 4);
            if (g->key < -24 || g->key > 24) return fail(err, err_n, "key は -24〜24", line_no);
        } else if (ce - q >= 5 && strncmp(q, "hold=", 5) == 0) {
            g->hold = atoi(q + 5);
            if (g->hold < 1 || g->hold > 32) return fail(err, err_n, "hold は 1〜32", line_no);
        } else {
            while (q < ce) {
                while (q < ce && (*q == ' ' || *q == '\t' || *q == '\r')) ++q;
                if (q >= ce) break;
                const char *te = q; while (te < ce && *te != ' ' && *te != '\t' && *te != '\r') ++te;
                const char *c1 = q; while (c1 < te && *c1 != ':') ++c1;
                const char *c2 = c1 < te ? c1 + 1 : te; while (c2 < te && *c2 != ':') ++c2;
                if (c1 >= te || c2 >= te) return fail(err, err_n, "歌詞:音名:拍 の形で書いてください", line_no);
                char num[24]; const size_t nl = (size_t)(te - c2 - 1);
                if (nl == 0 || nl >= sizeof num) return fail(err, err_n, "拍が数ではありません", line_no);
                memcpy(num, c2 + 1, nl); num[nl] = '\0';
                char *ne; const double beats = strtod(num, &ne);
                if (*ne || !(beats > 0.0)) return fail(err, err_n, "拍が数ではありません", line_no);
                const double dur = beats * 60.0 / (double)g->bpm;
                const int is_rest = (c1 - q == 1 && q[0] == '-') || (c2 - c1 - 1 == 1 && (c1[1] == 'R' || c1[1] == 'r'));
                if (is_rest) {
                    close_phrase(g, &open);
                    t16 += lround(dur * SEG_SR);
                    q = te; continue;
                }
                int midi;
                if (!note_to_midi(c1 + 1, (size_t)(c2 - c1 - 1), &midi)) return fail(err, err_n, "音名が読めません", line_no);
                const float hz = (float)(440.0 * pow(2.0, ((double)(midi + g->transpose + g->key) - 69.0) / 12.0));
                /* 歌詞を単位に分ける（server/kana.py の split_units）。単位 = かな 1 字、または かな＋小書き。「っ」は休みの単位 */
                uint32_t ucp[16][2]; int ulen[16], urest[16], nu = 0;
                for (const char *lp = q; lp < c1;) {
                    uint32_t cp;
                    if (!u8_next(&lp, c1, &cp)) return fail(err, err_n, "歌詞が読めません（UTF-8 のかなで書いてください）", line_no);
                    if (cp >= 0x30A1 && cp <= 0x30F6) cp -= 0x60;               /* カタカナ → ひらがな */
                    if (cp == 0x30FC) { if (!nu) return fail(err, err_n, "「ー」で始まる歌詞", line_no); continue; }
                    if (is_small(cp)) {
                        if (!nu || urest[nu - 1] || ulen[nu - 1] != 1) return fail(err, err_n, "小書きの前にかなが無い", line_no);
                        ucp[nu - 1][1] = cp; ulen[nu - 1] = 2; continue;
                    }
                    if (nu >= 16) return fail(err, err_n, "1 つの音符に歌詞が多すぎます", line_no);
                    if (cp == 0x3063) { urest[nu] = 1; ulen[nu] = 0; ++nu; continue; }
                    if (cp < 0x3041 || cp > 0x3093) return fail(err, err_n, "歌えない文字があります", line_no);
                    if (cp == 0x3062) cp = 0x3058; else if (cp == 0x3065) cp = 0x305A; else if (cp == 0x3092) cp = 0x304A;   /* ぢ づ を → じ ず お */
                    ucp[nu][0] = cp; ulen[nu] = 1; urest[nu] = 0; ++nu;
                }
                if (!nu) return fail(err, err_n, "歌詞が空です", line_no);
                double tail_s = dur * TAIL_FRAC < TAIL_MAX_S ? dur * TAIL_FRAC : TAIL_MAX_S;
                double head_s = dur - tail_s * (nu - 1);
                if (head_s <= 0) head_s = tail_s = dur / nu;                    /* 短い音に単位を詰め込みすぎ: 均等割り */
                for (int k = 0; k < nu; ++k) {
                    const long n16 = lround((k == 0 ? head_s : tail_s) * SEG_SR);
                    if (urest[k]) { close_phrase(g, &open); t16 += n16; continue; }
                    if (g->n_units >= NK_SING_MAX_UNITS || g->text_used + 8 >= NK_SING_TEXT_BYTES) {
                        if (err && err_n) snprintf(err, err_n, "曲が長すぎます（%d 単位まで）", NK_SING_MAX_UNITS);
                        return NK_SING_ERR_TOO_BIG;
                    }
                    if (!open) {
                        if (g->n_phrases >= NK_SING_MAX_PHRASES) { if (err && err_n) snprintf(err, err_n, "句が多すぎます（%d 句まで）", NK_SING_MAX_PHRASES); return NK_SING_ERR_TOO_BIG; }
                        nk_sing_phrase *ph = &g->phrase[g->n_phrases];
                        ph->first = (uint16_t)g->n_units; ph->count = 0; ph->text_off = (uint16_t)g->text_used;
                        open = 1;
                    }
                    nk_sing_phrase *ph = &g->phrase[g->n_phrases];
                    if (ph->count >= NK_SING_MAX_MORAS) { if (err && err_n) snprintf(err, err_n, "%d 行目: 休符なしで続く歌詞が長すぎます（%d 音まで）", line_no, NK_SING_MAX_MORAS); return NK_SING_ERR_TOO_BIG; }
                    for (int j = 0; j < ulen[k]; ++j) { u8_put3(g->text + g->text_used, ucp[k][j]); g->text_used += 3; }
                    nk_sing_unit *u = &g->unit[g->n_units++];
                    u->hz = hz; u->t0 = (float)((double)t16 / SEG_SR); u->dur = (float)((double)n16 / SEG_SR);
                    ph->count++;
                    t16 += n16;
                }
                q = te;
            }
        }
        p = *le ? le + 1 : le;
    }
    close_phrase(g, &open);
    g->total_s = (float)((double)t16 / SEG_SR);
    if (!g->n_units) { if (err && err_n) snprintf(err, err_n, "楽譜が空です"); return NK_SING_ERR_SYNTAX; }
    return 0;
}

int nk_sing_title(const char *score, char *out, size_t out_n) {
    if (!out || !out_n) return 0;
    out[0] = '\0';
    for (const char *p = score; p && *p;) {
        const char *le = p; while (*le && *le != '\n') ++le;
        const char *q = p; while (q < le && (*q == ' ' || *q == '\t')) ++q;
        if (le - q >= 6 && strncmp(q, "title=", 6) == 0) {
            q += 6; while (q < le && (*q == ' ' || *q == '\t')) ++q;
            const char *e = le; while (e > q && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) --e;
            size_t n = (size_t)(e - q); if (n >= out_n) n = out_n - 1;
            while (n > 0 && ((unsigned char)q[n] & 0xC0) == 0x80) --n;      /* UTF-8 の途中で切らない */
            memcpy(out, q, n); out[n] = '\0';
            return n > 0;
        }
        p = *le ? le + 1 : le;
    }
    return 0;
}

static long sum_d(const int32_t *d, int a, int b) { long s = 0; for (int i = a; i < b; ++i) s += d[i]; return s; }

/* nonki_stream_init の中（長さの予測の直後）で呼ばれる。d_hat を音符に合わせて書き換え、高さとモーラの入力を作る。
 * server/tools/nonki/nonki_sing.py の plan と同じ計算。 */
static void plan_cb(void *ctx, const int32_t *ids, int32_t n_ids, int32_t *d) {
    nk_sing_work *w = (nk_sing_work *)ctx;
    const nk_sing_unit *u = w->u;
    const int n = w->n;
    w->status = NK_SING_ERR_TOO_BIG;
    if (n_ids > NK_SING_MAX_IDS || n > NK_SING_MAX_MORAS) return;
    const int M = nonki_build_moras(ids, (int)n_ids, w->mo, NK_SING_MAX_MORAS, NULL);
    if (M != n) { w->status = NK_SING_ERR_MORA; w->n_mora = M; return; }
    const nonki_mora *mo = w->mo;
    const double t0 = u[0].t0;
    w->lead = (int)sum_d(d, 0, mo[0].b);                       /* 最初の母音より前（^ と子音） */
    /* beat[k] = k 番目の音の頭のフレーム（句の頭から）。beat[n] = 句の終わり */
    #define BEAT(k) ((k) < n ? lround(((double)u[(k)].t0 - t0) / FR) : lround(((double)u[n - 1].t0 + (double)u[n - 1].dur - t0) / FR))
    /* 子音（モーラの頭から母音の手前まで）: TTS の予測のまま。前の音の半分に入りきらなければ比例で縮める。w->gx を一時置き場に使う */
    for (int k = 0; k < n; ++k) {
        long c = sum_d(d, mo[k].a, mo[k].b);
        if (k > 0) {
            const long room = (long)((double)(BEAT(k) - BEAT(k - 1)) * PRE_MAX_FRAC);
            if (c > room) {
                const double sc = (double)room / (double)c;
                for (int i = mo[k].a; i < mo[k].b; ++i) { const int v = (int)((double)d[i] * sc); d[i] = v < 1 ? 1 : v; }
                c = sum_d(d, mo[k].a, mo[k].b);
            }
        }
        w->gx[k] = (float)c;
    }
    /* 母音: 自分の拍の頭から、次の音の子音の頭まで伸ばす */
    for (int k = 0; k < n; ++k) {
        const int has_next = k + 1 < n;
        const long end = BEAT(k + 1) - (has_next ? (long)w->gx[k + 1] : 0);
        const int tail_to = has_next ? mo[k + 1].a : mo[k].b + 1;
        const long tail = sum_d(d, mo[k].b + 1, tail_to);      /* 母音の後ろの PAD */
        const long v = end - BEAT(k) - tail;
        d[mo[k].b] = (int32_t)(v < 1 ? 1 : v);
    }
    #undef BEAT
    const long total = sum_d(d, 0, (int)n_ids);
    if (total > NK_SING_MAX_FRAMES) return;
    /* フレームごとの高さ: モーラの子音の頭から次のモーラの子音の頭まで、その音符の高さ。移り変わりは 1 次でなめらかにする */
    {
        int k = 0; long next_b = n > 1 ? sum_d(d, 0, mo[1].a) : total + 1;
        double y = log((double)u[0].hz);
        for (long f = 0; f < total; ++f) {
            while (k + 1 < n && f >= next_b) { ++k; next_b = k + 1 < n ? sum_d(d, 0, mo[k + 1].a) : total + 1; }
            y += GLIDE * (log((double)u[k].hz) - y);
            w->f0[f] = (float)exp(y);
        }
    }
    if (w->voice.vibrato) {                                     /* 母音が始まって VIB_DELAY 秒たったところから揺らす */
        for (int k = 0; k < n; ++k) {
            const long s0 = sum_d(d, 0, mo[k].b);
            for (long f = s0; f < s0 + d[mo[k].b]; ++f) {
                const double t = (double)(f - s0) * FR;
                if (t > VIB_DELAY) w->f0[f] = (float)((double)w->f0[f] * (1.0 + VIB_DEPTH * sin(2.0 * 3.14159265358979323846 * VIB_RATE * (t - VIB_DELAY))));
            }
        }
    }
    for (int k = 0; k < n; ++k) {                               /* モーラの高さの入力も音符から作る */
        const float v = w->voice.v_slope * (float)log((double)u[k].hz) + w->voice.v_icpt;
        w->mf[k].v[0] = w->mf[k].v[1] = w->mf[k].v[2] = v; w->mf[k].unv = 0;
    }
    memcpy(w->d, d, sizeof(int32_t) * (size_t)n_ids);
    w->n_ids = (int)n_ids; w->n_mora = M; w->n_frames = (int)total;
    nonki_sing_f0 = w->f0; nonki_sing_f0_n = (int32_t)total;
    nonki_sing_mora = w->mf; nonki_sing_mora_n = M;
    nonki_sing_pos_hold = w->voice.pos_hold; nonki_sing_pos_lo = 0;
    w->status = 0;
}

void nk_sing_arm(nk_sing_work *w, const nk_sing_song *song, int p, const nk_sing_voice *voice) {
    w->u = &song->unit[song->phrase[p].first];
    w->n = song->phrase[p].count;
    w->voice = *voice;
    if (song->hold >= 0) w->voice.pos_hold = song->hold;
    w->n_quiet = 0;
    w->status = NK_SING_ERR_SYNTAX; w->n_ids = w->n_mora = w->n_frames = w->lead = 0;
    nonki_sing_f0 = NULL; nonki_sing_f0_n = 0; nonki_sing_mora = NULL; nonki_sing_mora_n = 0; nonki_sing_pos_hold = 0; nonki_sing_pos_lo = 0;
    nonki_sing_plan_ctx = w; nonki_sing_plan_cb = plan_cb;
}

void nk_sing_disarm(void) {
    nonki_sing_plan_cb = NULL; nonki_sing_plan_ctx = NULL;
    nonki_sing_f0 = NULL; nonki_sing_f0_n = 0; nonki_sing_mora = NULL; nonki_sing_mora_n = 0;
    nonki_sing_pos_hold = 0; nonki_sing_pos_lo = 0;
}

static int cmp_f(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

/* 母音ごとの大きさ（フレームの RMS の中央）を測り、句の中央の LEVEL_FLOOR 倍より小さい音をそこまで持ち上げる（上限 LEVEL_MAX 倍）。
 * 倍率は母音の真ん中どうしを直線でつなぐ。server/tools/nonki/nonki_sing.py の level と同じ計算。 */
void nk_sing_level(nk_sing_work *w, int16_t *pcm, size_t n) {
    w->n_quiet = 0;
    if (w->status != 0) return;
    int np = 0;
    for (int k = 0; k < w->n_mora; ++k) {
        const int b = w->mo[k].b;
        const long s0 = sum_d(w->d, 0, b), len = w->d[b];
        const long lo = len >= 6 ? s0 + 2 : s0, hi = len >= 6 ? s0 + len - 2 : s0 + len;
        int nr = 0;
        for (long f = lo; f < hi && nr < NK_SING_MAX_FRAMES; ++f) {
            if ((size_t)(f + 1) * NONKI_HOP > n) break;
            double acc = 0.0; const int16_t *x = pcm + (size_t)f * NONKI_HOP;
            for (int i = 0; i < NONKI_HOP; ++i) acc += (double)x[i] * (double)x[i];
            w->rms[nr++] = (float)sqrt(acc / NONKI_HOP);
        }
        if (!nr) continue;
        qsort(w->rms, (size_t)nr, sizeof(float), cmp_f);
        w->gx[np] = ((float)s0 + (float)len / 2.0f) * (float)NONKI_HOP;
        w->gg[np] = w->rms[nr / 2];
        ++np;
    }
    if (np < 2) return;
    memcpy(w->rms, w->gg, sizeof(float) * (size_t)np);
    qsort(w->rms, (size_t)np, sizeof(float), cmp_f);
    const float med = w->rms[np / 2];
    for (int k = 0; k < np; ++k) {
        float g = LEVEL_FLOOR * med / (w->gg[k] > 1.0f ? w->gg[k] : 1.0f);
        if (g < 1.0f) g = 1.0f;
        if (g > LEVEL_MAX) { g = LEVEL_MAX; w->n_quiet++; }
        w->gg[k] = g;
    }
    if (!w->voice.level) return;
    int k = 0;
    for (size_t i = 0; i < n; ++i) {
        const float x = (float)i;
        while (k + 1 < np && x >= w->gx[k + 1]) ++k;
        float g;
        if (x <= w->gx[0]) g = w->gg[0];
        else if (k + 1 >= np) g = w->gg[np - 1];
        else g = w->gg[k] + (w->gg[k + 1] - w->gg[k]) * (x - w->gx[k]) / (w->gx[k + 1] - w->gx[k]);
        const int v = (int)((float)pcm[i] * g);
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
    }
}

/* ---- 前から順に決める版（合成しながら鳴らす。DLS-015）---- */
void nk_sing_level_begin(nk_sing_work *w) {
    w->lv_k = w->lv_np = w->lv_ng = w->lv_seg = 0; w->lv_done = 0; w->n_quiet = 0;
}

static void lv_gain(nk_sing_work *w, const nk_sing_hist *h, int m) {
    const float med = h->n ? h->v[h->n / 2] : w->gg[m];
    float g = LEVEL_FLOOR * med / (w->gg[m] > 1.0f ? w->gg[m] : 1.0f);
    if (g < 1.0f) g = 1.0f;
    if (g > LEVEL_MAX) { g = LEVEL_MAX; w->n_quiet++; }
    w->gg[m] = g;
    w->lv_ng = m + 1;
}

size_t nk_sing_level_feed(nk_sing_work *w, nk_sing_hist *h, int16_t *pcm, size_t n, int final) {
    if (w->status != 0) return final ? n : 0;
    while (w->lv_k < w->n_mora) {
        const int b = w->mo[w->lv_k].b;
        const long s0 = sum_d(w->d, 0, b), len = w->d[b];
        const long lo = len >= 6 ? s0 + 2 : s0, hi = len >= 6 ? s0 + len - 2 : s0 + len;
        if (!final && (size_t)hi * NONKI_HOP > n) break;
        int nr = 0;
        for (long f = lo; f < hi && nr < NK_SING_MAX_FRAMES; ++f) {
            if ((size_t)(f + 1) * NONKI_HOP > n) break;
            double acc = 0.0; const int16_t *x = pcm + (size_t)f * NONKI_HOP;
            for (int i = 0; i < NONKI_HOP; ++i) acc += (double)x[i] * (double)x[i];
            w->rms[nr++] = (float)sqrt(acc / NONKI_HOP);
        }
        w->lv_k++;
        if (!nr) continue;
        qsort(w->rms, (size_t)nr, sizeof(float), cmp_f);
        const float r = w->rms[nr / 2];
        w->gx[w->lv_np] = ((float)s0 + (float)len / 2.0f) * (float)NONKI_HOP;
        w->gg[w->lv_np] = r;
        if (h->n < NK_SING_HIST) {
            int i = h->n++;
            while (i > 0 && h->v[i - 1] > r) { h->v[i] = h->v[i - 1]; --i; }
            h->v[i] = r;
        }
        w->lv_np++;
        if (w->lv_np >= 2) lv_gain(w, h, w->lv_np - 2);          /* 1 つ前の音の倍率は、この音を測った今決まる */
    }
    if (final && w->lv_np < 2) { w->lv_done = n; return n; }      /* 母音が 1 つ以下の句は変えない（nk_sing_level と同じ） */
    if (final && w->lv_ng < w->lv_np) lv_gain(w, h, w->lv_np - 1);
    if (!w->lv_ng) return w->lv_done;
    const int ng = w->lv_ng;
    size_t lim = final ? n : (size_t)w->gx[ng - 1];
    if (lim > n) lim = n;
    int k = w->lv_seg;
    for (size_t i = w->lv_done; i < lim; ++i) {
        const float x = (float)i;
        while (k + 1 < ng && x >= w->gx[k + 1]) ++k;
        float g;
        if (x <= w->gx[0]) g = w->gg[0];
        else if (k + 1 >= ng) g = w->gg[ng - 1];
        else g = w->gg[k] + (w->gg[k + 1] - w->gg[k]) * (x - w->gx[k]) / (w->gx[k + 1] - w->gx[k]);
        if (w->voice.level) {
            const int v = (int)((float)pcm[i] * g);
            pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
        }
    }
    w->lv_seg = k;
    if (lim > w->lv_done) w->lv_done = lim;
    return w->lv_done;
}

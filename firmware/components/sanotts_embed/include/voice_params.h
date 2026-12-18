#pragma once
// 声ごとの値（DLS-314 の f0Shape と DLS-315 の vnoise）を model 領域の最後の 4 KB セクタに置く記録。
// ESP-IDF にも FreeRTOS にも依存しない（ファーム・書き込み器・ホストのテストで同じ実装を使う）。
//
// 記録（96 B、整数と浮動小数点はすべて LE。浮動小数点は IEEE754）
//   0  magic "NKVP"        4  version u16 = 1       6  flags u16 = 0
//   8  model_bytes u32     12 reserved u32 = 0
//   16 model_sha256[32]    （この記録が属するモデルの SHA-256。起動時にモデルを読み直して照合する）
//   48 k f64   56 center_hz f64   64 lo_hz f64   72 hi_hz f64   80 tau_ms f64
//   88 vnoise f32          92 crc32 u32（0..91 の CRC-32/IEEE）
// セクタの並び: 0..95 NKVP（上）/ 96..135 NKVN（任意。表示名）/ 136..159 NKVS（任意。歌い方の値。DLS-291）/ 160..175 NKVF（任意。F0 sd）/ 残りは 0xFF。任意の区画は独立。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NK_VP_SECTOR_BYTES 4096u
#define NK_VP_RECORD_BYTES 96u
#define NK_VP_VERSION 1u
#define NK_VP_K_MIN 0.5
#define NK_VP_K_MAX 3.0
#define NK_VP_DEFAULT_VNOISE 0.03f
#define NK_VP_DEFAULT_TAU_MS 75.0

typedef struct {
    double k, center_hz, lo_hz, hi_hz, tau_ms;   // k == 1.0 は整形なし（そのとき center 以降は 0 でもよい）
    float vnoise;
} nk_voice_values_t;

static inline uint32_t nk_vp_crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int b = 0; b < 8; ++b) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// 値の検査。NaN は比較がすべて偽になるので必ず落ちる。nonki_stream_set_f0shape / set_vnoise が受ける範囲と同じ。
static inline bool nk_vp_valid(const nk_voice_values_t *v) {
    if (!(v->k >= 0.0 && v->k <= NK_VP_K_MAX)) return false;
    if (!(v->vnoise > 0.0f && v->vnoise <= 1.0f)) return false;
    if (v->k != 1.0) {
        if (!(v->center_hz > 0.0 && v->lo_hz > 0.0 && v->lo_hz < v->center_hz && v->hi_hz > v->center_hz)) return false;
        if (!(v->tau_ms > 0.0)) return false;
    }
    return true;
}

static inline void nk_vp_put32(uint8_t *p, uint32_t n) { for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(n >> (8 * i)); }
static inline uint32_t nk_vp_get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void nk_vp_putd(uint8_t *p, double d) {
    uint64_t u; memcpy(&u, &d, 8);
    for (unsigned i = 0; i < 8; ++i) p[i] = (uint8_t)(u >> (8 * i));
}
static inline double nk_vp_getd(const uint8_t *p) {
    uint64_t u = 0;
    for (unsigned i = 0; i < 8; ++i) u |= (uint64_t)p[i] << (8 * i);
    double d; memcpy(&d, &u, 8); return d;
}

// 記録を作る。値が不正なら false（out は触らない）。
static inline bool nk_vp_encode(uint8_t out[NK_VP_RECORD_BYTES], uint32_t model_bytes, const uint8_t sha[32],
                                const nk_voice_values_t *v) {
    if (!nk_vp_valid(v)) return false;
    uint8_t r[NK_VP_RECORD_BYTES]; memset(r, 0, sizeof r);
    memcpy(r, "NKVP", 4); r[4] = (uint8_t)NK_VP_VERSION;
    nk_vp_put32(r + 8, model_bytes);
    memcpy(r + 16, sha, 32);
    nk_vp_putd(r + 48, v->k); nk_vp_putd(r + 56, v->center_hz); nk_vp_putd(r + 64, v->lo_hz);
    nk_vp_putd(r + 72, v->hi_hz); nk_vp_putd(r + 80, v->tau_ms);
    uint32_t vn; memcpy(&vn, &v->vnoise, 4); nk_vp_put32(r + 88, vn);
    nk_vp_put32(r + 92, nk_vp_crc32(r, 92));
    memcpy(out, r, sizeof r);
    return true;
}

// 記録を読む。magic・版・CRC・値の範囲のどれかが合わなければ false。model_sha は呼び出し側が照合する。
static inline bool nk_vp_decode(const uint8_t in[NK_VP_RECORD_BYTES], uint32_t *model_bytes, uint8_t sha[32],
                                nk_voice_values_t *v) {
    if (memcmp(in, "NKVP", 4) != 0) return false;
    if (in[4] != NK_VP_VERSION || in[5] != 0 || in[6] != 0 || in[7] != 0) return false;
    if (nk_vp_get32(in + 92) != nk_vp_crc32(in, 92)) return false;
    nk_voice_values_t t;
    t.k = nk_vp_getd(in + 48); t.center_hz = nk_vp_getd(in + 56); t.lo_hz = nk_vp_getd(in + 64);
    t.hi_hz = nk_vp_getd(in + 72); t.tau_ms = nk_vp_getd(in + 80);
    uint32_t vn = nk_vp_get32(in + 88); memcpy(&t.vnoise, &vn, 4);
    if (!nk_vp_valid(&t)) return false;
    *model_bytes = nk_vp_get32(in + 8);
    memcpy(sha, in + 16, 32);
    *v = t;
    return true;
}

// Optional name record at sector offset 96; NKVP v1 is unchanged.
// Relative offsets: 0 magic NKVN, 4 length, 5..35 ASCII + zero padding,
// 36 CRC-32/IEEE LE over bytes 0..35 (sector offsets 96..131).
#define NK_VN_RECORD_BYTES 40u
static inline bool nk_vn_encode(uint8_t out[40], const char *name) {
    if (!name) return false;
    size_t n = 0;
    while (n < 32 && name[n]) {
        if ((uint8_t)name[n] < 0x20 || (uint8_t)name[n] > 0x7e) return false;
        ++n;
    }
    if (n == 0 || n > 31) return false;
    uint8_t r[40] = {0};
    memcpy(r, "NKVN", 4); r[4] = (uint8_t)n;
    memcpy(r + 5, name, n);
    nk_vp_put32(r + 36, nk_vp_crc32(r, 36));
    memcpy(out, r, sizeof r);
    return true;
}
static inline bool nk_vn_decode(const uint8_t in[40], char out[32]) {
    if (memcmp(in, "NKVN", 4) || in[4] == 0 || in[4] > 31 ||
        nk_vp_get32(in + 36) != nk_vp_crc32(in, 36)) return false;
    for (unsigned i = 0; i < in[4]; ++i)
        if (in[5 + i] < 0x20 || in[5 + i] > 0x7e) return false;
    for (unsigned i = in[4]; i < 31; ++i) if (in[5 + i] != 0) return false;
    memcpy(out, in + 5, in[4]); out[in[4]] = 0;
    return true;
}

// Optional singing-values record at sector offset 136 (right after NKVN's 96..135; DLS-291). NKVP v1 and NKVN are unchanged
// (an old firmware never reads NKVS, an old record has none). NKVN is not required: a record without a name may still carry NKVS.
// Absent (0xFF), damaged or out of range -> the song is sung with the default values (nk_sing.h NK_SING_VOICE_FEMALE2PF).
// Relative offsets (24 B, LE, float32 = IEEE754): 0 magic NKVS, 4 version u8 = 1, 5 pos_hold u8 (0..16), 6 vibrato u8 (0/1),
// 7 level u8 (0/1), 8 key i8 (-24..24), 9..11 reserved = 0, 12 v_slope f32 (0 < x <= 100), 16 v_icpt f32 (|x| <= 1000),
// 20 CRC-32/IEEE LE over bytes 0..19 (sector offsets 136..159).
#define NK_VS_OFFSET 136u
#define NK_VS_RECORD_BYTES 24u
#define NK_VS_VERSION 1u
#define NK_VS_HOLD_MAX 16u
#define NK_VS_KEY_MAX 24
#define NK_VS_SLOPE_MAX 100.0f
#define NK_VS_ICPT_MAX 1000.0f

typedef struct {
    float v_slope, v_icpt;                 // モーラの高さの入力 v = v_slope·ln(Hz) + v_icpt（話し声で求めた直線）
    uint8_t pos_hold, vibrato, level;      // 音の中の位置を止めるフレーム（0 = 止めない）/ 振動 0・1 / 小さい音の持ち上げ 0・1
    int8_t key;                            // 既定の移調（半音）
} nk_sing_values_t;

// 値の検査。NaN は比較がすべて偽になるので必ず落ちる。tools/make_voice_record.py の sing_values と webui/model-flasher-core.js の validateSing が同じ範囲。
static inline bool nk_vs_valid(const nk_sing_values_t *v) {
    return v->v_slope > 0.0f && v->v_slope <= NK_VS_SLOPE_MAX &&
           v->v_icpt >= -NK_VS_ICPT_MAX && v->v_icpt <= NK_VS_ICPT_MAX &&
           v->pos_hold <= NK_VS_HOLD_MAX && v->vibrato <= 1 && v->level <= 1 &&
           v->key >= -NK_VS_KEY_MAX && v->key <= NK_VS_KEY_MAX;
}
static inline void nk_vs_putf(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); nk_vp_put32(p, u); }
static inline float nk_vs_getf(const uint8_t *p) { uint32_t u = nk_vp_get32(p); float f; memcpy(&f, &u, 4); return f; }

// 区画を作る。値が不正なら false（out は触らない）。
static inline bool nk_vs_encode(uint8_t out[NK_VS_RECORD_BYTES], const nk_sing_values_t *v) {
    if (!nk_vs_valid(v)) return false;
    uint8_t r[NK_VS_RECORD_BYTES]; memset(r, 0, sizeof r);
    memcpy(r, "NKVS", 4); r[4] = (uint8_t)NK_VS_VERSION;
    r[5] = v->pos_hold; r[6] = v->vibrato; r[7] = v->level; r[8] = (uint8_t)v->key;
    nk_vs_putf(r + 12, v->v_slope); nk_vs_putf(r + 16, v->v_icpt);
    nk_vp_put32(r + 20, nk_vp_crc32(r, 20));
    memcpy(out, r, sizeof r);
    return true;
}
// 区画を読む。magic・版・予約・CRC・値の範囲のどれかが合わなければ false（v は触らない）。
static inline bool nk_vs_decode(const uint8_t in[NK_VS_RECORD_BYTES], nk_sing_values_t *v) {
    if (memcmp(in, "NKVS", 4) != 0 || in[4] != NK_VS_VERSION || in[9] != 0 || in[10] != 0 || in[11] != 0 ||
        nk_vp_get32(in + 20) != nk_vp_crc32(in, 20)) return false;
    nk_sing_values_t t;
    t.pos_hold = in[5]; t.vibrato = in[6]; t.level = in[7]; t.key = (int8_t)in[8];
    t.v_slope = nk_vs_getf(in + 12); t.v_icpt = nk_vs_getf(in + 16);
    if (!nk_vs_valid(&t)) return false;
    *v = t;
    return true;
}

// NKVF（16 B、LE）: magic / 版 u8 / 予約 3 B / sd f32 / CRC-32/IEEE（0..11）。
#define NK_VF_OFFSET 160u
#define NK_VF_RECORD_BYTES 16u
#define NK_VF_VERSION 1u
enum { NK_VF_NONE = 0, NK_VF_RECORD = 1, NK_VF_TABLE = 2 };

static inline bool nk_vf_valid(float sd) {
    return sd > 0.0f && sd <= 2.0f;
}

static inline bool nk_vf_encode(uint8_t out[NK_VF_RECORD_BYTES], float sd) {
    if (!nk_vf_valid(sd)) return false;
    uint8_t r[NK_VF_RECORD_BYTES] = {0};
    memcpy(r, "NKVF", 4);
    r[4] = NK_VF_VERSION;
    nk_vs_putf(r + 8, sd);
    nk_vp_put32(r + 12, nk_vp_crc32(r, 12));
    memcpy(out, r, sizeof r);
    return true;
}

static inline bool nk_vf_decode(const uint8_t in[NK_VF_RECORD_BYTES], float *sd) {
    if (memcmp(in, "NKVF", 4) != 0 || in[4] != NK_VF_VERSION || in[5] != 0 || in[6] != 0 || in[7] != 0 ||
        nk_vp_get32(in + 12) != nk_vp_crc32(in, 12)) return false;
    const float value = nk_vs_getf(in + 8);
    if (!nk_vf_valid(value)) return false;
    *sd = value;
    return true;
}

static inline float nk_vf_select(bool mora_ok, float record, float table, int *source) {
    if (mora_ok && nk_vf_valid(record)) {
        *source = NK_VF_RECORD;
        return record;
    }
    if (mora_ok && nk_vf_valid(table)) {
        *source = NK_VF_TABLE;
        return table;
    }
    *source = NK_VF_NONE;
    return 0.0f;
}

#ifdef __cplusplus
}
#endif

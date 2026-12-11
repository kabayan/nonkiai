#pragma once
// 声の話す速さ（DLS-223）の範囲と、nonki_stream_init に渡す s_v の求め方。
//
// 速さは整数 rate_x100 = 70〜150（0.7〜1.5 倍、5 刻み、既定 100 = 1.0 倍）で持つ。
// sanoTTS は音素ごとの長さを d = clip[1,80](round(s_v * exp(log_d))) で決める。s_v はビルド時の定数 NONKI_S_V（v5 は 1.04f）で、
// nonki_stream_init に渡る。s_v を大きくすると遅く、小さくすると速くなる（長さだけが変わり、声の高さと音色は変わらない）。
// 速さ r 倍にするには s_v = NONKI_S_V / r = NONKI_S_V * 100 / rate_x100 を渡す。
// 起動時の声の照合（nk_flags_check.h）は NONKI_S_V そのものを見るので、速さを変えても食い違いは出ない。
//
// rate_x100 が既定（100）のときは計算を挟まず base をそのまま返す。NONKI_S_V * 100 / 100 が浮動小数で NONKI_S_V と 1 ビットも
// 違わない保証は無く、既定で今までと同じ音（ビット一致）にするために分岐を残す。
// ESP-IDF にも FreeRTOS にも依存しない（ファームとホストの試験 tools/test_voice_rate_config.py で同じ実装を使う）。
#ifdef __cplusplus
extern "C" {
#endif

#define NK_RATE_MIN_X100 70
#define NK_RATE_MAX_X100 150
#define NK_RATE_STEP_X100 5
#define NK_RATE_DEFAULT_X100 100

// 範囲内で、最小値から刻みの倍数だけ離れた値なら 1（70, 75, ..., 150）。それ以外は 0
static inline int nk_rate_x100_valid(int rate_x100) {
    return rate_x100 >= NK_RATE_MIN_X100 && rate_x100 <= NK_RATE_MAX_X100
        && (rate_x100 - NK_RATE_MIN_X100) % NK_RATE_STEP_X100 == 0;
}

// nonki_stream_init に渡す s_v。既定（100）と、範囲外・刻み外（来ない値。来ても既定として扱う）は base をそのまま返す。
static inline float nk_rate_s_v(float base_s_v, int rate_x100) {
    if (rate_x100 == NK_RATE_DEFAULT_X100 || !nk_rate_x100_valid(rate_x100)) return base_s_v;
    return base_s_v * 100.0f / (float)rate_x100;
}

// DLS-332: 発話時コマンド `###<話速><高さ>` の話速 speed（1.2 / 1.0 / 0.8）を、保存した速さ rate_x100 に掛けた s_v。
// speed == 1.0f は nk_rate_s_v をそのまま返す（`###` なし・`###N?` の文が今と同じ音 = ビット一致）。
// それ以外は 実効の倍率 = rate/100 × speed を保存できる範囲（0.7〜1.5 倍）で止めて base / 倍率（範囲外・刻み外の rate は 100 として扱う）。
static inline float nk_rate_s_v_scaled(float base_s_v, int rate_x100, float speed) {
    if (speed == 1.0f) return nk_rate_s_v(base_s_v, rate_x100);
    const int r = nk_rate_x100_valid(rate_x100) ? rate_x100 : NK_RATE_DEFAULT_X100;
    float x = (float)r / 100.0f * speed;
    const float lo = (float)NK_RATE_MIN_X100 / 100.0f, hi = (float)NK_RATE_MAX_X100 / 100.0f;
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return base_s_v / x;
}

#ifdef __cplusplus
}
#endif

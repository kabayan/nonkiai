#pragma once
// 重みの語彙（nonki_weights_vocab の値）と、アプリのビルドフラグ（NONKI_PHRASE_RULE_SBV2 / NONKI_TAIL_PAUSE / NONKI_S_V）の組の判定。
//
// 声ごとに、ids の作り方・話す速さ・間の取り方のフラグが違う（data/sanotts/v5/PORTING.md §2.1・§4）:
//   語彙 58 行以上（案 c = v5） : PHRASE=0 / TAIL=0 / S_V=1.04
//   語彙 57 行（v2-excite）     : PHRASE=1 / TAIL=1 / S_V=1.0
// 食い違っても重みの検査には掛からず、止まらずに声だけが黙って変わる（S_V の食い違いは話す速さが数 % 変わる）。
// 区画表が古い端末にアプリだけ（または声だけ）を書くと起きる（model の大きさが違う表では、app-flash では声が入れ替わらない）。
// 起動時に nk_tts_init が ESP_LOGE で知らせる（止めはしない。声が出ないよりはよい）。
// configure 時の照合（firmware/cmake/check_voice_flags.py）と同じ規則。試験は tools/test_voice_flags_check.py。
#ifdef __cplusplus
extern "C" {
#endif

// S_V の比較の許容幅。コンパイル時の float 定数（1.04f など）と、決まった値（1.04）の丸めの差を吸収するだけの小ささ。
#define NK_S_V_TOLERANCE 1e-4f

#define NK_FLAGS_WRONG_PHRASE 1
#define NK_FLAGS_WRONG_TAIL   2
#define NK_FLAGS_WRONG_S_V    4

typedef struct {
    int ok;            // 1 = 3 つとも合っている
    int wrong;         // 食い違っているフラグの印（NK_FLAGS_WRONG_* の OR）。ok なら 0
    int want_phrase;   // この語彙の声に要る NONKI_PHRASE_RULE_SBV2（0 か 1）
    int want_tail;     // 同 NONKI_TAIL_PAUSE
    float want_s_v;    // 同 NONKI_S_V（58 行以上は 1.04、57 行は 1.0）
    int v5_family;     // 1 = 語彙が 58 行以上（案 c = v5 の系統）
} nk_flags_verdict_t;

// phrase / tail は 0 か非 0（マクロの値をそのまま渡してよい）。s_v は NaN なら食い違いとして扱う。
static inline nk_flags_verdict_t nk_flags_check(int vocab, int phrase, int tail, float s_v) {
    nk_flags_verdict_t v;
    v.v5_family = vocab > 57;
    v.want_phrase = v.want_tail = v.v5_family ? 0 : 1;
    v.want_s_v = v.v5_family ? 1.04f : 1.0f;
    const float d = s_v - v.want_s_v;
    v.wrong = 0;
    if ((phrase != 0) != (v.want_phrase != 0)) v.wrong |= NK_FLAGS_WRONG_PHRASE;
    if ((tail != 0) != (v.want_tail != 0)) v.wrong |= NK_FLAGS_WRONG_TAIL;
    if (!(d <= NK_S_V_TOLERANCE && d >= -NK_S_V_TOLERANCE)) v.wrong |= NK_FLAGS_WRONG_S_V;
    v.ok = v.wrong == 0;
    return v;
}

#ifdef __cplusplus
}
#endif

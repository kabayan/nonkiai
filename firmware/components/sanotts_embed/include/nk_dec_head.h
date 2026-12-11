#pragma once
// 重みの復号器 G の頭の幅（decoder.hdown.weight の出力幅・decoder.hout.weight の入力幅）と、アプリのビルドの NONKI_DEC_HEAD の照合（DLS-278）。
//
// 幅 256 の声（man6qx・female2pf）と幅 512 の声（man2pf・female2pf）は、同じコアで鳴る。コアの hr・act 作業領域・arena の見積りは NONKI_DEC_HEAD で決まるので、
// アプリ（NONKI_DEC_HEAD）と重みの幅が違うと、コアは合成の最初の pull で nonki_conv1d_w が NONKI_ERR_SHAPE を返して止まる。
// 区画表が同じなので、アプリだけ（app-flash）または声だけを書くと、幅の違う組が端末にできる。それを起動時に、期待幅と実測幅つきで知らせて TTS の初期化を止める
// （nk_tts_init が呼ぶ。他の機能は動き続ける）。configure 時の照合（firmware/cmake/check_voice_flags.py の check_dec_head）と同じ規則。試験は tools/test_dec_head_check.py。
//
// テンソルの dims は blob の表の値（nonki_tensor が返す）。hdown.weight は (出力, 入力 76, 1)、hout.weight は (出力 1539, 入力, 1)。
// int8（v2）は入力を 16 に切り上げて持つが、dims は切り上げ前の値。fp32 も同じ読み方。
// ESP-IDF にも FreeRTOS にも依存しない（コアの nonki_tensor だけ。ファームとホストの試験で同じ実装を使う）。
#include <stdint.h>

#include "nonkitts.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int ok;          // 1 = hdown の出力幅も hout の入力幅も expected と同じ
    int expected;    // アプリのビルドの幅（NONKI_DEC_HEAD）
    int hdown_out;   // decoder.hdown.weight の出力幅。0 = 表に無い・範囲外で読めない・幅が 0
    int hout_in;     // decoder.hout.weight の入力幅。0 = 同上
} nk_dec_head_verdict_t;

static inline int nk_dec_head_dim(uint32_t d) { return d > 0x7fffffffu ? 0x7fffffff : (int)d; }

static inline nk_dec_head_verdict_t nk_dec_head_check(const nonki_weights *w, int expected) {
    nk_dec_head_verdict_t v = { 0, expected, 0, 0 };
    uint32_t dtype = 0, dims[4] = { 0, 0, 0, 0 };
    uint64_t nbytes = 0;
    if (nonki_tensor(w, "decoder.hdown.weight", &dtype, dims, &nbytes)) v.hdown_out = nk_dec_head_dim(dims[0]);
    if (nonki_tensor(w, "decoder.hout.weight", &dtype, dims, &nbytes)) v.hout_in = nk_dec_head_dim(dims[1]);
    v.ok = expected > 0 && v.hdown_out == expected && v.hout_in == expected;
    return v;
}

#ifdef __cplusplus
}
#endif

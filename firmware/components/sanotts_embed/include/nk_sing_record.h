/* 声の記録の NKVS（歌い方の値。voice_params.h）→ 歌い方の値 nk_sing_voice（nk_sing.h）。DLS-291。
 *
 * nk_tts.c が起動のとき 1 回使う関数と、tools/test_sing_voice.py のホストの試験が呼ぶ関数が同じ実装になるよう、ここに置く（ESP-IDF にも OS にも依存しない）。
 * 記録の NKVS が無い（0xFF のまま）・壊れている・値が範囲外なら false を返して out に触らない。そのとき歌は女性の声 female2pf の値（NK_SING_VOICE_FEMALE2PF）で歌う。
 */
#ifndef NK_SING_RECORD_H
#define NK_SING_RECORD_H

#include <stdbool.h>
#include <stdint.h>
#include "nk_sing.h"
#include "voice_params.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline bool nk_sing_voice_from_record(const uint8_t in[NK_VS_RECORD_BYTES], nk_sing_voice *out) {
    nk_sing_values_t v;
    if (!nk_vs_decode(in, &v)) return false;
    out->v_slope = v.v_slope;
    out->v_icpt = v.v_icpt;
    out->pos_hold = v.pos_hold;
    out->vibrato = v.vibrato;
    out->level = v.level;
    out->key = v.key;
    return true;
}

#ifdef __cplusplus
}
#endif

#endif

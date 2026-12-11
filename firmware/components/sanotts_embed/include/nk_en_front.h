// 英語の前処理のつなぎ（DLS-305、原本 .claude/.dls/raw/20261210_plan_en-front-firmware.md）。
// dict 区画に置いた英語のイメージ（tools/make_en_dict_region.py が作る "NKEN" の見出し + 辞書 END1 + G2P EG2P）を開き、
// 英文を合成の ids にする。重みの語彙が 85（英語）のときだけ nk_tts.c が使う。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// dict 区画を英語のイメージとして開く（起動時に 1 回）。見出し・2 本の SHA-256・blob の形のどれかが合わなければ false（理由はログ）。
bool nk_en_front_open(void);

// 英文 → ids。返り値は en_front_status（0 = OK、-2 = ids の受け皿が足りない）。*n_g2p = 辞書に無く G2P で読んだ語の数。
// G2P の作業領域が static なので、同時に 2 つのタスクから呼ばない（合成のタスク nk_voice だけが呼ぶ）。
int nk_en_front_to_ids(const char *text, size_t n, int32_t *ids, int32_t cap, int32_t *n_ids, int *n_g2p);

#ifdef __cplusplus
}
#endif

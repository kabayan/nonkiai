#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sdkconfig.h"

// DLS-284: StackChan のビルド（Kconfig の NK_BOARD_STACKCHAN。DLS-281）だけが持つ。nonkiai-stackchan-dev（ab4668f）の stackchan_head.h を写した。
// AtomS3R・EchoS3R の既定のビルドは、このファイルの中身も stackchan_head.cpp も入れない（宣言も CONFIG_NK_BOARD_STACKCHAN の中だけ。呼び出し側も同じ条件の中だけ）。
#if CONFIG_NK_BOARD_STACKCHAN

#ifdef __cplusplus
extern "C" {
#endif

// StackChan の首（yaw・pitch の2軸シリアルサーボ）を、歌の流れに合わせて動かす（DLS-083）。
// 時刻はすべて esp_timer_get_time() の µs で、音が鳴る予定の時刻を渡す。
//
// 曲名: 左右に ±15° ゆっくり揺れる → 曲名の発声の終わりから正面（yaw 0°・pitch 18°）
// カウント: 「3」「2」「1」の各発声の頭で正面から下へ 5° うなずいて戻る → 上へ 15° 向いて止まる（歌はその 0.5 秒後）
// 歌: 上を向いたまま、口が開いている間だけ左右 ±15° をゆっくり往復する。上下は ±5° を 1/f でゆっくり動く
// 歌い終わり: 正面へ戻り、止まったらトルクを切る

void nk_head_init(void);                                   // M5.begin の後に1回。電源を入れ、バスを開き、タスクを作る
void nk_head_sing_begin(void);                             // 歌の受け付け。トルクを入れて正面へ寄せる
void nk_head_sing_title(int64_t start_us, int64_t voiced_end_us);  // voiced_end_us が INT64_MAX なら終わりは未定
void nk_head_sing_title_end(int64_t voiced_end_us);
void nk_head_sing_count(int64_t start_us, const int32_t *onset_ms, int n);  // 各数字の発声の頭（カウントの頭から）
void nk_head_sing_song(int64_t start_us);
// カウントの後に上を向いて止まった時刻。まだなら 0、首が無い（初期化に失敗・首の設定が切）なら -1
int64_t nk_head_sing_up_ready_us(void);
void nk_head_sing_end(void);                               // 歌い終わり・中断。正面へ戻す

// 頭のタッチセンサー（Si12T、DLS-097）。init は M5.begin の後に1回。センサーが応えなければ false。
// poll はメインのループから呼び、触れていない状態から触れた瞬間だけ true を返す
bool nk_head_touch_init(void);
bool nk_head_touch_poll(void);

#ifdef __cplusplus
}
#endif

#endif  // CONFIG_NK_BOARD_STACKCHAN

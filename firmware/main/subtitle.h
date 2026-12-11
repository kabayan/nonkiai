#pragma once
// DLS-093: 字幕。話している文を画面の下に 1 行で出し、話している位置に合わせて替える（StackChan の 320×240）。DLS-095: 歌の歌詞も出す。
// 発話と歌の字幕は、それぞれ設定（nk_voice_config の sub_speech / sub_song）で切れる（切ると描かない。今出しているものも消す）。
// 状態の更新（begin / split / segment / end / lyrics_*）は声のタスク（歌の鳴り始めは再生のタスク）が呼び、描画（draw）は表示のループだけが呼ぶ（LCD を触るのは表示のループだけ）。
// 字は font 区画（partitions_stackchan.csv、U8g2 形式の日本語フォント）から読む。区画が無い・読めない機種では何もしない。
// DLS-284: StackChan のビルド（Kconfig の NK_BOARD_STACKCHAN。DLS-281）だけが持つ。nonkiai-stackchan-dev（ab4668f）の subtitle.h を写した。
// AtomS3R・EchoS3R の既定のビルドは、このファイルの中身も subtitle.cpp も入れない（宣言も CONFIG_NK_BOARD_STACKCHAN の中だけ）。

#include <stdbool.h>
#include <stdint.h>

#include "sdkconfig.h"

#if CONFIG_NK_BOARD_STACKCHAN

#ifdef __cplusplus
extern "C" {
#endif

// font 区画を貼り付けて字を使えるようにする。起動時に 1 回。使えれば true
bool nk_subtitle_init(void);

// 声のタスク: 発話の頭で文全体を渡す
void nk_subtitle_begin(const char *text);
// 声のタスク: 合成が文末（。！？）で区間に分けると決めたとき。以後、区間ごとに 1 文ずつ出す
void nk_subtitle_split(void);
// 声のタスク: 区間（分けないときは文全体）の音が start_us（esp_timer の時刻）に鳴り始め、dur_us 続く。
// 字幕はこの時刻と長さから話している位置を推し量り、1 行に入る分ずつ替える
void nk_subtitle_segment(int64_t start_us, int64_t dur_us);
// 声のタスク: 発話が終わった・止まった（歌も）。字幕を消す
void nk_subtitle_end(void);

// DLS-095: 歌の歌詞。歌う前（声のタスク）に句ごとのかなと始まりの時刻（曲の頭からの秒）・長さを渡し、歌の音が鳴り始める時刻を
// 再生のタスクが渡す。歌の音が鳴るまでは何も出さず、鳴り始めたら句ごとに替える。texts は句のかなを '\n' でつないだもの
void nk_subtitle_lyrics_begin(const char *texts, const float *t0_s, const float *dur_s, int n);
void nk_subtitle_lyrics_start(int64_t start_us);

// DLS-095: 字幕を出せるか（font 区画を貼れた）。BLE の字幕の設定（CTRL 0x35 / STATUS 0xA4）はこれが true の機種だけ
bool nk_subtitle_available(void);

// 表示のループ: 字幕の帯（画面の下）を、変わったときだけ描く。force は画面全体を塗り直した直後（帯も描き直す）
void nk_subtitle_draw(bool force);

#ifdef __cplusplus
}
#endif

#endif  // CONFIG_NK_BOARD_STACKCHAN

#pragma once
// DLS-258: 歌う曲の置き場と選び方。
//   - 本体に入っている 3 曲（firmware/data/songs。アプリに埋め込む。曲の ID 0〜2）と、設定の画面（BLE）から保存した曲（NVS 名前空間 nk_songs、最大 3 曲・1 曲 1,536 B。ID 3〜5）。
//   - 本体の曲も「消す」ことができる。曲そのものは読み取り専用のデータなので消さず、「歌わない」印（NVS の同じ名前空間のキー preset_off）を付ける。
//     印を付けた曲は「歌って」の候補にならず、選んで歌わせることもできない。「戻す」で印を外す。印は電源を切っても、アプリを書き直しても残る。
//     歌える曲（印の無い本体の曲 ＋ 歌える保存した曲）が 1 曲だけのとき、その曲は消せない（「歌って」で歌う曲が無くならないように）。
//   - 起動語の「歌って」: nk_song_sing_random が、歌える曲の中から前に歌った曲以外を 1 曲選び、歌の領域（voice_player_song_*）へ移して歌わせる。
//   - 画面（BLE CTRL 0x2C〜0x34）: 曲を「ためる場所」に 1 行ずつ足して、試しに歌う・保存する。一覧の曲を選んで歌う・消す・戻す。ためる場所は歌の領域とは別なので、
//     「歌って」が曲を替えても、画面でためた曲は変わらない。
// 曲の選び方・ためる場所・消す・戻す・歌うの判定・通知の形は song_core.h（ホストの試験あり）、曲の確かめは song_check.h（歌うときと同じ解析器）。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "wire_format.h"

#ifdef __cplusplus
extern "C" {
#endif

// BLE の命令の結果（STATUS [0xA2] の中身。形は wire_format.h）。reason = NK_SONG_OK か NK_SONG_ERR_*。
typedef struct {
    uint8_t reason;
    uint16_t line;                           // 読めなかった行（無ければ 0）
    uint16_t bytes;                          // 命令の後のためた曲の大きさ
    char message[NK_SONG_MESSAGE_BYTES];     // 解析器の理由（BAD_SONG のときだけ。ほかは空）
} nk_song_result_t;

// 一覧の曲 1 曲ぶん（STATUS [0xA3] の 1 件）
typedef struct {
    uint8_t id;                              // 曲の番号。0〜2 = 本体の曲、3〜5 = 保存した曲の番号 1〜3（song_core.h の ID と同じ）
    uint8_t flags;                           // NK_SONG_ITEM_DELETED（消してある本体の曲）| NK_SONG_ITEM_UNREADABLE（読めない保存した曲）
    uint16_t bytes;                          // 曲の大きさ（本体の曲はアプリに入っているテキストの大きさ）
    char title[NK_SONG_TITLE_BYTES];         // title= の値（無ければ空）
} nk_song_info_t;

// 起動時に 1 回（nvs_flash_init の後）。NVS の保存した曲と「歌わない」印を読み、歌える曲か（解析器で読めるか）と曲名を覚える。もう一度呼ぶと、覚えた状態を捨てて NVS から読み直す（再起動と同じ）。
esp_err_t nk_song_store_init(void);

// 「歌って」: 歌える曲（印の無い本体の曲と、読める保存した曲）から、前に歌った曲以外を 1 曲選んで歌わせる（聞き取りの持ち主は先に手放しておくこと）。
// 受け付けたら true（相づち・曲名・「3、2、1。」は曲を歌う側が言う）。歌い出せないとき（声が使えない・歌っている最中・曲を読めない・歌える曲が無い）は false。
bool nk_song_sing_random(void);
// DLS-314: 歌える曲はあるのに、声の言語の曲が 1 曲も無い（英語の声で日本語の曲しか無いなど）。「歌って」で歌えなかったときの返事を選ぶのに使う。
bool nk_song_voice_language_missing(void);

// 画面（BLE）の命令。どれも、結果を result に書く（reason = NK_SONG_OK なら成功）。
void nk_song_clear(nk_song_result_t *result);                               // ためた曲を空にする
void nk_song_add(const uint8_t *line, size_t n, nk_song_result_t *result);  // ためた曲に 1 行足す（1..NK_SONG_LINE_MAX B）
void nk_song_try(nk_song_result_t *result);                                 // ためた曲を確かめ、読めれば歌う（保存しない）
void nk_song_stop(nk_song_result_t *result);                                // 歌っていれば止める
void nk_song_save(nk_song_result_t *result);                                // ためた曲を確かめ、読めれば NVS の空いている番号へ保存する
// 一覧の曲を選んで歌う（id は 0..NK_SONG_ID_COUNT-1）。ためた曲は変えない。印の付いた本体の曲・空の番号は NO_SUCH、読めない保存した曲は BAD_SONG。歌い出したら、その曲を「前に歌った曲」にする。
void nk_song_play(uint8_t id, nk_song_result_t *result);
// 消す。id 0..2（本体の曲）は「歌わない」印を NVS に保存する。id 3..5（保存した曲）は NVS から消す（番号は詰めない）。歌える最後の 1 曲は LAST_SONG で断る。
void nk_song_delete(uint8_t id, nk_song_result_t *result);
// 戻す。印の付いた本体の曲の印を外す（NVS に保存）。それ以外は NO_SUCH。
void nk_song_restore(uint8_t id, nk_song_result_t *result);

// 曲の一覧を id の昇順（本体の 3 曲、保存した曲の順）に out へ書く（cap 件まで）。書いた件数を返す（cap を NK_SONG_ID_COUNT 以上にすれば全部。置き場が使えないときは 0）。
size_t nk_song_list(nk_song_info_t *out, size_t cap);

// シリアルの nvs: NVS の使用量と、本体の曲の印・保存した曲の数・大きさ・曲名をログへ出す。
void nk_song_log_nvs(void);

#ifdef __cplusplus
}
#endif

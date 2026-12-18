#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "device_weather.h"

#ifdef __cplusplus
extern "C" {
#endif

// NimBLE peripheral を起動する。IMU / M5Unified の初期化より先に呼ぶこと
// (notif DLS-190: BLE controller は内部 DRAM の連続ブロックを要求する)。
esp_err_t nk_ble_init(void);

// 接続済み かつ STREAM characteristic の notify が購読されている
bool nk_ble_stream_ready(void);

// notify 送出。送れなかったら false (呼び手は捨てて dropped を数える)
bool nk_ble_notify_stream(const uint8_t *data, size_t len);

// ネゴ済み MTU から 1 パケットに載るサンプル数を出す
uint8_t nk_ble_max_samples_per_pkt(void);

void nk_ble_notify_status_marker(uint32_t marker_id, uint32_t seq, uint32_t t_us);
void nk_ble_notify_status_state(void);
void nk_ble_notify_status_beep(uint32_t seq, uint32_t t_us, uint16_t freq_hz, uint16_t ms);
void nk_ble_notify_status_motion(uint8_t event_id, uint32_t seq, uint32_t t_us);
// Selected text for exactly this motion sequence; split to fit default ATT MTU.
void nk_ble_notify_motion_speech(uint8_t event_id, uint32_t seq, const char *text, bool accepted);
void nk_ble_notify_intent(uint8_t event_id, uint32_t seq, uint8_t intent, uint8_t reason,
                          uint8_t raw1, uint8_t raw2, float score1, float score2);
void nk_ble_notify_status_detector_state(void);
void nk_ble_notify_status_posture(void);
void nk_ble_notify_swap_nod_tilt(void);
void nk_ble_notify_listen_mode(void);
void nk_ble_notify_ir_pin(void);
// DLS-250: サーボの今の設定（nk_voice_config_get_servo_enabled。0 = 無効 / 1 = 有効）を STATUS [0xA0][enabled] で notify
void nk_ble_notify_servo(void);
// DLS-254: 瞬きに合わせて動く設定の今の値（nk_voice_config_get_servo_blink。0 = 動かない / 1 = 動く）を STATUS [0xA1][enabled] で notify（0xA0 と同じ場所で）
void nk_ble_notify_servo_blink(void);
// DLS-284（nonkiai-stackchan-dev DLS-095 の移し）: 字幕の入切の今の値を STATUS [0xA4][speech][song] で notify。宣言はどのビルドでも見えるが、定義があるのは StackChan のビルド
// （NK_BOARD_STACKCHAN）だけで、AtomS3R・EchoS3R の既定のビルドは呼ばない（字幕を出せない・font 区画から字を読めないときは、StackChan のビルドでも何も送らない）
void nk_ble_notify_subtitle(void);
// DLS-331: 聞き取りのマイクの感度の今の段を STATUS [0xA7][level] で notify。定義があるのは StackChan のビルドだけ
void nk_ble_notify_mic_gain(void);
// DLS-280: つないだ機種（nk_board_kind。NK_BOARD_*）を STATUS [0xA5][board] で notify。機種は変わらないので、STATUS の購読を始めたときだけ 1 回送る
void nk_ble_notify_board(void);
// DLS-315: 声の言語（NK_LANG_*）を STATUS [0xA6][lang] で notify。STATUS の購読を始めたとき（0xA5 の次）と、起動時に言語が決まったとき（main.cpp）に送る
void nk_ble_notify_lang(void);

// 全アクションの音声設定を STATUS characteristic 経由で 1 件ずつ順次 notify
void nk_ble_notify_all_voice_configs(void);

// DLS-021: 音量設定を STATUS characteristic で notify
void nk_ble_notify_voice_volume(uint8_t volume);
// DLS-221: 声のリミッタ・5 kHz の EQ の今の設定（nk_voice_config_get_dsp）を STATUS で notify
void nk_ble_notify_voice_dsp(void);
// DLS-223: 声の話す速さの今の値（nk_voice_config_get_rate_x100。70〜150）を STATUS で notify
void nk_ble_notify_voice_rate(void);
void nk_ble_notify_replies(void);
void nk_ble_notify_reply_editor(void);
void nk_ble_notify_ir_result(uint8_t direction, uint32_t request, int32_t err, uint32_t generation);

// 専用設定画面の名前通知。名前本体は ATT payload に収まるよう分割する。
void nk_ble_notify_name(void);
void nk_ble_notify_name_result(uint8_t operation, int32_t err);
void nk_ble_notify_time_result(int32_t err);
void nk_ble_notify_weather_result(int32_t err, const nk_weather_forecast_t *forecast);
void nk_ble_notify_weather_state(void);

// DLS-258: 歌の命令（CTRL 0x2C〜0x34）の結果を STATUS [0xA2] で通知する。op は NK_SONG_OP_*。形は wire_format.h。
void nk_ble_notify_song_result(uint8_t op, uint8_t reason, uint16_t line, uint16_t bytes, const char *message);
// DLS-258: 曲の一覧（本体の 3 曲と足した曲）を STATUS [0xA3] で 1 件ずつ通知する（曲の置き場が使えないときは [0xA3][0][0] を 1 件）。
void nk_ble_notify_song_list(void);

#ifdef __cplusplus
}
#endif

void nk_ble_notify_talk_tone(void);

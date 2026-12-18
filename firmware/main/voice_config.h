#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "motion_detector.h"
#include "reply_set.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NK_VOICE_TEXT_MAX_LEN 96
#define NK_VOICE_NAME_MAX_BYTES 30
#define NK_VOICE_NAME_MAX_CHARS 10
#define NK_VOICE_NAME_MAX_LEN (NK_VOICE_NAME_MAX_BYTES + 1)

// 各アクションの設定情報構造体
typedef struct {
    nk_motion_event_t event;
    const char *key_name;       // 識別キー (例: "tap1", "nod")
    char text[NK_VOICE_TEXT_MAX_LEN]; // 発声テキスト (UTF-8 日本語ひらがな等)
} nk_action_voice_config_t;

// 音声設定モジュールの初期化 (NVS からロード、未設定なら tap1 は自己紹介)
esp_err_t nk_voice_config_init(void);

// アクションに対する発声テキストを取得。tap1 の標準自己紹介は10種から抽選。
// tap2 の標準設定は100種のトリビア全文（最大127バイト）を返す。
// rock / wakeup の標準設定はそれぞれ10種の入眠・起床メッセージから抽選。
// nod / tilt_lr / turn_lr の標準設定は各10文から直前を避けて抽選。
// IMUイベント生成タスク専用。返された文は次の呼び出し前にコピーすること。
const char *nk_voice_config_get_text(nk_motion_event_t event);

// Raw toy direction setting (0..3); empty means silent, nullptr means invalid.
const char *nk_voice_config_get_listen_reply(uint8_t intent);

// A random built-in name greeting, copied to caller storage for a listen reply.
// Uses the current name even when tap1 has custom text.
bool nk_voice_config_build_greeting(char *buffer, size_t size);

// DLS-230: 起動の発話「わたしは、<今の名前>です。どうぞよろしくね！」を呼び手のバッファに組み立てる。名前を保存していなければ
// 既定の「のんきちゃん」（nk_voice_config_get_name と同じ名前）。NK_VOICE_BOOT_SPEECH_MAX_LEN バイトあれば、名前が最長（UTF-8 30 B）でも収まる
// （voice_config.cpp が static_assert で確かめる）。引数が不正なとき・収まらないときは false を返し、buffer は空文字にする
// （切れた文を話さない。呼び手は既定の文で話す）。
#define NK_VOICE_BOOT_SPEECH_MAX_LEN 96
bool nk_voice_config_build_boot_speech(char *buffer, size_t size);

// DLS-238: 端末の画面ボタン（BtnA）の試験の発話「こんにちは、<今の名前>だよ」を呼び手のバッファに組み立てる（短押し・長押しで同じ文）。
// 名前を保存していなければ既定の「のんきちゃん」で、今までの固定の文「こんにちは、のんきちゃんだよ」と同じ。NK_VOICE_BUTTON_SPEECH_MAX_LEN
// バイトあれば、名前が最長（UTF-8 30 B）でも収まる（voice_config.cpp が static_assert で確かめる）。引数が不正なとき・収まらないときは
// false を返し、buffer は空文字にする（切れた文を話さない。呼び手は既定の文で話す）。
#define NK_VOICE_BUTTON_SPEECH_MAX_LEN 64
bool nk_voice_config_build_button_speech(char *buffer, size_t size);

// 睡眠中に何らかのアクションを検出した際の寝言を10種から抽選する。
const char *nk_voice_config_get_sleep_talk(void);

// アクションの発声テキストを更新
esp_err_t nk_voice_config_set_text(nk_motion_event_t event, const char *text);

// アクションキー名から発声テキストを更新
esp_err_t nk_voice_config_set_text_by_key(const char *key, const char *text);

// 全設定の数を取得
size_t nk_voice_config_count(void);

// インデックスで設定を取得
const nk_action_voice_config_t *nk_voice_config_get_at(size_t index);

// 現在の設定を NVS に保存
esp_err_t nk_voice_config_save(void);

// 音量だけを NVS に保存（編集中の他の設定は保存しない）
esp_err_t nk_voice_config_save_volume(void);

// NVS から再読み込み
esp_err_t nk_voice_config_load(void);

// TTS 初期化直後、定型音声の合成より前に呼ぶ。
void nk_voice_config_sync_replies(bool en, bool dictionary_kansai);
bool nk_voice_config_replies_ready(void);
uint8_t nk_voice_config_get_reply_setting(void);
uint8_t nk_voice_config_get_next_reply_set(uint8_t setting);
esp_err_t nk_voice_config_save_reply_setting(uint8_t setting);

// デフォルト設定にリセット
void nk_voice_config_reset_defaults(void);

// JSON 形式で全設定をエクスポート
// buffer に JSON 文字列 (例: {"tap1":"タップいち","tap2":"タップに",...}) を書き込む
esp_err_t nk_voice_config_to_json(char *buffer, size_t max_len);

// JSON 形式から設定をインポート
esp_err_t nk_voice_config_from_json(const char *json_str);

// DLS-021: 音量設定 (0〜255)
uint8_t nk_voice_config_get_volume(void);
void nk_voice_config_set_volume(uint8_t volume);

// DLS-221: 声のリミッタ（利得の組み替え＋リミッタ）と 5 kHz の EQ。どちらも既定は切（今までと同じ音）。
// 古い NVS（キーが無い）は既定。次の発話の頭から効く（voice_player_set_dsp）。保存は nk_voice_config_save。
#define NK_VOICE_EQ_CUT_MAX_DB 10
#define NK_VOICE_EQ_CUT_DEFAULT_DB 5
typedef struct {
    uint8_t limiter;    // 0 = 切、1 = 入
    uint8_t eq;         // 0 = 切、1 = 入
    uint8_t eq_cut_db;  // EQ で 5 kHz を削る量（dB、0〜10）。eq が切でも値は持つ
} nk_voice_dsp_config_t;
nk_voice_dsp_config_t nk_voice_config_get_dsp(void);
// 入切が 0/1 以外、削る量が 10 を超えるときは false を返して変えない。
bool nk_voice_config_set_dsp(uint8_t limiter, uint8_t eq, uint8_t eq_cut_db);

// DLS-223: 声の話す速さ（倍率 × 100）。70〜150（0.7〜1.5 倍）の 5 刻み、既定 100（1.0 倍 = 今までと同じ音）。
// 古い NVS（キーが無い）と、範囲外・刻み外の保存値は 100。次の発話の頭から効く（voice_player_apply_rate_config → nk_tts_set_rate_x100）。
// 保存は nk_voice_config_save。範囲は sanotts_embed の nk_rate.h と同じ（voice_player.cpp が static_assert で突き合わせる）。
#define NK_VOICE_RATE_MIN_X100 70
#define NK_VOICE_RATE_MAX_X100 150
#define NK_VOICE_RATE_STEP_X100 5
#define NK_VOICE_RATE_DEFAULT_X100 100
uint8_t nk_voice_config_get_rate_x100(void);
// 範囲外・5 刻みでない値は false を返して変えない。
bool nk_voice_config_set_rate_x100(uint8_t rate_x100);

uint8_t nk_voice_config_get_display_style(void);
void nk_voice_config_set_display_style(uint8_t style);

// 現在の取り付け向けに nod / tilt_lr の最終割り当てを交換する。
bool nk_voice_config_get_swap_nod_tilt(void);
void nk_voice_config_set_swap_nod_tilt(bool enabled);

// stt32 DLS-1082: 認識モード（0=ぬいぐるみ、既定 / 1=おもちゃ）。聞き取る意図の集合と IR 送信の有無を決める。
// BLE・聞き取り・sampler の各タスクから読む。範囲外の番号は set が false を返して変えない。
uint8_t nk_voice_config_get_listen_mode(void);
bool nk_voice_config_set_listen_mode(uint8_t mode);
// Shared BLE/serial mutation: save, notify and emit mode.
bool nk_voice_config_change_listen_mode(uint8_t mode);

// IR destination: 0=built-in GPIO47 (default), 1=Grove GPIO2.
// DLS-250: 1（Grove GPIO2）はサーボ（下）と同じピンなので、サーボが有効の間は set が false を返して変えない（change も同じ。今の値を通知する）。
uint8_t nk_voice_config_get_ir_pin(void);
bool nk_voice_config_set_ir_pin(uint8_t pin);
bool nk_voice_config_change_ir_pin(uint8_t pin);

// DLS-250: サーボ（Grove 黄線 GPIO2 の SG90）。0 = 無効（既定。GPIO2 に何も出さない）/ 1 = 有効（起動時に初期位置 65° へ動き、話している間だけ往復し、
// 話し終えたらその場で止まる。何もしていないときは顔の瞬きと同じ時に今の角度から 8° 動いて止まる。DLS-251）。
// NVS のキーは servo_en。外付け IR（ir_pin=1）と同じ GPIO2 を使うので排他: ir_pin=1 のとき 1 にする要求は set が false を返して変えない。
// 範囲外（0 / 1 以外）も false。NVS に両方が立っていたら、読み込みでサーボを無効にする（外付け IR の選択を優先する）。
// DLS-284（nonkiai-stackchan-dev DLS-084）: StackChan のビルド（CONFIG_NK_BOARD_STACKCHAN）は、同じスイッチ（CTRL 0x29 / STATUS 0xA0）を首（stackchan_head.cpp）の入り切りに使う。
// SG90 の PWM は出さず（GPIO2 は StackChan の Port A の SDA）、NVS のキーは head_en（SG90 の時代に残る servo_en = 0 を引き継がない）、キーが無いときは 1（首を動かす）。
uint8_t nk_voice_config_get_servo_enabled(void);
bool nk_voice_config_set_servo_enabled(uint8_t enabled);
// 共有の変更（BLE の CTRL 0x29）: 排他・範囲を見る → ハードを合わせる（nk_servo_apply_config）→ NVS に保存 → STATUS 0xA0 で通知。
// ハードか保存に失敗したら設定とハードを元に戻して false。排他で拒んだときも今の値を通知する。
bool nk_voice_config_change_servo_enabled(uint8_t enabled);

// DLS-254: 瞬きに合わせたサーボの動き（8°）の設定。0 = 動かない / 1 = 動く（既定。今までの動き）。設定の画面でキャリブレーションの間だけ止めるために置く。
// NVS のキーは servo_blink（キーが無い古い NVS と、0 / 1 でない保存値は 1）。サーボの有効・無効や外付け IR（ir_pin=1）とは独立（排他は無関係）。0 / 1 以外は set が false を返して変えない。
uint8_t nk_voice_config_get_servo_blink(void);
bool nk_voice_config_set_servo_blink(uint8_t enabled);
// 共有の変更（BLE の CTRL 0x2B）: 範囲を見る → 動きの状態へ合わせる（nk_servo_apply_blink_config。即時に効く）→ NVS に保存 → STATUS 0xA1 で通知。
// 保存に失敗したら設定と動きを元に戻して false。範囲外は何も変えず何も知らせない。
bool nk_voice_config_change_servo_blink(uint8_t enabled);

// DLS-095（nonkiai-stackchan-dev）/ DLS-284: 字幕の入切。発話（speech）と歌の歌詞（song）を別々に持つ。0 = 出さない / 1 = 出す（既定）。
// 宣言はどのビルドでも見えるが、定義があるのは StackChan のビルド（NK_BOARD_STACKCHAN）だけで、AtomS3R・EchoS3R の既定のビルドは呼ばない（定義を持たない）。
// NVS のキーは sub_speech / sub_song（キーが無い古い NVS と、0 / 1 でない保存値は 1）。0 / 1 以外は set が false を返して変えない。
uint8_t nk_voice_config_get_subtitle_speech(void);
uint8_t nk_voice_config_get_subtitle_song(void);
bool nk_voice_config_set_subtitle(uint8_t speech, uint8_t song);
// 共有の変更（BLE の CTRL 0x35）: 範囲を見る → 設定を替える（字幕は次の描画から従う）→ NVS に保存 → STATUS 0xA4 で通知。
// 保存に失敗したら元に戻して false。範囲外は何も変えず何も知らせない。
bool nk_voice_config_change_subtitle(uint8_t speech, uint8_t song);

// DLS-331: 聞き取りのマイクの感度の段（0..6、表は mic_gain.h。既定 4 = +14 dB）。定義があるのは StackChan のビルドだけ。
// NVS のキーは mic_gain（キーが無い・範囲外は既定の段）。共有の変更（BLE の CTRL 0x36）: 範囲を見る → 替える → NVS に保存 → STATUS 0xA7 で通知。
// 保存に失敗したら元に戻して false。範囲外は何も変えず何も知らせない。次にマイクを開くときから効く。
uint8_t nk_voice_config_get_mic_gain(void);
bool nk_voice_config_change_mic_gain(uint8_t level);

// ぬいぐるみの名前。名前は音声設定とは独立して NVS に保持する。
const char *nk_voice_config_get_name(void);
esp_err_t nk_voice_config_set_name(const char *name);

// 名前を自己紹介へ反映して音声設定と一緒に NVS へ保存する。
esp_err_t nk_voice_config_save_name(void);

#ifdef __cplusplus
}
#endif

int8_t nk_voice_config_get_talk_tone(void);
int nk_voice_config_talk_tone_min(void);
int nk_voice_config_talk_tone_max(void);
bool nk_voice_config_change_talk_tone(int db);

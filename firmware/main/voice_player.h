#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// DLS-222: 声の合成へ渡せる文の最大バイト数（NUL を含まない）。天気の返事（場所 48 B・気温が int8 の全域で最長 381 B）が収まる大きさで、
// listen の返事の領域 kListenReplyBytes（384）と画面へ知らせる文の上限 NK_SPEECH_TEXT_MAX_BYTES（383）に合わせる（旧 127）。
#define NK_VOICE_PLAYER_TEXT_MAX_BYTES 383

// 音声プレーヤー初期化（声の初期化とフィラーの合成。DLS-234 で LittleFS のマウントをやめた）
esp_err_t voice_player_init(void);
bool voice_player_init_finished(void);

// 日本語/英字テキスト（ひらがな最長一致）を WAV 連結で非同期発声要求
// 内部でキュー（または直列タスク）に送信
bool voice_player_say(const char *text);

// Single tracked request owned by the IMU task. Pending includes queue wait.
typedef enum { NK_SPEECH_IDLE, NK_SPEECH_PENDING, NK_SPEECH_DONE, NK_SPEECH_CANCELLED } nk_speech_status_t;
bool voice_player_say_tracked(const char *text, bool exact);
nk_speech_status_t voice_player_tracked_status(void);

// USB シリアルの `say`（DLS-159）。既存の exact 合成（play_phrase の [EXACT SYNTH]）にそのまま流し、
// フィラーの完全一致では飛ばさず必ず合成して、合成の直後に 1 行の計測ログを出す。verbose なら ids の記号列と
// 分かち書きも出す。発話中・聞き取り中・書き込み中・声が未初期化のときは受け付けず、理由を返す。
typedef enum {
    NK_SAY_OK, NK_SAY_EMPTY, NK_SAY_TOO_LONG, NK_SAY_NOT_READY, NK_SAY_LISTENING,
    NK_SAY_MODEL_WRITE, NK_SAY_BUSY, NK_SAY_QUEUE_FULL,
} nk_say_result_t;
nk_say_result_t voice_player_say_diag(const char *text, bool verbose);
const char *voice_player_say_result_text(nk_say_result_t result);

// ---- 歌（sing32 DLS-010）----
// 曲のテキスト（かな:音名:拍。nk_sing.h）を行ごとにためて、歌わせる。シリアルの song / sing が使う。
bool voice_player_song_clear(void);      // 歌っている最中は消さずに false
bool voice_player_song_append(const char *line);      // 1 行を足す（改行は中で足す）。入りきらなければ false
size_t voice_player_song_bytes(void);
// dry = true なら合成して時間とメモリをログに出すだけで、音は鳴らさない。key は全体に足す半音。
nk_say_result_t voice_player_sing(bool dry, int key);
// DLS-338: 物語（listen_messages.h の index 番目、声の言語）を「お話を始めるね」→ 間 → 題名 → 本文の順に話す。
// StackChan では題名の間は歌の前置きと同じ首の揺れ、本文の間は歌と同じ首の動き。発話中・聞き取り中・書き込み中は受け付けない
nk_say_result_t voice_player_tell_story(uint8_t index);
// 歌の命令を処理している間（相づち・前置き・数える声・歌）は true（sing32 DLS-019）
bool voice_player_is_singing(void);
// 歌っていれば止めて true。歌っていなければ何もせず false。画面ボタンとシリアルの sing stop が使う
bool voice_player_sing_stop(void);
// DLS-284（nonkiai-stackchan-dev DLS-091 の移し）: 歌・発話のどちらかが動いていれば（合成中・再生中・キューにある・追跡中の返事を待っている）止めて true。何もしていない、
// または聞き取りが音声を持っている（voice_player_stop が何もしない）ときは false。画面のタップが使う。宣言はどのビルドでも見えるが、定義があるのは StackChan のビルド
// （NK_BOARD_STACKCHAN）だけで、AtomS3R・EchoS3R の既定のビルドは呼ばない
bool voice_player_speech_stop(void);

// Exclusive ownership while the shared I2S port is used by the microphone.
// Acquisition succeeds only with no queued/dequeued/playing voice or cue.
bool voice_player_listen_acquire(void);
void voice_player_listen_release(void);
// stt32 DLS-1082: 起動語の待受用。持っている間も発話はキューに残り（拒否しない）、待受側が yield_requested か speech_waiting を
// 見て listen_release で譲る。cue も譲りを要求して有界で待つ。聞き取り（acquire）の持ち主の扱いは変えない。
bool voice_player_listen_acquire_standby(void);
bool voice_player_listen_yield_requested(void);
bool voice_player_speech_waiting(void);
// アイドル時にだけモデル書き込み用に音声入出力を占有する。
bool voice_player_model_write_acquire(void);
void voice_player_model_write_release(void);
// Atomically return ownership and enqueue the exact tracked reply.
// DLS-222: text は NK_VOICE_PLAYER_TEXT_MAX_BYTES バイトまで（天気の文が最長）。長ければ false。
bool voice_player_listen_reply(const char *text, bool allow_filler);

// Audio cues use the same short lock around their Speaker calls. A listen
// owner is allowed only through the dedicated listen cue API.
bool voice_player_audio_lock(bool listen_owner);
void voice_player_audio_unlock(void);

// 現在再生中かどうか
bool voice_player_is_playing(void);
// Playback-time PCM envelope for the LCD face (false during quiet intervals).
bool voice_player_mouth_open(void);

// 再生停止
void voice_player_stop(void);

// DLS-021: スピーカー音量設定 (0〜255。保存値の意味。NVS・BLE・画面・serial の値)
// DLS-246: ES8311 の板では、M5 の音量は 255 に固定し、音量の分は ES8311 の DAC 音量 REG32 で下げる（量子化ノイズを増やさない）。M5.Speaker の音量を
// 替える入口はこれ（とその内側の dsp_reconcile）だけ。REG32 は I2C なので、IMU を止めた場所（発話の頭と Speaker.begin の後）でしか書けず、
// 音量を上げる変更は、REG32 で下げている間（リミッタ入を含む。キュー済みの PCM が割れるためでもある）は次の発話の頭まで遅らせる。
// 下げる変更と、鎖が旧い鎖のとき（REG32 を書けない・分からない・0xFF。リミッタ切）はすぐ効く（下げる変更は M5 の音量を比例して下げる）。
// get_volume は鎖が今実現している音量（保存値の意味の 0〜255。M5 に入っている音量ではない）、pending_volume は遅らせている音量（なければ -1）。
void voice_player_set_volume(uint8_t volume);
uint8_t voice_player_get_volume(void);
int voice_player_pending_volume(void);

// DLS-221: 声のリミッタ（ES8311 の DAC 音量 REG32 を下げた分をソフトで足し、その後ろでリミッタ）と 5 kHz の EQ（ピーキング、
// 削る量は 0〜10 dB）。どちらも既定は切（今までと同じ音）。次の発話の頭から効き、発話の途中では変えない。
// limiter / eq は 0 か 1、eq_cut_db は 0〜10。範囲外は何もせず false。
bool voice_player_set_dsp(uint8_t limiter, uint8_t eq, uint8_t eq_cut_db);
// nk_voice_config の今の DSP 設定（RAM）を声に反映する（起動時・NVS の再読み込み・BLE と serial の変更の後）。
void voice_player_apply_dsp_config(void);

// DLS-223: 声の話す速さ（70〜150 = 0.7〜1.5 倍、既定 100 = 今までと同じ速さ）。nk_voice_config の今の値（RAM）を sanoTTS へ渡す
// （起動時・NVS の再読み込み・BLE と serial の変更の後）。次の発話の頭から効き、1 本の発話の中では揃う（nk_tts.c が頭で 1 回読む）。
// 起動時は voice_player_init（フィラーの合成）より前に呼ぶ。起動時にためたフィラーは作り直さないので、変更は再起動後にフィラーにも効く。
void voice_player_apply_rate_config(void);

// M5.Speaker.begin() の直後に呼ぶ（M5Unified は begin のたびに REG32 を 0xFF に戻す）。今の音量に合う値へ REG32 を書き直して読み戻し、確かめてから
// M5 の音量を 255 へ上げる（DLS-246。書けない・確かめられない間は旧い鎖: M5 の音量 = v、REG32 は 0xFF として見る）。
// ES8311 の I2C を触るので、IMU を止めて idle にしてから呼ぶこと（呼ぶ場所は voice_listen の Speaker.begin の直後と audio_cue の起動時）。
void voice_player_after_speaker_begin(void);
// DLS-246: M5.Speaker.begin() の前に呼ぶ。begin が REG32 を 0xFF に戻すので、M5 の音量 255 のまま begin すると、REG32 を書き直すまで
// 255 × 0xFF = 2.45 倍で鳴る窓ができる。begin の前に M5 の音量を今の音量 v（旧い鎖）へ戻しておく（begin の後に voice_player_after_speaker_begin が
// REG32 を書いて 255 へ戻す）。スピーカーが止まっている間か起動時に呼ぶ（音は鳴っていない）。
void voice_player_before_speaker_begin(void);
// DLS-246: M5.Speaker.end() の前に呼ぶ。end の後、M5Unified は playRaw / tone の中で（begin されていなければ）暗黙に begin し、そのとき REG32 を 0xFF へ戻す
// （voice_player_after_speaker_begin を通らない）。M5 の音量 255 のままだと 255 × 0xFF = 2.45 倍で鳴るので、end の前に M5 の音量を v（旧い鎖）へ戻し、
// 鎖を旧い鎖として記録する。end の間（スピーカーが止まっている間）に発話の頭の dsp_reconcile が走っても、旧い鎖のまま（M5 の音量は 255 へ上がらない）。
void voice_player_before_speaker_end(void);

// DLS-027: 量子化別音声再生テスト (0=16bit PCM, 1=8bit PCM, 2=4bit IMA-ADPCM, text=発話文字列(NULLで既定「うん、そうだね」))
void voice_player_play_test_quant(uint8_t quant_mode, const char *text);

// DLS-026: HTS を通さずモーラ WAV 連結のみで再生テスト
void voice_player_say_wav_only(const char *text);

#ifdef __cplusplus
}
#endif

bool voice_player_talk_acquire(void);
void voice_player_talk_restore_volume(bool speaker_open);
bool voice_player_talk_line(const int16_t *tone, size_t count, const char *text,
                            uint32_t announced_ms, bool quiet,
                            bool (*open_speaker)() = nullptr, bool (*open_mic)() = nullptr, bool filled = false);
void voice_player_talk_abort(void);
bool voice_player_talk_line_pending(void);
void voice_player_talk_log_chain(void);

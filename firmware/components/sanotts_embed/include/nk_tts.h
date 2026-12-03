#pragma once
// voice_hts_* の置き換え。sanoTTS-jp（漢字 -> ids -> ストリーム合成）を呼ぶ。
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "nk_rate.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t nk_tts_init(void);
bool nk_tts_is_ready(void);
typedef struct {
    int dec_head, g_excite, phrase_rule_sbv2, tail_pause, int8_act;
} nk_model_flags_t;
// 合成コードと同じ翻訳単位のビルド定義を返す。
nk_model_flags_t nk_tts_model_flags(void);

// 声ごとの値（DLS-157）。model 領域の末尾の記録（voice_params.h）と、k を NVS で上書きした値。
// 記録が無い・モデルの SHA-256 が合わない・壊れているときは既定（k=1 = 整形なし / vnoise=0.03 = コアの既定）。
typedef struct {
    bool from_record;   // 記録を使っている（false = 既定）
    bool k_from_nvs;    // k は NVS の保存値
    double k, center_hz, lo_hz, hi_hz, tau_ms;
    float vnoise;
} nk_tts_params_t;
nk_tts_params_t nk_tts_params(void);   // 今効いている値（排他つきで 1 回コピー）
// 起動の画面の声の識別（DLS-162）。name = 記録の NKVN の名前（記録が合ったときだけ。無ければ NULL）。
// sha8 = model の blob の SHA-256 の先頭 8 桁（記録が合えば記録の SHA-256、記録が無い・壊れている・合わないときは blob から求めた値。
// 求められなければ NULL）。画面は name があれば name、無ければ "#" + sha8、どちらも無ければ "?"。音の値には関係しない。
const char *nk_tts_model_name(void);
const char *nk_tts_model_sha8(void);
// k を変えて NVS にモデルの SHA-256 と組で保存する。範囲 0.5〜3.0。ESP_ERR_INVALID_STATE = 記録が無い / 中心が無い。
esp_err_t nk_tts_set_k(double k);
esp_err_t nk_tts_reset_k(void);            // 記録に書いた k に戻す（NVS の保存を消す）

// 話す速さ（DLS-223）。rate_x100 = 70〜150（0.7〜1.5 倍、5 刻み。既定 100 = 今までと同じ速さ。範囲と s_v の求め方は nk_rate.h）。
// 次の発話の頭から効き、1 本の発話（nk_tts_synthesize_text_stream 1 回。区間に分けても）の中では揃う。声の高さと音色は変わらない。
// 範囲外・刻み外は false を返して変えない。保存はしない（NVS の保存は呼び手の nk_voice_config が持つ）。nk_tts_init の前に呼んでよい
// （起動時のフィラーの合成より前に、保存された速さを入れるため）。どのタスクから呼んでもよい。
bool nk_tts_set_rate_x100(uint8_t rate_x100);
uint8_t nk_tts_get_rate_x100(void);

// samples は 22.05 kHz の int16 チャンク（最大 512 サンプル）。false を返すと中断。
// total_estimated_samples は文全体を 1 回で合成するときの総サンプル数。区間に分けたときは (size_t)-1。
typedef bool (*nk_tts_stream_cb_t)(const int16_t *samples, size_t sample_count,
                                   size_t total_estimated_samples, void *user_ctx);
esp_err_t nk_tts_synthesize_text_stream(const char *text, nk_tts_stream_cb_t on_samples, void *user_ctx);

// 1 回で合成できない長さの文は「。」「！」「？」で区間に分けて合成する。
// 2 つ目以降の区間の最初の pull が済んで、まだその音を on_samples に渡す前に呼ぶ（区間の間の無音を入れる場所）。
typedef void (*nk_tts_boundary_cb_t)(void *user_ctx);
void nk_tts_set_boundary_cb(nk_tts_boundary_cb_t cb);
// 境目の無音の長さ（|x| <= 500 の連続）。前の区間の末尾 / 次の区間の先頭
typedef struct { int32_t tail_samples, lead_samples; } nk_boundary_info_t;
nk_boundary_info_t nk_boundary_info(void);

// 直近の nk_tts_synthesize_text_stream 1 本（= 1 発話）の計測（シリアルの `say` のログ用。DLS-159）。
// 数え方: nk_tts.c の「発話ごとの計測」のコメント（sanoTTS-jp-2 の main.c の synth_once と同じ）。
typedef struct {
    int route;                 // nonki_g2p_classify の分類: 0 = かな / 1 = 辞書 / 2 = 拒否（G2P 自体は常に辞書経路）
    int g2p_status;            // 最後の G2P の nonki_kanji_status（0 = OK）
    char g2p_status_text[40];
    int tokens;                // 最後の G2P の形態素数
    int ids;                   // 合成した ids の合計（区間に分けたときは区間の和）
    int segments;              // 合成した区間の数
    uint32_t g2p_us;           // G2P の時間の合計（1 回で合成できず分割したときは、分割前の試行を含む）
    uint32_t init_us;          // nonki_stream_init の時間の合計
    uint32_t pull_us;          // nonki_stream_pull_ptr の時間の合計
    uint32_t first_pull_us;    // 各区間の初回 pull の合計（warmup を含む）
    int pulls, over_budget;    // pull の回数 / 予算超過（dt > その pull の音声長）の回数
    int full_pulls;            // 満チャンク（n == NONKI_CHUNK）で各区間の初回でない pull の回数（控えの範囲）
    uint32_t full_med_us, full_mean_us;   // その中央値 / 平均
    uint32_t chunk_us;         // 満チャンク 1 個の音声長
    int pull_logged;           // 控えた pull の数（上限 256。超えた分は中央値に入らない）
    uint32_t samples;          // 合成した PCM のサンプル数（22,050 Hz）
} nk_utt_stats_t;
nk_utt_stats_t nk_tts_last_stats(void);
// true の間、合成の前に ids の記号列と辞書経路の分かち書きをログに出す（`say -v`）。nk_voice タスクの中で切り替える。
void nk_tts_set_verbose(bool on);

typedef void (*nk_tts_ready_cb_t)(void);
void nk_tts_set_ready_callback(nk_tts_ready_cb_t cb);
// 起動の段階を知らせる（label, 進み具合 0〜100 %）。nk_tts_init の中から呼ぶ
typedef void (*nk_tts_progress_cb_t)(const char *label, int pct);
void nk_tts_set_progress_cb(nk_tts_progress_cb_t cb);

// ---- 歌（sing32 DLS-010）-------------------------------------------------------------------------------------
// 曲のテキスト（かな:音名:拍。nk_sing.h）を全曲ぶん合成して、PSRAM に確保した 22.05 kHz の int16 に入れて返す。
// key は全体に足す半音（声の高さに合わせる移調）。*pcm は呼び出し側が heap_caps_free で返す。
// should_abort が true を返したら句の境で止めて ESP_ERR_INVALID_STATE を返す（NULL 可）。
// ふつうの発話と同じ arena を使うので、発話・聞き取りと同時には呼ばない（nk_voice のタスクから呼ぶ）。
typedef struct {
    int phrases, units;          // 句の数・音（モーラ）の数
    uint32_t audio_ms;           // 曲の長さ
    uint32_t synth_ms;           // 合成に掛かった時間（init + pull の合計）
    uint32_t worst_x1000;        // 句ごとの（合成の時間 / その句の音の長さ）の最大 × 1000
    uint32_t pcm_bytes;          // 全曲の PCM の大きさ
    uint32_t psram_free_before;  // 合成の前の PSRAM の空き
    char error[96];              // 失敗の理由（成功なら空）
} nk_sing_report_t;
// on_ready（NULL 可）: 句を 1 つ合成して全曲のバッファに足すたびに呼ぶ。pcm[0..ready) はもう変わらないので、鳴らしてよい。
// start_at_us（esp_timer の時刻）は、そこから鳴らし始めれば、残りの句の合成が再生に追い越されない見込みの時刻
// （最初の句の実測の速さに 1.25 倍の余裕を掛けて見積もる）。pcm は関数が戻った後も、呼び出し側が返すまで有効。
typedef void (*nk_sing_ready_cb_t)(void *ctx, const int16_t *pcm, size_t total, size_t ready, int64_t start_at_us);
esp_err_t nk_tts_sing_render(const char *score, int key, int16_t **pcm, size_t *n_samples,
                             bool (*should_abort)(void), nk_sing_report_t *report,
                             nk_sing_ready_cb_t on_ready, void *ready_ctx);
// 曲のテキストの title= の行（曲名）を out に写す。無ければ false
bool nk_tts_sing_title(const char *score, char *out, size_t out_n);

#ifdef __cplusplus
}
#endif

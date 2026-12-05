// voice_hts_* の置き換えの最小つなぎ。参考: sanoTTS-jp-2/esp32/main/main.c の synth_once / speak_kanji / tts_task
#include "nk_tts.h"
#include "nk_digits.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "nonkitts.h"
#include "nonkitts_stream.h"
#include "nonki_dict.h"
#include "nonki_dualcore.h"
#include "nonki_kanji.h"
#include "nonki_model.h"
#include "nonki_pcm.h"
#include "mora_f0.h"      // DLS-247: 予測器の作業領域・文の情報の列・採る形の判定（nonki_mora_f0_*）
#include "pred_feats.h"   // DLS-247: NONKI_PF_NCOL・nonki_pf_vocab
#include "nk_model_copy.h"
#include "nk_blob_size.h"
#include "nk_flags_check.h"
#include "nk_vocab.h"
#include "g2p.h"
#include "voice_params.h"
#include "nk_sing.h"      // sing32 DLS-010: 歌（曲のテキストの解釈・長さと高さの計画・音量の補正）
#include "openjtalk/text2mecab.h"   // log_verbose（say -v の分かち書き）が、ids の経路（nonki_kanji.c）と同じ text2mecab（半角 ASCII → 全角）を通す

static const char *TAG = "nk_tts";

#ifndef NONKI_ARENA_BYTES
#error "NONKI_ARENA_BYTES must be defined"
#endif
#ifndef NONKI_S_V
#define NONKI_S_V 1.2187f
#endif

// アプリ記述の直後に残す USB 書き込み器用の目印。無効な未定義フラグは 0 とする。
#ifndef NONKI_G_EXCITE
#define NONKI_G_EXCITE 0
#endif
#ifndef NONKI_PHRASE_RULE_SBV2
#define NONKI_PHRASE_RULE_SBV2 0
#endif
#ifndef NONKI_TAIL_PAUSE
#define NONKI_TAIL_PAUSE 0
#endif
#ifndef NONKI_INT8_ACT
#define NONKI_INT8_ACT 0
#endif
#define NK_FLAGS_TEXT_(v) #v
#define NK_FLAGS_TEXT(v) NK_FLAGS_TEXT_(v)
__attribute__((section(".rodata_custom_desc"), used))
const char nk_app_model_flags[] = "NKFLAGS1" NK_FLAGS_TEXT(NONKI_DEC_HEAD) ","
    NK_FLAGS_TEXT(NONKI_G_EXCITE) "," NK_FLAGS_TEXT(NONKI_PHRASE_RULE_SBV2) ","
    NK_FLAGS_TEXT(NONKI_TAIL_PAUSE) "," NK_FLAGS_TEXT(NONKI_INT8_ACT);
_Static_assert(sizeof(nk_app_model_flags) <= 64, "フラグの目印が長すぎます");

#define NK_MAX_IDS 350   // 1 回で合成できる ids の上限。超えると。で分割する
#define NK_IDS_CAP (2 * 128 + 3)
#define NK_OUT_SAMPLES 512
#define NK_SEG_BYTES 512  // 分割した 1 区間の UTF-8 の上限（NUL を含む）

static uint8_t *g_arena;   // PSRAM（起動時に確保。16 B 境界）
static int32_t g_ids[NK_IDS_CAP];
static nonki_weights g_w;
static jdict_t g_dict, g_udict;
static bool g_ready, g_udict_ok;
// 漢字 G2P のオプション（sanoTTS-jp-2 の DLS-347）。重みの語彙（埋め込みの行数）が 57 を超える案 c の重み（v5）
// だけ、fy を id 57 で出し、カタカナ語を 1 句・尾高にする。57 行の重み（v2-excite など）は 0 = nonki_kanji_to_ids_ex
// と同じ ids。nonki_weights_vocab はテンソルを 2 回引くので、区間ごとには呼ばず、重みを開いた後（nk_tts_init）
// に 1 回だけ決めて持つ。重みを開き直す経路は無い（g_w は init でだけ開く）ので、g_w と食い違わない。
static unsigned g_kanji_opts;
// DLS-247（nonkiTTS-dev の DLS-474 / DLS-477）: 予測器が「採る形」（残差ブロック 3 段 + 両方向 GRU。pf の声。blob に pred.gru.f.wh が在る）のとき、
// 漢字 G2P は ids と一緒に、記号ごとの文の情報の列（NONKI_PF_NCOL 個ずつ。pred_feats.h）を作り、合成の前に予測器へ渡す。渡さないと止まらずに
// 「列なし（全部 0）」で走り、学習と違う入力になる。置き場は PSRAM（arena の外。G2P は arena を作業領域に使う）。
// g_pf_n = いま g_ids に対応する列の ids の数（0 = 列なし）。g_pred_gru と g_pf_vocab は、重みを開いた後に 1 回だけ決める（g_kanji_opts と同じ。重みを開き直す経路は無い）。
static uint8_t *g_pf;
static int32_t g_pf_n;
static int g_pf_ok;          // 直前の G2P の結果: 1 = 列が付いた / 0 = 辞書の語のモーラの数が ids のモーラの数と合わず全部 0（say -v の表示用）
static bool g_pred_gru;
static nonki_pf_vocab g_pf_vocab;
static nk_tts_ready_cb_t g_ready_cb;

static nk_tts_progress_cb_t g_progress_cb;
#define PROGRESS(label, pct) do { if (g_progress_cb) g_progress_cb((label), (pct)); } while (0)

// ---- 声ごとの値（DLS-157）--------------------------------------------------------------------------------
// model 領域の末尾 4 KB セクタの記録（voice_params.h）を起動時に 1 回読む。記録のモデル SHA-256 が、いま PSRAM に
// 写したモデルの SHA-256 と一致するときだけ使う（違えば既定 = k=1 / vnoise はコアの既定）。k は NVS の
// 保存値（モデルの SHA-256 と組）で上書きできる。値は 1 つの構造体に持ち、portMUX で 1 回コピーしてから使う。
#define NVS_NS "nk_voice"
#define NVS_KEY_K "f0k"
static nk_tts_params_t g_params = { .k = 1.0, .tau_ms = NK_VP_DEFAULT_TAU_MS, .vnoise = NK_VP_DEFAULT_VNOISE };
static double g_record_k = 1.0;      // 記録に書いてあった k（reset 用）
static char g_model_name[32];
static char g_model_sha8[9];
const char *nk_tts_model_name(void) { return g_model_name[0] ? g_model_name : NULL; }
const char *nk_tts_model_sha8(void) { return g_model_sha8[0] ? g_model_sha8 : NULL; }
static uint8_t g_model_sha[32];      // 記録と一致したモデルの SHA-256（from_record のとき有効）
static portMUX_TYPE g_params_mux = portMUX_INITIALIZER_UNLOCKED;

nk_tts_params_t nk_tts_params(void) {
    nk_tts_params_t p;
    portENTER_CRITICAL(&g_params_mux);
    p = g_params;
    portEXIT_CRITICAL(&g_params_mux);
    return p;
}

static void params_log(const char *when) {
    const nk_tts_params_t p = nk_tts_params();
    if (!p.from_record) {
        ESP_LOGI(TAG, "声の値 %s: 既定（k=1 整形なし / vnoise=%.2f = コアの既定）", when, (double)p.vnoise);
        return;
    }
    ESP_LOGI(TAG, "声の値 %s: 記録を使う k=%.4f（%s）中心 %.4f Hz / 範囲 [%.4f, %.4f] Hz / τ %.1f ms / vnoise %.4f", when,
             p.k, p.k_from_nvs ? "NVS の保存値" : "記録の値", p.center_hz, p.lo_hz, p.hi_hz, p.tau_ms, (double)p.vnoise);
}

static bool nvs_k_get(double *k) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t buf[40];
    size_t n = sizeof buf;
    bool ok = nvs_get_blob(h, NVS_KEY_K, buf, &n) == ESP_OK && n == sizeof buf && memcmp(buf, g_model_sha, 32) == 0;
    if (ok) *k = nk_vp_getd(buf + 32);
    nvs_close(h);
    return ok;
}

static void sha8_hex(const uint8_t *sha, char *out /* 9 B */) {
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 4; ++i) {
        out[2*i] = hex[sha[i] >> 4];
        out[2*i+1] = hex[sha[i] & 15];
    }
    out[8] = 0;
}

// 記録が無い・壊れている・今のモデルと合わないとき、起動の画面と [BOOT] voice の行に出す声の識別（SHA-256 の先頭 8 桁。DLS-162）を、
// model の blob そのものから求める。blob の大きさは SAAN の表から（nk_blob_bytes）。⚠️ 識別を出すだけで、音の値（g_params。記録が
// 無いときは既定のまま）と、NVS の k と組にする g_model_sha（記録が合ったときだけ）には使わない。計算の時間はログに出す。
static void model_sha8_from_blob(const uint8_t *img, size_t part) {
    const size_t blob = nk_blob_bytes(img, part - NK_VP_SECTOR_BYTES);
    if (blob == 0) { ESP_LOGW(TAG, "声の識別: model の blob の大きさを表から求められない。SHA-256 の先頭 8 桁は出さない"); return; }
    uint8_t sha[32];
    const int64_t t0 = esp_timer_get_time();
    if (mbedtls_sha256(img, blob, sha, 0) != 0) { ESP_LOGE(TAG, "声の識別: SHA-256 を計算できない"); return; }
    const int64_t us = esp_timer_get_time() - t0;
    sha8_hex(sha, g_model_sha8);
    ESP_LOGI(TAG, "声の識別: 記録が使えないので、model の blob（%u B）の SHA-256 の先頭 8 桁 %s を出す（計算 %.1f ms）",
             (unsigned)blob, g_model_sha8, (double)us / 1000.0);
}

// params_from_record の結果
enum { PARAMS_RECORD = 0,   // 記録が合って、声の値と名前・SHA-256 の先頭 8 桁を記録から決めた
       PARAMS_NO_RECORD,    // 記録が無い・壊れている・範囲外・今のモデルと違う。既定の値のまま（識別は blob から）
       PARAMS_SHA_FAILED }; // SHA-256 を計算できなかった。既定の値のまま（識別も出さない）

static int params_from_record(const uint8_t *img, size_t part) {
    uint32_t mbytes = 0;
    uint8_t sha[32];
    nk_voice_values_t v;
    if (!nk_vp_decode(img + part - NK_VP_SECTOR_BYTES, &mbytes, sha, &v)) { params_log("起動（記録なし or 壊れている）"); return PARAMS_NO_RECORD; }
    if (mbytes == 0 || mbytes > part - NK_VP_SECTOR_BYTES) { ESP_LOGW(TAG, "声の値: 記録のモデルの大きさ %u B が範囲外。既定", (unsigned)mbytes); return PARAMS_NO_RECORD; }
    uint8_t actual[32];
    if (mbedtls_sha256(img, mbytes, actual, 0) != 0) { ESP_LOGE(TAG, "声の値: SHA-256 を計算できない。既定"); return PARAMS_SHA_FAILED; }
    if (memcmp(actual, sha, 32) != 0) { ESP_LOGW(TAG, "声の値: 記録のモデル SHA-256 がいまのモデルと違う。既定（記録は古い）"); return PARAMS_NO_RECORD; }
    memcpy(g_model_sha, sha, 32);
    sha8_hex(sha, g_model_sha8);
    nk_vn_decode(img + part - NK_VP_SECTOR_BYTES + NK_VP_RECORD_BYTES, g_model_name);
    nk_tts_params_t p = { .from_record = true, .k = v.k, .center_hz = v.center_hz, .lo_hz = v.lo_hz,
                              .hi_hz = v.hi_hz, .tau_ms = v.tau_ms, .vnoise = v.vnoise };
    g_record_k = v.k;
    double nk = 0.0;
    if (v.center_hz > 0.0 && nvs_k_get(&nk)) {
        if (nk >= NK_VP_K_MIN && nk <= NK_VP_K_MAX) { p.k = nk; p.k_from_nvs = true; }
        else ESP_LOGW(TAG, "声の値: NVS の k=%.3f は範囲外。記録の値を使う", nk);
    }
    portENTER_CRITICAL(&g_params_mux);
    g_params = p;
    portEXIT_CRITICAL(&g_params_mux);
    params_log("起動");
    return PARAMS_RECORD;
}

static void params_load(void) {
    g_model_name[0] = g_model_sha8[0] = 0;
    size_t part = 0;
    const uint8_t *img = (const uint8_t *)nk_model_image(&part);
    if (!img || part <= NK_VP_SECTOR_BYTES) { ESP_LOGW(TAG, "声の値: model の写しが無い。既定"); return; }
    if (params_from_record(img, part) == PARAMS_NO_RECORD) model_sha8_from_blob(img, part);
}

static esp_err_t nvs_k_store(const double *k /* NULL = 消す */) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    if (k) {
        uint8_t buf[40];
        memcpy(buf, g_model_sha, 32);
        nk_vp_putd(buf + 32, *k);
        e = nvs_set_blob(h, NVS_KEY_K, buf, sizeof buf);
    } else {
        e = nvs_erase_key(h, NVS_KEY_K);
        if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
    }
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

esp_err_t nk_tts_set_k(double k) {
    if (!(k >= NK_VP_K_MIN && k <= NK_VP_K_MAX)) return ESP_ERR_INVALID_ARG;
    k = (double)(long)(k * 1000.0 + 0.5) / 1000.0;
    nk_tts_params_t p = nk_tts_params();
    if (!p.from_record || !(p.center_hz > 0.0)) return ESP_ERR_INVALID_STATE;   // 中心が無い声は k を変えても効かない
    const esp_err_t e = nvs_k_store(&k);
    if (e != ESP_OK) return e;
    portENTER_CRITICAL(&g_params_mux);
    g_params.k = k;
    g_params.k_from_nvs = true;
    portEXIT_CRITICAL(&g_params_mux);
    params_log("k を変更");
    return ESP_OK;
}

esp_err_t nk_tts_reset_k(void) {
    if (!nk_tts_params().from_record) return ESP_ERR_INVALID_STATE;
    const esp_err_t e = nvs_k_store(NULL);
    if (e != ESP_OK) return e;
    portENTER_CRITICAL(&g_params_mux);
    g_params.k = g_record_k;
    g_params.k_from_nvs = false;
    portEXIT_CRITICAL(&g_params_mux);
    params_log("k を記録の値に戻した");
    return ESP_OK;
}

// 区間の nonki_stream_init 直後に呼ぶ（コアは init で既定に戻す）。記録が無ければ何もしない = 今までと同じ。
static void params_apply(nonki_stream *st, const nk_tts_params_t *p) {
    if (!p->from_record) return;
    const nonki_f0shape f = { p->k, p->center_hz, p->lo_hz, p->hi_hz, p->tau_ms };
    nonki_status r = nonki_stream_set_f0shape(st, &f);
    if (r != NONKI_OK) ESP_LOGE(TAG, "F0 整形の設定に失敗: %s（整形なしで続ける）", nonki_strerror(r));
    r = nonki_stream_set_vnoise(st, p->vnoise);
    if (r != NONKI_OK) ESP_LOGE(TAG, "vnoise の設定に失敗: %s（既定で続ける）", nonki_strerror(r));
}

// ---- 話す速さ（DLS-223）------------------------------------------------------------------------------------
// 範囲と s_v の求め方は nk_rate.h。値は 1 バイトの atomic（BLE・serial のタスクが書き、nk_voice の合成が読む）。
// 声ごとの値（g_params）とは別の持ち物: 速さは声でなく聞き手の好みなので、モデルの SHA-256 と組にせず、保存も呼び手（nk_voice_config）が持つ。
// 合成は発話の頭（synthesize_normalized）で 1 回だけ読み、区間ごとには読み直さない。
static _Atomic uint8_t g_rate_x100 = NK_RATE_DEFAULT_X100;

bool nk_tts_set_rate_x100(uint8_t rate_x100) {
    if (!nk_rate_x100_valid(rate_x100)) return false;
    atomic_store(&g_rate_x100, rate_x100);
    return true;
}

uint8_t nk_tts_get_rate_x100(void) { return atomic_load(&g_rate_x100); }

// 重みの語彙とアプリのフラグ（NONKI_PHRASE_RULE_SBV2 / NONKI_TAIL_PAUSE / NONKI_S_V）の組を照らす（規則は nk_flags_check.h）。
// 区画表が古い端末にアプリだけ（または声だけ）を書くと食い違う。重みの検査には掛からず声だけが黙って変わるので、
// 起動のログで知らせる。止めはしない（声が出ないよりはよい）。
static void flags_check_log(int vocab) {
    const nk_flags_verdict_t v = nk_flags_check(vocab, NONKI_PHRASE_RULE_SBV2, NONKI_TAIL_PAUSE, (float)NONKI_S_V);
    const char *family = v.v5_family ? "案 c = v5" : "v2-excite の系統";
    if (v.ok) {
        ESP_LOGI(TAG, "声とアプリのフラグの照合: 食い違い無し（重みの語彙 %d 行 = %s / NONKI_PHRASE_RULE_SBV2=%d NONKI_TAIL_PAUSE=%d NONKI_S_V=%.4f）",
                 vocab, family, (int)NONKI_PHRASE_RULE_SBV2, (int)NONKI_TAIL_PAUSE, (double)NONKI_S_V);
        return;
    }
    ESP_LOGE(TAG, "声とアプリのフラグが食い違っている（%s%s%s）: 重みの語彙 %d 行（%s）には NONKI_PHRASE_RULE_SBV2=%d / NONKI_TAIL_PAUSE=%d / "
             "NONKI_S_V=%.2f が要るが、このアプリは %d / %d / %.4f。重みの検査には掛からず、止まらずに ids の作り方・話す速さ・間の取り方が学習と違う声になる",
             (v.wrong & NK_FLAGS_WRONG_PHRASE) ? "PHRASE " : "", (v.wrong & NK_FLAGS_WRONG_TAIL) ? "TAIL " : "",
             (v.wrong & NK_FLAGS_WRONG_S_V) ? "S_V" : "", vocab, family, v.want_phrase, v.want_tail, (double)v.want_s_v,
             (int)NONKI_PHRASE_RULE_SBV2, (int)NONKI_TAIL_PAUSE, (double)NONKI_S_V);
    ESP_LOGE(TAG, "直し方: 全体を書き直す（idf.py -p <port> flash。区画表・アプリ・声を同じビルドで書く）か、このアプリに合う声を model に書く"
             "（v5 の声には PHRASE=0 / TAIL=0 / S_V=1.04f のアプリ、v2-excite の声には 1 / 1 / 1.0f のアプリ）。区画表が古い端末にアプリだけ（app-flash）"
             "または声だけを書くと起きる");
}

esp_err_t nk_tts_init(void) {
#if NONKI_DUALCORE
    if (!nonki_dualcore_start()) return ESP_FAIL;
#endif
#if defined(NONKI_HEAD_EXT) && NONKI_HEAD_EXT
    {
        const size_t hb = nonki_stream_head_ext_bytes();
        float *hbuf = (float *)heap_caps_aligned_alloc(16, hb, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!hbuf) return ESP_ERR_NO_MEM;
        nonki_stream_set_head_ext(hbuf, hb);
    }
#endif
    g_arena = (uint8_t *)heap_caps_aligned_alloc(16, NONKI_ARENA_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_arena) { ESP_LOGE(TAG, "arena %d B を PSRAM に確保できない", (int)NONKI_ARENA_BYTES); return ESP_ERR_NO_MEM; }
    ESP_LOGI(TAG, "arena %d B を PSRAM (%p) に確保", (int)NONKI_ARENA_BYTES, (void *)g_arena);
    // DLS-247: 採る形の予測器の作業領域（nonkiTTS-dev の DLS-477）。文の頭で 1 回使うだけなので、合成の arena（NONKI_ARENA_BYTES。変えない）は
    // 大きくせず、PSRAM に別に取って渡す。渡さない・取れないときの予測器は arena から取り、最長入力（NK_MAX_IDS = 350 記号）では 288,224 B 要って
    // 足りない（短い文は喋れるが、長い文だけ nonki_stream_init が NONKI_ERR_ARENA で止まる）。採る形でない重みは使わない（取っても害は無い）。
    {
        const size_t pn = nonki_mora_f0_scratch_bytes(NK_MAX_IDS, 1);
        void *ps = heap_caps_aligned_alloc(16, pn, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (ps) {
            nonki_mora_f0_set_scratch(ps, pn);
            ESP_LOGI(TAG, "予測器の作業領域 %u B を PSRAM (%p) に確保", (unsigned)pn, ps);
        } else {
            ESP_LOGE(TAG, "予測器の作業領域 %u B を PSRAM に確保できない。arena から取るので、長い文は NONKI_ERR_ARENA で合成できない", (unsigned)pn);
        }
    }
    g_pf = (uint8_t *)heap_caps_malloc((size_t)NK_IDS_CAP * NONKI_PF_NCOL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_pf) ESP_LOGE(TAG, "文の情報の列の置き場 %d B を PSRAM に確保できない。列なしで喋る（pf の声は学習と違う入力になる）", (int)(NK_IDS_CAP * NONKI_PF_NCOL));
    if (!nonki_model_open(&g_w)) return ESP_FAIL;
    {
        const int vocab = nonki_weights_vocab(&g_w);
        g_kanji_opts = nonki_kanji_opts_for_vocab(vocab);
        ESP_LOGI(TAG, "重みの語彙 %d 行 → 漢字 G2P の opts=%u（0 = nonki_kanji_to_ids_ex と同じ / 3 = fy を id 57・カタカナ語を 1 句尾高）",
                 vocab, g_kanji_opts);
        flags_check_log(vocab);
        g_pred_gru = nonki_mora_f0_gru(&g_w) != 0;
        const int nvocab = g_pred_gru ? nonki_mora_f0_vocab(&g_w, &g_pf_vocab) : 0;
        ESP_LOGI(TAG, "予測器の形: %s / 文の情報の列 %s / 文字列の語彙 %d 本（pos・cform・chain）",
                 g_pred_gru ? "採る形（残差ブロック 3 段 + 両方向 GRU。pf の声）" : "従来（pf 前の声）",
                 (g_pred_gru && g_pf) ? "を渡す" : "は使わない", nvocab);
    }
    PROGRESS("WEIGHTS ok", 18);
    params_load();   // フィラーのプリロード（voice_player）より前に値を決める
    if (!(nonki_dict_open(&g_dict) && nonki_kanji_init())) return ESP_FAIL;
    g_udict_ok = nonki_userdict_open(&g_udict, &g_dict);
    PROGRESS("DICT ok", 19);
    g_ready = true;
    ESP_LOGI(TAG, "ready (arena %d B)", (int)NONKI_ARENA_BYTES);
    if (g_ready_cb) g_ready_cb();
    return ESP_OK;
}

bool nk_tts_is_ready(void) { return g_ready; }

nk_model_flags_t nk_tts_model_flags(void) {
    nk_model_flags_t flags = { .dec_head = NONKI_DEC_HEAD };
#if NONKI_G_EXCITE
    flags.g_excite = NONKI_G_EXCITE;
#endif
#if NONKI_PHRASE_RULE_SBV2
    flags.phrase_rule_sbv2 = NONKI_PHRASE_RULE_SBV2;
#endif
#if NONKI_TAIL_PAUSE
    flags.tail_pause = NONKI_TAIL_PAUSE;
#endif
#if NONKI_INT8_ACT
    flags.int8_act = NONKI_INT8_ACT;
#endif
    return flags;
}

void nk_tts_set_ready_callback(nk_tts_ready_cb_t cb) { g_ready_cb = cb; }
void nk_tts_set_progress_cb(nk_tts_progress_cb_t cb) { g_progress_cb = cb; }

static nk_tts_boundary_cb_t g_boundary_cb;
static nk_boundary_info_t g_binfo;
static int32_t g_tail_run;   // 直前までの PCM の末尾の無音（|x| <= SIL_THR の連続）

#define NK_SIL_THR 500

nk_boundary_info_t nk_boundary_info(void) { return g_binfo; }
void nk_tts_set_boundary_cb(nk_tts_boundary_cb_t cb) { g_boundary_cb = cb; }

// ---- 発話ごとの計測（シリアルの `say` のログ用。DLS-159）-------------------------------------------------------
// 数え方は sanoTTS-jp-2 の esp32/main/main.c（synth_once）と同じ:
//   pull 1 回の時間 = nonki_stream_pull_ptr の前後の esp_timer_get_time の差（再生への受け渡しを含まない）
//   定常 xRT = 満チャンク pull（n == NONKI_CHUNK、各ストリームの初回 pull を除く）の中央値 / 満チャンクの音声長
//   予算超過 = pull の dt > その pull の音声長（n * NONKI_HOP / NONKI_SR）
// 計測しているのは合成を呼んでいる側のタスク（nk_voice）だけ。1 本の nk_tts_synthesize_text_stream が 1 発話。
#define NK_PULL_LOG 256
static nk_utt_stats_t g_st;
static uint32_t g_pull_us[NK_PULL_LOG];
static uint8_t g_pull_n[NK_PULL_LOG];   // bit7 = そのストリームの初回 pull
static int g_pull_logged;
static bool g_verbose;

void nk_tts_set_verbose(bool on) { g_verbose = on; }

static int cmp_u32(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

nk_utt_stats_t nk_tts_last_stats(void) {
    nk_utt_stats_t r = g_st;
    static uint32_t full[NK_PULL_LOG];
    int nf = 0;
    uint64_t sum = 0;
    for (int i = 0; i < g_pull_logged; ++i) {
        if ((g_pull_n[i] & 0x80) || (g_pull_n[i] & 0x7f) != NONKI_CHUNK) continue;
        full[nf++] = g_pull_us[i];
        sum += g_pull_us[i];
    }
    r.full_pulls = nf;
    r.full_med_us = r.full_mean_us = 0;
    if (nf > 0) {
        qsort(full, (size_t)nf, sizeof full[0], cmp_u32);
        r.full_med_us = (nf & 1) ? full[nf / 2] : (full[nf / 2 - 1] + full[nf / 2]) / 2;
        r.full_mean_us = (uint32_t)(sum / (uint64_t)nf);
    }
    r.pull_logged = g_pull_logged;
    r.chunk_us = (uint32_t)((uint64_t)NONKI_CHUNK * NONKI_HOP * 1000000ull / NONKI_SR);
    return r;
}

static nonki_kanji_status g2p(const char *t, size_t n, int32_t *n_ids) {
    int n_tok = 0, pf_ok = 0;
    // DLS-247: 採る形の予測器の重みなら、辞書の素性から文の情報の列も作る（g_ids と同じ並び。arena の外の g_pf に書く）
    const bool use_pf = g_pf != NULL && g_pred_gru;
    g_pf_n = 0;
    g_pf_ok = 0;
    const int64_t t0 = esp_timer_get_time();
    const nonki_kanji_status ks = nonki_kanji_to_ids_pf(&g_dict, g_udict_ok ? &g_udict : NULL, t, n,
                                g_arena, NONKI_ARENA_BYTES, g_ids, NK_IDS_CAP, n_ids, &n_tok, g_kanji_opts,
                                use_pf ? &g_pf_vocab : NULL, use_pf ? g_pf : NULL, &pf_ok);
    if (use_pf && ks == NONKI_KANJI_OK) { g_pf_n = *n_ids; g_pf_ok = pf_ok; }
    g_st.g2p_us += (uint32_t)(esp_timer_get_time() - t0);
    g_st.g2p_status = (int)ks;
    g_st.tokens = n_tok;
    snprintf(g_st.g2p_status_text, sizeof g_st.g2p_status_text, "%s", nonki_kanji_strerror(ks));
    return ks;
}

// DLS-247: 次の nonki_stream_init の中の予測器が 1 回だけ使う（使ったら外れる。発話をまたいで残らない）文の情報の列を渡す。
// 渡すのは、g2p が g_ids と一緒に作った列で、ids の数が合うときだけ（nonkiTTS-dev の synth_once と同じ条件）。それ以外 = 列なし・列を使わない重みは
// NULL = 全部 0（情報なし）。init の直前に必ず 1 回呼ぶ（呼ばないと、前の発話の列が残って別の発話の予測に使われうる）。
static void pf_arm(int32_t n_ids) {
    if (g_pf && g_pred_gru && g_pf_n == n_ids) nonki_mora_f0_set_feats(g_pf, (int)n_ids);
    else nonki_mora_f0_set_feats(NULL, 0);
}

// `say -v` 用: nonki_stream_init の直後に、予測器が出した値の集計（ホストの C の値と突き合わせる。nonkiTTS-dev の synth_once と同じ集計）を出す。
static void pf_log_after_init(void) {
    if (!g_verbose || !g_pred_gru || nonki_mora_f0_state(&g_w) != 3) return;
    const nonki_mora_f0_stat *ms = nonki_mora_f0_last_stat();
    ESP_LOGI(TAG, "[SAY-V] 高さの予測: モーラ %d / 無声 %d / Σv %.6f / Σ|v| %.6f", ms->n_mora, ms->n_unv, ms->sum, ms->sum_abs);
}

// `say -v` 用: 区間ごとに、ids を記号に戻した列と、辞書経路の分かち書き（表層 / 読み / 発音 / アクセント）を出す。
// 分かち書きは、ids を作る解析（nonki_kanji.c の nonki_kanji_to_ids_pf）と同じ入力・同じ規則でやり直して出す。
//  - 入力は、鍵にする前に Open JTalk の text2mecab（半角 ASCII → 全角。sanoTTS-jp-2 の DLS-347）に通す。
//  - 解析は、小さいかなの直前で語を切らない規則つきの jdict_analyze_ex2（JDICT_ANALYZE_NO_SPLIT_BEFORE_SMALL_KANA。DLS-182）で行う。
// そろえないと、ids を作る解析では 1 語の「ちょっと」が、表示だけ「ち|ょっと」と切れて、読みと表示が食い違って見える。
// 表示のための解析のやり直しで、音（ids）には効かない。
// g2p の直後・nonki_stream_init の前（arena が空いている間）に呼ぶ。text2mecab の写しと出力、Viterbi は arena の先頭を作業領域に使う
// （写しと出力は鍵 key（スタック）を作り終えたら読まないので、Viterbi と重なってよい）。
static void log_verbose(const char *text, size_t n, int32_t n_ids) {
    static char sym[640];
    nk_vocab_format((const int *)g_ids, (int)n_ids, sym, sizeof sym);
    ESP_LOGI(TAG, "[SAY-V] ids %d 個（PAD の _ は省く）: %s", (int)n_ids, sym);
    if (g_pred_gru && g_pf && g_pf_n == n_ids) {
        uint32_t h = 2166136261u;                   // 列の FNV-1a（ホストの bake_ids_tool --pf の列と突き合わせる）
        for (int32_t i = 0; i < n_ids * NONKI_PF_NCOL; ++i) { h ^= g_pf[i]; h *= 16777619u; }
        ESP_LOGI(TAG, "[SAY-V] 文の情報の列: %s / FNV-1a 0x%08x", g_pf_ok ? "付いた" : "モーラの数が合わず全部 0", (unsigned)h);
    }
    uint8_t key[NONKI_KANJI_KEY_MAX];
    size_t key_n = sizeof key;
    if (n >= sizeof key) {   // ids の経路（nonki_kanji_to_ids_pf）と同じ上限。これで下の写しと出力が arena に収まる
        ESP_LOGW(TAG, "[SAY-V] 分かち書き: 鍵に符号化できない");
        return;
    }
    const uint8_t *key_src = (const uint8_t *)text;
    size_t key_src_n = n;
#ifndef NONKI_KANJI_NO_TEXT2MECAB   // ids の経路（nonki_kanji.c）と同じ条件。陽性対照専用（text2mecab を外したビルド）では、表示も外してそろえる
    {
        // 写し（n+1 B）と出力（最大 3n+1 B。半角 ASCII 1 文字 = 全角 3 B）は arena の先頭に置く。n < NONKI_KANJI_KEY_MAX（1024）なので 4n+2 B <= 4,094 B。
        _Static_assert(4u * NONKI_KANJI_KEY_MAX <= NONKI_ARENA_BYTES, "text2mecab の写しと出力が arena に収まらない");
        char *in_copy = (char *)g_arena;
        char *t2m_out = in_copy + n + 1;
        memcpy(in_copy, text, n);   // text は n バイトで渡され NUL 終端とは限らない（ids の経路と同じ）ので、NUL 終端の写しを渡す
        in_copy[n] = '\0';
        if (text2mecab(t2m_out, 3u * n + 1u, in_copy) != TEXT2MECAB_RESULT_SUCCESS) {   // 失敗すると出力は空にされる
            ESP_LOGW(TAG, "[SAY-V] 分かち書き: 正規化できない");
            return;
        }
        key_src = (const uint8_t *)t2m_out;
        key_src_n = strlen(t2m_out);
    }
#endif
    if (jdict_encode_key(&g_dict, key_src, key_src_n, key, &key_n) != 0) {
        ESP_LOGW(TAG, "[SAY-V] 分かち書き: 鍵に符号化できない");
        return;
    }
    // 鍵を作り終えたので、写しと出力（arena の先頭）はもう読まない。次の Viterbi がその上に書いてよい。
    jdict_token_t tok[NONKI_KANJI_MAX_TOK];
    const int nt = jdict_analyze_ex2(&g_dict, g_udict_ok ? &g_udict : NULL, key, key_n,
                                     g_arena, nonki_kanji_vitbytes(NONKI_ARENA_BYTES), tok, NONKI_KANJI_MAX_TOK,   // ids の経路と同じ容量
                                     JDICT_ANALYZE_NO_SPLIT_BEFORE_SMALL_KANA);
    if (nt <= 0) { ESP_LOGW(TAG, "[SAY-V] 分かち書き: 解析できない（%d）", nt); return; }
    char line[384];
    size_t len = 0;
    for (int i = 0; i < nt; ++i) {
        char surf[96], feat[NONKI_KANJI_FEAT_MAX];
        if (jdict_key_to_utf8(&g_dict, key, tok[i].begin, tok[i].end, surf, sizeof surf) < 0) snprintf(surf, sizeof surf, "?");
        int r = -1;
        const bool unk = (tok[i].entry & JDICT_UNKNOWN_FLAG) != 0;
        if (unk) {
            r = jdict_unk_guess(&g_dict, tok[i].entry, surf, feat, sizeof feat);
            if (r < 0) r = jdict_unk_feature(&g_dict, tok[i].entry, surf, feat, sizeof feat);
        } else {
            r = jdict_entry_feature_ex(&g_dict, g_udict_ok ? &g_udict : NULL, tok[i].entry, surf, feat, sizeof feat);
        }
        // feature は MeCab 形式: 品詞,品詞細分類1〜3,活用型,活用形,原形,読み,発音,アクセント型/モーラ数,結合規則...
        // 読み・発音・アクセントは 8〜10 列目（0 起算で 7〜9）。未知語は 8 列しか無い。
        char read[48] = "-", pron[48] = "-", acc[16] = "-";
        if (r >= 0) {
            int col = 0;
            const char *p = feat;
            while (*p) {
                const char *q = p;
                while (*q && *q != ',') ++q;
                const size_t w = (size_t)(q - p);
                if (col == 7) snprintf(read, sizeof read, "%.*s", (int)w, p);
                else if (col == 8) snprintf(pron, sizeof pron, "%.*s", (int)w, p);
                else if (col == 9) snprintf(acc, sizeof acc, "%.*s", (int)w, p);
                ++col;
                if (!*q) break;
                p = q + 1;
            }
        }
        int w = snprintf(line + len, sizeof line - len, "%s%s/%s/%s/%s%s", i ? " | " : "", surf, read, pron, acc, unk ? "(未知語)" : "");
        if (w < 0 || (size_t)w >= sizeof line - len) { snprintf(line + sizeof line - 5, 5, "..."); break; }
        len += (size_t)w;
    }
    ESP_LOGI(TAG, "[SAY-V] 分かち書き %d 語（表層/読み/発音/アクセント型）: %s", nt, line);
}


// 文の終わり（。！？）の直後までを 1 区間として end を返す。無ければ末尾
static const char *sentence_end(const char *b) {
    for (const char *p = b; *p; ++p) {
        if (strncmp(p, "。", 3) == 0 || strncmp(p, "！", 3) == 0 || strncmp(p, "？", 3) == 0) return p + 3;
    }
    return b + strlen(b);
}

static esp_err_t synthesize_normalized(const char *text, nk_tts_stream_cb_t on_samples, void *user_ctx) {
    if (!g_ready || !text || !on_samples) return ESP_ERR_INVALID_STATE;
    esp_err_t ret = ESP_OK;
    g_tail_run = 0;
    const nk_tts_params_t vp = nk_tts_params();   // 1 本の発話の中では同じ値を使う
    // DLS-223: 話す速さ。これも発話の頭で 1 回だけ読み、区間（。で分けたとき）ごとに読み直さない（途中で値が変わっても 1 発話の速さは揃う）。
    // 既定（100）は NONKI_S_V をそのまま渡す = 今までと同じ音（ビット一致）。声の照合（flags_check_log）は NONKI_S_V のままで変わらない。
    const float s_v = nk_rate_s_v((float)NONKI_S_V, atomic_load(&g_rate_x100));
    memset(&g_st, 0, sizeof g_st);
    g_pull_logged = 0;
    {
        // 分類: かな中間表現 / 辞書経路 / 拒否（csrc/g2p.h）。⚠️ この firmware の G2P は分類に関わらず
        // 常に nonki_kanji_to_ids_pf（辞書経路。pf の声のときは文の情報の列も作る）を通る。ここは入力の種類を知らせるだけ。
        nonki_g2p_status why; int32_t eb;
        g_st.route = (int)nonki_g2p_classify(text, strlen(text), &why, &eb);
    }

    // 文全体を 1 回で合成できるか
    int32_t n_ids = 0;
    nonki_kanji_status ks = g2p(text, strlen(text), &n_ids);
    const bool whole_ok = (ks == NONKI_KANJI_OK && n_ids <= NK_MAX_IDS);
    if (!whole_ok && ks != NONKI_KANJI_OK && ks != NONKI_KANJI_ERR_TOO_LONG && ks != NONKI_KANJI_ERR_IDS) {
        ESP_LOGE(TAG, "G2P: %s", nonki_kanji_strerror(ks));
        return ESP_FAIL;
    }
    if (whole_ok && g_verbose) log_verbose(text, strlen(text), n_ids);
    if (!whole_ok) ESP_LOGW(TAG, "1 回で合成できない（G2P=%s / ids=%d / 上限 %d）。。で分割する",
                            nonki_kanji_strerror(ks), (int)n_ids, NK_MAX_IDS);
    const char *b = text;
    for (int k = 0; *b; ++k) {
        const char *e = whole_ok ? b + strlen(b) : sentence_end(b);
        if (!(k == 0 && whole_ok)) {
            // G2P は文末の判定（疑問文・句点）に strlen を使うので、区間を NUL 終端した写しで渡す
            static char seg[NK_SEG_BYTES];
            const size_t len = (size_t)(e - b);
            if (len >= sizeof seg) {
                ESP_LOGE(TAG, "区間 %d が長すぎる（%u B / 上限 %u B）", k + 1, (unsigned)len, (unsigned)(sizeof seg - 1));
                return ESP_ERR_INVALID_SIZE;
            }
            memcpy(seg, b, len);
            seg[len] = '\0';
            ks = g2p(seg, len, &n_ids);
            if (ks == NONKI_KANJI_OK && g_verbose) log_verbose(seg, len, n_ids);
            if (ks != NONKI_KANJI_OK || n_ids > NK_MAX_IDS) {
                ESP_LOGE(TAG, "区間 %d が合成できない（G2P=%s / ids=%d / 上限 %d）", k + 1,
                         nonki_kanji_strerror(ks), (int)n_ids, NK_MAX_IDS);
                return ESP_ERR_INVALID_SIZE;
            }
        }
        nonki_arena a;
        nonki_arena_init(&a, g_arena, NONKI_ARENA_BYTES);
        nonki_stream st;
        pf_arm(n_ids);   // DLS-247: init の中の予測器が使う文の情報の列（区間ごとに、その区間の g2p が作った列）
        const int64_t t_init = esp_timer_get_time();
        const nonki_status init_status = nonki_stream_init(&st, &g_w, &a, g_ids, n_ids, s_v);
        if (init_status != NONKI_OK) {
            ESP_LOGE(TAG, "nonki_stream_init: %s（区間 %d / ids %d 個）", nonki_strerror(init_status), k + 1, (int)n_ids);
            return ESP_FAIL;
        }
        g_st.init_us += (uint32_t)(esp_timer_get_time() - t_init);
        pf_log_after_init();
        g_st.ids += n_ids;
        g_st.segments++;
        bool first_pull = true;
        params_apply(&st, &vp);
        const size_t total = whole_ok ? (size_t)st.n_frames * NONKI_HOP : (size_t)-1;
        int16_t buf[NK_OUT_SAMPLES];
        bool seg_first = true;
        for (;;) {
            const float *chunk = NULL;
            int32_t n = 0;
            const int64_t t_pull = esp_timer_get_time();
            nonki_status s = nonki_stream_pull_ptr(&st, &chunk, &n);
            const uint32_t dt = (uint32_t)(esp_timer_get_time() - t_pull);
            if (s != NONKI_OK) return ESP_FAIL;
            if (n <= 0) break;
            g_st.pull_us += dt;
            g_st.pulls++;
            g_st.samples += (uint32_t)n * NONKI_HOP;
            if (first_pull) g_st.first_pull_us += dt;
            if (dt > (uint32_t)((uint64_t)n * NONKI_HOP * 1000000ull / NONKI_SR)) g_st.over_budget++;
            if (g_pull_logged < NK_PULL_LOG) {
                g_pull_us[g_pull_logged] = dt;
                g_pull_n[g_pull_logged] = (uint8_t)n | (first_pull ? 0x80 : 0);
                g_pull_logged++;
            }
            first_pull = false;
            const size_t ns = (size_t)n * NONKI_HOP;
            if (seg_first && k > 0) {
                // 前の区間の末尾 / この区間の先頭の無音を知らせてから、間の無音を入れさせる
                g_binfo.tail_samples = g_tail_run;
                int32_t lead = 0;
                for (size_t i = 0; i < ns; ++i) {
                    int x = nonki_f32_to_i16(chunk[i]);
                    if (x < 0) x = -x;
                    if (x > NK_SIL_THR) break;
                    ++lead;
                }
                g_binfo.lead_samples = lead;
                if (g_boundary_cb) g_boundary_cb(user_ctx);
            }
            seg_first = false;
            for (size_t off = 0; off < ns; off += NK_OUT_SAMPLES) {
                const size_t m = ns - off < NK_OUT_SAMPLES ? ns - off : NK_OUT_SAMPLES;
                for (size_t i = 0; i < m; ++i) {
                    buf[i] = nonki_f32_to_i16(chunk[off + i]);
                    const int x = buf[i] < 0 ? -buf[i] : buf[i];
                    g_tail_run = (x <= NK_SIL_THR) ? g_tail_run + 1 : 0;
                }
                if (!on_samples(buf, m, total, user_ctx)) return ESP_ERR_INVALID_STATE;
            }
        }
        b = e;
    }
    return ret;
}

// DLS-180: 分類・全文・分割の入口を全角数字にそろえる。
esp_err_t nk_tts_synthesize_text_stream(const char *text, nk_tts_stream_cb_t on_samples, void *user_ctx) {
    if (!g_ready || !text || !on_samples) return ESP_ERR_INVALID_STATE;
    const size_t len = strlen(text);
    if (len > (SIZE_MAX - 1) / 3) return ESP_ERR_INVALID_SIZE;
    const size_t capacity = len * 3 + 1;
    char *normalized = heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!normalized) return ESP_ERR_NO_MEM;
    esp_err_t ret = ESP_ERR_INVALID_SIZE;
    if (nk_normalize_digits(text, normalized, capacity)) {
        ret = synthesize_normalized(normalized, on_samples, user_ctx);
    }
    free(normalized);
    return ret;
}

// ---- 歌（sing32 DLS-010）-------------------------------------------------------------------------------------
// 句（休符で区切る）ごとに、かなを記号列にし、nk_sing の計画（音符に合わせた長さ・高さ）を仕掛けて合成する。
// 句の PCM は小さい音を持ち上げてから、全曲のバッファの、その句の頭の位置に足す。
bool nk_tts_sing_title(const char *score, char *out, size_t out_n) { return score && nk_sing_title(score, out, out_n) != 0; }

// 歌の合成の速さ（合成の時間 ÷ 音の長さ）の見込み。歌い終えるたびに、いちばん遅かった句の実測に替える（起動後の最初は 0.80）
static float g_sing_ratio = 0.80f;

// 句 p（0 始まり）まで足し終えたときに、もう変わらない標本の数。次の句は自分の頭の拍より前に子音を出すので、その分（0.75 秒）を残す
#define NK_SING_HOLDBACK_S 0.75f
static size_t sing_ready_after(const nk_sing_song *song, int p, size_t total) {
    if (p + 1 >= song->n_phrases) return total;
    const float t = song->unit[song->phrase[p + 1].first].t0 - NK_SING_HOLDBACK_S;
    const size_t r = t > 0.0f ? (size_t)(t * (float)NONKI_SR) : 0;
    return r < total ? r : total;
}

esp_err_t nk_tts_sing_render(const char *score, int key, int16_t **pcm_out, size_t *n_out,
                             bool (*should_abort)(void), nk_sing_report_t *rep,
                             nk_sing_ready_cb_t on_ready, void *ready_ctx) {
    nk_sing_report_t local; if (!rep) rep = &local;
    memset(rep, 0, sizeof *rep);
    if (pcm_out) *pcm_out = NULL;
    if (n_out) *n_out = 0;
    if (!g_ready || !score || !pcm_out || !n_out) return ESP_ERR_INVALID_STATE;
    rep->psram_free_before = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    nk_sing_song *song = heap_caps_malloc(sizeof *song, caps);
    nk_sing_work *w = heap_caps_malloc(sizeof *w, caps);
    int16_t *mix = NULL, *ph = NULL;
    nk_sing_hist *hist = NULL;
    esp_err_t ret = ESP_ERR_NO_MEM;
    if (!song || !w) { snprintf(rep->error, sizeof rep->error, "作業領域を PSRAM に確保できない"); goto done; }
    if (nk_sing_parse(score, key, song, rep->error, sizeof rep->error) != 0) { ret = ESP_ERR_INVALID_ARG; goto done; }
    rep->phrases = song->n_phrases; rep->units = song->n_units;
    const size_t total = (size_t)(song->total_s * (float)NONKI_SR) + NONKI_SR / 2;
    rep->audio_ms = (uint32_t)(song->total_s * 1000.0f);
    rep->pcm_bytes = (uint32_t)(total * sizeof(int16_t));
    mix = heap_caps_calloc(total, sizeof(int16_t), caps);
    if (!mix) { snprintf(rep->error, sizeof rep->error, "全曲の PCM %u B を PSRAM に確保できない", (unsigned)rep->pcm_bytes); goto done; }
    const nk_sing_voice voice = NK_SING_VOICE_FEMALE2PF;
    const nk_tts_params_t vp = nk_tts_params();
    hist = heap_caps_calloc(1, sizeof *hist, caps);
    if (!hist) { snprintf(rep->error, sizeof rep->error, "作業領域を PSRAM に確保できない"); goto done; }
    ret = ESP_OK;
    size_t ready = 0;
    // 鳴らし始めてよい時刻（sing32 DLS-015）。合成しながら鳴らすので、楽譜の音の長さと合成の速さの見込みから、合成を始める前に決める。
    // 音 j の真ん中までを鳴らしてよくなるのは、次の音 j+1 の終わりまで合成できた時（音量の補正が次の音を見る）。それが、再生が前の音 j-1 の
    // 真ん中（そこまでは鳴らしてよい）に着く時より前になるようにする。速さの見込みは、前に歌った時のいちばん遅い句の実測 × 1.15
    int64_t start_at = esp_timer_get_time();
    {
        const float r = 1.15f * g_sing_ratio;
        float tq = 0.0f, worst = 0.0f;                   // tq = 句 q の合成を始める時刻（今から、秒）
        for (int q = 0; q < song->n_phrases; ++q) {
            const nk_sing_unit *u = &song->unit[song->phrase[q].first];
            const int n = song->phrase[q].count;
            // 句の PCM は、音符の並びより約 0.45 秒長い（頭の拍より前に出る分と末尾。実測 0.42〜0.44 秒）。全部が頭にあるとして見る
            const float ps = u[0].t0 - 0.45f;
            float prev = u[0].t0 - NK_SING_HOLDBACK_S;           // ここまでは、この句の合成を待たずに鳴らしてよい
            if (prev < 0.0f) prev = 0.0f;
            const float last = u[n - 1].t0 + u[n - 1].dur;
            for (int j = 0; j < n; ++j) {
                const float end = j + 1 < n ? u[j + 1].t0 + u[j + 1].dur : last;
                const float need = tq + r * (end - ps) - prev;
                if (need > worst) worst = need;
                prev = u[j].t0 + u[j].dur * 0.5f;
            }
            tq += r * (last - ps);
        }
        start_at += (int64_t)(worst * 1e6f);
        ESP_LOGI(TAG, "[SING] 歌い出してよい時刻: 今から %d ms（合成÷音の見込み %d.%03d × 1.15）", (int)(worst * 1000.0f),
                 (int)g_sing_ratio, (int)(g_sing_ratio * 1000.0f) % 1000);
    }
    if (on_ready) on_ready(ready_ctx, mix, total, 0, start_at);      // 数える声を、合成の裏で言い始められるように
    for (int p = 0; p < song->n_phrases && ret == ESP_OK; ++p) {
        if (should_abort && should_abort()) { snprintf(rep->error, sizeof rep->error, "中断"); ret = ESP_ERR_INVALID_STATE; break; }
        const char *kana = song->text + song->phrase[p].text_off;
        int32_t n_ids = 0;
        const nonki_g2p_status gs = nonki_g2p(kana, strlen(kana), g_ids, NK_IDS_CAP, &n_ids, NULL);
        if (gs != NONKI_G2P_OK) { snprintf(rep->error, sizeof rep->error, "句 %d: かなを記号にできない（%s）", p + 1, nonki_g2p_strerror(gs)); ret = ESP_FAIL; break; }
        nonki_arena a;
        nonki_arena_init(&a, g_arena, NONKI_ARENA_BYTES);
        nonki_stream st;
        g_pf_n = 0;
        pf_arm(n_ids);                       // 文の情報の列は付けない（PC の試作と同じ。全部 0）
        nk_sing_arm(w, song, p, &voice);
        const int64_t t0 = esp_timer_get_time();
        const nonki_status is = nonki_stream_init(&st, &g_w, &a, g_ids, n_ids, (float)NONKI_S_V);
        if (is != NONKI_OK || w->status != 0) {
            snprintf(rep->error, sizeof rep->error, "句 %d: init=%s 計画=%d（TTS のモーラ %d / 音 %d）", p + 1, nonki_strerror(is), w->status, w->n_mora, w->n);
            ret = ESP_FAIL; nk_sing_disarm(); break;
        }
        const uint32_t init_us = (uint32_t)(esp_timer_get_time() - t0);
        params_apply(&st, &vp);
        const size_t cap = (size_t)st.n_frames * NONKI_HOP;
        ph = heap_caps_malloc(cap * sizeof(int16_t), caps);
        if (!ph) { snprintf(rep->error, sizeof rep->error, "句 %d: PCM %u B を確保できない", p + 1, (unsigned)(cap * 2)); ret = ESP_ERR_NO_MEM; nk_sing_disarm(); break; }
        const long start = lroundf((w->u[0].t0 - (float)w->lead * (float)NONKI_HOP / (float)NONKI_SR) * (float)NONKI_SR);
        const size_t floor0 = ready;         // ここより前は、前の句までで鳴らしてよいと伝えた（もう鳴らしているかもしれないので触らない）
        const size_t lim = sing_ready_after(song, p, total);     // この句の合成だけでは、ここより先を鳴らしてよいとは言えない（次の句が重なる）
        size_t np = 0, mixed = 0;
        nk_sing_level_begin(w);
        for (int fin = 0; !fin && ret == ESP_OK;) {
            const float *chunk = NULL; int32_t n = 0;
            const nonki_status s = nonki_stream_pull_ptr(&st, &chunk, &n);
            if (s != NONKI_OK) { snprintf(rep->error, sizeof rep->error, "句 %d: pull=%s", p + 1, nonki_strerror(s)); ret = ESP_FAIL; break; }
            if (n <= 0) fin = 1;
            else for (size_t i = 0; i < (size_t)n * NONKI_HOP && np < cap; ++i) ph[np++] = nonki_f32_to_i16(chunk[i]);
            if (fin) nk_sing_disarm();       // 外さないと、次のふつうの発話が歌の設定で走る
            const size_t done = nk_sing_level_feed(w, hist, ph, np, fin);       // 音量の補正が済んだところまでを曲に足す
            for (size_t i = mixed; i < done; ++i) {
                const long j = start + (long)i;
                if (j < (long)floor0 || (size_t)j >= total) continue;
                const int v = (int)mix[j] + (int)ph[i];
                mix[j] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
            }
            mixed = done;
            long r = fin ? (long)lim : start + (long)done;
            if (r > (long)lim) r = (long)lim;
            if (r > (long)ready) { ready = (size_t)r; if (on_ready) on_ready(ready_ctx, mix, total, ready, start_at); }
            if (!fin && should_abort && should_abort()) { snprintf(rep->error, sizeof rep->error, "中断"); ret = ESP_ERR_INVALID_STATE; }
        }
        nk_sing_disarm();
        const uint32_t all_us = (uint32_t)(esp_timer_get_time() - t0);
        if (ret == ESP_OK) {
            const uint32_t audio_us = (uint32_t)((uint64_t)np * 1000000ull / NONKI_SR);
            const uint32_t x1000 = audio_us ? (uint32_t)((uint64_t)all_us * 1000ull / audio_us) : 0;
            if (x1000 > rep->worst_x1000) rep->worst_x1000 = x1000;
            rep->synth_ms += all_us / 1000;
            ESP_LOGI(TAG, "[SING] 句 %d/%d: 音 %d / ids %d / %d フレーム（%u ms）/ 合成 %u ms（init %u ms）/ 合成÷音 = %u.%03u",
                     p + 1, song->n_phrases, w->n, (int)n_ids, (int)st.n_frames, (unsigned)(audio_us / 1000),
                     (unsigned)(all_us / 1000), (unsigned)(init_us / 1000), (unsigned)(x1000 / 1000), (unsigned)(x1000 % 1000));
        }
        heap_caps_free(ph); ph = NULL;
    }
    if (ret == ESP_OK && rep->worst_x1000 >= 400 && rep->worst_x1000 <= 950) g_sing_ratio = (float)rep->worst_x1000 / 1000.0f;
    nk_sing_disarm();
    // 失敗しても、on_ready に渡した後なら返す（再生のタスクが読んでいるかもしれない。呼び出し側が再生を止めてから返す）
    if (ret == ESP_OK || on_ready) { *pcm_out = mix; *n_out = total; mix = NULL; }
done:
    if (ph) heap_caps_free(ph);
    if (hist) heap_caps_free(hist);
    if (mix) heap_caps_free(mix);
    if (song) heap_caps_free(song);
    if (w) heap_caps_free(w);
    return ret;
}

#pragma once
// DLS-331: StackChan の聞き取りのマイクの感度（7 段）。設定の画面（webui/settings.html）が CTRL 0x36 で段を送り、
// 本体は NVS `mic_gain` に保存して、次にマイクを開くとき（聞き取りの開始・待受に戻るとき）から使う。
// 1 つの段は、ES7210 の MIC1・MIC2 の増幅（レジスタ 0x43・0x44。下位 4 ビットが段で、0x0B = 33 dB まで 3 dB 刻み・0x0E = 37.5 dB まで 1.5 dB 刻み。0x10 は有効）と、
// M5Unified の Mic の magnification（over_sampling 1 で 2 が等倍）の組。M5Unified の既定は 0x1B（33 dB）・2。
// ES7210 は 37.5 dB（0x1E）が上限なので、+4.5 dB より先はデジタルで足す。+14 dB で大きめの声が最大値に達し始めた（原本 §7）。
// ESP-IDF に依らない（ホストの試験 tools/test_mic_gain.py がそのままコンパイルする）。
#include <stdbool.h>
#include <stdint.h>

#define NK_MIC_GAIN_LEVELS 7
#define NK_MIC_GAIN_DEFAULT 4   // +14 dB（StackChan で「おはなし」が物語になり始めた値。DLS-331）

typedef struct {
    uint8_t es7210_gain;    // 0x43・0x44 に書く値
    uint8_t magnification;  // M5Unified の Mic の magnification
    uint8_t db_x10;         // M5Unified の既定（33 dB・等倍）からの増分の 10 倍（画面の表示と同じ値）
} nk_mic_gain_step_t;

static const nk_mic_gain_step_t kNkMicGainSteps[NK_MIC_GAIN_LEVELS] = {
    {0x1B, 2, 0},     // 0: M5Unified の既定（33 dB・等倍。DLS-331 より前の StackChan）
    {0x1E, 2, 45},    // 1: 37.5 dB・等倍
    {0x1E, 3, 80},    // 2: 37.5 dB・1.5 倍（+3.5 dB）
    {0x1E, 4, 105},   // 3: 37.5 dB・2 倍（+6.0 dB）
    {0x1E, 6, 140},   // 4: 37.5 dB・3 倍（+9.5 dB）。既定
    {0x1E, 8, 165},   // 5: 37.5 dB・4 倍（+12.0 dB）
    {0x1E, 10, 185},  // 6: 37.5 dB・5 倍（+14.0 dB）
};

static inline bool nk_mic_gain_valid(uint8_t level) { return level < NK_MIC_GAIN_LEVELS; }

// 範囲外の段は既定の段として扱う（NVS の壊れた値・古い値から読んだときの守り）
static inline nk_mic_gain_step_t nk_mic_gain_step(uint8_t level)
{
    return kNkMicGainSteps[nk_mic_gain_valid(level) ? level : NK_MIC_GAIN_DEFAULT];
}

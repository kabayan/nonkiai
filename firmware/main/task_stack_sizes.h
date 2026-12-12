#pragma once

#include <stdint.h>

namespace nk {
// ESP-IDF task creation and stack high-water marks both use bytes.
// Share these values between task creation and the serial diagnostics.
// 24,576: 32,768 は HTS 時代の値（DLS-020）。sanoTTS では起動のフィラー事前合成を含めても残りが 14 KB 以上ある（stt32 の作業での実測 min_free 14,348）。
// 内部 DRAM の最大連続領域が 31,744 B のとき、32,768 では作れず、声が一切出なかった（DLS-166）。
#if CONFIG_NK_BOARD_CARDPUTER
constexpr uint32_t kVoiceStackBytes = 16384;   // Cardputer（PSRAM なし）: 実測の最大使用は 11.6 KB。空けた分を読み付けに回す
#else
constexpr uint32_t kVoiceStackBytes = 24576;
#endif
constexpr uint32_t kSamplerStackBytes = 4096;
constexpr uint32_t kIrStackBytes = 3072;
// サーボの動きのタスク（DLS-250）。25 ms ごとに LEDC の duty を 1 回書くだけ。ログは付け外しを呼んだ側のタスクで出る（実機の min_free は [STACK] nk_servo で確かめる）。
constexpr uint32_t kServoStackBytes = 3072;
constexpr uint32_t kBootSpeechStackBytes = 4096;
constexpr uint32_t kShadowStackBytes = 6144;
constexpr uint32_t kListenStackBytes = 16384;
constexpr uint32_t kWakeStackBytes = 8192; // 起動語の待受（stt32 DLS-1082）
constexpr uint32_t kModelWriterStackBytes = 6144;
// 6,144: `say -v` を 2 回送った後の残りが 4,096 中 768 B だった（DLS-244）。
constexpr uint32_t kSerialSayStackBytes = 6144;
// 30d878c stt32 defaults (unchanged since dd10e50); diagnostics only, do not override upstream creation.
constexpr uint32_t kStt32PumpStackBytes = 4096;
constexpr uint32_t kStt32InferStackBytes = 12288;
constexpr uint32_t kStt32WorkerStackBytes = 8192;
} // namespace nk

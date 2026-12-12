// PSRAM の無い機種（Cardputer のビルド。CONFIG_NK_BOARD_CARDPUTER）だけ、このリポジトリの部品に -include で当てる（firmware/CMakeLists.txt）。
// 各所の heap_caps_*(…, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) を内部 SRAM の確保にする（MALLOC_CAP_SPIRAM を MALLOC_CAP_8BIT にする）。
// ESP-IDF 自身の部品には当てない（ヒープの登録が MALLOC_CAP_SPIRAM を使う）。
#pragma once
#include "esp_heap_caps.h"
#undef MALLOC_CAP_SPIRAM
#define MALLOC_CAP_SPIRAM MALLOC_CAP_8BIT  // 0 にすると caps 0 の確保が IRAM（32 ビットでしか読めない）に落ちうる

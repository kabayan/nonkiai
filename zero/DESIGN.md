# nonkiai for M5Stack Cardputer Zero

Cardputer Zero は ESP32 ではなく、Raspberry Pi CM0（Cortex-A53 × 4、使える RAM は約 352 MB）の上で Debian 13 arm64 が動く。
ESP-IDF のファームウェアはそのまま載らないので、Linux のアプリとして作る。合成のコアとつなぎは `firmware/` と同じコードを使う。

## 実機の様子（2026-12-12 に確かめた）

| 項目 | 実機 |
|---|---|
| OS | Debian 13（trixie）arm64、カーネル 6.18（rpi）。gcc・cmake は実機にある（apt で入れる） |
| 画面 | `/dev/fb0`（= `/dev/fb_lcd`）320×170、RGB565（panel-mipi-dbi） |
| キー | `tca8418c` が evdev（`/dev/input/event3`） |
| 音 | ES8389。PipeWire（pulse 互換）が持っている |
| 日本語フォント | Noto Sans CJK が入っている |
| アプリの起動 | 純正のランチャー APPLaunch（ユーザーの systemd、`APPLaunch.service`）が画面とキーを持つ。アプリは `/usr/share/APPLaunch/applications/*.desktop` の `Exec=` で起動され、`APPLAUNCH_LINUX_FBDEV_DEVICE` / `APPLAUNCH_LINUX_KEYBOARD_DEVICE` が指す fb とキーを使い、ESC で戻る |

## 作り

```
zero/
  CMakeLists.txt        実機でビルドする（firmware/ のソースを直接読む）
  shim/                 ESP-IDF の代わり: esp_log・esp_heap_caps（malloc）・esp_partition（区画 = $NONKIAI_DATA/<label>.bin を mmap）
                        esp_timer・nvs（保存しない）・esp_crc・portMUX（pthread）・sdkconfig.h（空）
  src/say_main.c        nonkiai-say: 文を合成して鳴らす / WAV に書く（Z1）
  （Z2 以降）src/app_main.cpp ほか: 画面（fb に顔・しゃべった文・入力欄）、キー（evdev → romaji_kana.h）、音（PulseAudio）
```

- 合成のコアは `firmware/third_party/sanoTTS-jp/csrc`、つなぎは `firmware/components/sanotts_embed`（`nk_tts.c` ほか）と `esp32/main` の `nonki_kanji.c`・`nonki_dict.c`。どれも書き換えない。
- PIE（ESP32-S3 専用）は使わない（W8A32 の移植可能 C）。2 コアの分担（`nonki_dualcore.c`、FreeRTOS）も入れない。
- 区画のデータは、区画と同じ大きさまで 0xFF で埋めたファイル: `model.bin`（0x14A000）・`dict.bin`（0x2E0000）・`userdict.bin`（0x6B000）。
  重みは写さず mmap を読む（`sdkconfig.h` に `CONFIG_SPIRAM` が無いので `nk_model_copy.c` が mmap の経路を通る）。
- Cardputer（ESP32-S3、PSRAM なし）と違い RAM が十分あるので、文の長さの上限・読点での分割はいらない。漢字も読める。

## 段階

| 段階 | 内容 | 状態 |
|---|---|---|
| Z1 | shim と TTS を実機でビルド。`nonkiai-say` で合成・再生 | 済: 漢字まじりの文で xRT 0.67（1 コア）、PulseAudio で鳴る |
| Z2 | APPLaunch のアプリ: 画面（顔・しゃべった文・入力欄）、キーのローマ字入力、ESC で戻る | |
| Z3 | マイク + 起動語（`nonkikws_wakehubert` のホスト用の経路。重みは `stt32w.bin`） | |
| Z4 | BlueZ の BLE で WebUI とつなぐ（`wire_format.h` の約束のまま） | |

## ビルドと試し方（実機の上）

```sh
sudo apt install cmake libpulse-dev libfreetype-dev libmbedtls-dev
cmake -S zero -B build-zero -DCMAKE_BUILD_TYPE=Release && cmake --build build-zero -j4
NONKIAI_DATA=~/nonkiai-data ./build-zero/nonkiai-say "こんにちは、のんきちゃんです。" [-o out.wav]
```

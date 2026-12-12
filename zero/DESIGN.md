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
  src/app_main.cpp      nonkiai-zero: APPLaunch のアプリ。画面（fb に顔・しゃべった文・入力欄。字は FreeType + Noto Sans CJK）、
                        キー（evdev → firmware/main/romaji_kana.h）、声（PulseAudio。口は鳴っている音の大きさで開く）（Z2）
  src/listen.cpp        起動語（Z3）: マイク 16 kHz → 音の立ち上がりの 0.5 s 前から 3 s の窓 → nonkikws_wakehubert → nonkikws_policy。
                        呼ばれたら「なあに？」と返し、次の発話の意図に firmware/main/listen_messages.h の返事をする
  src/window_cutter.h   聞き取りの窓の切り方（背景・立ち上がり・話し終わり・自分の音の除き方）。PulseAudio にも ESP にも依らない
  tests/                ホストの試験（`ctest --test-dir build-zero`。音は出さない）: test_window_cutter（窓の切り方 7 件。
                        16 kHz モノラルの WAV を渡すと、待受として切った窓を出す）と firmware/main/test_romaji_kana.cpp
  packaging/            make_data.py（データを作る）・install.sh（/usr/share/nonkiai と APPLaunch に入れる）・nonkiai.desktop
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
| Z2 | APPLaunch のアプリ: 画面（顔・しゃべった文・入力欄）、キーのローマ字入力、ESC で戻る | 済: 待機中 RSS 18 MB・CPU 5 % |
| Z3 | マイク + 起動語（`nonkikws_wakehubert` のホスト用の経路。重みは `stt32w.bin`） | 済: 推論 0.5 s/窓。スピーカーから流した TTS の「のんきちゃん」で起動・返事まで通った。人の声での精度は未確認 |
| Z4 | BlueZ の BLE で WebUI とつなぐ（`wire_format.h` の約束のまま） | 未着手（要るかどうかを決めてから） |

注意:
- マイク（ES8389）は左のチャンネルにだけ入る（右は無音）。2 チャンネルで開いて左を使う（1 チャンネルで開くと左右の平均で -6 dB になり、誤認識が多かった）。
  音は小さい（ピーク -30 dBFS ほど）ので、左をデジタルで 8 倍（+18 dB）する。`NONKIAI_MIC_GAIN` で変えられる。
  人の声で決めた（tools/kws_eval で録った窓を倍率を変えてかけ直した）: 4 倍では 30 cm の「のんきちゃん」7 回のうち 3 回が起動せず、
  8 倍で 1 回が基準（0.1）を超え、ほかの確率も上がった。12 倍以上は近くの大きな声が割れる。
  TTS の声を WAV のままかけると、逆に小さいほうが確率が高い（人の声とは違う。倍率は人の声で決める）
- 窓の切り方は nonkikws_service.c と同じ（背景 = 直前 1 s の 10 パーセンタイル、立ち上がり = 背景 + 12 dB、話し終わり = 背景 + 6 dB 以下が
  待受 0.2 s・聞き取り 0.5 s 続いたら閉じる。最長 3 s）。前は立ち上がりから必ず 3 s 待っていて、反応が firmware より 1.5 s ほど遅かった。
  録音は 20 ms ずつ受け取り（PulseAudio の既定はまとめて渡す）、推論は -O3 -mcpu=cortex-a53（1 窓 0.5 s → 0.1〜0.3 s）。
- 起動語に反応したら firmware と同じ「ピポ」（660 → 990 Hz）を鳴らして聞き、聞き終えたら「ポピ」（990 → 660 Hz）。
- `NONKIAI_DUMP_DIR=<dir>` を付けて起動すると、推論にかけた 3 s の窓を `<番号>_<wake|cmd>_<結果>_<確率>.wav` で残す（誤認識を調べるため）。
- 声は 1.4 倍（+3 dB）にし、出力（PipeWire）の音量を起動中だけ 100 % にする（SIGTERM・SIGINT・ESC のどれで終わっても元に戻す）。
- ランチャーの名前は英字（Nonkiai）。日本語の Name は一覧に出ない。
- 歌: 起動語のあとの「歌って」か、キーで「utatte」（うたって）と打って Enter。firmware と同じ順（「歌を歌うね。」・曲名・「3、2、1。」）のあと、
  `nk_tts_sing_render` が句を足すたびに鳴らす（合成÷音の最大 0.83 なので途切れない）。曲は firmware/data/songs の日本語の 3 曲（/usr/share/nonkiai/songs）。
- 天気は知らない（「まだわからないの」と答える）。設定は保存しない（NVS の代わりは無い）。

## ビルドと試し方（実機の上）

```sh
sudo apt install cmake libpulse-dev libfreetype-dev python3-pil
cmake -S zero -B build-zero -DCMAKE_BUILD_TYPE=Release && cmake --build build-zero -j4
python3 zero/packaging/make_data.py ~/nonkiai-data          # （Mac で作って送ってもよい）
NONKIAI_DATA=~/nonkiai-data ./build-zero/nonkiai-say "こんにちは、のんきちゃんです。" [-o out.wav]
sudo sh zero/packaging/install.sh ~/nonkiai-data            # ランチャーに「のんきちゃん」が出る（出なければ systemctl --user restart APPLaunch）
```

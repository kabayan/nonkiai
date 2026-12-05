# nonkiai

[English](README.en.md) | 日本語

nonkiai（のんきちゃんai）は、M5Stack ATOMS3R（ESP32-S3）とボイスベースだけで、ぬいぐるみやおもちゃを声で遊べるようにするファームウェアです。「のんきちゃん」と呼ぶか本体をたたくと、言われたことの意図を聞きとり、声で返事をします。聞きとりも音声合成もマイコンの中で動き、ネットにはつながりません。

このリポジトリは、開発用のリポジトリから同期したスナップショットです。履歴は持ちません。

## 新着

- 2026-12-05 [「ありがとう」の聞きとり・端末名を nonkiai に](#features): ぬいぐるみモードで「ありがとう」に返事をするようになり（20 出力）、Bluetooth で探したときの端末の名前を `nonkiai` にしました。1 本のアプリのまま出力数の違う聞きとりモデル（19〜21 出力）を差し替えられるようになりました
- 2026-12-03 [歌がうたえるようになりました](#sing): 「のんきちゃん」と呼んでから「歌って」と言うと、今の声で 1 曲歌います。曲は初めから 3 曲入っていて、設定の画面から足せます
- 2026-12-02 [サーボで動かす（なかよし！ロボっこキット対応）](#servo): 設定の画面でサーボの角度を試し、瞬きの動きを止めてホーンを取り付けられるようにしました（キャリブレーション）
- 2026-12-01 [サーボ（SG90）のオプション](#servo): 話している間だけゆっくり左右に動き、何もしていないときは瞬きに合わせて少し動きます
- 2026-12-01 [v5 の pf の声を既定に](#features): 声のモデルの既定を female2pf・man2pf にしました

## 目次

- [何を解決するか](#s1)
- [主な機能](#features)
- [使っている技術・必要な環境](#s3)
- [デモ動画](#s4)
- [公開ページで使う](#s5)
- [ビルド](#s6)
- [実機への書き込み](#s7)
  - [ビルドせずに書く（いちばん手軽）](#s8)
  - [ファイルの場所](#s9)
  - [USB で書き込む（初回）](#s10)
    - [ユーザー辞書（任意）](#s11)
  - [ブラウザから書き込む](#s12)
    - [Bluetooth で書く](#s13)
    - [全体を書く（idf.py flash と同じ一式）](#s14)
- [設定の画面を開く](#s15)
- [歌をうたう](#sing)
- [サーボで動かす（なかよし！ロボっこキット）](#servo)
- [ライセンス](#s17)

<a id="s1"></a>

## 何を解決するか

おもちゃに AI の機能を足したい人のためのものです。ぬいぐるみやおもちゃに「話しかけたら返事をしてほしい」「声で動かしたい」と思っても、多くの方法はクラウドやスマホにつなぐ必要があります。nonkiai は、部品代 5,000 円以下の ATOMS3R とボイスベースだけで、呼びかけの検出・言われたことの意図の聞きとり・声での返事をマイコンの中で行います。

<a id="features"></a>

## 主な機能

- 聞きとりの始め方は 2 つです。本体をたたくか、「のんきちゃん」と呼びます。
- 言われた言葉を文字にせず、「何をしてほしいか」（意図）として聞きとります。意図は 19 種類です（前進・後退・右・左・名前・天気・なんじ・元気・ほめる・はい・いいえ・おはよう・おやすみ・上・下・停止・開始・歌って・ありがとう）。
- 認識モードは 2 つです。ぬいぐるみモードはおしゃべり、おもちゃモードは前進・後退・右・左を赤外線で送ります。
- 返事は端末の中の音声合成で話します。声のモデルは女声の female2pf と男声の man2pf の 2 つです（v5 の pf の声。既定は female2pf）。声のモデルは 10 秒ほどの声の録音から作れます（学習のコードはこのリポジトリにはありません）。生成速度は、2026-11-13 に ATOMS3R（音声合成の作業領域は PSRAM）で v5 の female2（pf 前の声。同梱の pf の声で測り直した値ではありません）を測った定常 xRT が 0.65〜0.71 でした（日本語の 45 発話、音声の長さ 0.98〜7.0 秒。音声 92.88 ms 分を作る時間の中央値を 92.88 ms で割った値で、1 より小さければ話す時間より短い時間で作れます）。再生のアンダーラン（合成が間に合わずに音が途切れた回数）は 0 でした。作りながら順に再生します。
- 「歌って」と言うと、今の声で歌います。曲は初めから 3 曲（ジングルベル・どんぐりころころ・春よ来い）入っていて、設定の画面から 3 曲まで足せます（[歌をうたう](#sing)）。
- 赤外線の送り先は、内蔵の IR LED か、Grove につないだ外付けの IR ユニットから選べます。
- Grove につないだ SG90 サーボを、話している間だけゆっくり左右に動かせます（[サーボで動かす](#servo)）。
- 画面は 2 つです（PC の Chrome / Edge）。設定の画面（Web Bluetooth）は名前・音量・認識モード・IR のテスト送信と、時刻と東京の天気を端末へ送ります。書き込みの画面は、USB（Web Serial）ならアプリ・声のモデル・辞書・ユーザー辞書・起動語の書き換えと、旧い区画表の端末を新しい表にする移行、全体の書き込みをし、Bluetooth（Web Bluetooth）なら声のモデルと辞書を書き換えます（同じページの上の切り替えで選びます）。どちらも、公開ページ https://kabayan.github.io/nonkiai/ （GitHub Pages）で、clone も Python も無しに開けます（下の「公開ページで使う」）。

モデルの大きさは、すべて合わせて約 6 MB です（聞きとり 約 1.6 MB、音声合成 約 1.6 MB、読みの辞書 約 3.0 MB。いずれも INT8）。マイコンのフラッシュメモリに入っています。

<a id="s3"></a>

## 使っている技術・必要な環境

| 項目 | 内容 |
|---|---|
| ハードウェア | M5Stack ATOMS3R（ESP32-S3）、Atomic Voice Base、USB-C ケーブル |
| ファームウェア | ESP-IDF 5.4.4（`firmware/dependencies.lock`）、M5Unified、esp-dsp |
| 聞きとり | nonkiKWS（旧 stt32。ソースの写し `firmware/third_party/stt32` と重み `firmware/data/stt32` を同梱） |
| 音声合成 | sanoTTS-jp の写し（`firmware/third_party/sanoTTS-jp`）と、漢字の辞書（NAIST-JDIC の派生） |
| 画面 | HTML / JavaScript（Web Bluetooth・Web Serial、esptool-js） |
| 中継サーバ | Python 3（`tools/model_flasher_server.py`） |
| 公開ページ | GitHub Pages（`docs/`。画面と、中継サーバの応答を静的なファイルに書き出した `api/`） |
| ブラウザ | Chrome / Edge |

天気は [Open-Meteo](https://open-meteo.com/) から、画面を開いたブラウザが取得します。API キーは要りません。

<a id="s4"></a>

## デモ動画

準備中

<a id="s5"></a>

## 公開ページで使う

PC の Chrome / Edge があれば、clone も Python も要らずに、公開ページ（GitHub Pages）から ATOMS3R の設定と書き込みができます。

| 画面 | URL | つなぎ方 |
|---|---|---|
| 設定の画面 | https://kabayan.github.io/nonkiai/ | Bluetooth（Web Bluetooth） |
| 書き込みの画面 | https://kabayan.github.io/nonkiai/model-flasher.html | USB（Web Serial）または Bluetooth（ページの上の切り替え） |

- 書き込みの画面で書けるのは、このリポジトリに同梱のものです（pf の声 female2pf・man2pf、共通辞書、ユーザー辞書、ビルド済みのアプリ、起動語の重み（「のんきちゃん」の 1 つ）、全体の一式）。手元の中継サーバ（下の「ブラウザから書き込む」）が返すものと同じバイト列を、静的なファイルにして置いてあります。ボタンや文にある「中継サーバ」は、公開ページでは、ページと一緒に配られている同梱のファイルのことです。
- 公開ページの中身は、同期したときのコミットのものです（アプリは `firmware/prebuilt/` のビルド済みのもので、`build-info.json` に元のコミットが書いてあります）。`docs/` は同期のたびに作り直されるので、直接は直しません。
- 書き込みの手順（USB・Bluetooth・全体を書く）と、書くと元に戻せないことは、下の「実機への書き込み」「ブラウザから書き込む」と同じです。

<a id="s6"></a>

## ビルド

必要なもの:

- M5Stack ATOMS3R と Atomic Voice Base、USB-C ケーブル
- ESP-IDF 5.4.4（版は `firmware/dependencies.lock` に固定されています）

ESP-IDF の `export.sh` を読み込んだシェルで実行します。

```sh
cd firmware
idf.py set-target esp32s3
idf.py build
```

ソースと重みはリポジトリに入っています。ビルドのときにネットから取ってくるのは、ESP-IDF の依存コンポーネントだけです。

<a id="s7"></a>

## 実機への書き込み

<a id="s8"></a>

### ビルドせずに書く（いちばん手軽）

ESP-IDF が無くても、ビルド済みの一式（`firmware/prebuilt/`）をそのまま書けます。中身は `idf.py flash` が書くものと同じです（ブートローダー 0x0・パーティション表 0x8000・アプリ 0x10000・声のモデル female2pf の 0x187000（v5 の pf の声。声の値の記録は無い）・辞書 0x321000・音声認識の重み 0x601000）。ユーザー辞書（0x795000）は含まれません（`idf.py flash` も書きません。使うときは下の「ユーザー辞書」）。どのソースのコミットからビルドしたかは `firmware/prebuilt/build-info.json` に書いてあります。

どちらの方法でも ATOMS3R の今の中身は上書きされ、元には戻せません。

**公開ページで書く**（Chrome / Edge だけ。clone も Python も要りません）

1. https://kabayan.github.io/nonkiai/model-flasher.html を開きます。
2. 「端末に USB で接続」で ATOMS3R のポートを選びます。
3. 「全体を書く（idf.py flash と同じ）」で「中継サーバの一式を取得」（公開ページに置いてある、ビルド済みの一式です）を押し、「全体を書く」を押します。

**ブラウザで書く**（Python 3 と Chrome / Edge だけ。手元で画面を配ります）

1. リポジトリのルートで `python3 tools/model_flasher_server.py` を実行し、http://localhost:8095/ を開きます。
2. 「端末に USB で接続」で ATOMS3R のポートを選びます。
3. 「全体を書く（idf.py flash と同じ）」で「中継サーバの一式を取得」を押し、「全体を書く」を押します。

くわしくは下の「ブラウザから書き込む」を見てください。

**esptool で書く**（コマンド 1 行）

```sh
pip install esptool
cd firmware/prebuilt
esptool.py --chip esp32s3 -p <PORT> write_flash @flash_args
```

`<PORT>` は ATOMS3R のシリアルポートです（Linux なら `/dev/ttyACM0`、Windows なら `COM3` など）。esptool v5 では `esptool --chip esp32s3 -p <PORT> write-flash @flash_args` とも書けます。書き終わると ATOMS3R が再起動します。

<a id="s9"></a>

### ファイルの場所

書き込むファイルは、リポジトリの中の次の場所にあります。

| ファイル | 中身 | 使う場面 |
|---|---|---|
| `firmware/data/sanotts/v5/female2pf-v5-int8.bin` | 声のモデル female2pf（v5 の pf の女声。既定。声の値の記録は無い） | `idf.py flash`・ビルドせずに書く・ブラウザ（声の一覧に出る） |
| `firmware/data/sanotts/v5/man2pf-v5-int8.bin` | 声のモデル man2pf（v5 の pf の男声） | `idf.py flash`（`-DNK_MODEL_BIN` で指定）・ブラウザ（声の一覧に出る） |
| `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` | ユーザー辞書（v5-20261129d。pf の声と組。英単語入り）の領域イメージ（438,272 B） | 別に書く（0x795000。`idf.py flash` もビルド済みの一式も書かない）・ブラウザ（USB。「手元のユーザー辞書の領域イメージ」） |
| `firmware/data/sanotts/v5/userdict_region.bin` | 旧い 5 語のユーザー辞書の領域イメージ（64 KB。英単語は読めない） | ブラウザ（USB。「手元のユーザー辞書の領域イメージ」で選ぶ予備。中継サーバは区画表の移行の一式にだけ配る）。今の区画表にも前の区画表にも入る |
| `firmware/data/sanotts/k1_dict_4mb.bin` | 漢字の辞書 | `idf.py flash`・ブラウザ |
| `firmware/data/stt32/sing/weights_partition.bin` | 音声認識の重み（20 出力。「歌って」「ありがとう」が出る。形式は WKH3） | `idf.py flash`・ブラウザ（起動語の一覧の「のんきちゃん」）。ビルド済みの一式（`firmware/prebuilt/`）が書く重みも、その `flash_args` が指すこのファイル |
| `firmware/build/nonkiact2_sampler.bin` | アプリ（ビルドすると作られる） | `idf.py flash`・ブラウザ |
| `firmware/prebuilt/` | ビルド済みのブートローダー・パーティション表・アプリと、書き込み先の一覧（`flash_args`・`flasher_args.json`） | ビルドせずに書く |

<a id="s10"></a>

### USB で書き込む（初回）

```sh
idf.py -p <PORT> flash
```

`<PORT>` は ATOMS3R のシリアルポートです（Linux なら `/dev/ttyACM0` など）。初回はアプリ・声のモデル（既定は v5 の pf の女声 female2pf。v5 には声の値の記録はありません）・辞書・音声認識の重みをまとめて書き込みます。2 回目以降でアプリだけを変えたときは、`idf.py -p <PORT> app-flash` で足ります。ただし、区画表や声、音声認識の重みの形式が変わる更新（例: pf の声への移行、起動語の重みの形式 WKH3 への移行〔区画表の位置も動く〕）では `app-flash` では足りず、全体の書き込み（`idf.py -p <PORT> flash`）が要ります。音声認識の重みはアプリの量子化の表と組でないと、起動時に断られて聞き取りが始まりません（今のアプリは、現行の `stt32w` 区画に収まる 17〜21 出力の WKH3 重みを 1 本のアプリのまま差し替えて読めます。固定出力だった前のアプリや WKH2 までしか読めないアプリからの移行ではアプリと重みの更新が要り、ブラウザの USB の画面はアプリだけを書くときも端末に残る重みとの組を照らして、組でなければ書かずに止めます）。区画表が古い端末にアプリだけを書くと、声とアプリのフラグが食い違い、起動のログに赤い行（「声とアプリのフラグが食い違っている」）が出て、声が黙って変わります（ブラウザの画面はこの書き方を止めます）。区画表が今の世代でない端末（旧い世代・前の世代・DLS-234 の世代・DLS-247 の世代）は、全体を書き直して今の表にします（`idf.py flash`、またはブラウザの USB の画面の「全体を書く」）。書き込み済みのユーザー辞書は、旧い世代・前の世代・DLS-234 の世代では置き場所が変わるので残らず、書いた後に別に書きます。DLS-247 の世代から今の世代へは、ユーザー辞書の区画（0x795000 から 0x6B000 = 438,272 B）が同じ位置・同じ大きさのままなので、書き込み済みのユーザー辞書は残り、書き直さなくてかまいません（ブラウザの画面で、別のファームが入っていた端末へ書くときは、一式に含まれない領域を空にするので別です。下の「全体を書く」を見てください）。

旧い build ディレクトリから pf の v5 に移るときは、声のモデルとフラグを `-D` で全部明示すると確実です（モデルのパスと 3 つのフラグ）。既存の build ディレクトリは、前の configure のモデル（`NK_MODEL_BIN`）がキャッシュに残り、既定より優先されます。pf 前の声は、このリポジトリには入っていないので、`-D` 無しだと「model image is missing: …」で configure が止まります（その場合は、`-D` で pf の声を指定するか、build ディレクトリを作り直します）。

```sh
idf.py -DNK_MODEL_BIN="$PWD/data/sanotts/v5/female2pf-v5-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

`-D` 無しで build したときも、キャッシュに旧い既定（消した v2-excite の声のパスと PHRASE=1 / TAIL=1 / S_V=1.0f）がそのまま残っているだけなら、ビルドが新しい既定（v5）に移して警告を出します（v2-excite の声は同梱をやめたので、使い続ける設定はありません）。

声を男声（man2pf）にするときは、ビルドのときに重みを指定します（v5 の pf の男声）。

```sh
idf.py -DNK_MODEL_BIN="$PWD/data/sanotts/v5/man2pf-v5-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

ひとつ前の v2-excite の声（female2 / man2）は、使わなくなったので同梱をやめました（重み・bundle・声の値の記録を消しました）。今の写し（`firmware/third_party/sanoTTS-jp`、nonkiTTS-dev 8085c1e）は、v2-excite の声が使う SBV2 の句境界の規則（PHRASE_RULE_SBV2）を実装していないので、`-DNONKI_PHRASE_RULE_SBV2=1` は configure が止めます（DLS-231）。ビルドは声とフラグの組を照らし、食い違えば止まって直し方を出します。

<a id="s11"></a>

#### ユーザー辞書（任意）

ユーザー辞書（v5-20261129d。pf の声と組。共通の語表と英単語。AI・どこから・寒がり・在り・在る も入っています）は、`idf.py flash` もビルド済みの一式も書きません。使うときは別に書きます（区画表は 0x795000 から 438,272 B）。SUD1 のヘッダ込みで 437,441 B なので、DLS-234 の世代の 128 KB（0x7E0000）にも、前の区画表の 64 KB（0x620000）にも入りません。書き込みは、どこで実行するかでファイルのパスが変わります。

ビルドして `idf.py flash` で書いた場合は、`firmware` ディレクトリで実行します（ESP-IDF の `export.sh` を読み込んだシェル）。

```sh
cd firmware
python -m esptool --chip esp32s3 -p <PORT> write_flash 0x795000 data/sanotts/v5/userdict_v5_20261129d_region.bin
```

ビルド済みの一式（`firmware/prebuilt/`）で書いた場合は、`firmware/prebuilt` ディレクトリで実行します（`pip install esptool` した環境）。

```sh
cd firmware/prebuilt
esptool.py --chip esp32s3 -p <PORT> write_flash 0x795000 ../data/sanotts/v5/userdict_v5_20261129d_region.bin
```

<a id="s12"></a>

### ブラウザから書き込む

PC の Chrome / Edge から USB（Web Serial）または Bluetooth（Web Bluetooth）で ATOMS3R に書き込めます。ページの上の切り替えで経路を選びます。ほかのサーバーやネットのサービスは要りません（USB の画面が読み込む esptool-js だけはネットから取ります）。USB はアプリ・声のモデル・辞書・ユーザー辞書・起動語を書けて、初めての ATOMS3R（出荷時のファームなど、別のファームが入っているもの）や旧い区画表の ATOMS3R には「全体を書く」を使います。Bluetooth は声のモデルと辞書だけを書けます（アプリ・区画表・ユーザー辞書・起動語は書けません）。以下は USB の説明で、Bluetooth は最後の「Bluetooth で書く」です。

1. リポジトリのルートで次を実行し、http://localhost:8095/ を開きます。Web Serial は HTTPS か localhost でしか動かないので、手元で画面を配ります（clone が要らないときは、上の「公開ページで使う」）。

   ```sh
   python3 tools/model_flasher_server.py
   ```

2. 「端末に USB で接続」で ATOMS3R のポートを選びます。別のファームが入っていると「端末に nonkiact2 のパーティション表がありません」と出ますが、接続はそのまま残ります。下の「全体を書く」に進んでください。
3. 書くものを選びます。
   - 声のモデル（v5）: 「声の一覧を取得」を押すと、手元の v5 の pf の声（`firmware/data/sanotts/v5/` の female2pf と man2pf。表示は `female2pf-v5` / `man2pf-v5`）が一覧の先頭に出ます。選んで「選んだ重みを取得」を押します。画面は、重みの語彙の行数（v5 は 58 行）とフラグの組が合っていること、端末のアプリのフラグ（`512,1,0,0,1`）と一致することを確かめてから書きます。声の値の記録（v5 は k=1 整形なし・vnoise 0.03 で、記録なしと同じ音）もいっしょに書き、端末の名前は `female2pf-v5` / `man2pf-v5` になります。
   - 声のモデルの bundle の ZIP: 「手元のモデル bundle（.zip）を選択」で選びます。素の `.bin` は選べません。v5 の bundle の ZIP が要るとき（「手元のモデル bundle」で選ぶ・別の PC へ渡す）は、`python3 tools/local_bundles.py <出力先>` で重みから作れます（ZIP は置いていません。同じ重みから毎回同じバイト列ができます）。ひとつ前の v2-excite の bundle は同梱をやめました。
   - 共通辞書（本辞書）: `firmware/data/sanotts/k1_dict_4mb.bin`
   - ユーザー辞書（声ごと）: 手元の v5 の声を選ぶと、その声と組のユーザー辞書（v5-20261129d。英単語入り。今の区画表のとき）が「ユーザー辞書（声ごと）」の欄にいっしょに入ります。端末の共通辞書（本辞書）が、組の共通辞書と同じと「照合」で確かめられたときだけ書けます。声と組でない手元のものは、「手元のユーザー辞書の領域イメージ」で `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` を選びます（予備）。端末の中身と同じなら書きません。
   - アプリ: `firmware/build/nonkiact2_sampler.bin`（ビルドした場合）
4. 「照合」で違うものを確かめ、「書き込む」を押します。

書き込みが途中で切れたときは、もう一度つないで「照合」からやり直してください。アプリが起動しなくなったときは、下の「全体を書く」か `idf.py -p <PORT> flash` で書き直せます。

<a id="s13"></a>

#### Bluetooth で書く

ページの上の切り替えで「Bluetooth（Web Bluetooth）」を選び（`http://localhost:8095/#ble` でも開けます）、「端末を探して接続」→ 声の一覧（USB と同じ。手元の v5 の声が先頭）か辞書を選び、「端末の中身と照合」→「このモデルを書き込む」を押します。USB のケーブルは要りませんが、次のことに気をつけてください。

- 書けるのは声のモデル（と声の値の記録）と辞書のどちらか 1 つです。アプリ・区画表・ユーザー辞書は書けません（端末の書き込み口が、声のモデルと辞書の 2 つの領域だけだからです）。v5 の声に付けるユーザー辞書は USB の画面で書いてください。
- 旧い区画表の端末には v5 の声が入りません。Bluetooth では区画表を書けないので、画面は書かずに理由を出します。USB の「全体を書く」で今の表にしてください。
- Bluetooth で書いたあとに声が出なかった事例が 1 件あり、原因はまだ分かっていません。書いたあとは USB を一度抜いて差し直し、端末の電源を入れ直してください。

<a id="s14"></a>

#### 全体を書く（`idf.py flash` と同じ一式）

画面は `firmware/build/flasher_args.json` が並べるファイルを、`idf.py flash` と同じアドレスに書きます。ビルドしていなければ（`firmware/build/` が無ければ）、ビルド済みの `firmware/prebuilt/flasher_args.json` を使います。

1. 接続したあと、「全体を書く（idf.py flash と同じ）」の「中継サーバの一式を取得」を押します。ブートローダー・パーティション表・アプリ・声のモデル（v5 は声の値の記録なし）・辞書・音声認識の重みが一覧に出ます。
2. 「全体を書く」を押し、確認で OK を押します。全部で約 8 MB あるので数分かかります。書いたあとは、領域ごとに端末の中身を照合してから端末をリセットします。

今の中身は保存しないので、元のファームには戻せません。別のファームが入っていた ATOMS3R では、一式に含まれない設定の領域（nvs・phy_init・userdict）も空にします。nonkiai（旧 nonkiact2）を書いたことのある ATOMS3R では、設定（nvs）は残ります。ユーザー辞書（userdict）は、今の世代と DLS-247 の世代の ATOMS3R では残り（位置・大きさが同じです）、旧い世代・前の世代・DLS-234 の世代の ATOMS3R では残りません（置き場所が変わるので、書いた後に別に書きます）。

<a id="s15"></a>

## 設定の画面を開く

公開ページなら、https://kabayan.github.io/nonkiai/ を Chrome / Edge で開き、「つなぐ」で ATOMS3R（端末名 `nonkiai`。以前の版は `nonkiact2`、以前つないだことのある PC やスマホでは OS が覚えた古い名前が出ることがあります）を選びます（Bluetooth）。手元で配るときは、次のとおりです。

1. リポジトリのルートで `python3 tools/model_flasher_server.py` を実行します。
2. http://localhost:8095/index.html を Chrome / Edge で開き、「つなぐ」で ATOMS3R（`nonkiai`）を選びます（Bluetooth）。

<a id="sing"></a>

## 歌をうたう

「のんきちゃん」と呼んで合図の音が鳴ったあと、「歌って」と言うと、のんきちゃんが今の声で 1 曲歌います。PC はつながなくてかまいません。

- **歌う曲**: 初めから入っている 3 曲（ジングルベル・どんぐりころころ・春よ来い）と、足した曲の中から選ばれます。続けて頼むと、前と違う曲を歌います。
- **止める**: 歌の最中に本体の画面ボタンを押すと止まります。歌っている間は、呼びかけには答えません。
- **曲を選ぶ・足す・消す**: 設定の画面（https://kabayan.github.io/nonkiai/settings.html ）の「歌」の欄でできます。
  - 一覧の曲を選んで歌わせられます。
  - 曲のテキスト（歌詞・音の高さ・長さを 1 音ずつ書いたもの）を貼ると、試しに歌わせてから本体に保存できます。足せるのは 3 曲までで、電源を切っても残ります。
  - 同じ欄に、曲のテキストを対話型の AI に作らせるためのプロンプトがあり、コピーして使えます。著作権の保護期間の中にある歌詞や旋律は入れないでください。
  - 曲は消せます。初めから入っている曲は「歌わない」ようにするだけで、あとで戻せます。歌える曲が 1 曲だけのときは消せません。
- **書き込み**: 「歌って」が聞きとれるのは、19 出力以上の聞きとりのモデルです（同梱は「ありがとう」も入った 20 出力の WKH3）。前の版から更新するときは、アプリと一緒に起動語（聞きとりのモデル）も書いてください（区画表が前の世代の端末は、USB の「全体を書く」でまとめて更新します）。書き込みの画面は、組み合わせが合わないときは止めて案内します。

<a id="servo"></a>

## サーボで動かす（なかよし！ロボっこキット）

Grove につないだ SG90 サーボを、話している間だけゆっくり左右に動かせます。サーボの可動域とホーンの取り付け位置は、[なかよし！ロボっこキット](https://github.com/hayakawagomichan/robokko)（ATOM S3R の顔表示と SG90 サーボで動く、手のひらサイズのロボットのキット。プログラム・作り方・3D 印刷データが公開されています）を調べて合わせました。ロボっこキットのソースやファームは使っていません（nonkiai のサーボの制御は自作です）。

- **配線**: ロボっこキットの「5. サーボをつなぐ」と同じです（Grove の黄 = G2 を信号、赤 = 5V、黒 = GND。白 = G1 は使いません）。SG90 は製品によって線の色が違うので、購入品の仕様で確かめてください。
- **有効にする**: のんきちゃんの画面（https://kabayan.github.io/nonkiai/ ）の「サーボ（SG90）」を有効にします。既定は無効で、無効のときは Grove の端子に何も出しません。外付けの IR ユニットと同じ端子（G2）を使うので、どちらか一方だけ使えます。
- **動き**: 電源を入れると初期の位置（65°）へ動き、話している間だけ 20〜65° をゆっくり往復し、話し終えたらその場で止まります。何もしていないときは、顔の瞬きに合わせて 8° だけ動きます。
- **ホーンの取り付け・キャリブレーション**: 設定の画面（https://kabayan.github.io/nonkiai/settings.html ）のサーボの欄で「何もしていないとき瞬きに合わせて動く」を外し、角度（20〜65°）を送って止めた状態で取り付けます。ロボっこキットのホーンの取り付け位置は 20° です（キットではダブルクリックで動かす位置）。終わったらチェックを戻します。

nonkiai は ATOMS3R に Atomic Voice Base を重ねて使います。Voice Base を重ねた本体も、ロボっこキットの 3D 印刷の部品に収まりました（USB 給電のために、部品に穴をあけました）。

<a id="s17"></a>

## ライセンス

ルートの `LICENSE`（MIT）がかかるのは、このリポジトリの自作のコードだけです。同梱物はそれぞれのライセンスに従います。

| 対象 | ライセンス |
|---|---|
| 自作のコード | MIT（`LICENSE`） |
| v5 の pf の声 female2pf / man2pf（`firmware/data/sanotts/v5/*pf-v5-int8.bin`） | MIT（`firmware/data/sanotts/v5/LICENSE`。nonkiTTS 公開版 v5-20261130-01 と同じ）。帰属と利用の制限は `firmware/data/sanotts/v5/NOTICE.md` |
| ユーザー辞書 v5-20261129d（`firmware/data/sanotts/v5/userdict_v5_20261129d*.bin`） | CEFR-J Wordlist 1.5（出典の明記が必要）・kanalizer（MIT）・CMU Pronouncing Dictionary（BSD 型）を使って作った語表。`firmware/data/sanotts/v5/NOTICE.md` |
| 音声認識 nonkiKWS（旧 stt32）のソースの写しと重み（`firmware/third_party/stt32`・`firmware/data/stt32`） | Apache-2.0（Copyright 2026 adlib ltd.）。第三者の表記は `firmware/third_party/stt32/firmware/components/nonkikws_wakehubert/NOTICE`・`firmware/third_party/stt32/firmware/components/nonkikws/NOTICE` |
| 漢字の辞書 `k1_dict_4mb.bin` | NAIST-JDIC の派生（修正 BSD、`firmware/data/sanotts/COPYING.naist-jdic`） |
| sanoTTS-jp のソースの写し | `firmware/third_party/sanoTTS-jp` の `LICENSE` / `NOTICE.md` |
| 姿勢推定 x-io Fusion の写し | MIT（`firmware/third_party/Fusion/LICENSE.md`） |
| Open JTalk 由来のコード | 各 `COPYING` / `LICENSE.open_jtalk` |

v5 の pf の声 female2pf / man2pf は、nonkiTTS 公開版（https://github.com/kabayan/nonkiTTS 、`release.json` v5-20261130-01）と同じ重みです。

1. 学習素材の音声は、Irodori-TTS v4.1 Small（Aratako/Irodori-TTS-v4.1-Small、MIT）で作りました。実在の人の録音は使っていません。文は ROHAN4600（CC0-1.0）・ITA コーパス（パブリックドメイン / Unlicense）・AICA コーパス（CC0-1.0）・COEIROINK コーパス（パブリックドメイン / Unlicense）です。
2. その音声だけから、sanoTTS-jp を参考に作り直した nonkiTTS v5 の構成で声のモデルを学習しました。つくよみちゃんコーパス由来の教師・ラベル・重みは使っていません。
3. Irodori-TTS の model card の Ethical Restrictions に合わせ、この声の利用者にも、他人の声へのなりすまし（本人の明示的な同意がない場合）と、人を誤解させる・誤情報を広める目的での利用をしないよう求めます（全文は `firmware/data/sanotts/v5/NOTICE.md`）。

# 導入と設定

[README へ戻る](../README.md) | [English](setup.en.md)

## 必要な環境

M5Stack ATOMS3R と Atomic Voice Base、または M5Stack の StackChan、USB-C ケーブル、PC の Chrome / Edge が必要です。手元でビルドするときは ESP-IDF 5.4.4、手元で画面を配るときは Python 3 を使います。

<a id="s5"></a>

## 公開ページで使う

PC の Chrome / Edge があれば、clone も Python も要らずに、公開ページ（GitHub Pages）から ATOMS3R の設定と書き込みができます。

| 画面 | URL | つなぎ方 |
|---|---|---|
| 設定の画面 | https://kabayan.github.io/nonkiai/ | Bluetooth（Web Bluetooth） |
| 書き込みの画面 | https://kabayan.github.io/nonkiai/model-flasher.html | USB（Web Serial）または Bluetooth（ページの上の切り替え） |

- 公開の USB 書き込み画面では、日本語 9 声・英語 8 声、標準語・関西弁のユーザー辞書、英語の辞書、会話の台本、ビルド済みのアプリ、起動語「のんきちゃん」と全体の一式を選べます。機種に合うファイルが使われます。画面の「中継サーバ」は公開ページと一緒に配られる同梱ファイルを指します。
- 公開ページの中身は、同期したときのコミットのものです（アプリは `firmware/prebuilt/` のビルド済みのもので、`build-info.json` に元のコミットが書いてあります）。`docs/` は同期のたびに作り直されるので、直接は直しません。
- 書き込みの手順（USB・Bluetooth・全体を書く）と、書くと元に戻せないことは、下の「実機への書き込み」「ブラウザから書き込む」と同じです。

<a id="s6"></a>

## ビルド

必要なもの:

- M5Stack ATOMS3R と Atomic Voice Base（または M5Stack の StackChan）、USB-C ケーブル
- ESP-IDF 5.4.4（版は `firmware/dependencies.lock` に固定されています）。配布用のビルド済み一式は ESP-IDF 5.5 で作られています。

ESP-IDF の `export.sh` を読み込んだシェルで実行します。

```sh
cd firmware
idf.py set-target esp32s3
idf.py build
```

StackChan 向けは、別のビルドディレクトリと設定でビルドします（区画表は 16 MB の `partitions_stackchan.csv`）。

```sh
cd firmware
idf.py -B build_stackchan -D SDKCONFIG=sdkconfig.stackchan -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.stackchan" build
```

ソースと重みはリポジトリに入っています。ビルドのときにネットから取ってくるのは、ESP-IDF の依存コンポーネントだけです。

<a id="s7"></a>

## 実機への書き込み

<a id="s8"></a>

### ビルドせずに書く（いちばん手軽）

ビルド済みの一式は ATOMS3R 用が `firmware/prebuilt/`、StackChan 用が `firmware/prebuilt-stackchan/` です。どちらもブートローダー（0x0）、パーティション表（0x8000）、アプリ（0x10000）に加えて、次のファイルを書きます。元のコミットと書き込むファイルの一覧は各一式の `build-info.json` にあります。ユーザー辞書と会話の台本は USB の書き込み画面で別に書けます。

| ファイル | ATOMS3R | StackChan |
|---|---|---|
| 既定の声 female2pf | 0x1D2000 | 0x1D7000 |
| 共通辞書 | 0x30C000 | 0x321000 |
| 音声認識の重み | 0x5EC000 | 0x601000 |
| 字幕フォント | — | 0x800000 |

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
| `artifacts/tts-r256/female2pf-v5-r256-int8.bin` | 声のモデル female2pf（v5 の pf の女声。幅 256。既定） | `idf.py flash`・ビルドせずに書く・ブラウザ（声の一覧に出る） |
| `artifacts/tts-r256/man6qx-v5-r256-int8.bin` | 声のモデル man6qx（v5 の pf の男声。幅 256） | `idf.py flash`（`-DNK_MODEL_BIN` で指定）・ブラウザ（声の一覧に出る） |
| `firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin` | 標準語の共通ユーザー辞書の領域イメージ | USB で別に書く |
| `firmware/data/sanotts/v5/userdict_man4_standard.bin` | man4 専用の標準語ユーザー辞書 | USB で声と一緒に書く |
| `firmware/data/sanotts/v5/userdict_kansai.bin` | 日本語 9 声共通の関西弁ユーザー辞書 | USB で声と一緒に書く |
| `firmware/data/talk/` | 標準語と関西弁の会話の台本 | USB の「台本を書く」 |
| `firmware/data/sanotts/k1_dict_4mb.bin` | 漢字の辞書 | `idf.py flash`・ブラウザ |
| `firmware/data/stt32/sing/weights_partition.bin` | 音声認識の重み（21 出力。「歌って」「ありがとう」「おはなし」が出る。形式は WKH3） | `idf.py flash`・ブラウザ（起動語の一覧の「のんきちゃん」）。ビルド済みの一式（`firmware/prebuilt/`）が書く重みも、その `flash_args` が指すこのファイル |
| `firmware/build/nonkiact2_sampler.bin` | アプリ（ビルドすると作られる） | `idf.py flash`・ブラウザ |
| `firmware/prebuilt/` | ビルド済みのブートローダー・パーティション表・アプリと、書き込み先の一覧（`flash_args`・`flasher_args.json`） | ビルドせずに書く |
| `firmware/prebuilt-stackchan/` | StackChan 向けのビルド済みの一式（`flash_args` が字幕のフォント `firmware/data/fonts/japan_gothic_p_32.u8g2` も 0x800000 に書く） | StackChan にビルドせずに書く・ブラウザ（StackChan をつないだとき） |

<a id="s10"></a>

### USB で書き込む（初回）

```sh
idf.py -p <PORT> flash
```

`<PORT>` は端末のシリアルポートです。アプリだけが変わり、区画表・声・起動語との組み合わせが合う場合は `idf.py -p <PORT> app-flash` で更新できます。起動語が旧形式の場合は、対応するアプリと重みを一緒に更新してください。

今の区画表ではユーザー辞書を 512 KiB に広げ、台本の区画を追加しました。前の版の端末を更新するには、USB の「区画表の移行」の案内に従うか「全体を書く」を選びます。移行が使えるのはアプリと声の区画だけが変わる場合です。直前の区画表から今の区画表へは「全体を書く」を使い、そのあとユーザー辞書と台本を書きます。

旧い build ディレクトリから幅 256 の pf の v5 に移るときは、声のモデルとフラグを `-D` で全部明示すると確実です（モデルのパスと、復号器の幅 `NONKI_DEC_HEAD`、3 つのフラグ。ファームの既定の `NONKI_DEC_HEAD` は 256 で、同梱の声も幅 256 です。幅が合わないと configure が止まります）。既存の build ディレクトリは、前の configure のモデル（`NK_MODEL_BIN`）がキャッシュに残り、既定より優先されます。幅 512 の旧い声や pf 前の声は、このリポジトリには入っていないので、キャッシュにそれらが残った build ディレクトリで `-D` 無しだと「model image is missing: …」で configure が止まります（その場合は、`-D` で声を指定するか、build ディレクトリを作り直します）。

```sh
idf.py -DNK_MODEL_BIN="$PWD/../artifacts/tts-r256/female2pf-v5-r256-int8.bin" -DNONKI_DEC_HEAD=256 \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

`-D` 無しで build したときも、キャッシュに旧い既定（消した v2-excite の声のパスと PHRASE=1 / TAIL=1 / S_V=1.0f）がそのまま残っているだけなら、ビルドが新しい既定（v5）に移して警告を出します（v2-excite の声は同梱をやめたので、使い続ける設定はありません）。

声を男声（man6qx）にするときは、ビルドのときに重みを指定します（v5 の pf の男声。幅 256）。

```sh
idf.py -DNK_MODEL_BIN="$PWD/../artifacts/tts-r256/man6qx-v5-r256-int8.bin" \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash
```

ひとつ前の v2-excite の声（female2 / man2）は、使わなくなったので同梱をやめました（重み・bundle・声の値の記録を消しました）。今の写し（`firmware/third_party/sanoTTS-jp`、nonkiTTS-dev c14ec11）は、v2-excite の声が使う SBV2 の句境界の規則（PHRASE_RULE_SBV2）を実装していないので、`-DNONKI_PHRASE_RULE_SBV2=1` は configure が止めます（DLS-231）。ビルドは声とフラグの組を照らし、食い違えば止まって直し方を出します。

<a id="s11"></a>

#### ユーザー辞書（任意）

USB の書き込み画面で日本語・方言・声を選ぶと、組のユーザー辞書が選ばれます。標準語は man4 専用と他の声の共通辞書、関西弁は全 9 声共通です。書き込み画面は、拍の高低を読めないアプリには関西弁の辞書を書きません。先に対応するアプリへ更新してください。

ユーザー辞書は ATOMS3R では 0x780000、StackChan では 0xA80000 です。台本は ATOMS3R では 0x1A6000、StackChan では 0x880000 です。「全体を書く」や `idf.py flash` の一式とは別に、USB で書けます。

<a id="s12"></a>

### ブラウザから書き込む

Chrome / Edge で公開の書き込み画面を開くか、リポジトリのルートで `python3 tools/model_flasher_server.py` を実行して http://localhost:8095/ を開きます。

1. USB で端末をつなぎ、「端末に USB で接続」でポートを選びます。画面が機種と現在の声を表示します。
2. 言語を選びます。日本語では標準語・関西弁を選んでから声を選びます。声はリストから選べます。英語を選ぶと、声と組の英語辞書が選ばれます。
3. 起動語を選び、「書く」を押します。画面がアプリ、辞書、声、ユーザー辞書、起動語、台本の組み合わせを確認し、必要なファイルを書きます。
4. 個別に書くときは「詳しい設定」を開きます。台本を差し替える手順は[台本を書く](features.md#talk-script)を参照してください。手元の声はモデル bundle（.zip）で選べます。`python3 tools/local_bundles.py <出力先>` で同梱の重みから作れます。

途中で切れたら再接続して「照合」からやり直します。アプリが起動しないときは「全体を書く」か `idf.py -p <PORT> flash` で書き直せます。

<a id="s13"></a>

#### Bluetooth で書く

ページの上の切り替えで「Bluetooth（Web Bluetooth）」を選び（`http://localhost:8095/#ble` でも開けます）、「端末を探して接続」→ 声の一覧（USB と同じ。手元の v5 の声が先頭）か辞書を選び、「端末の中身と照合」→「このモデルを書き込む」を押します。USB のケーブルは要りませんが、次のことに気をつけてください。

- 英語の声と英語の辞書、台本は USB で書きます。
- 書けるのは声のモデル（と声の値の記録）と辞書のどちらか 1 つです。アプリ・区画表・ユーザー辞書は書けません（端末の書き込み口が、声のモデルと辞書の 2 つの領域だけだからです）。v5 の声に付けるユーザー辞書は USB の画面で書いてください。
- 旧い区画表の端末には v5 の声が入りません。Bluetooth では区画表を書けないので、画面は書かずに理由を出します。USB の「全体を書く」で今の表にしてください。
- Bluetooth で書いたあとに声が出なかった事例が 1 件あり、原因はまだ分かっていません。書いたあとは USB を一度抜いて差し直し、端末の電源を入れ直してください。

<a id="s14"></a>

#### 全体を書く（`idf.py flash` と同じ一式）

画面は `firmware/build/flasher_args.json` が並べるファイルを、`idf.py flash` と同じアドレスに書きます。ビルドしていなければ（`firmware/build/` が無ければ）、ビルド済みの `firmware/prebuilt/flasher_args.json` を使います。

1. 接続したあと、「全体を書く（idf.py flash と同じ）」の「中継サーバの一式を取得」を押します。ブートローダー・パーティション表・アプリ・声のモデル・辞書・音声認識の重みが一覧に出ます。
2. 「全体を書く」を押し、確認で OK を押します。ATOMS3R では一式が約 7.58 MB あるので数分かかります。書いたあとは、領域ごとに端末の中身を照合してから端末をリセットします。

「全体を書く」では元のファームを保存しません。別のファームが入っていた端末では設定の区画も初期化します。nonkiai の旧版から更新するときは設定（NVS）を引き継ぎます。区画表の更新でユーザー辞書の場所が移るため、更新後にユーザー辞書と台本を書いてください。

<a id="s15"></a>

## 設定の画面を開く

公開ページなら、https://kabayan.github.io/nonkiai/ を Chrome / Edge で開き、「つなぐ」で ATOMS3R（端末名 `nonkiai`。以前の版は `nonkiact2`、以前つないだことのある PC やスマホでは OS が覚えた古い名前が出ることがあります）を選びます（Bluetooth）。手元で配るときは、次のとおりです。

1. リポジトリのルートで `python3 tools/model_flasher_server.py` を実行します。
2. http://localhost:8095/index.html を Chrome / Edge で開き、「つなぐ」で ATOMS3R（`nonkiai`）を選びます（Bluetooth）。

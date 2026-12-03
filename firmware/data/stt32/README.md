# stt32 の生成済み重み

起動語モデルの組（`qlayout.h` と `weights_partition.bin`）は 2 つある。アプリに焼く組は、`firmware/CMakeLists.txt` の `NK_STT32_SING` が決める。

| 組 | 置き場 | 出力の数（NC） | layout_id | 「歌って」 | 焼くビルド |
|---|---|---:|---|---|---|
| **既定** | `sing/` | 19 | `0x49294d29` | 出る | 既定のビルド（`NK_STT32_SING=ON`。2026-12-03 に既定にした） |
| 前の既定 | このディレクトリの直下 | 18 | `0x0f777cc1` | 出ない | `-DNK_STT32_SING=OFF` |

## どの組をアプリに焼くか

既定のビルド（`idf.py build` / `idf.py app`）は 19 出力で、`stt32w` にも `sing/weights_partition.bin` を焼く（configure の最後に `stt32w image (NK_STT32_SING=ON): …/sing/weights_partition.bin` と出る）。
18 出力で作るときは、既定の `build/` を壊さないよう別のディレクトリで、`firmware/` から 1 行:

```sh
idf.py -B build_legacy18 -DNK_STT32_SING=OFF -DSDKCONFIG="$PWD/build_legacy18/sdkconfig" app
```

（このビルドは configure のたびに警告（`NK_STT32_SING=OFF: 起動語モデルは 18 出力（data/stt32/ の直下）で作る。「歌って」は出ない。…`）を出す。アプリの目印は `NKSTT32L0f777cc1` になる。）

- **組が合わないと動かない**: アプリの出力の数（NC）と layout_id は、端末の `stt32w` の重みと同じでなければならない。違うと、端末は起動時に重みを断り（`ESP_LOGE`、`stt32_wakehubert_init` が失敗）、聞き取りが始まらない。
  既定のビルドの `idf.py flash` はアプリと `stt32w`（19 出力）を同じビルドで書くので揃う。アプリだけを書く `app-flash` は、端末の `stt32w` が同じ出力の数のときだけ使える
  （18 出力のままの端末に 19 出力のアプリを `app-flash` すると合わない。USB の書き込み画面の「起動語」で 19 出力の重みも書く、または `idf.py flash`）。
- **古い build ディレクトリ**: `NK_STT32_SING=OFF` を覚えた build ディレクトリ（前の既定のまま configure したもの）は、既定を替えても 18 出力のままになる（CMake の `option()` はキャッシュの値を上書きしない）。
  configure のたびに上の警告が出る。19 出力にするには `-DNK_STT32_SING=ON` を付けて configure し直すか、build ディレクトリを作り直す。
- **書き込み画面**: 中継サーバ（`tools/model_flasher_server.py`）は、アプリに焼く `qlayout.h`（`WAKE_LAYOUT`。既定は `sing/qlayout.h`）を基準に、一覧の起動語を照らす。下の「ほかの起動語の重み」を参照。
  公開の `firmware/prebuilt/` は、作り直すまで 18 出力のアプリ（目印 `0f777cc1`）のまま（`docs/model-flasher.md`）。

## 18 出力の組（直下。`NK_STT32_SING=OFF`）

元: stt32 `feature/nonkiact2-integration` の `8a87728815c5f8c16cff3dff30ee7662c27b658e`
（stt32 DLS-1106。重みのイメージを WKH2 にした版。引き渡しは stt32 の `docs/handoff_nonkiact2_wkh2_20261123.md`）。
重みは z（18 クラス、17 意図＋起動語 のんきちゃん、stt32 DLS-1073 / stt32 DLS-1082）。blob は WKH1 の版と同じ
（stt32 `30d878c1da083ed8016a548e8a7936595de45bf0` の z、md5 `d754c19556912c118f4e54352f748837`）で、変わったのは見出しだけ
（16 B の WKH1 → 128 B の WKH2。量子化シフトを `qlayout.h` から見出しへ移した）。
生成物は upstream の git 管理外なので、このディレクトリに保存する。

| ファイル | サイズ (B) | SHA-256 |
|---|---:|---|
| `weights_partition.bin`（WKH2。見出し 128 B + blob 1,649,216 B） | 1,649,344 | `d0a9ceaabbbe2387171fe0d12b1890e6e362d50a5047319c9d2c69e072374255` |
| `qlayout.h`（NC 18、layout_id `0x0f777cc1`） | 4,591 | `3fce24137f0ab5c41a90aa4c6a678df7390e8740528494e1436eac8da95d835f` |
| 参考: `weights_partition.bin` の 128 B 以降（blob。WKH1 の版の元 `weights.bin` と同じ） | 1,649,216 | `ef5f7442ace5d1feac9e01cdb09dfeac5878eaf3c0a4e8b40bbfce19350ca404` |

見出しの値: 起動語 id `nonkichan`、表示名 `のんきちゃん`、NC 18、NNET 10、CRC32 `0xc564f4fe`。

## 19 出力の組（`sing/`。既定。「歌って」入り）

stt32 `af5feda` と同時に作成した 19 出力（起動語「のんきちゃん」、stt32 DLS-1111）を `sing/` に置く。元は `/mnt/usb/voicesamples/stt32/artifacts/sing_intent_20261203/selected/`。
2026-12-03 に、試験用から既定のビルドが焼く組にした（利用者が決めた。DLS-256 の「新モデルを既定にする」）。

| ファイル | サイズ (B) | SHA-256 |
|---|---:|---|
| `sing/weights_partition.bin`（WKH2、layout ID `0x49294d29`） | 1,650,624 | `439d14d44bba33abd933274eba82cc92332e7aceb51a7f11957fe2d0664aa9f6` |
| `sing/qlayout.h`（NC 19） | 4,593 | `03df86faeaad5af1b520cc6ca78e3084dd754cf907f2eda8275c5b7c1caf8091` |
| 参考: `sing/weights_partition.bin` の 128 B 以降（blob） | 1,650,496 | `583e88669218a79685deb6809818e9e6b6adefaf0105c99cf0c85afae18cc0f6` |

見出しの値: 起動語 id `nonkichan`、表示名 `のんきちゃん`、NC 19、NNET 10、CRC32 `0x0a4c2ba9`。stt32 の `regen_wakehubert_weights.py --check`（`--qlayout sing/qlayout.h` つき）は `check OK`（2026-12-03）。
`stt32w` には 64 B 余る（18 出力は 1,344 B）。使える起動語は「のんきちゃん」だけ（ずんだもん・つくよみちゃんの 19 出力のモデルはまだ無い）。
`idf.py flash` はアプリと、この `stt32w` の重みを書く。

## イメージの見出し（WKH2、128 B、リトルエンディアン）

| 位置 | 中身 |
|---:|---|
| 0 | `"WKH2"` |
| 4 | u32 blob 長 |
| 8 | u16 見出し長（128） |
| 10 | u8 NC（クラス数） |
| 11 | u8 NNET（分類器の本数） |
| 12 | u32 layout_id（NC と `qlayout.h` の `OFF_*` 全部の CRC32） |
| 16 | u32 blob の CRC32（`zlib.crc32`） |
| 20 | u8 × 39 の量子化シフトと乗数（右シフトは 1〜62、3 番目の `SN` は乗数で 1〜255） |
| 59 | 起動語 id（ASCII、16 B、NUL 詰め） |
| 75 | 表示名（UTF-8、32 B、NUL 詰め） |
| 107〜127 | 0 |

blob は 128 B の位置から始まる。以前の WKH1 は 16 B（`WKH1`・little-endian u32 の blob 長・予約 8 B）で、シフトは `qlayout.h` に
コンパイル時の定数として入っていた。今はモデルごとのシフトがイメージにあり、`qlayout.h` には構造（`OFF_*`・`STT32_WH_NC`・
`STT32_WH_LAYOUT_ID`）だけが残る。アプリ 1 本のまま `stt32w` に書く重みだけで起動語を替えられるのは、このため（DLS-229）。
書き出しと読み取りの実装は stt32 の `tools/wkh2.py`。

ファームは起動時に見出しを確かめ、WKH1 のイメージ、NC・NNET・layout_id がファームと違うもの、シフトが範囲外のもの、blob が短いものを拒否する
（`ESP_LOGE` を出し、`stt32_wakehubert_init` が失敗を返す）。CRC32 はファームでは確かめないので、書く側で確かめる。

## 書く前の検査

```sh
python3 /path/to/stt32/tools/regen_wakehubert_weights.py --check firmware/data/stt32/sing/weights_partition.bin --qlayout firmware/data/stt32/sing/qlayout.h   # 既定の 19 出力
python3 /path/to/stt32/tools/regen_wakehubert_weights.py --check firmware/data/stt32/weights_partition.bin --qlayout firmware/data/stt32/qlayout.h             # 18 出力
```

終了コードが 0（`check OK`）なら合格。見るのは magic・見出し長・NC・NNET・layout_id・blob 長・CRC32・シフトの値域で、`--qlayout` を付けると
NC と layout_id を `qlayout.h` とも照らす。1 つでも違えば `NG:` を出して終了コード 1。

## 作り方（Python 標準ライブラリのみ）

z は、WKH1 の版の元（旧形式の `weights.bin` と `qlayout.h`。`S_*` を持つ）から、stt32 の `--repack` で作った。学習はしない。
入力は `/mnt/usb/voicesamples/stt32/artifacts/wkh2_images_20261123/_old_wkh1/generated_z/`（`weights.bin` は上の blob、`qlayout.h` は
SHA-256 `505cd7b88dec4f990ffdb22bf8a09b277c808342bf42b430b0060fde7051cede`）。

```sh
python3 /path/to/stt32/tools/regen_wakehubert_weights.py \
  --repack <旧 weights.bin> <旧 qlayout.h> \
  --wake-id nonkichan --name のんきちゃん --out firmware/data/stt32
```

`--out` に新しい `qlayout.h`（`S_*` を除き `STT32_WH_LAYOUT_ID` を足した版。`OFF_*` は旧と同じ）と `weights_partition.bin`（WKH2）が出る。
この出力は上の表の 2 ファイルとバイト単位で一致した（2026-11-23）。新しく学習した起動語は、
`--from-q <Q.pkl> [--wake <語>] --wake-id <id> --name <表示名> --out <DIR>`（torch が要る）が `weights.bin`・`qlayout.h`・`weights_partition.bin`（WKH2）を出す。
旧い `--pack` は旧形式の `qlayout.h`（`S_*` あり）からシフトを読むので、この `qlayout.h` では `AssertionError: \bS_STEM` で失敗する。

## ほかの起動語の重み

**公開版（nonkiai）には、ずんだもん・つくよみちゃんの重み（`wake/zundamon/`・`wake/tsukuyomi/`）を入れない**（利用者が 2026-12-03 に決めた。DLS-260）。公開版の起動語は「のんきちゃん」（19 出力。`sing/`）だけで、
公開版の `wake/catalog.json` は、公開の同期（`tools/sync_public.py`）が、この 2 件を外して書く（のんきちゃんの 1 件）。直下の 18 出力の組（`weights_partition.bin`・`qlayout.h`。`NK_STT32_SING=OFF` のビルドが使う）は公開版にも入れる。
この節の、この 2 本に触れる文・表の行は、本体のリポジトリでの話。

ずんだもん・つくよみちゃんの WKH2 は `wake/<id>/weights_partition.bin` に入れてある（USB の書き込み画面で選んで `stt32w` に書く。DLS-229）。
この 2 本は **18 出力**（layout_id `0x0f777cc1`）で、既定のアプリ（19 出力）とは出力の数が違い、端末は断る。そのため書き込み画面は、この 2 本を一覧に出したまま
「使えません：NC が qlayout.h と違います…」の理由つきで**選べなくする**（`tools/export_static.py` の公開サイトにも、この 2 本の重みは置かない）。ファイルは消さず、18 出力のビルド
（`NK_STT32_SING=OFF`）と、19 出力のモデルを stt32 で作り直したときのために残す。のんきちゃんは、アプリに焼くのと同じ 1 本（既定は `sing/weights_partition.bin`。`wake/` には複製しない）。
元は stt32 の成果物 `/mnt/usb/voicesamples/stt32/artifacts/wkh2_images_20261123/<ディレクトリ>/`（`weights_partition.bin` と `qlayout.h`）で、コピーして `sha256sum` で確かめた。

| 起動語 | id | stt32 の成果物のディレクトリ | このリポジトリのファイル | サイズ (B) | weights_partition.bin の SHA-256 | blob の CRC32 |
|---|---|---|---|---:|---|---|
| のんきちゃん（19 出力。既定） | `nonkichan` | `sing_intent_20261203/selected` | `sing/weights_partition.bin` | 1,650,624 | `439d14d44bba33abd933274eba82cc92332e7aceb51a7f11957fe2d0664aa9f6` | `0x0a4c2ba9` |
| のんきちゃん（18 出力。`NK_STT32_SING=OFF`） | `nonkichan` | `z` | `weights_partition.bin` | 1,649,344 | `d0a9ceaabbbe2387171fe0d12b1890e6e362d50a5047319c9d2c69e072374255` | `0xc564f4fe` |
| ずんだもん（18 出力） | `zundamon` | `zundamon` | `wake/zundamon/weights_partition.bin` | 1,649,344 | `b5a4e3004c61234fe2be5e23681a9171f7f5e06bb946d8a2988dd4758b5a358f` | `0x08a8d83a` |
| つくよみちゃん（18 出力） | `tsukuyomi` | `tsukuyomi` | `wake/tsukuyomi/weights_partition.bin` | 1,649,344 | `ac63ac6cf11a65a81d898327960ba3b57507c933ac3c576c7e8f40735f49b3a7` | `0xd8103885` |

18 出力の 3 本は、stt32 の `regen_wakehubert_weights.py --check <weights_partition.bin> --qlayout qlayout.h`（直下の `qlayout.h`）が `check OK`（終了コード 0）。
この 3 本の `qlayout.h` は同じ（直下の `qlayout.h`。SHA-256 は上の表のとおり、layout_id `0x0f777cc1`）。19 出力の `sing/qlayout.h` とは NC・layout_id が違う。
`_old_wkh1/` は WKH1 の旧い版（参照用）。

### 一覧（`wake/catalog.json`）

書き込み画面（USB の「起動語」）に出す一覧の正本。各モデルの項目は次の 6 つ（ほかは足さない）。

| 項目 | 中身 |
|---|---|
| `id` | 起動語 id。見出しの起動語 id と同じ（小文字の英数字と `_`、16 文字まで） |
| `name` | 画面に出す表示名（UTF-8 で 32 B 以内。見出しの表示名と同じ） |
| `status` | 実機での状態の文。画面の一覧に表示名と並べて出す |
| `file` | 重みのファイル。`firmware/data/stt32/` からの相対パス（この外は配らない）。のんきちゃんは、アプリに焼くのと同じ組の `sing/weights_partition.bin` |
| `bytes` | ファイルの大きさ |
| `sha256` | ファイルの SHA-256 |

状態（2026-11-23 時点）: のんきちゃん = 「使用中」（nonkiact2 の実機で反応を確認。2026-12-03 に 19 出力に替えたが、状態の文は同じ）、つくよみちゃん = 「実機で合格」（stt32 の実機の採点）、ずんだもん = 「実機の採点前」。
採点が進んだら `status` を書き換える。

中継サーバ（`tools/model_flasher_server.py`）は、`/api/wake.json`（一覧）と `/api/wake/<id>.bin`（重み）を返す前に、毎回、実ファイルを一覧と、アプリに焼く `qlayout.h`（`WAKE_LAYOUT`。既定は `sing/qlayout.h`）に照らす:
大きさ・SHA-256（一覧と同じ）、WKH2 の見出し（magic・見出し長 128・NC（`qlayout.h` の `STT32_WH_NC`）・NNET 10・layout_id（`qlayout.h` の `STT32_WH_LAYOUT_ID`）・
blob 長・blob の CRC32・シフトの値域・予約領域・起動語 id が一覧と同じ）。合わないものは、一覧に理由つきで出し、重みの取得は断る（502）。今は、のんきちゃん（19 出力）だけが通り、
ずんだもん・つくよみちゃん（18 出力）は「NC が qlayout.h と違います（イメージ 18、qlayout.h 19）…出力の数が 19 のモデルに作り直すまで書けません」で止まる。
`WAKE_LAYOUT` と `firmware/CMakeLists.txt` の `NK_STT32_SING` の既定と `wake/catalog.json` ののんきちゃんは、同時に替える（`python3 tools/test_stt32_integration.py` が 3 つの一致を確かめる）。
試験は `python3 tools/test_model_flasher_server.py WakeTests`（実ファイルと `sing/qlayout.h` が一覧と合うことも確かめる）。

新しい起動語を足すとき: stt32 で、アプリに焼く組（19 出力。`sing/qlayout.h` と同じ NC・layout_id）に合う WKH2 のイメージを作り（上の「作り方」。`--wake-id` と `--name` が見出しの id・表示名になる）、
`wake/<id>/weights_partition.bin` に置いて `sha256sum` で確かめ、`catalog.json` に 1 件足す。`qlayout.h` が替わった（アプリを作り直した）ときは、`layout_id` の合わない重みは画面で選べなくなるので、stt32 で作り直す。

## 書き込み

`stt32w` は 0x602000 / 0x193000 B（1,650,688 B。DLS-247 の区画表。DLS-234 では 0x640000 / 0x1A0000 B に広げていたが、pf の声とユーザー辞書の領域に回すため 0xD000 縮め、v5 の世代と同じ大きさに戻した）で、見出し込みで収まる（19 出力の既定は残り 64 B、18 出力の 3 本は残り 1,344 B）。
`idf.py flash` にはこのイメージ（既定は `sing/weights_partition.bin`、`NK_STT32_SING=OFF` は直下の `weights_partition.bin`）を含め、`app-flash` では書かない。
ビルドは `STT32_WAKEHUBERT_EMBED_WEIGHTS=OFF`、生成物の参照先は既定で `sing/`（`NK_STT32_SING=OFF` はこのディレクトリの直下）。
アプリの `third_party/stt32/` の写し（`wakehubert.cpp`）・`qlayout.h`・`weights_partition.bin` は同時に替える。どれか 1 つだけ替えると、
古い `qlayout.h` ではビルドが `#error` で止まり、WKH1 のイメージでは起動時に `stt32_wakehubert_init` が失敗する。

アプリは、この `qlayout.h` の `STT32_WH_LAYOUT_ID`（量子化の表の版。重みの見出しの layout_id と起動時に照らす値）を、目印 `NKSTT32L` + 8 桁の 16 進（小文字。
例 既定は `NKSTT32L49294d29`、`NK_STT32_SING=OFF` は `NKSTT32L0f777cc1`）としてアプリの先頭 4 KB に持つ（`firmware/main/app_stt32_layout.c`。`firmware/main/CMakeLists.txt` が `qlayout.h` から読んで渡す。読めなければ configure が止まる）。
`qlayout.h` を替えたらアプリを作り直す（目印も替わる）。

起動語だけを替えるときは、アプリを作り直さず、USB の書き込み画面（`docs/model-flasher.md` の「起動語」）で `wake/` の重みを選んで `stt32w` に書く。
書けるのは、書き込みの後に端末に載るアプリ（同じ操作でアプリも書くならそのアプリ、書かないなら端末の今のアプリ）の目印が、書くイメージの layout_id と同じときだけ
（目印が無い・2 つ以上・違う値は止まる。アプリの量子化の表（layout_id）と合わない重みは、端末が起動時に断り、聞き取りが始まらない）。
端末の今の `stt32w` の見出し（今の起動語）は、画面の表示と「同じなら書かない」にだけ使い、この判定には使わない。

## ライセンス

重み（`weights_partition.bin`・`qlayout.h`）は stt32 の出荷物で、Apache-2.0（Copyright 2026 adlib ltd.）。
上流の重み（wakehubert-mel-bigru・hubert-base-ls960、Apache-2.0）と蒸留データ（LibriSpeech・MSWC、CC BY 4.0）の表記は
`firmware/third_party/stt32/firmware/components/stt32_wakehubert/NOTICE` にある（stt32 DLS-1094）。

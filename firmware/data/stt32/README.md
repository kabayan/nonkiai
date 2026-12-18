# nonkiKWS-dev（旧 stt32）の生成済み重み

起動語モデルの組（`qlayout.h` と `weights_partition.bin`）は、`sing/` の 1 つだけ（のんきちゃん。21 出力、形式 WKH3、layout_id `0x428211a9`）。書き込み画面で選べるほかの 2 本の起動語（ずんだもん・つくよみちゃん）は 20 出力の WKH3（layout_id `0x2c6cac65`）の重みだけを持つ。出力の数は違うが、今のアプリは 17〜32 出力の WKH3 を読めるので（DLS-273）、3 本とも同じアプリで使える。

**2026-12-04 に、利用者が「WKH2、18 出力の組は今後使わない」と決めた**（stt32 の DLS-1117 / DLS-1118 / DLS-1119）。このディレクトリの直下にあった 18 出力の組（`qlayout.h`・`weights_partition.bin`。NC 18、layout_id `0x0f777cc1`、WKH2）と、それを焼く `NK_STT32_SING=OFF` の経路（`firmware/CMakeLists.txt`）、WKH2 の重みは消した。
**2026-12-05 に、nonkiKWS-dev（旧 stt32）`ea9c9e34` への移行とあわせて 19 出力（`0x49294d29`）から「ありがとう」（intent 19）を含む 20 出力（`0x2c6cac65`）へ替えた**（nonkiKWS-dev DLS-1125 / DLS-1127 / DLS-1128）。
**2026-12-11 に、のんきちゃんを「物語」（intent 20）を含む 21 出力（`0x428211a9`）へ替えた**（nonkiKWS-dev DLS-1133 / DLS-1134、DLS-330）。2026-12-12 に、重みだけを、物語の行を言い方「おはなし」「おはなしして」で作り直したものに替えた（nonkiKWS-dev DLS-1141。`qlayout.h` は同じ）。ずんだもん・つくよみちゃんには物語を足さない（利用者の決定、2026-12-11）。過去の判断は `.claude/.dls/` と git の履歴に残る。

| 組 | 置き場 | 出力の数（NC） | layout_id | 「歌って」 / 「ありがとう」 / 「物語」 | 形式 |
|---|---|---:|---|---|---|
| **使う組（これだけ）** | `sing/` | 21 | `0x428211a9` | どれも出る | WKH3（見出し 512 B） |

## どの組をアプリに焼くか

ビルド（`idf.py build` / `idf.py app`）は `sing/` の組（21 出力）で、`stt32w` にも `sing/weights_partition.bin` を焼く（configure の最後に `stt32w image: …/sing/weights_partition.bin` と出る）。
`NK_STT32_SING` は `ON` だけで、`-DNK_STT32_SING=OFF` を指定された・前の既定の `OFF` が build ディレクトリのキャッシュに残っているときは、configure が止まる（`-DNK_STT32_SING=ON` を付けて configure し直すか、build ディレクトリを作り直す）。

- **組が合わないと動かない**: アプリのエンコーダ版と、重みの見出しの NC から算出した期待 `layout_id` は、端末の `stt32w` の重みと合っていなければならない。違うと、端末は起動時に重みを断り（`ESP_LOGE`、`nonkikws_wakehubert_init` が失敗）、聞き取りが始まらない。
  今のアプリ（可変 NC 目印 `NKSTT32V1,17,32,21` つき、DLS-273）は、現行 `stt32w` 区画（1,654,784 B）に収まる 17〜21 出力の WKH3 をアプリ 1 本のまま差し替えて読める。アプリだけを書く `app-flash` は、端末の `stt32w` が同じエンコーダ版の WKH3 のときだけ使える
  （前の形式〔WKH2・WKH1〕や別のエンコーダ版の重みが残る端末は、アプリを替えても聞き取りが始まらない。USB の書き込み画面の「起動語」で今の重みも書く、または `idf.py flash`）。
- **区画表**: WKH3 の重みは、DLS-247 の世代の `stt32w`（0x193000 = 1,650,688 B）に入らない（21 出力 1,653,888 B は 3,200 B、20 出力 1,652,288 B は 1,600 B 超える）。今の区画表（DLS-351。`stt32w` は AtomS3R 系 0x5EC000、StackChan 0x601000、いずれも 0x194000 B = 1,654,784 B）が要るので、DLS-247 の世代までの端末は、USB の書き込み画面の「全体を書く」で今の区画表にしてから書く（`docs/model-flasher.md`）。
- **書き込み画面**: 中継サーバ（`tools/model_flasher_server.py`）は、アプリに焼く `qlayout.h`（`WAKE_LAYOUT` = `sing/qlayout.h`）を基準に、一覧の起動語を照らす。下の「ほかの起動語の重み」を参照。
  公開の `firmware/prebuilt/` は、この組のビルド（目印 `428211a9`・WKH3 目印 `NKSTT32WKH3`・可変 NC 目印 `NKSTT32V1,17,32,21`）から作ってある（`docs/model-flasher.md`）。

## 使う組（`sing/`。21 出力。「歌って」「ありがとう」「物語」入り）

起動語「のんきちゃん」。nonkiKWS-dev の既定と同じ 21 出力（nonkiKWS-dev DLS-1141、`b21be94e`）で、元は `/mnt/usb/voicesamples/nonkiKWS-dev/artifacts/intent_story_20261210/add_nonkichan_21_r20261211222529/`（`weights_partition_wkh3.bin`・`qlayout.h`）。
生成物は upstream の git 管理外なので、このディレクトリに保存する。

| ファイル | サイズ (B) | SHA-256 |
|---|---:|---|
| `sing/weights_partition.bin`（WKH3。見出し 512 B + blob 1,653,376 B、layout ID `0x428211a9`） | 1,653,888 | `1c272d9b32864c519f4d9dea23d408ef3cda3d925c273f9e877295ba694d4cf2` |
| `sing/qlayout.h`（NC 21） | 4,553 | `4e2691023fb98982d24a94fa785eec37c3f4a32632e61041d24b51d327ef2303` |
| 参考: `sing/weights_partition.bin` の 512 B 以降（blob） | 1,653,376 | `5017e7af0175fc8af712d8e3af8dad254e4062d0f9a7a2176a227601b245dbc8` |

見出しの値: 起動語 id `nonkichan`、表示名 `のんきちゃん`、NC 21、NNET 10、blob の CRC32 `0x148949eb`、名前の領域の CRC32 `0x22b27fec`。nonkiKWS-dev の `regen_wakehubert_weights.py --check`（`--qlayout sing/qlayout.h` つき）は `check OK`（2026-12-12）。
`stt32w`（1,654,784 B）には 896 B 余る（22 出力からは区画を広げないと入らない）。`idf.py flash` はアプリと、この `stt32w` の重みを書く。

## イメージの見出し（WKH3、512 B、リトルエンディアン）

| 位置 | 中身 |
|---:|---|
| 0 | `"WKH3"` |
| 4 | u32 blob 長 |
| 8 | u16 見出し長（512） |
| 10 | u8 NC（クラス数） |
| 11 | u8 NNET（分類器の本数） |
| 12 | u32 layout_id（NC と `qlayout.h` の `OFF_*` 全部の CRC32） |
| 16 | u32 blob の CRC32（`zlib.crc32`。blob だけ） |
| 20 | u8 × 39 の量子化シフトと乗数（右シフトは 1〜62、3 番目の `SN` は乗数で 1〜255） |
| 59 | 起動語 id（ASCII、16 B、NUL 詰め） |
| 75 | 表示名（UTF-8、32 B、NUL 詰め） |
| 107 | 0 |
| 108 | u32 名前の領域（128〜511）の CRC32 |
| 112〜127 | 0 |
| 128〜511 | 名前の領域（384 B）: 先頭 1 B が名前の個数（NC と同じ）、続けて名前ごとに 1 B の長さ + UTF-8 の本体、残りは 0 |

名前は出力番号順で、0〜16 が公開ヘッダ（`nonkikws_intents.h`）の intent（`いいえ` `おはよう` … `開始`）、17 が起動語の表示名、18 が「歌って」、19 が「ありがとう」、20 が「物語」（21 出力の重みだけ）。blob は 512 B の位置から始まる。
シフトはモデルごとにイメージにあり、`qlayout.h` には構造（`OFF_*`・`NONKIKWS_WH_NC`・`NONKIKWS_WH_LAYOUT_ID`）だけが残る。アプリ 1 本のまま `stt32w` に書く重みだけで起動語を替えられるのは、このため（DLS-229）。
書き出しと読み取りの実装は nonkiKWS-dev の `tools/wkh2.py`（`pack_image` / `parse_image`）。

ファームは起動時に見出しを確かめ、WKH3 以外の magic、NC が 17〜32 の外のもの、NNET がファームと違うもの、layout_id がその NC から算出した値と違うもの、シフトが範囲外のもの、blob が短いもの、名前の個数が NC と違う WKH3 を拒否する
（`ESP_LOGE` を出し、`nonkikws_wakehubert_init` が失敗を返す）。**blob の CRC32・名前の領域の CRC32・予約領域（107 と 112〜127）はファームでは確かめない**ので、書く側（中継サーバと書き込み画面）で確かめる。
WKH2（128 B）・WKH1（16 B）のイメージは、この画面・サーバは書かせない（端末に残っているものは「旧い形式」と表示するだけで、中身は読まない）。

## 書く前の検査

```sh
python3 /path/to/nonkiKWS-dev/tools/regen_wakehubert_weights.py --check firmware/data/stt32/sing/weights_partition.bin --qlayout firmware/data/stt32/sing/qlayout.h
python3 /path/to/nonkiKWS-dev/tools/regen_wakehubert_weights.py --check firmware/data/stt32/wake/zundamon/weights_partition.bin    # 20 出力の起動語には --qlayout を付けない（sing/qlayout.h は 21 出力なので NG になる）
```

終了コードが 0（`check OK`）なら合格。見るのは magic・見出し長・NC・NNET・layout_id・blob 長・CRC32・シフトの値域・名前の一覧で、`--qlayout` を付けると
NC と layout_id を `qlayout.h` とも照らす。1 つでも違えば `NG:` を出して終了コード 1。

## 作り方

nonkiKWS-dev 側の作業（このリポジトリでは学習しない）。新しく学習した起動語は、nonkiKWS-dev の `regen_wakehubert_weights.py --from-q <Q.pkl> [--wake <語>] --wake-id <id> --name <表示名> --out <DIR>`（torch が要る）が
`weights.bin`・`qlayout.h`・`weights_partition.bin`（WKH3）を出す。
出力番号順の名前は、書き出しのときに学習時のクラス順と公開ヘッダ `nonkikws_intents.h` に照らしてから入れる（食い違えば書き出しは止まる）。
詳細は nonkiKWS-dev の `docs/handoff_nonkiact2_story_20261210.md`・`docs/handoff_nonkiact2_thank_you_20261205.md`・`docs/handoff_nonkiact2_rename_nonkikws_20261205.md`。

## ほかの起動語の重み

**公開版（nonkiai）には、ずんだもん・つくよみちゃんの重み（`wake/zundamon/`・`wake/tsukuyomi/`）を入れない**（利用者が 2026-12-03 に決めた。DLS-260）。公開版の起動語は「のんきちゃん」（`sing/`）だけで、
公開版の `wake/catalog.json` は、公開の同期（`tools/sync_public.py`）が、この 2 件を外して書く（のんきちゃんの 1 件）。
この節の、この 2 本に触れる文・表の行は、本体のリポジトリでの話。

ずんだもん・つくよみちゃんの WKH3 は `wake/<id>/weights_partition.bin` に入れてある（USB の書き込み画面で選んで `stt32w` に書く。DLS-229）。
どちらも 20 出力で、アプリに焼く組（`sing/qlayout.h`。21 出力）とは NC・layout_id が違うが、可変 NC 対応のアプリ（目印 `NKSTT32V`）となら画面で選べて書ける（「物語」は聞き取らない）。
のんきちゃんは、アプリに焼くのと同じ 1 本（`sing/weights_partition.bin`。`wake/` には複製しない）。
この 2 本の元は nonkiKWS-dev の成果物 `/mnt/usb/voicesamples/nonkiKWS-dev/artifacts/intent_arigato_20261204/add_<id>_20/weights_partition.bin` で、コピーして `sha256sum` と `--check` で確かめた。

| 起動語 | id | nonkiKWS-dev の成果物のディレクトリ | このリポジトリのファイル | サイズ (B) | SHA-256 | blob の CRC32 | 名前の領域の CRC32 |
|---|---|---|---|---:|---|---|---|
| のんきちゃん | `nonkichan` | `intent_story_20261210/add_nonkichan_21_r20261211222529` | `sing/weights_partition.bin` | 1,653,888 | `1c272d9b32864c519f4d9dea23d408ef3cda3d925c273f9e877295ba694d4cf2` | `0x148949eb` | `0x22b27fec` |
| ずんだもん | `zundamon` | `intent_arigato_20261204/add_zundamon_20` | `wake/zundamon/weights_partition.bin` | 1,652,288 | `f7dc4fb2f0e49e5ae0abffb81cdf7920df0ecf1f0c3cd6fc77ab04d7aea0cc4f` | `0x7b287fa6` | `0x5ee0e76a` |
| つくよみちゃん | `tsukuyomi` | `intent_arigato_20261204/add_tsukuyomi_20` | `wake/tsukuyomi/weights_partition.bin` | 1,652,288 | `5fc2e938058f696193ccdb4b52aca5a69d218b837ce63f1af27321798d07f7d7` | `0x78a60d5c` | `0xb54037c5` |

3 本とも、nonkiKWS-dev の `regen_wakehubert_weights.py --check <weights_partition.bin>` が `check OK`（2026-12-12。のんきちゃんは `--qlayout sing/qlayout.h` つき、20 出力の 2 本は付けずに）。名前の一覧は 0〜16 が intent、17 が起動語の表示名、18 が「歌って」、19 が「ありがとう」で、3 本とも同じ並び（17 だけが違う）。のんきちゃんだけは、続けて 20 が「物語」。
3 本の blob は互いに違う（起動語ごとに別の重み）。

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

状態（2026-12-12 時点）: のんきちゃん = 「使用中」、つくよみちゃん・ずんだもん = 「20 出力（実機未確認）」。のんきちゃんの 21 出力 WKH3 は AtomS3R 実機の起動ログ（21 intents、20: 物語）と、利用者の声での「おはなし」まで確認済み（DLS-344）で、ずんだもん・つくよみちゃん 20 出力の実機確認はこれから。
採点が進んだら `status` を書き換える。

中継サーバ（`tools/model_flasher_server.py`）は、`/api/wake.json`（一覧）と `/api/wake/<id>.bin`（重み）を返す前に、毎回、実ファイルを一覧と、アプリに焼く `qlayout.h`（`WAKE_LAYOUT` = `sing/qlayout.h`）に照らす:
大きさ・SHA-256（一覧と同じ）、WKH3 の見出し（magic・見出し長 512・NC・NNET 10・layout_id〔配るアプリが可変 NC 対応なら、NC が対応範囲の中で、layout_id がその NC から算出した値と同じ。対応していないアプリなら、どちらも `qlayout.h` と同じ〕・
blob 長・blob の CRC32・シフトの値域・予約領域（107 と 112〜127）・起動語 id が一覧と同じ・名前の領域の CRC32・名前の一覧の形）。合わないものは、一覧に理由つきで出し、重みの取得は断る（502）。
一覧の各件には、見出しから読んだ名前の一覧（`names`）が載り、画面に「名前（出力番号:名前）：…」と出る。今は 3 本とも通る。
WKH2・WKH1 のイメージは、理由をつけて断る（「WKH2 のイメージです。書き込み画面が書くのは WKH3（見出し 512 B。起動語と intent の名前の一覧を持つ）のイメージだけです…」）。
`WAKE_LAYOUT` と `firmware/CMakeLists.txt` の `NONKIKWS_WAKEHUBERT_GENERATED_DIR` と `wake/catalog.json` ののんきちゃんは、同時に替える（`python3 tools/test_stt32_integration.py` が一致を確かめる）。
試験は `python3 tools/test_model_flasher_server.py WakeTests`（実ファイルと `sing/qlayout.h` が一覧と合うことも確かめる）。

新しい起動語を足すとき: nonkiKWS-dev で、アプリが読める WKH3 のイメージ（同じエンコーダ版で、`stt32w` に入る 17〜21 出力）を作り（上の「作り方」。`--wake-id` と `--name` が見出しの id・表示名になる）、
`wake/<id>/weights_partition.bin` に置いて `sha256sum` と `--check` で確かめ、`catalog.json` に 1 件足す。エンコーダ版が替わったときは、前の版の重みは画面で選べなくなるので、nonkiKWS-dev で作り直す。

## 書き込み

`stt32w` は 0x194000 B（1,654,784 B。DLS-351 は AtomS3R 系 0x5EC000、StackChan 0x601000。DLS-247 の世代は 0x602000 / 0x193000 B = 1,650,688 B で、WKH3 の重みが入らなかったので、factory から 0x1000 回して広げた。
DLS-234 では 0x640000 / 0x1A0000 B だったが、pf の声とユーザー辞書の領域に回すため DLS-247 で 0xD000 縮めた）で、見出し込みの 21 出力（1,653,888 B）は 896 B、20 出力の 2 本（1,652,288 B）は 2,496 B 余る。
`idf.py flash` にはこのイメージ（`sing/weights_partition.bin`）を含め、`app-flash` では書かない。
ビルドは `NONKIKWS_WAKEHUBERT_EMBED_WEIGHTS=OFF`、生成物の参照先は `sing/`。
アプリの `third_party/stt32/` の写し（`wakehubert.cpp`）・`qlayout.h`・`weights_partition.bin` は同時に替える。どれか 1 つだけ替えると、
古い `qlayout.h` ではビルドが `#error` で止まり、WKH2 / WKH1 のイメージでは起動時に `nonkikws_wakehubert_init` が失敗する。

アプリは、この `qlayout.h` の `NONKIKWS_WH_LAYOUT_ID`（量子化の表の版。重みの見出しの layout_id と起動時に照らす値）を、目印 `NKSTT32L` + 8 桁の 16 進（小文字。
例 `NKSTT32L428211a9`）としてアプリの先頭 4 KB に持つ（`firmware/main/app_stt32_layout.c`。`firmware/main/CMakeLists.txt` が `qlayout.h` から読んで渡す。読めなければ configure が止まる）。
`qlayout.h` を替えたらアプリを作り直す（目印も替わる）。

アプリはもう 1 つ、WKH3 の重みを読めることを示す目印 `NKSTT32WKH3`（`NKSTT32` + `WKH3` + NUL）を、同じ先頭 4 KB に持つ（`firmware/main/app_stt32_layout.c`。DLS-268）。
2026-12-04 より前に配ったアプリ（WKH2 までしか読めない旧 `stt32_wakehubert`）は、`NKSTT32L` を持っていても `NKSTT32WKH3` が無いので、WKH3 の重みと組にならないアプリを見分けられる。
`firmware/main/CMakeLists.txt` は、`third_party/stt32` の写しの `wakehubert.cpp` が WKH3 の magic を受けること（`memcmp(b, "WKH3", 4) == 0` または `!= 0`）を確かめ、受けなければ configure を止める（写しが WKH3 を読めないまま目印だけが出ないように）。
写しを替えるときは、WKH3 を読める版（nonkiKWS-dev `ea9c9e34` 以降。`tools/sync_stt32.py`）にする。

起動語だけを替えるときは、アプリを作り直さず、USB の書き込み画面（`docs/model-flasher.md` の「起動語」）で `wake/` の重みを選んで `stt32w` に書く。
書けるのは、書き込みの後に端末に載るアプリ（同じ操作でアプリも書くならそのアプリ、書かないなら端末の今のアプリ）に WKH3 を読める目印 `NKSTT32WKH3` があり、かつ、可変 NC 目印 `NKSTT32V` の範囲にイメージの NC が入って layout_id が算出値と同じとき（`NKSTT32V` の無い前のアプリでは、目印 `NKSTT32L` がイメージの layout_id と同じとき）だけ
（`NKSTT32L` が無い・2 つ以上・違う値、`NKSTT32WKH3` が無い〔WKH2 までしか読めない前の配布アプリ〕は止まる。アプリの量子化の表（layout_id）と合わない重み、アプリが読めない形式の重みは、端末が起動時に断り、聞き取りが始まらない）。
アプリだけを書くときも、端末に残る起動語が WKH3 なら、書くアプリに `NKSTT32WKH3` が無いと止まる。公開前の検査（`tools/export_static.py --strict`）も、配るアプリ（`firmware/prebuilt`）に `NKSTT32WKH3` が無いと止まる。
端末の今の `stt32w` の見出し（今の起動語）は、画面の表示と「同じなら書かない」にだけ使い、この判定には使わない（旧い形式〔WKH2・WKH1〕は、中身を読まず「旧い形式」と表示するだけ）。

## ライセンス

重み（`weights_partition.bin`・`qlayout.h`）は nonkiKWS-dev（旧 stt32）の出荷物で、Apache-2.0（Copyright 2026 adlib ltd.）。
上流の重み（wakehubert-mel-bigru・hubert-base-ls960、Apache-2.0）と蒸留データ（LibriSpeech・MSWC、CC BY 4.0）の表記は
`firmware/third_party/stt32/firmware/components/nonkikws_wakehubert/NOTICE` にある（stt32 DLS-1094）。

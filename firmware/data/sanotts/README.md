# sanoTTS-jp の重みと声レコード

声の重みは `artifacts/tts-r256/` に置く。**既定の声は v5（案 c）の幅 256 の pf の女声 female2pf**（`artifacts/tts-r256/female2pf-v5-r256-int8.bin`。下の「v5（案 c）」節）、男声は幅 256 の pf の man6qx（`artifacts/tts-r256/man6qx-v5-r256-int8.bin`）。公開版（nonkiai）の声はこの 2 本だけ（DLS-278・DLS-279。利用者 2026-12-07）で、ライセンスと帰属は同じ置き場の `LICENSE`・`NOTICE.md`、SHA-256 は `SHA256SUMS`。置くのは重みの `.bin` だけで、bundle の ZIP と声の値の記録は置かない（v5 は記録を使わない。ZIP が要るときは `python3 tools/local_bundles.py <出力先>`）。`v5/` には、組のユーザー辞書（`userdict_v5_20261129d*`）と、幅 512 の時代の重み（pf の female2pf / man2pf、pf 前の female2 / man2）がある。幅 512 の重みは本体のリポジトリ（開発用）だけにあり、公開版には入れない。書き込み画面も幅 256 でない声は書かない。

**DLS-278: ファームの既定の幅は 256**。`firmware/CMakeLists.txt` の既定は `NONKI_DEC_HEAD=256`、`NK_MODEL_BIN=../artifacts/tts-r256/female2pf-v5-r256-int8.bin`（重みの `hdown` の出力幅と `hout` の入力幅が `NONKI_DEC_HEAD` と同じ）。公開版にもこの置き場の重みがあるので、既定のまま configure が通る（`-D` は要らない）。本体のリポジトリにある幅 512 の重み（`v5/` のもの）で組むには、`-DNONKI_DEC_HEAD=512` と `-DNK_MODEL_BIN=<絶対パス>/data/sanotts/v5/female2pf-v5-int8.bin` を **両方**付ける（configure が重みの幅とアプリの幅を照らし、食い違えば止める。起動時にも照らし、食い違えば TTS の初期化だけ止めて期待幅と実測幅をログに出す）。

## 消した声 v2-excite（2026-12-03）

旧い声 v2-excite の female2 と man2 は、使わなくなったのでリポジトリから消した。消したのは重み（`*-v2-excite-int8.bin`）・bundle（`*-v2-excite-bundle.zip`。model-builder の検証済み ZIP のコピー）・声の値の記録（`*-v2-excite-record.bin`）の計 6 本で、git の履歴には残る。

- 今の写し（`firmware/third_party/sanoTTS-jp`、nonkiTTS-dev f624d1a）は、v2-excite の声が使う SBV2 の句境界の規則（PHRASE_RULE_SBV2）を実装していないので、残しても鳴らせなかった。`-DNONKI_PHRASE_RULE_SBV2=1` は configure が止める（DLS-231）。v2-excite を使い続けるビルドの設定（`-DNK_VOICE_KEEP_V2=ON`）も無い。
- 旧い build ディレクトリのキャッシュに旧既定（v2-excite の blob のパス）が残っていても、止まらずに v5 に移る（下の「ビルドと書き込み」）。
- 端末の model には、まだ v2-excite が書かれていることがある（起動の画面と `[BOOT] voice:` の行が、記録に入っていた表示名 `voice: female2-v2-excite-bundle` / `man2-v2-excite-bundle` で出る）。その端末には v5 を書き直す（USB の「全体を書く」）。書き込み画面とファームは、語彙 57 行の系統の重み（v2-excite）を見分けて、合わない組を拒否・警告する処理を今も持つ。

## レコードの生成と検証

リポジトリのルートで実行する。生成器と `--check` は Python 標準ライブラリのみを使う。検証テストには Node.js と C コンパイラ（`cc`）も必要。リポジトリには bundle も記録も置かない（v2-excite のものは消した）ので、生成には bundle の ZIP を必ず渡す:

```sh
python3 tools/make_voice_record.py BUNDLE.zip --output RECORD.bin
python3 tools/make_voice_record.py BUNDLE.zip --output RECORD.bin --check
python3 tools/test_voice_record.py     # bundle をその場で合成して確かめる（v2-excite の声の値を持たせた女声・男声）
```

`--output` を省くと、bundle のファイル名の `-bundle.zip` を `-record.bin` に替えた名前で、bundle の隣に書く（`-bundle.zip` で終わらない bundle には `--output` が要る）。`--check` は一切書かず、不一致・欠落なら失敗する。生成は決定的。bundle 内のモデルサイズ・SHA を検証し、WebUI core と同じ f0Shape / vnoise の既定値・数値変換を使う。表示名は WebUI の手元のファイル選択と同じく、bundle ファイル名から最後の拡張子を除いた名前を使う。ASCII 1〜31 字でなければ NKVN を省略し、manifest の voice / label / run へはフォールバックしない。

レコードは 4096 B。先頭 96 B は NKVP v1（モデルサイズ・SHA、k / centerHz / loHz / hiHz / tauMs の float64、vnoise の float32、CRC32）、続く 40 B（96〜135）は任意の NKVN 表示名と CRC32、その後ろの 24 B（136〜159）は任意の NKVS 歌い方の値と CRC32（DLS-291。下）。残りは 0xff。NKVN と NKVS はどちらかだけでも置ける。テストは合成した bundle を JS validateManifest / fileDisplayName / encodeVoiceSector に渡して全バイトを照合し、ファームの C nk_vp_decode / nk_vn_decode / nk_vs_decode で全フィールドを検証する。

**NKVS（歌い方の値。DLS-291）**: bundle の `build-flags.json` の `voice.sing`（`{vSlope, vIcpt, posHold, vibrato, level, key}`。ほかに `keyAuto`・`keyByEar`・`measure` があっても記録には入れない）を、記録の 136 から 24 B で運ぶ。端末は声ごとに、この値で歌う（モーラの高さの入力 v = vSlope·ln(Hz) + vIcpt、音の中の位置を止めるフレーム posHold、振動、小さい音の持ち上げ、既定の移調 key。曲の `key=`・`hold=` は基準の声 female2pf の値と読み、別の声には声との差を足す）。記録の形（整数と float32 は LE）:

| 位置（記録の先頭から） | 内容 |
|---|---|
| 0〜3 | magic `NKVS` |
| 4 | 版 u8 = 1 |
| 5 / 6 / 7 | posHold u8（0〜16。0 は止めない）/ vibrato u8（0・1）/ level u8（0・1） |
| 8 | key i8（-24〜24） |
| 9〜11 | 予約（0） |
| 12 / 16 | vSlope f32（0 < x ≤ 100）/ vIcpt f32（\|x\| ≤ 1000） |
| 20〜23 | CRC-32/IEEE LE（0〜19） |

Python の Struct では `'<4sBBBBb3xff'` + CRC。範囲は float32 に丸めた値で検査し、6 つとも JSON の数（文字列・真偽は不可）で必須、整数の欄は整数だけ。生成器（`tools/make_voice_record.py` の `sing_values`）・WebUI（`webui/model-flasher-core.js` の `validateSing` / `singRecord`）・ファーム（`voice_params.h` の `nk_vs_valid` / `nk_vs_encode` / `nk_vs_decode`）が同じ範囲を検査し、同じ 24 B を作る。例（man6qx の測定値 vSlope 3.61473・vIcpt -18.300578・posHold 4・vibrato 1・level 1・key -11）は `4e4b565301040101f5000000bc576740956792c1fac06dbd`。`voice.sing` が無い bundle には NKVS を付けず、ファームは記録が無い・CRC や範囲が壊れている NKVS も同じに扱って、今までと同じ女性の声 female2pf の値（`nk_sing.h` の `NK_SING_VOICE_FEMALE2PF`）で歌う。NKVP と NKVN の形は変わらず、古いファームは NKVS を読まない。ファームは NKVP のモデルの SHA-256 が今のモデルと合ったときだけ NKVS を読み、起動のログに `歌い方の値 起動: 記録（NKVS）を使う …` か `… 記録に無い（NKVS なし …）` を 1 行出す。書けるのは USB の書き込み（model 末尾 4 KB を書く）だけで、Bluetooth の書き込み（PARAMS）は NKVP の 96 B だけを書くので NKVN も NKVS も運ばない。`python3 tools/test_sing_voice.py` が、記録の 24 B → 歌い方の値の写し・曲の key=/hold= の直し方・配線を、同梱のコアと実物の `nk_sing.c` で確かめる。

手元の声（`tools/local_bundles.py`）は、重みの隣に `<声の名前>-sing-meta.json`（例 `man6qx-v5-r256-sing-meta.json`。`voice.sing` と同じ形のオブジェクト）があるとき、その値を bundle の `voice.sing` と一覧の run の `sing` に入れる。無ければ入れない。不正な値のファイルがあれば、その声は一覧に出さず理由を警告に出す。`artifacts/tts-r256/` には、まだ置いていない。

## ビルドと書き込み

`idf.py flash` は区画表・アプリと、model（0x1d7000、0x14a000 B）の重み・末尾セクタ（0x320000）のレコード・dict（0x321000）・stt32w（0x601000）を書く（番地は `firmware/partitions.csv`）。レコード位置は CMake がパーティションの offset + size - 4096 から計算する。重みは末尾セクタに侵入できない。区画表は 6 世代あり、今の表（DLS-312）は、下の表の DLS-268 の世代から factory を 0x10000 / 0x1c7000（+0x50000 = 1,863,680 B。英語の表を足したアプリ 1,524,704 B に余り 338,976 B）、model を 0x1d7000 / 0x14a000（記録を除いて 1,347,584 B。幅 256 の重みの最大 1,255,152 B に余り 92,432 B。幅 512 の pf の重みは入らない）にしたもの（dict・stt32w・userdict は同じ）。末尾はちょうど 0x800000 で、LittleFS は無い。

| 区画 | 旧い世代（v2-excite まで） | 前の世代（pf 前の v5 の重みが入る） | DLS-234 の世代 | DLS-247 の世代 | DLS-268 の世代 |
|---|---|---|---|---|---|
| factory（アプリ） | 0x10000 / 0x1c0000 | 0x10000 / 0x1a0000 | 0x10000 / 0x1c0000 | 0x10000 / 0x178000（アプリ 1,409,632 B に対して余り 130,464 B） | 0x10000 / 0x177000（アプリ 1,457,056 B［2026-12-04 のビルド］に対して余り 78,944 B［5.1%］。参考: DLS-247 の世代の factory 1,540,096 B に、前の prebuilt のアプリ 1,456,640 B を入れたときの余りは 83,456 B） |
| model | 0x1d0000 / 0x170000 | 0x1b0000 / 0x190000 | 0x1d0000 / 0x190000 | 0x188000 / 0x19a000（記録は 0x321000） | 0x187000 / 0x19a000（記録は 0x320000。重みの上限 1,675,264 B に、幅 512 の pf の blob 1,671,600 B が入る。余り 3,664 B。幅 256 の pf の blob は 1,255,088 B［female2pf］・1,255,152 B［man6qx］で、余りは 420,176 B・420,112 B） |
| dict | 0x340000 / 0x2e0000 | 0x340000 / 0x2e0000 | 0x360000 / 0x2e0000 | 0x322000 / 0x2e0000 | **0x321000 / 0x2e0000**（本辞書 3,013,752 B の余り 904 B。大きさは同じ） |
| stt32w | 0x630000 / 0x193000 | 0x630000 / 0x193000 | 0x640000 / 0x1a0000 | 0x602000 / 0x193000（1,650,688 B。WKH3 の重み 1,651,008 B は 320 B 入らない） | **0x601000 / 0x194000**（1,654,784 B。20 出力 WKH3 重み 1,652,288 B［`sing/`。見出し 512 B + blob 1,651,776 B］の余り 2,496 B。21 出力 1,653,888 B まで収容） |
| userdict | 0x620000 / 0x10000 | 0x620000 / 0x10000 | 0x7e0000 / 0x20000（128 KB） | 0x795000 / 0x6b000 | **0x795000 / 0x6b000**（438,272 B。pf の声と組の v5-20261129d の領域イメージ 438,272 B が入る。DLS-247 の世代と同じ） |
| littlefs | 0x7c3000 / 0x3d000 | 0x7c3000 / 0x3d000 | 無し | 無し | 無し（DLS-194 から中身が空の読み取り専用の予備だった。WAV の予備も無くした） |

model 枠は v5 の blob（pf 前は 1,576,544 B）を入れるため旧い世代の 0x170000 から広げた（前の世代で factory を 0x1c0000 から 0x1a0000 に縮め、DLS-234 の世代で factory を 0x1c0000 に戻して dict 以降をすべて動かした）。DLS-247 の世代は pf の blob（1,671,600 B。前の世代・DLS-234 の世代の model の上限 1,634,304 B を 37,296 B 超える）と、組のユーザー辞書 v5-20261129d（SUD1 のヘッダ込みで 437,441 B。DLS-234 の世代の 128 KB を 306,369 B 超える）が入るよう、factory から 0x48000・stt32w から 0xd000 を回して model を +0xa000・userdict を +0x4b000 にした（計 348,160 B）。今の世代（DLS-268）は、起動語の重みを WKH3（見出し 512 B。1,651,008 B）にしたため DLS-247 の世代の stt32w（1,650,688 B）に 320 B 入らなくなり、factory を 0x1000 縮めて stt32w を 0x1000 広げた（stt32w 0x601000・0x194000。model と dict は大きさそのままで位置が 0x1000 前へ動き、userdict は動かない）。model・dict・stt32w・userdict の番地は 0x10000（MMU のページ）の境に揃わない（4 KB の境のみ）。ファームは区画を `esp_partition_mmap`（番地を 0x10000 に切り下げて貼り、返す番地を動かす）とラベル・`part->size` で開くので、番地の決め打ちは無い。

**声や区画表が変わる更新は、アプリだけ（`app-flash`）では足りない。** 前の世代・旧い世代・DLS-234 の世代から今の世代への移行は model・dict・stt32w・userdict がすべて動くので、全体を書き直す（書き込み画面の「全体を書く」も同じ。書き込み済みのユーザー辞書は残らないので、書いた後に別に書く）。手順（旧い build ディレクトリでも、この `-D` を全部付ければ確実に幅 256 の pf の v5 になる。既存の build ディレクトリはキャッシュの `NK_MODEL_BIN` が前の値のまま優先され、前の声〔幅 512 の pf・pf 前〕が書かれる。男声は `NK_MODEL_BIN` を `$PWD/../artifacts/tts-r256/man6qx-v5-r256-int8.bin` にする）:

```sh
cd firmware
idf.py -DNK_MODEL_BIN="$PWD/../artifacts/tts-r256/female2pf-v5-r256-int8.bin" -DNONKI_DEC_HEAD=256 \
    -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f build
idf.py -p <PORT> flash     # 区画表・アプリ・model・dict・stt32w を同じビルドで書く（全体）
# ユーザー辞書（v5-20261129d。pf の声と組。任意）。idf.py flash は userdict の領域を書かないので、別に書く（番地 0x795000、438,272 B）
python -m esptool --chip esp32s3 -p <PORT> write_flash 0x795000 data/sanotts/v5/userdict_v5_20261129d_region.bin
```

区画表が古い端末（旧い世代）に v5 のアプリだけを書くと、model が v2-excite のまま、アプリのフラグ（PHRASE / TAIL / S_V）が v5 用で食い違う（v5 の声だけを v2-excite のアプリに書いても同じ）。重みの検査には掛からず声だけが黙って変わるので、起動のログ（`nk_tts`）に E の行「声とアプリのフラグが食い違っている（PHRASE / TAIL / S_V のどれか）」と直し方を出す（止めはしない。語彙 58 行なら PHRASE=0 / TAIL=0 / S_V=1.04、57 行なら 1 / 1 / 1.0 が正しい組。S_V は 1e-4 の許容幅で比べる。正しい組では「食い違い無し」の I の行）。

旧い build ディレクトリ（旧既定の v2-excite の blob のパスと PHRASE=1 / TAIL=1 / S_V=1.0f がキャッシュに残っているもの）は、v2-excite の重みを消したので、そのままでは消えたパスを指して configure が止まる。そこで、configure が旧既定そのものの組を見つけて新しい既定（v5・0 / 0 / 1.04f）に移し、WARNING を出す（`firmware/cmake/migrate_old_defaults.cmake`。`-D` で明示した値でも、旧既定そのものの組なら移す）。旧既定と一部でも違う組（利用者が選んだ組）には触らない。

ビルドでは configure のたびに、声の blob（重みの語彙 58 行 = v5 / 57 行 = 旧い声の系統。v2-excite は消した）とフラグを照らす（`firmware/cmake/check_voice_flags.py`）。要る組は v5 が PHRASE=0 / TAIL=0 / S_V=1.04f、57 行の系統が 1 / 1 / 1.0f（PHRASE=1 の組は、この写しでは configure が別に止める）で、食い違えば止まり、直し方の `-D` を出す。NK_MODEL_BIN も NONKI_*（改名前は SAAN_*。旧い名前の `-D` は黙って無視されるので、configure が警告する）も既存の build ディレクトリでは前のキャッシュが優先されるので、声を替えるときは `-D` を 4 つとも付ける。声を書かない（`-DNK_MODEL_BIN=`）ときは照合しない。意図して外すときだけ `-DNK_VOICE_FLAG_CHECK=OFF`（外している間は configure のたびに警告が出る）。configure が止まると idf.py は CMakeCache.txt を消すので、`-D` 無しで再実行すると既定（v5・0 / 0 / 1.04f）で通る。

`NK_MODEL_BIN` の `-int8.bin` を `-record.bin` に置換した既存ファイルを configure のたびに推定する。man2 に切り替えても female2 のレコードをキャッシュしない。`-DNK_MODEL_RECORD_BIN=...` で明示指定、空値で無効化できる。レコード欠落時は警告する。

ブラウザの `webui/model-flasher.html`（`python3 tools/model_flasher_server.py`。USB と Bluetooth を選べる）からは、v5 は「声の一覧」の先頭に手元の重み（幅 256 の pf の声 `female2pf-v5-r256` / `man6qx-v5-r256`）が出る。重みと音声値を一緒に書く。素の重みだけを手動で書くとレコードが古いままになるため、対応するレコード（bundle から `tools/make_voice_record.py` で作る）も末尾セクタへ書くこと。

モデルのフラグ（bundle の build-flags.json と書き込み画面が使うキー名で、DLS-225 から SAAN_ のまま。モデルの blob の先頭の印も `SAAN` のまま）は、v5 が SAAN_DEC_HEAD=256（幅 512 の時代の重みは 512）、SAAN_G_EXCITE=1、SAAN_PHRASE_RULE_SBV2=0、SAAN_TAIL_PAUSE=0、SAAN_INT8_ACT=1 で、ファームの既定がこちら（消した v2-excite は SAAN_PHRASE_RULE_SBV2=1、SAAN_TAIL_PAUSE=1 で、ほかは同じだった）。ファームのビルドの変数名は NONKI_*（改名前は SAAN_*）で、同じ値に対応する（話す速さは NONKI_S_V=1.04f）。ファームとそろえる。

## v5（案 c）

`v5/`（`v5/README.md`、移植の手順は `v5/PORTING.md`）。既定の声は `artifacts/tts-r256/female2pf-v5-r256-int8.bin`（幅 256 の pf の女声。1,255,088 B、SHA-256 は `artifacts/tts-r256/SHA256SUMS`。DLS-278 から。その前の既定は幅 512 の `v5/female2pf-v5-int8.bin` = 1,671,600 B〔nonkiTTS 公開版 v5-20261130-01 のもの。DLS-247 から〕、さらに前は pf 前の `v5/female2-v5-int8.bin` = 1,576,544 B）。男声は `artifacts/tts-r256/man6qx-v5-r256-int8.bin`（幅 256 の pf。1,255,152 B）。pf の声は、予測器が残差ブロック 3 段 + 両方向 GRU の形（blob に `pred.gru.*` と文字列の語彙 `pred.fv.*` が在る）で、辞書の素性から作る文の情報の列（記号ごとに 5 B。`csrc/pred_feats.c`）を合成の前に渡して使う（ファームは `nk_tts.c` が渡す。写しが nonkiTTS-dev 8085c1e 以降でないと `pred.gru.*` を読めず鳴らない）。pf 前の重みは同じコアで鳴る（予測器は従来の形）が、一覧には出さない。公開版（nonkiai）には、幅 512 の重み（pf の `v5/female2pf-v5-int8.bin`・`v5/man2pf-v5-int8.bin`、pf 前の `v5/female2-v5-int8.bin`・`v5/man2-v5-int8.bin`）と v4 のユーザー辞書（`v5/userdict_v4_en*`）を入れない（DLS-260・DLS-279。`v5/README.md`）。語彙は 58 行（`fy` を id 57 で出す）で、ファームは起動時に重みの語彙から漢字 G2P のオプションを決める（57 行の重み = 旧い声の系統は従来どおり）。

- 声の値の記録（`*-record.bin`）は v5 では使わない。隣に置かないこと（`-int8.bin` の隣に `-record.bin` があると CMake が拾う）。名前は記録に入っているので、記録の無いモデルには名前が無い（書き込み画面で書いたときは記録に名前が入り、`voice: female2pf-v5-r256` と出る）。起動の画面と `[BOOT] voice:` の行には、代わりに model の blob の SHA-256 の先頭 8 桁を `voice: #9bae4f85`（幅 256 の female2pf）/ `#a0a94e27`（幅 256 の man6qx）の形で出す（幅 512 の pf は `#0238bd92`（female2pf）/ `#b2291495`（man2pf）、pf 前は `#cdb1a483`（female2）/ `#7a593c9e`（man2））（blob の大きさは SAAN の表の最後のテンソルの終わりを 16 B 境界に切り上げた値で、起動のたびに blob を計算する。時間は起動ログの「声の識別」の行。音の値は記録なしの既定のまま。`show_boot_voice_name`）。
- 辞書は 4 MB 辞書（`k1_dict_4mb.bin`）のまま。
- ユーザー辞書は v5-20261129d（pf の声と組。nonkiTTS 公開版 v5-20261130-01。共通の語表 + 英単語。K1D1 の v4 形式で blob 437,377 B、SHA-256 `ba04d414…`）。領域イメージ `v5/userdict_v5_20261129d_region.bin`（SUD1 のヘッダ 64 B + blob + 0xFF の埋めで 438,272 B = userdict の区画 0x6b000）は `idf.py flash` も `firmware/prebuilt/` の一式も書かない。別に書く（0x795000）。ビルドした場合は、上の手順のコードブロックの最後の行（`cd firmware` の後の `data/sanotts/v5/userdict_v5_20261129d_region.bin`）。`firmware/prebuilt/` で書いた場合は、`cd firmware/prebuilt` の後で `esptool.py --chip esp32s3 -p <PORT> write_flash 0x795000 ../data/sanotts/v5/userdict_v5_20261129d_region.bin`。領域イメージは `python3 tools/build_userdict_region.py <blob> <出力>`（既定の大きさは partitions.csv の userdict。`tools/test_build_userdict_region.py` が確かめる）で作る。SUD1 のヘッダ込みで 437,441 B なので、128 KB の userdict（DLS-234 の世代）にも 64 KB の userdict（前の世代まで）にも入らない。pf 前の声（`female2-v5` / `man2-v5`）の組だった v4（`v5/userdict_v4_en_region.bin`。128 KB、SUD1 のヘッダ込みで 118,929 B）と旧い 5 語の `v5/userdict_region.bin`（64 KB）も残してあり、今の区画の前半に書いても開ける（pf の声に v4 を組むと、学習時の ids と食い違う）。読むには、写しが nonkiTTS-dev 8085c1e（`firmware/third_party/sanoTTS-jp`）であることと、本辞書が `k1_dict_4mb.bin`（SHA-256 `b7bb311b…`）であること（ユーザー辞書は本辞書と組）が要る。
- 書き込み画面（USB / Bluetooth）には、手元の幅 256 の pf の重み（`artifacts/tts-r256/`）から作る bundle（model のフラグ 256,1,0,0,1、voice.vnoise 0.03、f0Shape なし）が一覧の先頭に出る。bundle の ZIP は置かない（重みが既に git の中にあり、ZIP は同じバイト列の重複になる）。ZIP が要るときは `python3 tools/local_bundles.py <出力先>`（同じ重みから毎回同じバイト列）。画面は記録（k=1 整形なし・vnoise 0.03）といっしょに書くが、記録なしと同じ音になる（`tools/test_v5_record_pcm.py`）。区画表が今の世代でない端末は USB の「全体を書く」で今の表へ移す。ユーザー辞書も USB の画面で書ける（Bluetooth では書けない）。くわしくは `docs/model-flasher.md`。
- pf の声のつなぎ（DLS-247）: 起動時に予測器の作業領域（`nonki_mora_f0_scratch_bytes(350, 1)` = 280,560 B）を PSRAM に取り、漢字 G2P は `nonki_kanji_to_ids_pf` で文の情報の列（記号ごとに 5 B）も作り、合成の前（`nonki_stream_init` の直前。区間ごと）に `nonki_mora_f0_set_feats` で予測器に渡す（`nk_tts.c`）。`python3 tools/test_pf_voice.py` が、ホストの C（gcc が要る）で本物のコア・pf の重み・ユーザー辞書 v5-20261129d・本辞書を動かして確かめる（ids が `_opt` と同じ・列が付く・列で予測器の値が変わり 1 回で外れる・作業領域ありで 350 ids の見積もりが arena 174,080 B に収まり、なしだと 153 ids を超える文が収まらない）。実機では `say -v` の `[SAY-V]` の行（ids の数・文の情報の列の FNV・高さの予測の集計。`docs/serial-say.md`）をホストの値と突き合わせる。

## 辞書とライセンス

`k1_dict_4mb.bin`: 3,013,752 B、dict（今の世代は 0x321000 / 0x2e0000）。SHA-256 `b7bb311bd99d5a67e24ccd4c40e927f8bf4e13dc79ed786c7b67c865f6dc73ac`。NAIST-JDIC 派生、修正 BSD（`COPYING.naist-jdic`）。モデル・bundle・レコードは MIT（`LICENSE`）。

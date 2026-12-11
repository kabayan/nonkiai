# sanoTTS-jp v5（案 c）の重みと辞書

sanoTTS-jp-2 から 2026-11-13 にローカルコピーしたもの（sanoTTS-jp-2 の DLS-353）。移植の手順は `PORTING.md`（sanoTTS-jp-2 の `reports/model-builder/v5-port-nonkiact2-20261113.md` の写し）。
nonkiact2 では f877176 で組み込み済み（`firmware/partitions.csv`・`firmware/CMakeLists.txt`）だった。**DLS-278 から、既定の声と書き込み画面（`docs/model-flasher.md`）の声の一覧に出る声は、幅 256 の `female2pf` / `man6qx`**（`../../../../artifacts/tts-r256/` の `female2pf-v5-r256-int8.bin`・`man6qx-v5-r256-int8.bin`。帰属は同じ場所の `NOTICE.md`）。このディレクトリの幅 512 の pf の声（DLS-247 の `female2pf-v5-int8.bin`・`man2pf-v5-int8.bin`。下の「pf の声」）と、pf 前の `female2-v5-int8.bin`・`man2-v5-int8.bin`（同じコアで鳴るが、予測器は従来の形で、組のユーザー辞書も v4 で pf の声の v5-20261129d と違う）は、書き込み画面の一覧に出さない（書き込み画面が書けるのは幅 256 の声だけ。`idf.py -DNK_MODEL_BIN=… -DNONKI_DEC_HEAD=512` では選べる）。bundle（`model-int8.bin` + `build-flags.json`、フラグ 256,1,0,0,1、voice.vnoise 0.03）は `tools/local_bundles.py` が `artifacts/tts-r256/` の重みから作る（ZIP は置かない。重複になるため）。

| このディレクトリ | sanoTTS-jp-2 での元の名前 | バイト |
|---|---|---:|
| `female2-v5-int8.bin` | `.workflows/model-builder/irodori-direct-female2-moraf0c-20261110/g2/blob/casec-int8-pi8.bin` | 1,576,544 |
| `man2-v5-int8.bin` | `.workflows/model-builder/irodori-direct-man2-v5-20261112/blob/man2-v5-int8-pi8.bin` | 1,576,544 |
| `userdict_5words.bin` | `.workflows/model-builder/irodori-direct-female2-moraf0c-20261110/g2/userdict/user_D1S2_ari.bin` | 19,188 |
| `userdict_region.bin` | 同 `g2/fw/atoms3r-casec-dict283k/userdict_region.bin`（userdict 領域 64 KB のイメージ） | 65,536 |
| `userdict_v4_en.bin` | nonkiTTS-dev の `.workflows/model-builder/voice-v5-man2s4-20261119/userdict-device/user.bin`（v4。共通の語表 261 行 + CEFR-J の英単語 6,795 行。female2s4 の run のものと md5 一致） | 118,865 |
| `userdict_v4_en_region.bin` | 上の `userdict_v4_en.bin` から `python3 tools/build_userdict_region.py` で作った userdict 領域のイメージ（DLS-234。SUD1 のヘッダ 64 B + blob 118,865 B + 0xFF の埋め 12,143 B。先頭 118,929 B は nonkiTTS-dev の `.workflows/fw-check/man2s4-ud512k/userdict_region.bin` と一致。`tools/test_build_userdict_region.py` が作り直して比べる） | 131,072 |

- **公開版（nonkiai）には、上の表の `female2-v5-int8.bin`・`man2-v5-int8.bin`（pf 前の声）と、v4 のユーザー辞書（`userdict_v4_en.bin`・`userdict_v4_en_region.bin`・`userdict_v4_en_words.tsv`・`userdict_v4_en_english.tsv`・`userdict_v4_en.json`）を入れない**（利用者が 2026-12-03 に決めた。DLS-260）。**下の「pf の声」の幅 512 の重み（`female2pf-v5-int8.bin`・`man2pf-v5-int8.bin`）も入れない**（利用者が 2026-12-07 に決めた。DLS-279。公開版の声は `../../../../artifacts/tts-r256/` の幅 256 の `female2pf`・`man6qx` だけ）。公開版の `SHA256SUMS` は、公開の同期（`tools/sync_public.py`）が、入れないファイルの行を外して書く。この README の、これらのファイルに触れる表の行・文・手順は、本体のリポジトリでの話。
- SHA-256 は `SHA256SUMS`（`sha256sum -c SHA256SUMS` で確かめられる）。
- **辞書は今後も 4 MB 辞書（既存の `../k1_dict_4mb.bin`、135,000 entries、SHA-256 `b7bb311b…`）を使う**（2026-11-13 利用者の決定。sanoTTS-jp-2 の DLS-354）。283,027 entries の辞書は 8 MB の表に入らないので写していない。5 語のユーザー辞書は 4 MB 辞書と keytab / keyesc が一致するので組める（実機では未確認）。
- v5 の blob は旧 `model` 枠（0x170000）に入らなかった（記録の 4,096 B を除いて 73,312 B 足りない）ので、案 B で `partitions.csv` の factory を 0x1A0000、`model` を 0x1B0000 / 0x190000 にした（blob に 57,760 B 余る。`PORTING.md` §2.2 の案 A は採らなかった）。その後 DLS-234 で区画表をもう一度変えた（factory 0x1C0000、model 0x1D0000 / 0x190000、dict 0x360000、stt32w 0x640000 / 0x1A0000、userdict 0x7E0000 / 0x20000、LittleFS なし。blob の余りは同じ 57,760 B）。さらに DLS-247 で pf の声とユーザー辞書 v5-20261129d が入るよう変えた（DLS-247 の表: factory 0x178000、model 0x188000 / 0x19A000、dict 0x322000、stt32w 0x602000 / 0x193000、userdict 0x795000 / 0x6B000、LittleFS なし）。DLS-268 で、起動語の重みの形式 WKH3（1,651,008 B）が stt32w に入るよう factory と stt32w を 0x1000 動かした（今の表: factory 0x177000、model 0x187000 / 0x19A000、dict 0x321000、stt32w 0x601000 / 0x194000、userdict 0x795000 / 0x6B000、LittleFS なし）。`PORTING.md` と `userdict_region.bin` の説明は、それより前の表（0x620000 / 64 KB）の話。
- ⚠️ v5 は record.bin を使わない。フラグ（`NONKI_PHRASE_RULE_SBV2=0`・`NONKI_TAIL_PAUSE=0`・`NONKI_S_V=1.04f`。改名前は `SAAN_*`）と `g2p()` の呼び出し（`nonki_kanji_to_ids_opt`。改名前は `saan_kanji_to_ids_opt`）を直さないと、止まらずに音や ids が変わる（`PORTING.md` §2・§3）。いまの `firmware/CMakeLists.txt` と `nk_tts.c` は直してある。
- 実機で試聴した v5 は sanoTTS-jp-2 の 9f06425〜794c2d0 のコード（読みの修正 DLS-333 を含まない）で作ったもの。
- `userdict_v4_en.bin` は 2026-11-21 に nonkiTTS-dev からコピーした（want:M、DLS-231）。作った時の記録は `userdict_v4_en.json`（元の `device.json`。本辞書の SHA-256 は `b7bb311b…` で `../k1_dict_4mb.bin` と同じ）、使った語表は `userdict_v4_en_words.tsv`（元の `words.tsv`）・`userdict_v4_en_english.tsv`（元の `english.tsv`）。SUD1 のヘッダの無い K1D1 の blob で、書くときは 64 B のヘッダを付ける（nonkiTTS-dev の `.workflows/fw-check/man2s4-ud512k/userdict_region.bin` = 118,929 B がその形）。
- v4 は SUD1 のヘッダ込みで 118,929 B。前の表の userdict（64 KB）には入らないが、DLS-234 の表の userdict 0x7E0000 / 128 KB には入る。書くのは領域イメージ `userdict_v4_en_region.bin`（128 KB。DLS-234 の区画の大きさ。`idf.py flash` も `firmware/prebuilt/` の一式も書かない。別に書く: `python3 -m esptool --chip esp32s3 -p <PORT> write_flash 0x7e0000 userdict_v4_en_region.bin`。今の表（DLS-247）では userdict は 0x795000 にあり、同じファイルをそこに書いても開ける）。読むには写しが nonkiTTS-dev fed12f7 以降（v4 の引き方は `csrc/jdict.c`）で、本辞書が `../k1_dict_4mb.bin`（v4 は本辞書と組）であることも要る。旧い 5 語の `userdict_region.bin`（64 KB）は、今の区画の前半に書いても動く（英単語は読めない）。

## pf の声（2026-11-30 写し。DLS-247 で組み込み済み）

nonkiTTS 公開版 v5-20261130-01（release.json）の声と組のユーザー辞書を、nonkiTTS-dev の `.workflows/model-builder/` から写した。SHA-256 は release.json と一致。nonkiact2 には DLS-247 で組み込んだ: コアの写しを nonkiTTS-dev 8085c1e にし（予測器が採る形 = 残差ブロック 3 段 + 両方向 GRU と、辞書の素性から作る文の情報の列 `csrc/pred_feats.c` を読む）、区画を model 0x188000 / 0x19A000・userdict 0x795000 / 0x6B000 に広げた（`firmware/partitions.csv` の冒頭）。DLS-278 の前は、`idf.py flash` の既定の声が女声の `female2pf-v5-int8.bin`、書き込み画面の声の一覧に出るのもこの 2 声だった（DLS-278 から、既定の声と一覧の声は幅 256 の `artifacts/tts-r256/` の 2 声。上の冒頭）。フラグ（`NONKI_DEC_HEAD=512` / `NONKI_G_EXCITE=1` / `NONKI_S_V=1.04f` / `NONKI_TAIL_PAUSE=0` / `NONKI_ARENA_BYTES=174080`）は pf 前と同じ（`NONKI_DEC_HEAD` の既定は 256 なので、この 2 本を選ぶときは `-DNONKI_DEC_HEAD=512` を付ける）。

| ファイル | 元 | バイト数 |
|---|---|---:|
| `man2pf-v5-int8.bin` | `voice-v5-man2pf-20261129/export2/model-int8.bin` | 1,671,600 |
| `female2pf-v5-int8.bin` | `voice-v5-female2pf-20261129/export2/model-int8.bin` | 1,671,600 |
| `userdict_v5_20261129d.bin` | `voice-v5-*pf-20261129/userdict/user.bin`（2 声共通、SUD1 のヘッダ無し。nonkiTTS-dev の `userdict/v5-20261129d/user.bin` と同じ） | 437,377 |
| `userdict_v5_20261129d_region.bin` | 上から `python3 tools/build_userdict_region.py` で作った userdict 区画（0x6B000）のイメージ（SUD1 のヘッダ 64 B + blob + 0xFF の埋め 831 B。`tools/test_build_userdict_region.py` が作り直して比べる） | 438,272 |
| `userdict_v5_20261129d.json` | nonkiTTS-dev の `userdict/v5-20261129d/manifest.json` から、書き込み画面の中継サーバ（`tools/model_flasher_server.py`）が読む形に写した記録（blob の SHA-256・大きさ・組の本辞書 `b7bb311b…` の SHA-256） | - |

- 書き込み: `idf.py flash` は model（pf の重み）・dict・stt32w・アプリ・区画表を書き、userdict は書かない。ユーザー辞書は別に書く: `python3 -m esptool --chip esp32s3 -p <PORT> write_flash 0x795000 userdict_v5_20261129d_region.bin`。区画が動くので、書き込み済みの端末は全体を書き直す（`idf.py flash`、または書き込み画面の「全体を書く」。nvs の設定は残り、ユーザー辞書は残らない）。
- 声とユーザー辞書は組: 学習時の ids は v5-20261129d で作った。pf の声に v4 を組むと、新しい行（読みの修正）が当たる文で端末の ids が学習と食い違う。
- 予測器の作業領域は PSRAM（`nk_tts.c` が起動時に `nonki_mora_f0_scratch_bytes(350, 1)` = 280,560 B を取って渡す）。合成の arena（174,080 B）は大きくしない。渡すと 350 ids の見積もりは 288,224 B → 147,488 B で arena に収まる。取れないと予測器は arena から取り、153 ids を超える文は `nonki_stream_init` が NONKI_ERR_ARENA で止まる（起動時に E ログ）。`tools/test_pf_voice.py` がホストの C で確かめる。
- 起動の画面と `[BOOT] voice:` の行の識別は、記録の無い声の blob の SHA-256 の先頭 8 桁で、`#0238bd92`（female2pf）/ `#b2291495`（man2pf）。

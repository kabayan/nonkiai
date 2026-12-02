# v5（案 c）を nonkiact2 で使うための移植手順書

作成 2026-11-13。宛先は nonkiact2 の作業者。v5 = 案 c（female2・man2 の 2 声、AtomS3R、モーラ F0 予測器つき）。
v5 は AtomS3R の m5unified 構成（sanoTTS-jp-2 の `esp32/boards/m5unified`）で実機の試聴が済んでいる。**nonkiact2 のファームに載せたことはない。**
以下で「確認した」はこのセッションで実物かコードを読んだこと、「未確認」は読んでも測ってもいないこと。

> 2026-11-21 の注記（DLS-231 / DLS-234）: この手順書は 2026-11-13 の時点（上流の改名前。sanoTTS-jp-2 799ebb3）の写しで、識別子は改名後の名前（nonkiTTS-dev 969b972 以降）に直した
> （`SAAN_*` → `NONKI_*`、`saan_*` → `nonki_*`、`saanotts*` → `nonkitts*`）。直していないもの: モデルの blob の先頭の印 `SAAN`、bundle の build-flags.json と書き込み画面の
> フラグのキー名（`SAAN_DEC_HEAD` など。DLS-225）。区画表はこの後 DLS-234 と DLS-247（pf の声のため。`v5/README.md`）で変わった（今の表は `firmware/partitions.csv`。§2.2・§3.2・§3.4・§6 の「今の表」「0x620000」「littlefs」は 2026-11-13 の表の話）。
>
> 2026-12-03 の注記: v2-excite（旧い声。female2・man2 の重み・bundle・声の値の記録）はリポジトリから消した（使えない。git の履歴に残る）。この手順書の v2-excite の言及は、
> v5 に替える前との比較（2026-11-13 の時点の記録）として残してあるもので、v2-excite を使い続ける手順ではない。

## 0. 先に結論（nonkiact2 にそのまま載らない点が 3 つある）

| # | 内容 | 根拠 |
|---|---|---|
| 1 | **v5 の重み blob 1,576,544 B は nonkiact2 の `model` 枠に入らない。** 枠 0x170000 = 1,507,328 B から末尾の記録用 4,096 B を引くと 1,503,232 B で、**73,312 B 足りない**（v2-excite の blob は 1,476,992 B） | `partitions.csv` / `CMakeLists.txt` の `nonki_flash_data_image`（model は枠 − 4096 で検査）/ blob の実測 |
| 2 | **283,027 entries の辞書（5,635,487 B）は nonkiact2 の 8 MB に入らない。** 枠 0x560000 が要り、stt32w と littlefs を全部捨てても足りない（§3.2 の計算）。**4 MB 辞書（今の `k1_dict_4mb.bin`、135,000 entries）なら入る。** ✅ **nonkiact2 は今後も 4 MB 辞書を使う**（2026-11-13 利用者の決定。sanoTTS-jp-2 の DLS-354）。283k 辞書でだけ読める語（例「在ります」）はユーザー辞書で足す | §3.2 |
| 3 | **グルーのコードを 1 か所直さないと、v5 の ids が作れない。** `nk_tts.c` の `g2p()` は `nonki_kanji_to_ids_ex` を呼んでいる。v5 の重み（語彙 58 行）は `nonki_kanji_to_ids_opt` + `nonki_kanji_opts_for_vocab(nonki_weights_vocab(w))` で作った ids で学習している（`fy` を id 57 で出す・カタカナ語を 1 句・尾高にする）。_ex のままだと**止まらずに ids が変わる** | sanoTTS-jp-2 `esp32/main/main.c` の speak_kanji / `nonki_kanji.h` の DLS-347 の節 |

## 1. 渡すもの一覧

置き場は sanoTTS-jp-2 の作業ツリー（git 管理外の `.workflows/model-builder/`）。パスは sanoTTS-jp-2 のルートからの相対。

| もの | パス | バイト | SHA-256 |
|---|---|---:|---|
| female2 の v5 blob（予測器も W8A8） | `.workflows/model-builder/irodori-direct-female2-moraf0c-20261110/g2/blob/casec-int8-pi8.bin` | 1,576,544 | `cdb1a483411c203ae30d4e766efbc68fe938a7a1e7bced6efb6167fb58e34137` |
| man2 の v5 blob | `.workflows/model-builder/irodori-direct-man2-v5-20261112/blob/man2-v5-int8-pi8.bin` | 1,576,544 | `7a593c9e612f826f37d8402327a6e4a9013abcacea2451f9ebe483b8780a16c6` |
| 4 MB 辞書（135,000 entries。nonkiact2 の `k1_dict_4mb.bin` と同一） | `.workflows/model-builder/dict4-20261101/k1_dict_4mb_r5k776.bin` | 3,013,752 | `b7bb311bd99d5a67e24ccd4c40e927f8bf4e13dc79ed786c7b67c865f6dc73ac` |
| 283k 辞書（283,027 entries。**nonkiact2 には入らず、使わない**。§3.2・DLS-354。nonkiact2 には写していない。参考のため記載） | `.workflows/model-builder/dict-m128-20261112/dict_F128k_283027.bin` | 5,635,487 | `cff6c1732c45ea8e05c6f0d658be9b696fa8cf73f0f627b6e45656e713b3239b` |
| ユーザー辞書の本体 `user_D1S2_ari.bin`（5 語: AI・どこから・寒がり・在り・在る。raw §21.60） | `.workflows/model-builder/irodori-direct-female2-moraf0c-20261110/g2/userdict/user_D1S2_ari.bin` | 19,188 | `cac73251f49417d9b16f7e6351277c7a851d39657ed2499683131cf1e5315209` |
| 同上を userdict 領域の形（SUD1 ヘッダ + 0xFF 埋め）にしたもの | `.workflows/model-builder/irodori-direct-female2-moraf0c-20261110/g2/fw/atoms3r-casec-dict283k/userdict_region.bin` | 65,536 | `4500e6649393654a7d57ae00ea24c302c48dd2a284ae2b2404e776acc71fd6c9` |

- 辞書の中身は 2 つとも同じ keytab / keyesc / moratab（283k は 4 MB 辞書から作り足したもの。raw §21.59）。ユーザー辞書は keytab・keyesc が本辞書とバイト一致であることを端末が検査する。✅ **4 MB 辞書・283k 辞書・5 語版ユーザー辞書の keytab / keyesc の SHA-256 は 3 つとも一致**（keytab `3721258b0e1d788d…` / keyesc `87124b3f8608a104…`。2026-11-13 にセクションを切り出して比べた）ので、5 語版は 4 MB 辞書と組める。**4 MB 辞書とこの 5 語版の組を実機で通した記録は無い**（実機で通したのは 4 MB + 3 語版 = raw §21.53、283k + 5 語版 = raw §21.60）。**未確認**
- 声レコード（`*-record.bin`）は **v5 では要らない**（§2.3）。

## 2. nonkiact2 の今の設定と v5 の差

### 2.1 NONKI_* フラグ（改名前は SAAN_*）

左は nonkiact2 の `firmware/CMakeLists.txt` の既定値、右は v5 を作ったときのフラグ（`scripts/build_v5_atoms3r.sh`。値は旧セッションのビルドスクリプトと一字も変えていない）。

| フラグ | nonkiact2（v2-excite） | v5 | nonkiact2 での扱い |
|---|---|---|---|
| `NONKI_KANJI` / `NONKI_ENABLE_PIE` / `NONKI_DUALCORE` | 1 / 1 / 1 | 1 / 1 / 1 | そのまま |
| `NONKI_ARENA_BYTES` | 174080 | 174080 | そのまま（v5 の arena 検査: 350 ids で 146,144 B。raw §21.53） |
| `NONKI_MEM_HEAD_PF` / `NONKI_HEAD_EXT` / `NONKI_DEC_HEAD` | 8 / 1 / 512 | 8 / 1 / 512 | そのまま |
| `NONKI_DEC_OC` / `NONKI_DEC_DWOC` / `NONKI_OC_QPAR` | 1 / 1 / 1 | 1 / 1 / 1 | そのまま |
| `NONKI_G_EXCITE` / `NONKI_FFT_TAB_RAM` / `NONKI_EXC_TAB_RAM` | 1 / 1 / 1 | 1 / 1 / 1 | そのまま |
| **`NONKI_PHRASE_RULE_SBV2`** | 1 | **無し（0）** | **0 にする。** v5 の ids を作った `bake_ids_tool` はこの 2 つ無しでビルドされていて、付けると ids が変わる（raw §21.52） |
| **`NONKI_TAIL_PAUSE`** | 1 | **無し（0）** | **0 にする**（同上） |
| **`NONKI_S_V`** | `1.0f` | **`1.04f`** | **`1.04f` にする**（長さ 1.04 倍が標準。raw §21.4） |
| `NONKI_OJ_PSRAM` | 1 | 0（内部 DRAM） | **1 のまま**でよいはず。置き場だけの違いで ids は変わらない（コード上。**実機で確かめていない**）。0 にすると内部 DRAM が減る（`nonkitts_core/CMakeLists.txt` の注記・nonkiact2 の旧メモ §2 で 12,232 B 不足） |
| `NONKI_MODEL_PSRAM` / `NONKI_MODEL_PSRAM_SWAP` | 無し | 1 / 1 | **要らない。** nonkiact2 は `nk_model_copy.c` が model 全体を PSRAM に写す（同じ役） |
| `NONKI_M5_ATOMIC_ECHO` / `NONKI_BOOT_SPEAK` / `NONKI_SPK_VOLUME` / `NONKI_ATOMS3R_NONKI_CYCLE` / `CCACHE_ENABLE` | 無し | 板と UI の設定 | **要らない**（m5unified のファーム固有） |
| モデル側の印 `nk_app_model_flags`（`nk_tts.c`） | `dec_head=512, g_excite=1, phrase_rule_sbv2=1, tail_pause=1, int8_act=1` | 上の PHRASE / TAIL が 0 | フラグを直せば印も自動で `…,1,0,0,1` になる。**WebUI の model-flasher がこの印と bundle の `build-flags.json` を照合するかは確かめていない。v5 の bundle zip は作っていない。未確認** |

`NONKI_*` の CMake の既定は `if(NOT DEFINED …)` なので、`idf.py -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f` で上書きできる。`firmware/CMakeLists.txt` の既定値の列を書き換えるほうが確実（`NONKI_PHRASE_RULE_SBV2` / `TAIL_PAUSE` が 0 のとき `nonkitts_core` と `sanotts_embed` の両方で定義されないことは、2 つの CMakeLists の `if(NONKI_…)` を読んで確認した。実際にビルドして `compile_commands.json` で確かめてはいない）。

### 2.2 パーティション

nonkiact2 の今の表（`firmware/partitions.csv`）と、v5 に要るものの差。

| 領域 | 今 | v5 に要る | 差 |
|---|---|---|---|
| model | 0x1D0000 / 0x170000（1,507,328 B。記録 4,096 B を引いて 1,503,232 B） | blob 1,576,544 B。記録セクタを残すなら +4,096 = 1,580,640 B → 4 KB 単位で **0x182000**（1,581,056 B） | **+0x12000（73,728 B）** |
| dict（4 MB 辞書） | 0x340000 / 0x2E0000（3,014,656 B）。blob 3,013,752 B で余り 904 B | 同じ | 無し |
| dict（283k 辞書） | 同上 | 5,635,487 B → 0x560000（5,636,096 B） | **+0x280000（2,621,440 B）。入らない（§3.2）** |
| userdict | 0x620000 / 0x10000 | 19,188 B（領域イメージは 65,536 B） | 無し |
| factory（app） | 0x1C0000（1,835,008 B）。今の app は 1,362,336 B（`firmware/build/nonkiact2_sampler.bin`）で余り 472,672 B | v5 のコード（mora_f0.c・予測器・`nonki_kanji` の変更）が足される | **増える量は未測定。** 余り 472,672 B に収まるかは nonkiact2 でビルドするまで分からない |

4 MB 辞書で model を広げる場合の配置（算術のみ。**この表で焼いたことは無い**）。dict は `esp_mmu_map` で貼るので、**先頭を 64 KB 境界に置くこと**（今の 0x340000 は境界。ESP-IDF の MMU の仕様。sanoTTS-jp-2 の `nonki_dict.c` は `part->address` をそのまま渡す。境界を外したときに何が起きるかは**試していない**）。

| 領域 | offset | size |
|---|---|---|
| model | 0x1D0000 | 0x182000（→ 終わり 0x352000） |
| dict | **0x360000**（64 KB 境界まで 0xE000 空ける） | 0x2E0000 |
| userdict | 0x640000 | 0x10000 |
| stt32w | 0x650000 | 0x193000（→ 終わり 0x7E3000） |
| littlefs | 0x7E3000 | **0x1D000（118,784 B。今の 249,856 B の約 48%）** |

- littlefs の使用量は**測っていない**（nonkiact2 の `tasks/todo.md` に「先に littlefs の使用量と userdict の要否を測る」とある）。
- factory を縮めるなら app の増分を先に測る。表を変えると**全領域を焼き直す**（`docs/model-flasher.md`）。

### 2.3 record.bin（声の高さの整形と vnoise）は v5 で要るか

**要らない（コードを読んで確認した）。**

- nonkiact2 の `params_apply()`（`nk_tts.c`）は**記録が有効なときだけ** `nonki_stream_set_f0shape`（k / 中心 / 範囲 / τ）と `nonki_stream_set_vnoise` を呼ぶ。記録が無い・SHA が合わないときは何も呼ばず、コアの既定のまま。
- v5 のファーム（m5unified）は `-DNONKI_F0_V1_*` も `-DNONKI_EXC_VNOISE_V1` も渡していない。`main.c` は両方とも**フラグが無ければコードごと入らない**（`NONKI_F0SHAPE 0`）。つまり v5 の試聴・実機測定は F0 整形も vnoise 設定も無しの音。
- 記録の k（female2 = 1.5 / man2 = 2.0）は v2-excite の声に合わせたもので、v5 では予測器が F0 を決める。**v5 に k を重ねた音は聴いていない。**
- よって v5 の blob を焼くときは**記録を焼かない**。記録の無い model は `params_load` が「記録なし」で既定にする（SHA 不一致のときも既定）。CMake は `NK_MODEL_BIN` が `-int8.bin` で終わるときだけ隣の `-record.bin` を自動で探す。v5 の blob 名は `-pi8.bin` で終わるので探されない。**blob を `*-int8.bin` に改名し、隣に旧 `-record.bin` を置くと拾う**ので改名しないこと。
- 旧メモにあった `NK_VP_DEFAULT_VNOISE` は 0.03f。v5 は vnoise を設定しないのでコアの既定で鳴る（v5 の実機と同じ）。

## 3. 手順

### 3.1 sanoTTS-jp-2 の写しを v5 のコード入りにする

1. 写す commit: **この手順書と `scripts/build_v5_atoms3r.sh` 等を含む sanoTTS-jp-2 のコミット**（コードは `2fe2dc5` 時点で v5 を含み、読みの修正 DLS-333 `bd361ad` も含む）。今の写しは `42e78bb` で、**v5 のコードを含まない**（`csrc/mora_f0.c` が無い。確認した）。
2. `firmware/third_party/sanoTTS-jp/FILES.txt` に次の 3 つを足す（v5 の firmware をビルドしたときの `ninja -t deps` に出て、今の FILES.txt に無いもの。確認した）:
   - `csrc/mora_f0.c`
   - `csrc/mora_f0.h`
   - `csrc/mora_table.h`

   （`esp32/components/nonkitts_core/CMakeLists.txt` が `mora_f0.c` を SRCS に持つのでビルド対象になる。`42e78bb` → HEAD の差は 22 ファイル、うち firmware が読むのは `csrc/nonkitts*.c|h`・`csrc/label_ids.c|h`・`csrc/mora_*`・`esp32/main/nonki_kanji.c|h`・`esp32/main/main.c`（nonkiact2 は読まない）・`nonkitts_core/CMakeLists.txt`。）
3. `python3 tools/sync_sanotts.py <sanoTTS-jp-2> <commit>` → `third_party/sanoTTS-jp/README.md` と `firmware/CMakeLists.txt` のコミット記述を更新。
4. **`sanotts_embed/nk_tts.c` の `g2p()` を直す**（§0 の 3）:

   ```c
   // いま
   nonki_kanji_to_ids_ex(&g_dict, g_udict_ok ? &g_udict : NULL, t, n, g_arena, NONKI_ARENA_BYTES, g_ids, NK_IDS_CAP, n_ids, &n_tok);
   // v5
   const unsigned opts = nonki_kanji_opts_for_vocab(nonki_weights_vocab(&g_w));
   nonki_kanji_to_ids_opt(&g_dict, g_udict_ok ? &g_udict : NULL, t, n, g_arena, NONKI_ARENA_BYTES, g_ids, NK_IDS_CAP, n_ids, &n_tok, opts);
   ```

   - 57 行の重み（v2-excite など）は `opts = 0`（`nonki_kanji_to_ids_ex` と同じ ids。`nonki_kanji.h` に「opts == 0 なら _ex と同じ結果（bit 一致）」とある）なので、**声の blob を替えてもこの 1 本で足りる**。
   - `nonki_weights_vocab` は 1 発話に 1 回の呼び出しにする（テンソル検索を 2 回するため）。`g2p()` は区間ごとに呼ばれるので、`nk_tts_init` で 1 回計算して static に持つほうがよい。
   - `nk_vocab.h`（ログ用の 57 トークン表）に 58 番目の `fy` が無い。`say -v` のログで `?57` と出るだけ。

### 3.2 283k 辞書が入らない計算

8 MB の使い方（nonkiact2 の今の表。合計がちょうど 0x800000 になることを確認した）に、v5 の model（0x182000）と 283k 辞書（0x560000）を入れる:

| 項目 | B |
|---|---:|
| 先頭 0x10000 + factory 0x1C0000 + model 0x182000 + dict 0x560000 + userdict 0x10000 + stt32w 0x193000 | 0xA55000 = 10,899,456 |
| flash 全体 0x800000 | 8,388,608 |
| **littlefs をゼロにしても超える量** | **2,445,312** |

stt32w（1,650,688 B）を外しても足りない（794,624 B 超過）。**283k 辞書を載せるなら stt32w と factory の見直しが要る。** v5 を nonkiact2 で使うなら当面は **4 MB 辞書（v5 が最初に試聴された組。raw §21.53）**。

### 3.3 フラグとパーティションを直す

- `firmware/CMakeLists.txt`: `NONKI_PHRASE_RULE_SBV2=1` → `0`、`NONKI_TAIL_PAUSE=1` → `0`、`NONKI_S_V=1.0f` → `1.04f`（§2.1）。
- `firmware/partitions.csv`: §2.2 の配置（または別案）。`CONFIG_PARTITION_TABLE_*` は nonkiact2 のものをそのまま使う。

### 3.4 焼く

```sh
cd firmware
idf.py -DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f \
    -DNK_MODEL_BIN=<female2 の v5 blob> -DNK_DICT_BIN=<4 MB 辞書> -DNK_MODEL_RECORD_BIN= build
# ⚠️ 3 つのフラグは -D で明示する。firmware/CMakeLists.txt は if(NOT DEFINED …) で cache を優先するので、
#    既定値を書き換えただけでは既存の build/CMakeCache.txt に残った PHRASE=1・TAIL=1・S_V=1.0f のまま旧設定で作られる
# NK_MODEL_RECORD_BIN は空にして、旧レコードを書かない（空値で無効化できる = data/sanotts/README.md）
idf.py flash          # model と dict を書く。表を変えたので全領域を焼き直す
```

userdict 領域（nonkiact2 では 0x620000 / 0x10000。§2.2 で動かした場合はその offset）には `userdict_region.bin`（§1）を書く。**nonkiact2 の `idf.py flash` は userdict を書かない**（README の記述と CMake を読んだ。`esptool.py write_flash <offset> userdict_region.bin` を別に打つ）。ユーザー辞書の作り方は sanoTTS-jp-2 の `scripts/k1/build_user_dict.py` と `flash_user_dict.py`。

### 3.5 声の差し替え（female2 ↔ man2）

- 2 つの blob は**同じフラグ・同じ寸法**で作ってある（246 tensor / 1,576,544 B。sanoTTS-jp-2 の `scripts/build_v5_atoms3r.sh` で female2 と man2 のファームを作ると、旧セッションのビルドスクリプトの差は blob のパスとビルドディレクトリだけ。両方のスクリプトを比べて確認した）。
- よって **model パーティションの blob だけ入れ替えれば声が替わる**はず。ただし**nonkiact2 のファームで blob だけ替えて鳴らしたことは無い**。**未確認**（sanoTTS-jp-2 の m5unified では、blob を替えたファームを作り直して焼いて確かめた）。
- ユーザー辞書と辞書は声に依らない。

## 4. 注意（フラグと重みが食い違ったときに、止まらず音だけ変わる組み合わせ）

旧メモ（`reports/model-builder/nonkiact2-sanotts-integration-memo-20261025.md` §4）の表を v5 の分に書き直す。**以下はコードを読んだ範囲で、食い違いを実機で起こして確かめてはいない。**

| 組み合わせ | 起きること |
|---|---|
| v5 の blob + `PHRASE_RULE_SBV2=1` / `TAIL_PAUSE=1` のまま | 止まらない（検査が無い）。**ids の作り方が学習と違う**。音は鳴るが品質が黙って落ちる |
| v5 の blob + `NONKI_S_V=1.0f` のまま | 止まらない。**話す速さが 4% 速くなる**（学習は 1.04 倍の長さ） |
| v5 の blob + `g2p()` が `_ex` のまま | 止まらない。`fy` が `hy` に置き換わり、カタカナ語の句・アクセントが変わる。**対象は「フュ」とカタカナ語（辞書が複数のノードに切ったもの）で、該当しない文では ids は同じと読める（実測はしていない）** |
| v2-excite の blob（57 行）+ 直した `g2p()` | `opts_for_vocab(57) = 0` なので ids は `_ex` と同じ。ただし PHRASE / TAIL / S_V は v5 用に変えたままなので、**v2-excite の声は黙って変わる**（当時の記録。v2-excite の重みは消したので、戻す道は無い） |
| `NONKI_DEC_HEAD` / `NONKI_G_EXCITE` の食い違い | 旧メモ §4 と同じ（`NONKI_ERR_SHAPE` / `NONKI_ERR_MISSING` で止まる。励起なしのファーム + 励起ありの blob は止まらず別の音） |
| **旧セッションの記録 `-record.bin` を v5 の blob に付けて焼く** | SHA が合わないので既定で鳴る（`params_load` の照合。コードを読んだ）。害は無いが、起動ログに「記録は古い」と出る |

- **実機で試聴した v5 のファームは、読みの修正（DLS-333 の `bd361ad`）を含まない版**（旧セッションのビルドは `9f06425` 相当のコードに表だけ足したもの）。main から作ると、**小さいかな（ぁぃぅぇぉゃゅょゎ・ァィゥェォャュョヮ）の直前で語を切っていた文の ids が変わりうる**（`bd361ad` の説明: 既定の解析は 14,887 文・469,845 語で分かち書きが全語一致、特徴量の違いは連結語の後半が戻った 7 語だけ）。**v5 の blob をその ids で聴き直してはいない。**
  - 同じコードのビルドの比較: `9f06425` と同じコード（`794c2d0` の worktree）で作った app は、旧セッションの app と**サイズが同じ 2,457,760 B**（版の文字列・時刻・ELF の SHA-256・末尾のチェックサムの 77 バイトだけ違う）。`bd361ad` を含む main では **2,458,672 B（+928 B）**。差は `csrc/jdict.c`・`jdict.h`・`esp32/main/nonki_kanji.c` の変更で説明がつく（`794c2d0` → HEAD の差分は firmware が読むファイルではこの 3 つだけ。`bake_ids_tool.c` は firmware に入らない）。
- v5 の実機値（AtomS3R・m5unified・arena が内部 DRAM・W8A8+PIE・`NONKI_OJ_PSRAM=0`）。**nonkiact2 のファームで測った値ではない。**

| 値 | 数字 | 出典 |
|---|---|---|
| 鳴らし始めまで（G2P + init + プリロール）。female2 | 176 ids で 609.6 ms / 146 ids で 587.1 ms / 85 ids で 487.9 ms（283k 辞書） | raw §21.60 |
| 同。man2 | 616.7 / 590.2 / 496.8 ms | raw §21.63 |
| 定常 xRT 中央値 / 平均 | female2 0.475 / 0.478〜0.483、man2 0.475 / 0.476〜0.477 | raw §21.60 / §21.63 |
| アンダーラン | 0 | 同上 |
| 予測器 fp32 → int8 の init | 176 ids で 185.74 ms（fp32 のとき 1,100.05 ms） | raw §21.56 |

- **nonkiact2 では PSRAM に arena を置く**。旧メモ §3 では v2-excite の定常 xRT が sanoTTS 単独（arena が内部 DRAM）で 0.476、nonkiact2（PSRAM）で 0.654〜0.657 だった。v5 の定常 xRT は v2-excite と同じ水準（0.475〜0.476。同じ DRAM の条件）なので、nonkiact2 の PSRAM 構成では 0.65 前後になると**推測**できるが、**測っていない**。D-049 の定常 xRT ≤ 0.5 を満たすかは未確認。
- v5 は予測器が発話の頭で 1 回走る分、鳴らし始めが延びる（nonkiact2 の PSRAM arena での値は**未測定**）。

## 5. 辞書とファームの作り直し方（sanoTTS-jp-2 側のスクリプト）

どちらも sanoTTS-jp-2 の作業ツリーで動く。バイナリとログは git に入れない。

| やること | コマンド | 結果 |
|---|---|---|
| 283k 辞書の作り直し | `uv run --no-project --with numpy python scripts/k1/build_dict_v5_283k.py --base-dict <k1_dict_4mb_r5k776.bin> --dict-dir <sys.dic の入ったディレクトリ> --out <出力>` | 5,635,487 B・283,027 entries・SHA-256 `cff6c173…` と**バイト一致**（旧辞書と `cmp` で一致を確認した）。`--dict-dir` の sys.dic は D-042 の凍結物（SHA-256 `0328ca62…`）でなければ止まる。pyopenjtalk-plus 0.4.1.post9 同梱の `dictionary/` |
| v5 firmware（AtomS3R・m5unified 構成）のビルド | `bash scripts/build_v5_atoms3r.sh <model blob> <dict blob> <build dir> [messages dir]` | `<build dir>/nonkitts_m5.bin` など。**nonkiact2 には使わない**（nonkiact2 は自前の CMake）。フラグの正本として読む |

- `build_dict_v5_283k.py` の中身: フル辞書の全エントリを取り、4 MB 辞書に入っている見出し語を先に取り、残りを（最小 wcost, 見出し語の長さ）の順に足す。moratab・keytab・未知語・行列・文字表は 4 MB 辞書のものに固定。283,027 entries は枠 5,636,096 B に収まる最大として旧セッションで探した値（raw §21.59）。別の枠に合わせる探索はこのスクリプトに入れていない（`--target` を変えて作り、`stat` でサイズを確かめる）。
- BtnA の 3 文のヘッダ（`esp32/boards/m5unified/v5_messages/nonki_messages.h`）は m5unified のファーム用。nonkiact2 では使わない。

## 6. nonkiact2 側のチェックリスト

- [ ] `third_party/sanoTTS-jp` を v5 のコード入りに更新（FILES.txt に 3 ファイルを足す）
- [ ] `nk_tts.c` の `g2p()` を `_opt` に（§3.1-4）
- [ ] `CMakeLists.txt` の既定: PHRASE 0 / TAIL 0 / S_V 1.04f
- [ ] `partitions.csv`: model を 0x182000 以上、dict を 64 KB 境界に。littlefs の使用量を測る
- [ ] blob は v5 の female2 / man2（§1）、辞書は 4 MB、record は焼かない
- [ ] userdict に `userdict_region.bin` を別に焼く
- [ ] app が factory に収まるか確認（未測定）
- [ ] 実機で定常 xRT・アンダーラン・鳴らし始めを測る（nonkiact2 の PSRAM arena では未測定）
- [ ] 小さいかなを含む文（「いっしょ」など旧メモ §5 の文）の ids を `say -v` で見て、聴き直す

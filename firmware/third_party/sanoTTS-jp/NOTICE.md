# 帰属とサードパーティの扱い

nonkiTTS は、日本語の小型音声合成を ESP32-S3（AtomS3R など）とブラウザ（wasm）で鳴らすためのリポジトリです。
ここに書くのは、このリポジトリに**入っているもの**と、**配るもの**（v5 の声の重み・辞書・再生用のコード）の出所と条件です。
再生ページ（`web-v5/`）に付ける表示は [`web-v5/NOTICE.txt`](web-v5/NOTICE.txt) と [`web-v5/LICENSE.txt`](web-v5/LICENSE.txt) で、
この文書はそれと矛盾しないように書いています（食い違ったら `web-v5/NOTICE.txt` が正）。

## このリポジトリのライセンス

コードとドキュメントは MIT（[`LICENSE`](LICENSE)）。著作権表示は次の 2 者です。

- Copyright (c) 2026 ayutaz（原典 sanoTTS-jp のコード）
- Copyright (c) 2026 kabayan（nonkiTTS で書き足した部分）

v5 の声の重み（`model-*.bin`）も MIT です（[`web-v5/LICENSE.txt`](web-v5/LICENSE.txt)）。
原典 sanoTTS-jp の v1〜v4 の重みに付く専用ライセンスは、**この声の重みには当たりません**
（この声は、つくよみちゃんコーパスなどの教師・ラベル・重みを使っていません。下の「v5 の声の素材」）。

## 原典と論文

- **sanoTTS-jp**（<https://github.com/ayutaz/sanoTTS-jp>、MIT、Copyright (c) 2026 ayutaz）から派生しました。
  C99 の推論コア（`csrc/`）・G2P・辞書リーダ・アクセント規則、端末の漢字経路と PCM の後処理（`esp32/main/`）、
  Python の語彙・損失・学習用コード（`src/nonkitts/`）には原典のコードを引き継いだ部分があります。原典の著作権表示は [`LICENSE`](LICENSE) に残しています。
  声を作るパイプライン（`scripts/v5/` ほか）は nonkiTTS で作り直したもので、原典の v1〜v4 の学習工程は入っていません。
- **論文** "sanoTTS: The Smallest Real-Time Neural TTS on a General-Purpose Microcontroller"
  （arXiv:2608.21378）の数値（構成の寸法・設計値）を参照しています。論文は参照のみで、本文は取り込んでいません。
- 論文の著者らの公式実装 `Ampixa/sanoTTS` は GPL-3.0 です。原典 sanoTTS-jp はそのソースを参照しない clean-room 実装で、
  本リポジトリも公式実装のソースを取り込んでいません。
- `csrc/label_ids.c` / `csrc/label_ids.h` は **piper-plus**（<https://github.com/ayutaz/piper-plus>、MIT）の
  `piper_plus_g2p/japanese.py` の規則を C に写したものです（ホストと同じ列を出すため）。piper-plus は学習にも実行にも使いません。
  ホスト側の照合用スクリプト（`scripts/kana_g2p.py`）が、あれば `piper_plus_g2p` を import します。

## v5 の声の素材

v5 の声（man2・female2）は、**CC0 / パブリックドメイン / Unlicense のテキストコーパスの文を Irodori-TTS で読ませた音声**だけから学習しました。

| 素材 | 中身 | ライセンス | 取得元 |
|---|---|---|---|
| ROHAN4600 | 文 | CC0（パブリックドメイン） | <https://github.com/mmorise/rohan4600> |
| ITA コーパス | 文 | パブリックドメイン | <https://github.com/mmorise/ita-corpus> |
| COEIROINK コーパス | 文 | パブリックドメイン / Unlicense | <https://github.com/shirowanisan/coeiroink-corpus-manager> |
| AICA コーパス | 文 | CC0-1.0 | <https://github.com/reinehonoka/aica-corpus> |
| **Irodori-TTS v4.1 Small** | 上の文を読ませて学習素材の音声を作った | MIT（本文は model card にリンクのみ） | <https://huggingface.co/Aratako/Irodori-TTS-v4.1-Small> |

**Irodori-TTS v4.1 Small**（Aratako/Irodori-TTS-v4.1-Small、作者 Chihiro Arata、ライセンス MIT）の model card には、
MIT とは別に **Ethical Restrictions** の 4 項目があります（なりすまし禁止 / 誤情報への利用禁止 /
声が偶然実在の人物に似ることへの免責 / 責任の免責）。原文のまま引用した全文は
[`web-v5/NOTICE.txt`](web-v5/NOTICE.txt) の 3 にあります（取得 2026-11-20）。
**このリポジトリの v5 の声を配る・使う人にも同じ制限を求めます**: 他人の声へのなりすまし（本人の明示的な同意がない場合）、
および人を誤解させる・誤情報を広める目的での音声の利用はしないこと。

⚠️ 重みを入れた firmware を配るときは、[`web-v5/NOTICE.txt`](web-v5/NOTICE.txt) と同じ帰属（上の表と Ethical Restrictions）を同梱してください。

## 辞書

端末の漢字辞書は、`pyopenjtalk-plus 0.4.1.post9` の `sys.dic`（NAIST-JDIC 由来。SHA-256
`0328ca62355100aba6df13af56912ad88cf10246e2a286005b89cb8ce2cef652`。`scripts/k1/dict_manifest.json` に凍結）を枝刈りしたものです。
v5 の端末（AtomS3R）と再生ページに載せる辞書（`dict.bin.gz`）は、学習の ids を作る辞書と同じ 135,000 エントリに枝刈りしたもの（4 MB 辞書）です。
NAIST（BSD 3 条項）・UniDic Consortium（BSD 3 条項）・名古屋工業大学（修正 BSD）の著作権表示が必要で、
全文は [`tools/model-builder/licenses/NOTICE-dictionary.txt`](tools/model-builder/licenses/NOTICE-dictionary.txt) にあります
（配布する辞書には、リリース資産の `NOTICE-dictionary.txt` を同梱する）。
ユーザー辞書（`user-*.bin`）は本辞書とは別に引く、誤読を直す語表と英単語の語表で、このリポジトリで作ったものです。
英単語の語表（`scripts/voice_specs/v5-userdict-english.tsv`）は次のものから作りました（`scripts/k1/gen_english_words.py`）。

| 対象 | 使い方 | 条件 |
|---|---|---|
| [CEFR-J Wordlist 1.5](https://github.com/openlanguageprofiles/olp-en-cefrj)（東京外国語大学 投野由紀夫研究室） | A1〜B2 の語の集合 | 研究・商用とも無償、出典の明記が必要。「CEFR-J Wordlist Version 1.5. 東京外国語大学 投野由紀夫研究室.」 |
| [kanalizer](https://github.com/VOICEVOX/kanalizer)（VOICEVOX） | 読みの案（見直して直した） | MIT（コード・データセットとも） |
| [The CMU Pronouncing Dictionary](https://github.com/cmusphinx/cmudict)（Carnegie Mellon University） | 型（アクセント）を決める強勢 | BSD 型（Copyright (C) 1993-2015 Carnegie Mellon University） |

## リポジトリに含まれている第三者コード

| 対象 | ライセンス | 場所 |
|---|---|---|
| **Open JTalk**（NJD / JPCommon 系 34 ファイル） | 修正 BSD（Copyright (c) 2008-2016 Nagoya Institute of Technology / HTS Working Group） | [`csrc/openjtalk/`](csrc/openjtalk/) |
| **dr_flac**（mackron/dr_libs の `dr_flac.h` v0.13.5） | パブリックドメイン（Unlicense）または MIT-0 の選択（Copyright 2023 David Reid） | [`esp32/boards/audition/third_party/dr_flac/`](esp32/boards/audition/third_party/dr_flac/) |
| **nnn112358 の M5Stack 移植から取り込んだ 3 ファイル** | MIT（Copyright (c) 2026 nnn112358） | [`esp32/boards/m5unified/main/nonki_audio_m5.cpp`](esp32/boards/m5unified/main/nonki_audio_m5.cpp) / [`nonki_ui_m5.cpp`](esp32/boards/m5unified/main/nonki_ui_m5.cpp) / [`scripts/blob_to_header.py`](scripts/blob_to_header.py) |

**Open JTalk** は端末で漢字を扱う経路で使います。

- ライセンス全文は [`csrc/openjtalk/COPYING`](csrc/openjtalk/COPYING)。出所・バージョン・改変の一覧は [`csrc/openjtalk/PROVENANCE.md`](csrc/openjtalk/PROVENANCE.md)
- 取得元は `pyopenjtalk-plus 0.4.1.post9` の sdist 同梱（`lib/open_jtalk/src`）。全ファイル連結の SHA-256 は `572fc2b7341530ff56d9c415fdb7df41886ad9ed57e6975579cb3a4b644a5f43`
- 改変は `jpcommon_label.c` の `MAXBUFLEN` 1024 → 256 の 1 件だけ（[`PROVENANCE.md`](csrc/openjtalk/PROVENANCE.md) の表）
- 修正 BSD は MIT と同居できます（コピーレフトではない）。
- ESP32 ビルドは一時ヒープを PSRAM に向けるが、取り込んだ C は変えていない（差し替えの実装 `esp32/components/nonkitts_core/oj_heap_psram.c` は本プロジェクトが書いたもの）。

**dr_flac** は試聴用 firmware（`esp32/boards/audition/`）が flash の FLAC を展開するのに使います。改変なしの写しで、出所と SHA-256 は同ディレクトリの
[`SOURCE.txt`](esp32/boards/audition/third_party/dr_flac/SOURCE.txt)、ライセンス文は `dr_flac.h` の末尾にあります。

**nnn112358 の 3 ファイル**は、第三者による M5Stack 移植
（[nnn112358/SanoTTS-jp-M5StackCoreS3](https://github.com/nnn112358/SanoTTS-jp-M5StackCoreS3)）から、このリポジトリの API に合わせて書き換えて取り込んだものです。
各ファイルの冒頭に出所と MIT を書いてあります。MIT 同士なので `LICENSE` と衝突しません。著作権表示は残してください。

## ビルド時・実行時に取得する第三者コンポーネント（リポジトリには入っていない）

| 対象 | 版 | ライセンス | どこで使うか |
|---|---|---|---|
| **ESP-IDF** | v5.5（ビルドスクリプトの前提） | Apache-2.0（全文は [`LICENSE-APACHE-2.0.txt`](LICENSE-APACHE-2.0.txt)） | firmware のビルド。**ESP-IDF のコードを含む firmware イメージを配るときは、このライセンス全文を同梱する** |
| **M5Unified** | `esp32/boards/m5unified/main/idf_component.yml` で 0.2.25 に固定（試聴用は `esp32/boards/audition/main/idf_component.yml` で 0.2.22） | MIT（Copyright (c) 2021 M5Stack） | M5Stack 系の画面・スピーカー。ESP-IDF Component Registry から取得 |
| **M5GFX** | 同上で 0.2.32（試聴用は 0.2.36） | MIT（同上）。⚠️ `src/lgfx/` は LovyanGFX 由来で FreeBSD ライセンス、同梱の日本語フォントは IPA フォントライセンス v1.0（`src/lgfx/Fonts/IPA/`） | 同上 |
| **esptool-js** | 0.5.5 | 取得元（npm パッケージ）の表示に従う | `tools/audition/audition-usb.js` がブラウザで実行時に `unpkg.com` から読む。このリポジトリには入っていない |

⚠️ 画面に文字を出すビルドは **IPA 由来のフォントデータをバイナリに含みます**。M5Unified / M5GFX を含む firmware を配るときは、上の表示も同梱してください。
⚠️ `dependencies.lock` は `.gitignore` なので、固定は版の明示で行っています。

## Python の依存

`pyproject.toml` に書いた依存です。インストールした版のメタデータで確認したライセンス:

| パッケージ | 用途 | ライセンス |
|---|---|---|
| numpy | 数値計算 | BSD-3-Clause ほか |
| scipy | 信号処理 | BSD 系（Enthought / SciPy Developers） |
| soundfile | WAV の読み書き | BSD-3-Clause |
| torch (PyTorch) | 学習 | BSD 系ほか（Apache-2.0 を含む複合） |
| scikit-learn | 辞書のクラスタ化 | BSD-3-Clause |
| pyworld | F0 抽出 | MIT |
| pillow | ページ用の画像 | MIT-CMU |
| pyopenjtalk-plus（任意の `dict`。`==0.4.1.post9` に固定） | 辞書・ユーザー辞書の判定 | MIT（Open JTalk と NAIST-JDIC を含む。上の辞書の節） |
| onnxruntime（`pyopenjtalk-plus[onnxruntime]` が引く） | Nani 予測 | MIT |

これらはリポジトリに入れておらず、`uv sync` で取得します。

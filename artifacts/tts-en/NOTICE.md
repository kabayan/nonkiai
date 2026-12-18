# 英語の声 8 本の出所と帰属

このディレクトリの `female2-en-r256-int8.bin`（1,203,648 B、SHA-256 `8bba9b7f9aa1a4e991c7aee793b551865885ad2ccd84a09bdeccf555dcf57b13`）は、nonkiTTS-dev の Model Builder の `female2-en-r256-model-bundle.zip` の `model-int8.bin` を改名したものです。英語の前処理（語彙 85）の声で、復号器の出力の頭の幅（`NONKI_DEC_HEAD`）は 256 です。ビルドのフラグは `build-flags.json`、バイト数と SHA-256 は `SHA256SUMS`（`sha256sum -c SHA256SUMS` で確かめられます）。

`man2-en-r256-int8.bin`（1,203,648 B、SHA-256 `a9d0db70184a6e791998f94dfa9c25592a1850c79454d544b3d48ff540948fd7`）は、nonkiTTS-dev の `voice-v5-man2-en-20261208/export2/model-int8.bin` を改名したものです。語彙は 85、幅は 256 です。`man2-en-r256-build-flags.json` は Model Builder API が同じ run について返した bundle から取り出しました。

| ファイル | nonkiTTS-dev の run | バイト |
|---|---|---:|
| `female3-en-r256-int8.bin` | `voice-v5-female3-en-20261210` | 1,203,648 |
| `female4-en-r256-int8.bin` | `voice-v5-female4-en-20261209` | 1,203,648 |
| `man2-en-r256-int8.bin` | `voice-v5-man2-en-20261208` | 1,203,648 |
| `man3-en-r256-int8.bin` | `voice-v5-man3-en-20261208` | 1,203,648 |
| `man4-en-r256-int8.bin` | `voice-v5-man4-en-20261215` | 1,203,648 |
| `man5-en-r256-int8.bin` | `voice-v5-man5-en-20261210` | 1,203,648 |
| `man6-en-r256-int8.bin` | `voice-v5-man6-en-20261214` | 1,203,648 |
| `female2-en-r256-int8.bin` | `female2 (EN) 手元` | 1,203,648 |

## ライセンス

重みは MIT です（同じディレクトリの `LICENSE`。`../tts-r256/LICENSE` と同じ文で、著作権者は ayutaz と kabayan）。

## 組で使う辞書と G2P

英語の本文を音の記号にするのに、`../../firmware/data/sanotts/en/` の `en_dict.bin`（The CMU Pronouncing Dictionary から組んだもの、BSD 型のライセンス）と `en_g2p.bin`（g2p_en の学習済みの重みを int8 にしたもの、Apache License 2.0）を使います。帰属は `../../firmware/data/sanotts/en/NOTICE.md` と `NOTICE-english.txt` のとおりです。日本語の本辞書・ユーザー辞書は使いません。

## female2 (EN) の学習の素材

- 本文: Common Voice の sentence-collector の英文（CC0）から、上の辞書に全語が載る文だけを選んだもの（約 5,400 文）。
- 教師の音声: 日本語の声 female2 と同じ声の英語の音声を、次の手順で作りました。
  1. female2 の日本語の参照音声（Irodori-TTS で作った声の参照。`../tts-r256/NOTICE.md` の Irodori-TTS の節）から、Chatterbox（MIT）で英語の参照音声を作り、resemble-enhance（MIT）で整音しました。
  2. その英語の参照から、Qwen3-TTS（Apache License 2.0）で学習の本文を読ませました。
- 学習の手順と値は、日本語の v5 の声と同じです（nonkiTTS-dev）。

## man2 (EN) の学習の素材

- 本文は Common Voice の sentence-collector の英文（CC0）です。上流の生成ジョブが参照した text set `4e3380c1473f4647bc698449ea66294c` と、その選文に使った `scripts/v5/en_select.py` に基づきます。
- 上流の `NOTICE.md` によると、日本語の man2 は CC0・パブリックドメイン・Unlicense の文を Irodori-TTS で読ませた音声だけから学習しました。
- man2 の日本語の参照音声から多言語版 Chatterbox（MIT）で英語の参照を作り、resemble-enhance（MIT）で整音しました。採用候補は `enh_mtl_cfg1_t2`、登録された話者は `enref_man2_enh_mtl_cfg1_t2_v2` です。生成ジョブ `29dbed2e167d4cc2998174f54f3686cc` は、その参照から Qwen3-TTS 1.7B Base（Apache-2.0）で学習用の英文を読ませたことを記録しています。

Chatterbox の出力には、聞こえない透かし（Perth）が入ります。教師の参照音声に入っていた透かしが、これらの重みの出す音に残るかどうかは確かめていません。

## 追加の声の学習素材

本文は、既存の man2 (EN) と同じ Common Voice sentence-collector の CC0 英文セット `4e3380c1473f4647bc698449ea66294c` です。採用行は声ごとに選別されています。教師の生成経路は指定 run の試聴ページと nonkiTTS-dev の英語の学習記録、英語参照の出所は Model Builder の `origin.source` を参照しました。英語の参照は各行に記載した音声合成で作っています。元の日本語参照の作り方を確認できた範囲は、日本語の声の NOTICE に記載しています。

| 声 | 英語の参照の作成 | 学習用の教師音声 |
|---|---|---|
| man3 (EN) | 日本語 man3 から Chatterbox-multilingual | Qwen3-TTS |
| man4 (EN) | 日本語 man4（モデル `6c359668` の参照）から Chatterbox-multilingual | 英語学習経路の Qwen3-TTS。指定の 12 月 15 日 run の教師モデルの個別リビジョンは不明 |
| man5 (EN) | 日本語 man5 から Chatterbox-multilingual | Qwen3-TTS |
| man6 (EN) | 日本語 man6 から Qwen3-TTS 1.7B Base | Qwen3-TTS |
| female3 (EN) | 日本語 female3 から Chatterbox-multilingual | Qwen3-TTS |
| female4 (EN) | 日本語 female4 から Chatterbox-multilingual | Qwen3-TTS |

Chatterbox は MIT、Qwen3-TTS は Apache-2.0 です。各声の学習は英語の参照を使って合成した教師音声に基づきます。英語音声の由来と日本語参照の来歴は別々に記載しています。

## 利用の制限

日本語の声と同じく、Irodori-TTS の Ethical Restrictions（`../tts-r256/NOTICE.md` の 3）に従ってください。他人の声へのなりすまし（本人の明示的な同意がない場合）、および人を誤解させる・誤情報を広める目的での音声の利用はしないでください。

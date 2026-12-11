# 英語の声 female2 (EN)・man2 (EN) の出所と帰属

このディレクトリの `female2-en-r256-int8.bin`（1,203,648 B、SHA-256 `8bba9b7f9aa1a4e991c7aee793b551865885ad2ccd84a09bdeccf555dcf57b13`）は、nonkiTTS-dev の Model Builder の `female2-en-r256-model-bundle.zip` の `model-int8.bin` を改名したものです。英語の前処理（語彙 85）の声で、復号器の出力の頭の幅（`NONKI_DEC_HEAD`）は 256 です。ビルドのフラグは `build-flags.json`、バイト数と SHA-256 は `SHA256SUMS`（`sha256sum -c SHA256SUMS` で確かめられます）。

`man2-en-r256-int8.bin`（1,203,648 B、SHA-256 `a9d0db70184a6e791998f94dfa9c25592a1850c79454d544b3d48ff540948fd7`）は、nonkiTTS-dev の `voice-v5-man2-en-20261208/export2/model-int8.bin` を改名したものです。語彙は 85、幅は 256 です。`man2-en-r256-build-flags.json` は Model Builder API が同じ run について返した bundle から取り出しました。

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

## 利用の制限

日本語の声と同じく、Irodori-TTS の Ethical Restrictions（`../tts-r256/NOTICE.md` の 3）に従ってください。他人の声へのなりすまし（本人の明示的な同意がない場合）、および人を誤解させる・誤情報を広める目的での音声の利用はしないでください。

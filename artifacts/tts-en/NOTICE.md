# 英語の声 female2 (EN) の出所と帰属

このディレクトリの `female2-en-r256-int8.bin`（1,203,648 B、SHA-256 `8bba9b7f9aa1a4e991c7aee793b551865885ad2ccd84a09bdeccf555dcf57b13`）は、nonkiTTS-dev の Model Builder の `female2-en-r256-model-bundle.zip` の `model-int8.bin` を改名したものです。英語の前処理（語彙 85）の声で、復号器の出力の頭の幅（`NONKI_DEC_HEAD`）は 256 です。ビルドのフラグは `build-flags.json`、バイト数と SHA-256 は `SHA256SUMS`（`sha256sum -c SHA256SUMS` で確かめられます）。

## ライセンス

重みは MIT です（同じディレクトリの `LICENSE`。`../tts-r256/LICENSE` と同じ文で、著作権者は ayutaz と kabayan）。

## 組で使う辞書と G2P

英語の本文を音の記号にするのに、`../../firmware/data/sanotts/en/` の `en_dict.bin`（The CMU Pronouncing Dictionary から組んだもの、BSD 型のライセンス）と `en_g2p.bin`（g2p_en の学習済みの重みを int8 にしたもの、Apache License 2.0）を使います。帰属は `../../firmware/data/sanotts/en/NOTICE.md` と `NOTICE-english.txt` のとおりです。日本語の本辞書・ユーザー辞書は使いません。

## 学習の素材

- 本文: Common Voice の sentence-collector の英文（CC0）から、上の辞書に全語が載る文だけを選んだもの（約 5,400 文）。
- 教師の音声: 日本語の声 female2 と同じ声の英語の音声を、次の手順で作りました。
  1. female2 の日本語の参照音声（Irodori-TTS で作った声の参照。`../tts-r256/NOTICE.md` の Irodori-TTS の節）から、Chatterbox（MIT）で英語の参照音声を作り、resemble-enhance（MIT）で整音しました。
  2. その英語の参照から、Qwen3-TTS（Apache License 2.0）で学習の本文を読ませました。
- 学習の手順と値は、日本語の v5 の声と同じです（nonkiTTS-dev）。

Chatterbox の出力には、聞こえない透かし（Perth）が入ります。教師の参照音声に入っていた透かしが、この重みの出す音に残るかどうかは確かめていません。

## 利用の制限

日本語の声と同じく、Irodori-TTS の Ethical Restrictions（`../tts-r256/NOTICE.md` の 3）に従ってください。他人の声へのなりすまし（本人の明示的な同意がない場合）、および人を誤解させる・誤情報を広める目的での音声の利用はしないでください。

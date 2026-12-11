# v5 の pf の声とユーザー辞書の帰属と注意

このディレクトリの pf の声（`man2pf-v5-int8.bin`・`female2pf-v5-int8.bin`）とユーザー辞書（`userdict_v5_20261129d.bin`・`userdict_v5_20261129d_region.bin`）は、nonkiTTS 公開版 v5-20261130-01（https://github.com/kabayan/nonkiTTS の `release.json`）と同じものです。帰属と注意は、同じ公開版の `NOTICE.md`（272cd0d、2026-11-30）に合わせています。

幅 512 のこの pf の声の重み（`man2pf-v5-int8.bin`・`female2pf-v5-int8.bin`）は、公開版（nonkiai）には入りません（2026-12-07 に、公開版の声を幅 256 の 2 声だけにしました）。公開版の声は `../../../../artifacts/tts-r256/` の `female2pf-v5-r256-int8.bin`・`man6qx-v5-r256-int8.bin` で、帰属と注意はそこの `NOTICE.md` にあります。この文書の 3（ユーザー辞書）・4（本辞書）は、その 2 声にも当たります。

## 1. 声の重み

MIT（同じディレクトリの `LICENSE`。nonkiTTS 公開版の `LICENSE` と同じ）。

声は、CC0 / Public Domain / Unlicense のコーパス（ROHAN4600・COEIROINK・ITA・AICA）の文を Irodori-TTS で読ませた音声だけから学習しました。つくよみちゃんコーパス由来の教師・ラベル・重みは使っていません（sanoTTS-jp の v1.x の重みとその LICENSE-MODEL.md は、この重みには当たりません）。

この重みは sanoTTS-jp のエンジンや辞書（v1.x）では動きません。v5 の構成のエンジン（このファームの `firmware/third_party/sanoTTS-jp` の写し）と、同梱の辞書・ユーザー辞書が必要です。

## 2. 学習素材の音声: Irodori-TTS v4.1 Small

この声は、Irodori-TTS v4.1 Small で生成した音声を学習素材にして作りました。

- Aratako/Irodori-TTS-v4.1-Small  https://huggingface.co/Aratako/Irodori-TTS-v4.1-Small
- 作者: Chihiro Arata / ライセンス: MIT（本文は model card にリンクのみ: https://choosealicense.com/licenses/mit/ ）

同 model card (License & Ethical Restrictions) の Ethical Restrictions（原文のまま引用。nonkiTTS 公開版の取得 2026-11-20）:

1. No Impersonation: Do not use this model to clone or impersonate the voice of any individual (e.g., voice actors, celebrities, public figures) without their explicit consent.
2. No Misinformation: Do not use this model to generate deepfakes or synthetic speech intended to mislead others or spread misinformation.
3. Voice Generation Disclaimer: When generating speech purely from text or captions without using reference audio, it is possible that the generated voice may coincidentally resemble that of a real person. This is strictly a probabilistic artifact within the latent space. The model was not trained with the intent of reproducing specific individuals.
4. Liability Disclaimer: The developers assume no liability for any misuse of this model. Users are solely responsible for ensuring their use of the generated content complies with applicable laws and regulations in their jurisdiction.

この声の利用者にも同じ制限を求めます: 他人の声へのなりすまし（本人の明示的な同意がない場合）、および人を誤解させる・誤情報を広める目的での音声の利用はしないでください。

## 3. ユーザー辞書（v5-20261129d）

端末の誤読を直す語表と英単語の語表です。本辞書とは別に引きます。

- 英単語の語の集合: CEFR-J Wordlist Version 1.5. 東京外国語大学 投野由紀夫研究室.（https://github.com/openlanguageprofiles/olp-en-cefrj。研究・商用とも無償、出典の明記が必要）
- 読みの案: kanalizer（VOICEVOX、MIT。https://github.com/VOICEVOX/kanalizer）。見直して直しました。
- 型（アクセント）の強勢: The CMU Pronouncing Dictionary（Copyright (C) 1993-2015 Carnegie Mellon University、BSD 型。https://github.com/cmusphinx/cmudict）

## 4. 本辞書

NAIST-JDIC 由来（`../k1_dict_4mb.bin`。135,000 エントリ）。ライセンス全文は `../COPYING.naist-jdic`。

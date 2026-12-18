# 幅 256 の声の重みの帰属と注意

このディレクトリの 9 本は、nonkiTTS-dev の Model Builder の一式に入っている `model-int8.bin` を改名したものです。復号器の出力頭の幅は 256 です。既定のビルドとビルド済みの一式の声は female2pf です。SHA-256 は `SHA256SUMS` で確認できます。

| ファイル | nonkiTTS-dev の run | バイト |
|---|---|---:|
| `female4-v5-r256-int8.bin` | `voice-v5-femaile4pf-r256-20261206` | 1,255,040 |
| `female2pf-v5-r256-int8.bin` | `voice-v5-female2pf-r256-20261206` | 1,255,088 |
| `female3-v5-r256-int8.bin` | `voice-v5-female3pf-r256-20261206` | 1,255,056 |
| `female5-v5-r256-int8.bin` | `voice-v5-female5xl-r256n-20261213` | 1,255,056 |
| `man2-v5-r256-int8.bin` | `voice-v5-man2pf-r256-20261206` | 1,255,088 |
| `man3-v5-r256-int8.bin` | `voice-v5-man3pf-r256-20261206` | 1,255,056 |
| `man4-v5-r256-int8.bin` | `voice-v5-man4-6c359668-20261214` | 1,254,992 |
| `man5-v5-r256-int8.bin` | `voice-v5-man5pf-r256-20261206` | 1,255,040 |
| `man6qx-v5-r256-int8.bin` | `voice-v5-man6qx-r256-20261206` | 1,255,152 |

本辞書 `../../firmware/data/sanotts/k1_dict_4mb.bin` はすべての声で共通です。標準語は man4 が一式の専用辞書、他の 8 声が一式と同じ `userdict_v5_20261129d.bin` を使います。関西弁は全 9 声で共用します。辞書の帰属は `../../firmware/data/sanotts/v5/NOTICE.md` と `../../firmware/data/sanotts/v5/NOTICE-kansai.md` を参照してください。

## 1. 声の重みのライセンス

重みは MIT です（同じディレクトリの `LICENSE`。nonkiTTS 本体の `LICENSE` と同じ文で、著作権者は ayutaz と kabayan）。nonkiTTS-dev の NOTICE.md は v5 の重みを MIT としています。既存の 2 声については以下の確認記録もあります。

| 声 | ライセンス | 根拠 |
|---|---|---|
| `female2pf-v5-r256` | MIT | 元の run が nonkiTTS 公開版 v5-20261130-01 の female2pf と同じで、その重みは MIT（`../../firmware/data/sanotts/v5/NOTICE.md` の 1。nonkiTTS-dev の `NOTICE.md` も v5 の声の重み（`model-*.bin`）を MIT としています）。重みの作者（kabayan）が 2026-12-07 に、female2pf も MIT でよいと確認しました |
| `man6qx-v5-r256` | MIT | 教師の話者データは Irodori-TTS で作成したもの。重みの作者（kabayan）が 2026-12-07 に、「man6 の話者データは Irodori-TTS で作成したものなのでライセンスは MIT」と申告しました |

Irodori-TTS 本体の表記（2026-12-07 に確かめました）:

- コード（https://github.com/Aratako/Irodori-TTS。eaf74d6 の `LICENSE` と `README.md` の License 節）: MIT License、Copyright (c) 2026 Aratako。`README.md` は、モデルの重み（Model Weights）のライセンスは各 model card を見る、と書いています。
- 重み Aratako/Irodori-TTS-v4.1-Small（https://huggingface.co/Aratako/Irodori-TTS-v4.1-Small の model card「License & Ethical Restrictions」）: MIT。MIT とは別に Ethical Restrictions があります（下の 3）。

この声は、sanoTTS-jp のエンジンや辞書（v1.x）では動きません。v5 の構成のエンジン（このファームの `firmware/third_party/sanoTTS-jp` の写し）と、同梱の辞書・ユーザー辞書が必要です。

## 2. 元の run

既存の female2pf と man6qx は、nonkiTTS-dev の元の run を写し、復号器の出力の頭の幅（512）だけを 256 にして、g_c1 の段から学び直した声です（レシピの他の値は元と同じ。nonkiTTS-dev の DLS-539）。教師の音声と本文は、元の run と同じです。

- female2pf: 元の run は `voice-v5-female2pf-20261129` で、nonkiTTS 公開版 v5-20261130-01 の female2pf と同じ run です（`../../firmware/data/sanotts/v5/README.md` の「pf の声」）。
- man6qx: 元の run は `voice-v5-man6qx-20261204` です。教師の音声は、nonkiTTS-dev の dataset-builder の音声セット man6（採用 5,027 文）の、Irodori-TTS で生成した音声です。

## 3. 教師の音声: Irodori-TTS v4.1 Small

以下は Irodori-TTS で生成した音声を学習素材に使った声の帰属です。

- Aratako/Irodori-TTS-v4.1-Small  https://huggingface.co/Aratako/Irodori-TTS-v4.1-Small
- 作者: Chihiro Arata（Irodori-TTS の `README.md` の引用欄） / ライセンス: MIT（model card の License は MIT。本文は model card にリンクのみ: https://choosealicense.com/licenses/mit/ ）

同 model card (License & Ethical Restrictions) の Ethical Restrictions（原文のまま引用。nonkiTTS 公開版の取得 2026-11-20。2026-12-07 に model card を開いて、4 項とも同じ文であることを確かめました）:

1. No Impersonation: Do not use this model to clone or impersonate the voice of any individual (e.g., voice actors, celebrities, public figures) without their explicit consent.
2. No Misinformation: Do not use this model to generate deepfakes or synthetic speech intended to mislead others or spread misinformation.
3. Voice Generation Disclaimer: When generating speech purely from text or captions without using reference audio, it is possible that the generated voice may coincidentally resemble that of a real person. This is strictly a probabilistic artifact within the latent space. The model was not trained with the intent of reproducing specific individuals.
4. Liability Disclaimer: The developers assume no liability for any misuse of this model. Users are solely responsible for ensuring their use of the generated content complies with applicable laws and regulations in their jurisdiction.

この声の利用者にも同じ制限を求めます: 他人の声へのなりすまし（本人の明示的な同意がない場合）、および人を誤解させる・誤情報を広める目的での音声の利用はしないでください。

## 4. 本文のコーパス

- female2pf: 元の run が nonkiTTS 公開版の female2pf と同じなので、`../../firmware/data/sanotts/v5/NOTICE.md` の 1 のとおりです（CC0 / Public Domain / Unlicense のコーパス ROHAN4600・COEIROINK・ITA・AICA の文を Irodori-TTS で読ませた音声だけから学習。つくよみちゃんコーパス由来の教師・ラベル・重みは使っていません）。
- man6qx: 本文は、nonkiTTS-dev の dataset-builder の本文の組（6298607e）から選んだ文です。dataset-builder が日本語の本文として読み込めるコーパスは ROHAN4600（CC0）・COEIROINK（Public Domain / Unlicense）・ITA（Public Domain / Unlicense）・AICA（CC0）の 4 つだけです（nonkiTTS-dev の `tools/dataset-builder/cache_corpora.py`）。

## 5. 確かめていない点（2026-12-07 時点）

- man6qx の教師の音声を生成した Irodori-TTS のサーバーのモデルは、nonkiTTS-dev の記録（2026-12-02 の調査メモ）で「Irodori-TTS-v4.1-Small-MF」と書かれています。上の 3 の Aratako/Irodori-TTS-v4.1-Small と同じ重みかどうかは未確認です（nonkiTTS 公開版の female2pf の NOTICE は、素材を Irodori-TTS v4.1 Small と書いています）。
- man6qx の本文（音声セット man6 の採用 5,027 文。本文の組 6298607e から選んだ文）の、コーパスごとの内訳は未確認です。つくよみちゃんコーパスの文が入っていないことは、読み込めるコーパスが上の 4 つだけであること以上には確かめていないので、この声については「つくよみちゃんコーパス由来のものを使っていない」とは書いていません。
- man6qx の話者データを Irodori-TTS で作ったことは、重みの作者の申告（2026-12-07）で、作成時の記録（参照音声の生成ログなど）では確かめていません。

## 6. 追加の声の学習素材

Model Builder の各 run とモデル一覧の `corpus`、`origin`、一式の README・辞書 NOTICE、指定 run の試聴ページの教師表記、nonkiTTS-dev の記録を照合しました。本文セット `6298607e` は dataset-builder の日本語の組です。読み込める本文コーパスは §4 の 4 種で、採用行の内訳は不明です。

| 声 | 本文 | 教師の音声と参照音声の来歴 |
|---|---|---|
| man2 | セット `b7f1e914`。採用行の内訳は不明 | nonkiTTS-dev の NOTICE に、CC0・パブリックドメイン・Unlicense の文を Irodori-TTS で読ませた音声だけを使ったという記載があります。参照音声の元の録音の有無は不明です。 |
| man3 | `6298607e` | 試聴ページの教師は Irodori-TTS、Model Builder の参照は `vdref_1792736820126_55902886` です。教師モデルの版と参照音声の元の録音の有無は不明です。 |
| man4 | `6298607e` | 同じ参照 `vdref_1796823629652_92097767` の生成記録に Irodori-TTS-v4.1-Small-MF（2026-12-11 ASR 調査記録）。参照音声の元の録音の有無は不明です。 |
| man5 | `6298607e` | 試聴ページの教師は Irodori-TTS、Model Builder の参照は `speaker_98d18490059d` です。教師モデルの版と参照音声の元の録音の有無は不明です。 |
| female3 | `6298607e` | Irodori-TTS と同じ参照 `speaker_3e3af0b4ee9f` は 2026-11-27 の教師音声の調査記録で確認しました。参照音声の元の録音の有無は不明です。 |
| female4 | `6298607e` | 試聴ページの教師は Irodori-TTS、Model Builder の参照は `speaker_0e0c5f064398` です。教師モデルの版と参照音声の元の録音の有無は不明です。 |
| female5 | `6298607e` | female5xl-r256 系の教師は Irodori-TTS（2026-12-13 のイントネーション調査記録）。Model Builder の参照は `vdref_1795964056574_12000232` です。参照音声の元の録音の有無は不明です。 |

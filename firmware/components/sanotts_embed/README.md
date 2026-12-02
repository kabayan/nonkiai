# sanotts_embed

nonkiact2 の音声合成を HTS から sanoTTS-jp に置き換えるためのつなぎ（`nk_tts.h`）。

- sanoTTS-jp の C ファイルは `SANOTTS_DIR`（`firmware/CMakeLists.txt`）から読む。既定はリポジトリ内の写し `firmware/third_party/sanoTTS-jp`。
- 写したコミット: `8085c1e1ffa00e4eb19e660b63e96efa8b42894f`（nonkiTTS-dev。`firmware/third_party/sanoTTS-jp/README.md`。写し直しは `tools/sync_sanotts.py`）
- 必要なパーティション: `model`（type 0x40、重み blob）、`dict`（0x41、漢字辞書）、`userdict`（0x42、ユーザー辞書）。`firmware/partitions.csv` を見る。
- 重みは起動時に PSRAM へ写して使う（`nk_model_copy.c`）。
- 計測用の関数（G2P probe、分割上限の変更、xRT・アンダーランの計測）は載せていない。計測用は sano-measure の作業ツリーに残してある。
- pf の声（予測器が採る形。DLS-247）: 起動時に予測器の作業領域（350 記号ぶん = 280,560 B）と文の情報の列の置き場（ids の上限 259 × 5 B）を PSRAM に取り、漢字 G2P は `nonki_kanji_to_ids_pf`、合成の前（区間ごと）に `nonki_mora_f0_set_feats` で列を渡す（`nk_tts.c` の `g2p` / `pf_arm`）。`tools/test_pf_voice.py` が確かめる。

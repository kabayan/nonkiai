nonkiTTS モデル一式（v5・英語）

声: female2 (EN)  幅: 256  語彙: 85

- model-int8.bin : W8A8 のモデル（予測器つき）
- build-flags.json : ビルドフラグ
- NOTICE-english.txt : 英語の辞書と G2P の出所。配布するときは残すこと

英語の前処理（本文 → ids）には次の 2 本が要る。この ZIP には入っていない（SHA-256 で照らすこと）:
- en_dict.bin : 1,706,514 B  sha256 7077db1d011cdc47b262d759fb1de5c47c1159496457797386844bc9d61521ba
- en_g2p.bin : 857,340 B  sha256 db6382f1769e4f3a21464953a9b78ef50a4a1e18a7d7963f57a691a63f1ecbcb
日本語の本辞書・ユーザー辞書は使わない。

model のフラグは、このモデルを鳴らすファーム・ホスト合成で必ずそろえてください。食い違ってもエラーは出ずに、別の音になります。
build-flags.json の "model" と "cmdline" がそれです（idf.py にもホストの gcc 合成にも同じ -D を渡す）。

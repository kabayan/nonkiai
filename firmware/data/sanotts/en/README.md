# 英語の前処理の辞書と G2P（female2 (EN) と組）

nonkiTTS-dev の英語の声 female2 (EN)（幅 256・512）が学習の ids を作るのに使った 2 本の写し。端末の英語の前処理
（nonkiTTS-dev の `csrc/en_front.c`。本文 → 語彙 85 の ids）が読む。

| ファイル | 形 | 大きさ | 中身 |
|---|---|---:|---|
| `en_dict.bin` | `END1` | 1,706,514 B | CMUdict の全語、語ごとに最初の読み 1 つ、16 語の区画で前方一致を詰めたもの |
| `en_g2p.bin` | `EG2P` | 857,340 B | 辞書に無い語の G2P（g2p_en の checkpoint20.npz を行ごとの対称 int8 にしたもの） |

SHA-256 は `SHA256SUMS`。nonkiTTS-dev の Model Builder の「幅N のモデルとフラグをダウンロード」（`female2-en-r<幅>-model-bundle.zip`）の
`build-flags.json` の `englishFront.dict.sha256` / `englishFront.g2p.sha256` と同じ値で、モデルとの組はこれで照らす。
食い違う版を載せると ids が変わり、エラーは出ずに別の音になる。

- 出所: nonkiTTS-dev の `scripts/v5/en_front.py build` の出力（`.workflows/en-student-20261203/front/`、2026-12-03 作成）。
  学習の入力としての記録は同じ作業場所の `eval3-r256/reuse.json`
- 置き場の前提（nonkiTTS-dev DLS-515・DLS-516）: 8 MB の板の dict 区画（0x2E0000 = 3,014,656 B）に 2 本で 2,563,854 B（85%）。
  端末は RAM に読み込まず flash から直接引く。ファームの読み出し・区画・書き込み画面はまだ無い（この 2 本は置いただけ）
- 公開版には入れない（`tools/public_manifest.txt` で外す）。英語の声を公開すると決めたときに外す行を消す

ライセンスは `NOTICE.md`。

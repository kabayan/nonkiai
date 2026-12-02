# sanoTTS-jp（写し）

nonkiact2 のビルドが読む sanoTTS-jp-2 のファイルだけを写したもの。別のマシンで sanoTTS-jp-2 を clone しなくてもビルドできるようにするため（DLS-151）。

- 写した元: nonkiTTS-dev（旧 sanoTTS-jp-2。`git@github.com:kabayan/nonkiTTS-dev.git`）のコミット `8085c1e1ffa00e4eb19e660b63e96efa8b42894f`（2026-12-01。pf の声の予測器と文の情報の列 `csrc/pred_feats.{c,h}` を含む。その前は fed12f7741fb0c42a16f76a537cee292569a0fe5〔2026-11-21。969b972 に `csrc/oj_heap_psram.h` を足したもの〕、さらにその前は sanoTTS-jp-2 の `799ebb3b952e3b1f52c55c2ee6f8d0a0b1d466f6`）
- 写したファイル: ビルド（`ninja -t deps` と `compile_commands.json`）が実際に読んだソースとヘッダ、`esp32/components/nonkitts_core/CMakeLists.txt`、ライセンス（`LICENSE`、`NOTICE.md`、`csrc/openjtalk/COPYING`・`PROVENANCE.md`）
- ディレクトリの形は元と同じ（`nonkitts_core/CMakeLists.txt` が `../../../csrc` を相対で読むため）
- **ここを直接直さない。** 直すときは sanoTTS-jp-2 で直してから `python3 tools/sync_sanotts.py <sanoTTS-jp-2 の場所> <コミット>` で写し直す
- 手元の sanoTTS-jp-2 を直接使うときは `idf.py -DSANOTTS_DIR=<絶対パス> ...`

ライセンス: コードは MIT（`LICENSE`）。`csrc/openjtalk/` は Open JTalk の修正 BSD（`csrc/openjtalk/COPYING`）。

`NOTICE.md` は写した元のリポジトリのものをそのまま置いています。中のリンク先（`LICENSE-MODEL.md`・`MODEL_CARD.md`・`docs/` など）は写していません。`NOTICE.md` にある「配布されるモデルの重みは MIT ではない」という注意は、sanoTTS-jp が配布するモデルの重みについてのものです。このファームが使う声のモデル female2 / man2（`firmware/data/sanotts/`）には当たらず、female2 / man2 は MIT（`firmware/data/sanotts/LICENSE`）です。

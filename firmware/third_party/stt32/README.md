# stt32 の写し

stt32 `feature/nonkiact2-integration` の
`af5feda28d5fc38618ee980a978e0c5ab5f4d8c1` から、`FILES.txt` の 2 component（20 ファイル。ライセンス文 LICENSE（Apache-2.0）と第三者の表記 NOTICE を含む。補正の `Kconfig.projbuild`・`eq_fir_coeffs.h` を含む）
だけを写したもの。`host/`・診断アプリ・音声 HAL は含まない。
ここにある upstream ファイルを直接編集しない。

更新はリポジトリのルートで実行する（未コミットの変更は取り込まない）。

```sh
python3 tools/sync_stt32.py /path/to/stt32 af5feda28d5fc38618ee980a978e0c5ab5f4d8c1
```

生成物は `firmware/data/stt32/README.md` を参照。重みはアプリへ埋め込まず、
`stt32w` パーティションからラベルで読み取る（subtype は任意、ここでは data 0x43）。

`8a87728`（stt32 DLS-1106）以降の `wakehubert.cpp` は、起動語ごとに違う量子化シフトを重みのイメージの見出し（WKH2、128 B）から起動時に読む。
この版は 18 出力の既存モデルと「歌って」を含む 19 出力モデルに対応する（nonkiact2 の既定のビルドは 19 出力。`firmware/CMakeLists.txt` の `NK_STT32_SING`）。
モデルに対応する `qlayout.h` と `weights_partition.bin` を組で使う（既定は `firmware/data/stt32/sing/`、18 出力は `firmware/data/stt32/` の直下）。

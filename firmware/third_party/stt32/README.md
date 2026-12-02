# stt32 の写し

stt32 `feature/nonkiact2-integration` の
`8a87728815c5f8c16cff3dff30ee7662c27b658e` から、`FILES.txt` の 2 component（20 ファイル。ライセンス文 LICENSE（Apache-2.0）と第三者の表記 NOTICE を含む。補正の `Kconfig.projbuild`・`eq_fir_coeffs.h` を含む）
だけを写したもの。`host/`・診断アプリ・音声 HAL は含まない。
ここにある upstream ファイルを直接編集しない。

更新はリポジトリのルートで実行する（未コミットの変更は取り込まない）。

```sh
python3 tools/sync_stt32.py /path/to/stt32 8a87728815c5f8c16cff3dff30ee7662c27b658e
```

生成物は `firmware/data/stt32/README.md` を参照。重みはアプリへ埋め込まず、
`stt32w` パーティションからラベルで読み取る（subtype は任意、ここでは data 0x43）。

`8a87728`（stt32 DLS-1106）以降の `wakehubert.cpp` は、起動語ごとに違う量子化シフトを重みのイメージの見出し（WKH2、128 B）から起動時に読む。
写しだけを更新せず、`firmware/data/stt32/qlayout.h`（`STT32_WH_LAYOUT_ID` を持つ版）と `weights_partition.bin`（WKH2）も同時に替える。
どれか 1 つだけ替えると、古い `qlayout.h` ではビルドが `#error` で止まり、WKH1 のイメージでは起動時に `stt32_wakehubert_init` が失敗する。

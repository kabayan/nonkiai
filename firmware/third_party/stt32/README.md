# nonkiKWS-dev（旧 stt32）の写し

nonkiKWS-dev（旧 stt32。リポジトリ改名は nonkiKWS-dev DLS-1128）`feature/nonkiact2-integration` の
`9f04b3e882efff92993ed8f7c890a3426800c7a9` から、`FILES.txt` の 2 component（`nonkikws`・`nonkikws_wakehubert`、20 ファイル。ライセンス文 LICENSE（Apache-2.0）と第三者の表記 NOTICE を含む。補正の `Kconfig.projbuild`・`eq_fir_coeffs.h` を含む）
だけを写したもの。`host/`・診断アプリ・音声 HAL は含まない。
ここにある upstream ファイルを直接編集しない。
置き場（`firmware/third_party/stt32/`）とパーティション名（`stt32w`）は互換のためそのまま残している。

更新はリポジトリのルートで実行する（未コミットの変更は取り込まない）。

```sh
python3 tools/sync_stt32.py /path/to/nonkiKWS-dev 9f04b3e882efff92993ed8f7c890a3426800c7a9
```

生成物は `firmware/data/stt32/README.md` を参照。重みはアプリへ埋め込まず、
`stt32w` パーティションからラベルで読み取る（subtype は任意、ここでは data 0x43）。

`8a87728`（stt32 DLS-1106）以降の `wakehubert.cpp` は、起動語ごとに違う量子化シフトを重みのイメージの見出しから起動時に読む。
`b424fb8`（nonkiKWS-dev DLS-1125）以降は WKH3 専用（見出し 512 B。起動語と出力番号順の intent の名前の一覧を持つ。WKH2 / WKH1 は起動時に拒否。名前の個数が NC と違う WKH3 も断る）。
`7d877ff2` / `a07390f2`（nonkiKWS-dev DLS-1127）で `NONKIKWS_INTENT_THANK_YOU`（19 = 「ありがとう」）を含む 20 出力モデルに対応し、`ea9c9e34` で C/Kconfig/CMake の記号を `nonkikws_*` / `NONKIKWS_*` に改名した。
`9f04b3e8`（nonkiKWS-dev DLS-1132 / nonkiai-dev DLS-273）以降は可変出力数対応（17〜32 出力の既存形式 WKH3 を起動時に見出しの `NC` から分類器配置と期待 `layout_id` を計算・照合して開く）。既定ビルドの `firmware/data/stt32/sing/` は引き続き 20 出力の WKH3 と後方互換目印 `NKSTT32L` 用の `qlayout.h` を持つ。

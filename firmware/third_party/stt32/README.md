# nonkiKWS-dev（旧 stt32）の写し

nonkiKWS-dev（旧 stt32。リポジトリ改名は nonkiKWS-dev DLS-1128）`feature/nonkiact2-integration` の
`ead70f8525fe29dd6a217e50ef28f2d011395a09` から、`FILES.txt` の 4 component（`nonkikws`・`nonkikws_wakehubert`・`dtmf_link`・`nonkikws_talk`、30 ファイル。ライセンス文 LICENSE（Apache-2.0）と第三者の表記 NOTICE を含む。補正の `Kconfig.projbuild`・`eq_fir_coeffs.h` を含む）
だけを写したもの。`host/`・診断アプリ・音声 HAL は含まない。
ここにある upstream ファイルを直接編集しない。
置き場（`firmware/third_party/stt32/`）とパーティション名（`stt32w`）は互換のためそのまま残している。

更新はリポジトリのルートで実行する（未コミットの変更は取り込まない）。

```sh
python3 tools/sync_stt32.py /path/to/nonkiKWS-dev ead70f8525fe29dd6a217e50ef28f2d011395a09
```

生成物は `firmware/data/stt32/README.md` を参照。重みはアプリへ埋め込まず、
`stt32w` パーティションからラベルで読み取る（subtype は任意、ここでは data 0x43）。

`8a87728`（stt32 DLS-1106）以降の `wakehubert.cpp` は、起動語ごとに違う量子化シフトを重みのイメージの見出しから起動時に読む。
`b424fb8`（nonkiKWS-dev DLS-1125）以降は WKH3 専用（見出し 512 B。起動語と出力番号順の intent の名前の一覧を持つ。WKH2 / WKH1 は起動時に拒否。名前の個数が NC と違う WKH3 も断る）。
`7d877ff2` / `a07390f2`（nonkiKWS-dev DLS-1127）で `NONKIKWS_INTENT_THANK_YOU`（19 = 「ありがとう」）を含む 20 出力モデルに対応し、`ea9c9e34` で C/Kconfig/CMake の記号を `nonkikws_*` / `NONKIKWS_*` に改名した。
`03f058d8`（nonkiKWS-dev DLS-1132 / nonkiai-dev DLS-273）以降は可変出力数対応（17〜32 出力の既存形式 WKH3 を起動時に見出しの `NC` から分類器配置と期待 `layout_id` を計算・照合して開く）。既定ビルドの `firmware/data/stt32/sing/` は WKH3 と後方互換目印 `NKSTT32L` 用の `qlayout.h` を持つ。
`d5e86cc3`（旧 ID `00e557e2`。nonkiKWS-dev DLS-1133 / DLS-1134）で公開ヘッダに `NONKIKWS_INTENT_STORY`（20 = 「物語」）を足し、`NONKIKWS_INTENT_COUNT` を 21 にした（03f058d8 からの差はこのヘッダだけ）。既定ビルドの `firmware/data/stt32/sing/` は 21 出力（layout_id 0x428211A9）。
`8b1d071f`（nonkiKWS-dev DLS-1153 / 1154 / 1166 / 1179 / 1180）で、端末同士の番号の聞き取り（`number_rx`・`on_number`・`nonkikws_quiet_ms`）と、番号の音の符号化・受信の `dtmf_link`、会話の管理の `nonkikws_talk` を足した。`on_number` を渡さない組み込み方は前の版と同じ。`dtmf_link`・`nonkikws_talk` には部品ごとの LICENSE / NOTICE が無い（上流のルートの LICENSE に従う。公開版に入れる前に扱いを決める）。診断用の `nonkikws_diag.h`・`nonkikws/Kconfig.projbuild` は写さない。
`ead70f85`（nonkiKWS-dev DLS-1181）で、台本の版の桁を、台詞の文と声色を除いた会話の進み方だけから決めるようになった（差は `talk_core.c`・`talk_core.h` だけ）。標準語と関西弁の台本の端末どうしが会話できる。前の版の端末とは同じ台本でも桁が合わず会話できない。

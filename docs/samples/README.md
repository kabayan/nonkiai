# README の試聴音声

既存の 10 本は nonkiTTS-dev の `8cdfbcdb1ee9eedbb6f4c65a8b1909da8d96b28b` で作成しました。今回追加した標準語・英語の 33 本と関西弁の 1 本は nonkiTTS-dev の `af3d6872e7f626e1cbaea47ea7d1836cf9c2118a` から作った C の合成器を使いました。`NONKITTS_SRC` は nonkiTTS-dev のソースの場所を指します。このリポジトリのルートで、上流のソースを `.scratch/` に写してビルドします。

```sh
mkdir -p .scratch/tts
git -C "$NONKITTS_SRC" archive af3d6872e7f626e1cbaea47ea7d1836cf9c2118a csrc esp32/main | tar -x -C .scratch/tts
make -C .scratch/tts/csrc -j4 tail_synth_c_a8_r256 bake_ids_tool bake_en_ids_tool
```

`texts.tsv` の本文を、声ごとに番号順で前処理に渡します。以下は 1 文分のコマンドです。日本語の `blob` は `artifacts/tts-r256/<声>-v5-r256-int8.bin`、英語は `artifacts/tts-en/<声>-r256-int8.bin` です。日本語は重みごとに予測器の入力列も作ります。

```sh
tool=.scratch/tts/csrc
dict=firmware/data/sanotts
user="$dict/v5/userdict_v5_20261129d.bin"
# man4 の標準語は user="$dict/v5/userdict_man4_standard.bin"

# 日本語: 1 行目から route と n_tok を除き、2 行目の PF と付与数を置き換える
printf '%s\n' "$sentence" | "$tool/bake_ids_tool" \
  --user "$user" --pf "$blob" --keep-fy --kata-r4 \
  "$dict/k1_dict_4mb.bin" 174080 > "$out/front.tsv"
awk -v n="$number" 'NR == 1 && $1 == 1 {printf "%d %d", n, $2; for (i=4; i<=NF; i++) printf " %s", $i; print ""}' \
  "$out/front.tsv" > "$out/ids.tsv"
awk -v n="$number" '$1 == "PF" && $2 > 0 {printf "%d %d", n, NF-2; for (i=3; i<=NF; i++) printf " %s", $i; print ""}' \
  "$out/front.tsv" > "$out/pf.tsv"
"$tool/tail_synth_c_a8_r256" "$blob" "$out/ids.tsv" "$out" "$scale" 65536 0 0 1 "$out/pf.tsv"

# 英語: G2P を使った語の数（2 列目）を除く
printf '%s\n' "$sentence" | "$tool/bake_en_ids_tool" "$dict/en/en_dict.bin" "$dict/en/en_g2p.bin" |
  awk -v n="$number" '$1 > 0 {printf "%d %d", n, $1; for (i=3; i<=NF; i++) printf " %s", $i; print ""}' > "$out/ids.tsv"
"$tool/tail_synth_c_a8_r256" "$blob" "$out/ids.tsv" "$out" "$scale" 65536 0 0 1

# 日英共通
ffmpeg -i "$out/$number.wav" -ac 1 -b:a 80k "docs/samples/$voice-$number.mp3"
```

`out` は先に作った作業用ディレクトリです。`scale` は既定の 1.04、物語の冒頭は `###SN` に合わせて 1.30（1.04 ÷ 0.8）にしました。高さの変更は 0、ゲインは 1、F0 の整形は既定の無効、`vnoise` はコアの既定の 0.03 です。WAV はモノラル、22,050 Hz で出力されます。


## 関西弁の試聴

`female2pf-kansai.mp3` は female2pf で「せやな、ほんまやで。」を読みます。通常の日本語の手順で `user` を `"$dict/v5/userdict_kansai.bin"` に替え、`bake_ids_tool` に `--pitch` を足します。出力の `PITCH` 行から記号ごとの拍の高低を取り出します。文番号は 1、`scale` は 1.04 です。

```sh
awk -v n="$number" '$1 == "PITCH" && $2 > 0 {printf "%d %d", n, NF-2; for (i=3; i<=NF; i++) printf " %s", $i; print ""}'   "$out/front.tsv" > "$out/pitch.tsv"
"$tool/tail_synth_c_a8_r256" "$blob" "$out/ids.tsv" "$out" "$scale" 65536 0 0 1   "$out/pf.tsv" - "$out/pitch.tsv"
ffmpeg -i "$out/$number.wav" -ac 1 -b:a 80k docs/samples/female2pf-kansai.mp3
```

`-` は疑問文の上がりを合成器の既定値に保つ指定です。拍の高低は合成器が `pitch.tsv` から読み込みます。辞書の帰属は [NOTICE-kansai.md](../../firmware/data/sanotts/v5/NOTICE-kansai.md) を参照してください。

#!/usr/bin/env python3
# Cardputer Zero に置くデータ（区画と同じ大きさまで 0xFF で埋めたファイル）を作る。リポジトリの直下で: python3 zero/packaging/make_data.py <出力先>
# 大きさは firmware/partitions.csv の区画と同じ（区画の末尾の空きを 0xFF と見るコードがあるので、そろえておく）。
import os, sys
out = sys.argv[1]
os.makedirs(out, exist_ok=True)
for name, src, size in [
    ("model", "artifacts/tts-r256/female2pf-v5-r256-int8.bin", 0x14A000),
    ("dict", "firmware/data/sanotts/k1_dict_4mb.bin", 0x2E0000),
    ("userdict", None, 0x6B000),                                   # 空（ユーザー辞書なし）
    ("stt32w", "firmware/data/stt32/sing/weights_partition.bin", 0x194000),
]:
    b = open(src, "rb").read() if src else b""
    assert len(b) <= size, (src, len(b), size)
    open(os.path.join(out, name + ".bin"), "wb").write(b + b"\xff" * (size - len(b)))
    print(name, len(b), "->", size)

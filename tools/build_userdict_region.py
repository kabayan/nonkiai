#!/usr/bin/env python3
"""ユーザー辞書の blob（K1D1。userdict_v5_20261129d.bin・userdict_v4_en.bin など）から、userdict 区画の領域イメージを作る。標準ライブラリのみ。

領域イメージの形（リトルエンディアン。firmware/third_party/sanoTTS-jp/esp32/main/nonki_dict.c の nonki_userdict_open が開く形）:
    +0   "SUD1"（4 B）
    +4   blob 長（u32 LE）
    +8   blob の SHA-256（32 B）
    +40  予約（0 埋め。+64 まで）
    +64  K1D1 の blob
    その後ろは 0xFF で区画の大きさまで埋める（消した後のフラッシュと同じ。端末は blob 長の外を読まない）

大きさの既定は firmware/partitions.csv の userdict の大きさ（DLS-247 から 0x6B000 = 438,272 B。DLS-234 の世代は 0x20000 = 128 KB）。
pf の声と組の v5-20261129d（blob 437,377 B）は SUD1 のヘッダ込みで 437,441 B で、DLS-234 の世代の 128 KB の区画には入らず、今の区画（831 B の余り）に入る。
v4 のユーザー辞書（共通の語表 + 英単語。blob 118,865 B）は SUD1 のヘッダ込みで 118,929 B なので、旧い 64 KB の区画には入らない。
region_image(blob) のように size を省くと、0xFF で埋めずにヘッダ + blob だけを返す。書き込み画面の中継サーバ（tools/model_flasher_server.py）は、
model-builder の bundle の userdict.bin（ヘッダの無い blob）に、この関数で同じヘッダを付けて配る（ヘッダを付ける実装はここの 1 本だけ）。

使い方（リポジトリのルートで）:
    python3 tools/build_userdict_region.py firmware/data/sanotts/v5/userdict_v5_20261129d.bin firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin
    python3 tools/build_userdict_region.py --size 0x20000 firmware/data/sanotts/v5/userdict_v4_en.bin firmware/data/sanotts/v5/userdict_v4_en_region.bin   # DLS-234 の世代の 128 KB の区画の形
    python3 tools/build_userdict_region.py --size 0x10000 firmware/data/sanotts/v5/userdict_5words.bin /tmp/userdict_region.bin   # 旧い 64 KB の区画の形
    python3 tools/build_userdict_region.py --check BLOB REGION                                                                   # REGION が BLOB から作ったものと同じか

書き込みは idf.py flash も firmware/prebuilt/ の一式もしない（userdict は別に書く）。userdict の番地（0x795000）は partitions.csv:
    python3 -m esptool --chip esp32s3 -p <PORT> write_flash 0x795000 firmware/data/sanotts/v5/userdict_v5_20261129d_region.bin
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PARTITIONS_CSV = ROOT / "firmware" / "partitions.csv"
MAGIC = b"SUD1"
BLOB_MAGIC = b"K1D1"
HEADER_BYTES = 64


def partition_size(csv_path=PARTITIONS_CSV):
    """partitions.csv の userdict の大きさ（バイト）。"""
    for line in Path(csv_path).read_text(encoding="utf-8").splitlines():
        cells = [c.strip() for c in line.split(",")]
        if cells and cells[0] == "userdict":
            return int(cells[4], 0)
    raise ValueError(f"{csv_path} に userdict の行が無い")


def region_image(blob, size=None):
    """blob（K1D1）に SUD1 のヘッダを付け、0xFF で size バイトまで埋めた領域イメージ。
    size を省くと埋めない（ヘッダ 64 B + blob だけ）。書き込み画面の中継サーバ（tools/model_flasher_server.py）が、
    model-builder の bundle の userdict.bin（ヘッダの無い blob）に SUD1 のヘッダを付けて配る形で、ヘッダを付ける実装はここの 1 本だけ。"""
    blob = bytes(blob)
    if not blob:
        raise ValueError("blob が空")
    if blob[:4] != BLOB_MAGIC:
        raise ValueError(f"blob の先頭が {BLOB_MAGIC.decode()} でない: {blob[:4]!r}（SUD1 のヘッダが付いた領域イメージを渡していないか）")
    if size is not None and HEADER_BYTES + len(blob) > size:
        raise ValueError(f"ヘッダ {HEADER_BYTES} B + blob {len(blob):,} B = {HEADER_BYTES + len(blob):,} B が領域 {size:,} B に入らない")
    header = MAGIC + struct.pack("<I", len(blob)) + hashlib.sha256(blob).digest()
    image = header.ljust(HEADER_BYTES, b"\0") + blob
    return image if size is None else image + b"\xff" * (size - len(image))


def parse_size(text):
    value = int(text, 0)
    if value <= HEADER_BYTES:
        raise argparse.ArgumentTypeError("size は 64 より大きく")
    return value


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--size", type=parse_size, help="領域の大きさ（既定: partitions.csv の userdict の大きさ）")
    parser.add_argument("--check", action="store_true", help="作らずに、2 つ目の引数の領域イメージが blob から作ったものと同じかを確かめる")
    parser.add_argument("blob", type=Path, help="K1D1 の blob（SUD1 のヘッダなし）")
    parser.add_argument("out", type=Path, help="書く領域イメージ（--check のときは確かめる領域イメージ）")
    args = parser.parse_args(argv)
    size = args.size or partition_size()
    blob = args.blob.read_bytes()
    image = region_image(blob, size)
    if args.check:
        existing = args.out.read_bytes()
        if existing != image:
            print(f"違う: {args.out}（{len(existing):,} B）は {args.blob} から作った {size:,} B と一致しない", file=sys.stderr)
            return 1
        print(f"一致: {args.out}（{size:,} B）")
        return 0
    args.out.write_bytes(image)
    print(f"{args.out}: {size:,} B（SUD1 のヘッダ 64 B + blob {len(blob):,} B + 0xFF 埋め {size - HEADER_BYTES - len(blob):,} B）、"
          f"blob の SHA-256 {hashlib.sha256(blob).hexdigest()}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        sys.exit(1)

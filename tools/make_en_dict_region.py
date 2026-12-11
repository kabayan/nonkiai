#!/usr/bin/env python3
"""英語の dict 区画のイメージを作る（DLS-305、原本 .claude/.dls/raw/20261210_plan_en-front-firmware.md §3）。

英語の重み（語彙 85）を書いた端末は、dict 区画に日本語の漢字辞書（K1D1）の代わりにこのイメージを置く。
端末（firmware/components/sanotts_embed/nk_en_front.c）は先頭 4 B で日本語と英語を見分け、見出しの
位置・長さ・SHA-256 で 2 本を照らしてから開く。

見出し（128 B、リトルエンディアン）:
    +0   "NKEN"
    +4   版（u16 = 1）
    +6   見出しの大きさ（u16 = 128）
    +8   辞書の位置（u32）   +12 辞書の長さ（u32）   +16 辞書の SHA-256（32 B）
    +48  G2P の位置（u32）   +52 G2P の長さ（u32）   +56 G2P の SHA-256（32 B）
    +88  予約（0 埋め）
辞書（"END1"）は 128 B から、G2P（"EG2P"）は辞書の後ろの 16 B 境界から置く。間は 0 埋め。

使い方:
    python3 tools/make_en_dict_region.py OUT [--dict en_dict.bin] [--g2p en_g2p.bin] [--max-bytes N]
"""
from __future__ import annotations

import argparse
import hashlib
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EN_DIR = ROOT / "firmware" / "data" / "sanotts" / "en"
MAGIC = b"NKEN"
VERSION = 1
HDR = 128
ALIGN = 16
DICT_PART_BYTES = 0x2E0000   # firmware/partitions.csv の dict（StackChan の表も同じ大きさ）


def build(dict_blob: bytes, g2p_blob: bytes) -> bytes:
    if dict_blob[:4] != b"END1":
        raise ValueError("辞書の先頭が END1 でない")
    if g2p_blob[:4] != b"EG2P":
        raise ValueError("G2P の先頭が EG2P でない")
    d_off = HDR
    g_off = (d_off + len(dict_blob) + ALIGN - 1) // ALIGN * ALIGN
    hdr = bytearray(HDR)
    hdr[0:4] = MAGIC
    struct.pack_into("<HH", hdr, 4, VERSION, HDR)
    struct.pack_into("<II", hdr, 8, d_off, len(dict_blob))
    hdr[16:48] = hashlib.sha256(dict_blob).digest()
    struct.pack_into("<II", hdr, 48, g_off, len(g2p_blob))
    hdr[56:88] = hashlib.sha256(g2p_blob).digest()
    out = bytearray(hdr)
    out += dict_blob
    out += bytes(g_off - len(out))
    out += g2p_blob
    return bytes(out)


def parse(img: bytes) -> dict:
    """build の逆（試験と確かめ用）。端末の nk_en_front.c と同じ検査をする。"""
    if len(img) < HDR or img[:4] != MAGIC:
        raise ValueError("先頭が NKEN でない")
    ver, hdr = struct.unpack_from("<HH", img, 4)
    if ver != VERSION or hdr != HDR:
        raise ValueError(f"版 {ver} / 見出し {hdr} B が違う")
    out = {}
    for name, at in (("dict", 8), ("g2p", 48)):
        off, n = struct.unpack_from("<II", img, at)
        if off < HDR or off % ALIGN or off + n > len(img):
            raise ValueError(f"{name} の位置 {off} / 長さ {n} が範囲外")
        blob = img[off:off + n]
        if hashlib.sha256(blob).digest() != img[at + 8:at + 40]:
            raise ValueError(f"{name} の SHA-256 が合わない")
        out[name] = blob
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out", type=Path)
    ap.add_argument("--dict", type=Path, default=EN_DIR / "en_dict.bin")
    ap.add_argument("--g2p", type=Path, default=EN_DIR / "en_g2p.bin")
    ap.add_argument("--max-bytes", type=int, default=DICT_PART_BYTES)
    a = ap.parse_args(argv)
    img = build(a.dict.read_bytes(), a.g2p.read_bytes())
    if len(img) > a.max_bytes:
        print(f"イメージ {len(img)} B が区画 {a.max_bytes} B を超える", file=sys.stderr)
        return 1
    a.out.write_bytes(img)
    print(f"{a.out}: {len(img)} B（区画 {a.max_bytes} B、余り {a.max_bytes - len(img)} B）"
          f" sha256={hashlib.sha256(img).hexdigest()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

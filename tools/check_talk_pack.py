#!/usr/bin/env python3
"""Build and validate NKTZ collections of NKTP v1 talk packs."""
import argparse
from pathlib import Path
import re
import struct
import zlib


def check_talk_pack(data):
    """Return (node_count, root_count, version_digit), or raise ValueError."""
    if data is None or len(data) < 16:
        raise ValueError("ERR_ARG")
    magic, version, nodes, crc, roots, reserved = struct.unpack_from("<4sHHIHH", data)
    if magic != b"NKTP":
        raise ValueError("ERR_MAGIC")
    if version != 1 or reserved != 0:
        raise ValueError("ERR_FORMAT")
    if not 1 <= roots <= nodes <= 10000:
        raise ValueError("ERR_COUNT")
    if len(data) != 16 + 168 * nodes:
        raise ValueError("ERR_LENGTH")
    pack = memoryview(data)
    if zlib.crc32(pack[16:]) != crc:
        raise ValueError("ERR_CRC")

    flow_crc = zlib.crc32(struct.pack("<HH", nodes, roots))
    for i in range(nodes):
        start = 16 + 168 * i
        node_id, call, role, emotion, count = struct.unpack_from("<HBBBB", data, start)
        if node_id != i:
            raise ValueError("ERR_ID")
        if data[start + 167] != 0:
            raise ValueError("ERR_TEXT")
        if not 1 <= count <= 16 or call > 1 or role > 2 or emotion > 2 or data[start + 70] == 0:
            raise ValueError("ERR_NODE")
        for j in range(16):
            edge_id, call, weight = struct.unpack_from("<HBB", data, start + 6 + 4 * j)
            if j < count:
                if edge_id >= nodes or call > 1 or not 1 <= weight <= 100:
                    raise ValueError("ERR_EDGE")
            elif edge_id != 65535:
                raise ValueError("ERR_EDGE")
        flow_crc = zlib.crc32(pack[start:start + 4], flow_crc)
        flow_crc = zlib.crc32(pack[start + 5:start + 70], flow_crc)
    return nodes, roots, flow_crc % 10


# NKTZ v1: 16-byte header, 32-byte entries, then contiguous zlib streams.
# All integers are little-endian. CRCs use IEEE CRC-32.
HEADER = struct.Struct("<4sHHII")  # magic, version, count, total bytes, directory CRC
ENTRY = struct.Struct("<20sIII")  # zero-padded id, compressed bytes, raw bytes, raw CRC
ID = re.compile(rb"[a-z0-9]{1,20}")
TALK_CAPACITY = 0x2C000  # smallest supported talk partition (AtomS3R/EchoS3R)
MAX_RAW = 16 + 168 * 10000


def check_talk_bundle(data, capacity=TALK_CAPACITY):
    if len(data) > capacity:
        raise ValueError("ERR_CAPACITY")
    if len(data) < HEADER.size:
        raise ValueError("ERR_LENGTH")
    magic, version, count, length, crc = HEADER.unpack_from(data)
    end = HEADER.size + count * ENTRY.size
    if magic != b"NKTZ" or version != 1 or not count or end >= length or length != len(data):
        raise ValueError("ERR_FORMAT")
    if zlib.crc32(data[HEADER.size:end]) != crc:
        raise ValueError("ERR_DIRECTORY_CRC")
    packs = {}
    for index in range(count):
        name, compressed, raw, crc = ENTRY.unpack_from(data, HEADER.size + index * ENTRY.size)
        identifier = name.rstrip(b"\0")
        if not ID.fullmatch(identifier) or identifier.decode() in packs:
            raise ValueError("ERR_DIALECT")
        if not 0 < compressed <= length - end or not 16 <= raw <= MAX_RAW:
            raise ValueError("ERR_LENGTH")
        inflater = zlib.decompressobj()
        try:
            pack = inflater.decompress(data[end:end + compressed], raw + 1)
        except zlib.error as error:
            raise ValueError("ERR_DEFLATE") from error
        if len(pack) != raw or not inflater.eof or inflater.unused_data or zlib.crc32(pack) != crc:
            raise ValueError("ERR_PAYLOAD")
        packs[identifier.decode()] = check_talk_pack(pack)
        end += compressed
    if end != length or "standard" not in packs:
        raise ValueError("ERR_DIRECTORY")
    return packs


def build_talk_bundle(directory, capacity=TALK_CAPACITY):
    entries, streams = [], []
    for path in sorted(directory.glob("*.bin")):
        identifier = path.stem.encode()
        if not ID.fullmatch(identifier) or path.resolve().parent != directory.resolve():
            raise ValueError(f"ERR_DIALECT: {path.name}")
        pack = path.read_bytes()
        check_talk_pack(pack)
        stream = zlib.compress(pack, level=9)
        entries.append(ENTRY.pack(identifier, len(stream), len(pack), zlib.crc32(pack)))
        streams.append(stream)
    table = b"".join(entries)
    length = HEADER.size + len(table) + sum(map(len, streams))
    if length > capacity:
        raise ValueError(f"ERR_CAPACITY: {length} > {capacity}")
    bundle = HEADER.pack(b"NKTZ", 1, len(entries), length, zlib.crc32(table)) + table + b"".join(streams)
    return bundle, check_talk_bundle(bundle, capacity)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--build", type=Path, help="directory of dialect NKTP files")
    parser.add_argument("--capacity", type=lambda value: int(value, 0), default=TALK_CAPACITY)
    args = parser.parse_args()
    try:
        if args.build is not None:
            bundle, packs = build_talk_bundle(args.build, args.capacity)
            args.image.write_bytes(bundle)
        else:
            data = args.image.read_bytes()
            if len(data) > args.capacity:
                raise ValueError("ERR_CAPACITY")
            packs = check_talk_bundle(data, args.capacity) if data.startswith(b"NKTZ") else {"NKTP": check_talk_pack(data)}
    except (OSError, ValueError) as error:
        parser.exit(1, f"{args.image}: {error}\n")
    for identifier, (nodes, roots, digit) in packs.items():
        print(f"{identifier}: {nodes} nodes, {roots} roots, version digit {digit}")


if __name__ == "__main__":
    main()

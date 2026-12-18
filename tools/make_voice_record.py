#!/usr/bin/env python3
"""Generate a deterministic NKVP/NKVN/NKVS/NKVF sector from a model bundle (stdlib only). The bundle is required: the repository ships no bundle or record (the v2-excite ones were removed).

NKVS (singing values, DLS-291) comes from build-flags.json voice.sing and is written at sector offset 136 (after NKVN's 96..135; NKVN is not required).
Layout (24 B, LE): 0 "NKVS", 4 version u8 = 1, 5 posHold u8, 6 vibrato u8, 7 level u8, 8 key i8, 9..11 zero, 12 vSlope f32, 16 vIcpt f32, 20 CRC-32 of bytes 0..19.
Same layout and checks as voice_params.h (nk_vs_encode / nk_vs_valid) and webui/model-flasher-core.js (validateSing / singRecord).

NKVF (pitch standard deviation) comes from build-flags.json voice.f0Sd and is written independently at sector offset 160.
Layout (16 B, LE): 0 "NKVF", 4 version u8 = 1, 5..7 zero, 8 sd f32, 12 CRC-32/IEEE of bytes 0..11."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import zipfile
import zlib

KEYS = ('SAAN_DEC_HEAD', 'SAAN_G_EXCITE', 'SAAN_PHRASE_RULE_SBV2', 'SAAN_TAIL_PAUSE', 'SAAN_INT8_ACT')


def number(value):
    if isinstance(value, bool):
        return math.nan
    if isinstance(value, (int, float)):
        return float(value)
    if isinstance(value, str) and re.fullmatch(r'[+-]?\d+(\.\d+)?([eE][+-]?\d+)?', value.strip()):
        return float(value)
    return math.nan


def valid_name(value):
    return isinstance(value, str) and re.fullmatch(r'[ -~]{1,31}', value) is not None


SING_HOLD_MAX = 16
SING_KEY_MAX = 24
SING_SLOPE_MAX = 100.0
SING_ICPT_MAX = 1000.0


def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]


def sing_values(value):
    """build-flags.json voice.sing (DLS-291) -> the 6 values the NKVS record holds: {vSlope, vIcpt, posHold, vibrato, level, key}. Raises ValueError.

    Only JSON numbers count (not strings or booleans). vSlope / vIcpt are checked after rounding to float32 (what the record stores): 0 < vSlope <= 100, |vIcpt| <= 1000.
    posHold 0..16, vibrato 0/1, level 0/1, key -24..24 are integers. keyAuto / keyByEar / measure are not part of the record and are not read.
    The same checks as voice_params.h nk_vs_valid and webui/model-flasher-core.js validateSing."""
    if not isinstance(value, dict):
        raise ValueError('voice.sing must be an object')

    def get(key):
        raw = value.get(key)
        if isinstance(raw, bool) or not isinstance(raw, (int, float)):
            raise ValueError(f'voice.sing.{key} must be a number')
        try:
            return float(raw)
        except OverflowError:
            raise ValueError(f'voice.sing.{key} is out of range') from None

    def whole(key, low, high):
        number_ = get(key)
        if not number_.is_integer() or not low <= number_ <= high:
            raise ValueError(f'voice.sing.{key} must be an integer in {low}..{high}')
        return int(number_)

    def single(key):
        raw = get(key)
        if not math.isfinite(raw) or abs(raw) > 1e30:        # beyond float32 -> invalid either way (struct.pack would overflow)
            raise ValueError(f'voice.sing.{key} is out of range')
        return f32(raw)

    out = {'vSlope': single('vSlope'), 'vIcpt': single('vIcpt')}
    if not 0 < out['vSlope'] <= SING_SLOPE_MAX:
        raise ValueError(f'voice.sing.vSlope must be in (0, {SING_SLOPE_MAX:g}]')
    if not -SING_ICPT_MAX <= out['vIcpt'] <= SING_ICPT_MAX:
        raise ValueError(f'voice.sing.vIcpt must be in [{-SING_ICPT_MAX:g}, {SING_ICPT_MAX:g}]')
    out['posHold'] = whole('posHold', 0, SING_HOLD_MAX)
    out['vibrato'] = whole('vibrato', 0, 1)
    out['level'] = whole('level', 0, 1)
    out['key'] = whole('key', -SING_KEY_MAX, SING_KEY_MAX)
    return out


def sing_record(sing):
    """The 24 B NKVS record for sing_values()' result (sector offsets 136..159)."""
    record = bytearray(24)
    struct.pack_into('<4sBBBBb3xff', record, 0, b'NKVS', 1, sing['posHold'], sing['vibrato'], sing['level'], sing['key'], sing['vSlope'], sing['vIcpt'])
    struct.pack_into('<I', record, 20, zlib.crc32(bytes(record[:20])))
    return bytes(record)


def f0sd_value(value):
    """Validate a present voice.f0Sd and round it to the stored float32."""
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError('voice.f0Sd must be a number')
    if 0 < value <= 2:
        sd = f32(value)
        if sd > 0:
            return sd
    raise ValueError('voice.f0Sd must be in (0, 2] and positive as float32')


def f0sd_record(value):
    record = struct.pack('<4sB3xf', b'NKVF', 1, f0sd_value(value))
    return record + struct.pack('<I', zlib.crc32(record))


def bundle_values(bundle):
    """(blob, sha, [k, centerHz, loHz, hiHz, tauMs, vnoise], name). The singing values are bundle_record_values()'s fifth item."""
    return bundle_record_values(bundle)[:4]


def bundle_record_values(bundle):
    """bundle_values() plus validated voice.sing and voice.f0Sd (None when missing or null)."""
    with zipfile.ZipFile(bundle) as archive:
        manifest = json.loads(archive.read('build-flags.json'))
        blob = archive.read('model-int8.bin')
    sha = hashlib.sha256(blob).hexdigest()
    if (not 0 < len(blob) <= 16 * 1024 * 1024 or manifest.get('blobBytes') != len(blob)
            or str(manifest.get('blobSha256', '')).lower() != sha):
        raise ValueError('bundle model size/hash mismatch')
    flags = manifest.get('model', {})
    if any(not re.fullmatch(r'\d+', str(flags.get(key, ''))) for key in KEYS):
        raise ValueError('invalid model flags')
    voice = manifest.get('voice') or {}
    shape = manifest.get('f0Shape')
    if shape is None and 'k' in voice:
        shape = voice
    values = [1., 0., 0., 0., 75.]
    if shape is not None:
        values = [number(shape.get(key, 75 if key == 'tauMs' else None))
                  for key in ('k', 'centerHz', 'loHz', 'hiHz', 'tauMs')]
        if values[0] == 1:
            values[1:4] = [x if x >= 0 else 0. for x in values[1:4]]
            if not values[4] > 0:
                values[4] = 75.
    raw = voice.get('vnoise')
    if raw is None and int(flags['SAAN_G_EXCITE']) == 1:
        raise ValueError('excitation model requires voice.vnoise')
    noise = number(raw) if raw is not None else .03
    if not 0 < noise <= 1:
        raise ValueError('invalid vnoise')
    noise = struct.unpack('<f', struct.pack('<f', noise))[0]
    k, center, lo, hi, tau = values
    if (not all(math.isfinite(x) for x in values + [noise]) or not 0 <= k <= 3
            or not 0 < noise <= 1 or (k != 1 and not (0 < lo < center < hi and tau > 0))):
        raise ValueError('invalid voice values')
    candidate = re.sub(r'\.[^.]*$', '', bundle.name)
    name = candidate if valid_name(candidate) else None
    sing = sing_values(voice['sing']) if voice.get('sing') is not None else None
    sd = f0sd_value(voice["f0Sd"]) if voice.get("f0Sd") is not None else None
    return blob, sha, values + [noise], name, sing, sd


def generate(bundle):
    blob, sha, values, name, sing, sd = bundle_record_values(bundle)
    sector = bytearray(b'\xff' * 4096)
    sector[:96] = bytes(96)
    struct.pack_into('<4sHHII32s5df', sector, 0, b'NKVP', 1, 0, len(blob), 0, bytes.fromhex(sha), *values)
    struct.pack_into('<I', sector, 92, zlib.crc32(sector[:92]))
    if name:
        sector[96:136] = bytes(40)
        struct.pack_into('<4sB', sector, 96, b'NKVN', len(name))
        sector[101:101 + len(name)] = name.encode('ascii')
        struct.pack_into('<I', sector, 132, zlib.crc32(sector[96:132]))
    if sing:
        sector[136:160] = sing_record(sing)         # NKVS: after NKVN's 96..135; also written when there is no name
    if sd is not None:
        sector[160:176] = f0sd_record(sd)
    return bytes(sector)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bundle', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--check', action='store_true', help='compare without writing')
    args = parser.parse_args()
    output = args.output or args.bundle.with_name(args.bundle.name.replace('-bundle.zip', '-record.bin'))
    if output == args.bundle:
        parser.error('use --output for a bundle without the -bundle.zip suffix')
    expected = generate(args.bundle)
    if args.check:
        if not output.exists() or output.read_bytes() != expected:
            raise SystemExit(f'{output}: differs or missing')
    else:
        output.write_bytes(expected)
    print(f'{output.name}: {hashlib.sha256(expected).hexdigest()} ({len(expected)} bytes)')


if __name__ == '__main__':
    main()

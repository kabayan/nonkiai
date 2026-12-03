#!/usr/bin/env python3
"""手元の v5 の重み（firmware/data/sanotts/v5/*pf-v5-int8.bin。pf の声 female2pf・man2pf）から、書き込み画面用の bundle を作る。標準ライブラリのみ。

bundle は model-builder の bundle と同じ形（model-int8.bin + build-flags.json）の ZIP。中継サーバ（model_flasher_server.py）は
この関数で作った情報を、model-builder の run と並べて一覧に出す（ZIP は作らず、重みそのものを /api/runs/<id>/model-int8.bin で配る）。
ZIP が要るとき（「手元のモデル bundle」で選ぶ・別の PC へ渡す）は、このファイルを直接実行して書き出す:

    python3 tools/local_bundles.py out/            # out/female2pf-v5-bundle.zip と man2pf-v5-bundle.zip を書く
    python3 tools/local_bundles.py                 # 書かずに一覧と SHA-256 だけ出す

なぜ ZIP をリポジトリに入れないか: 重みは firmware/data/sanotts/v5/ に既に git の中にある（1,671,600 B が 2 本）。ZIP は同じ
バイト列に 1.3 KB の JSON と README を足すだけなので、入れると 3.3 MB が重複する。ここの ZIP は無圧縮（STORED）・日時固定で、同じ重みから
いつでも同じバイト列になる（tools/test_local_bundles.py が確かめる）。

フラグの決め方: SAAN_PHRASE_RULE_SBV2 / SAAN_TAIL_PAUSE は重みの語彙の行数から決める（58 行以上 = 0 / 0、57 行 = 1 / 1。
firmware/cmake/check_voice_flags.py と同じ規則を、その実装のまま使う）。SAAN_DEC_HEAD=512 / SAAN_G_EXCITE=1 / SAAN_INT8_ACT=1 は
v5 のファームの印（NKFLAGS1512,1,0,0,1）と同じで、tools/test_local_bundles.py が firmware/prebuilt のアプリの印と突き合わせる。

メモ: 手元の重みにはモデルのコメント（model-builder の models.py の set_note）の出どころが無いので、build-flags.json に "memo" を入れない
（model-builder の bundle も、コメントが無いモデルは "memo" を入れない。書き込み画面は「メモなし」と出す。DLS-397）。

声の値: v5 は記録を焼かない（f0Shape なし = k=1 整形なし、voice.vnoise = コアの既定 0.03）。書き込み画面は記録を書くが、その値は
記録なしと同じ音になる（tools/test_v5_record_pcm.py が PCM のビット一致で示す）。
"""
import argparse
import hashlib
import io
import json
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
V5_DIR = ROOT / "firmware/data/sanotts/v5"
# (声の名前, 重みのファイル名)。一覧にはこの順で出す。DLS-247 から pf の声（nonkiTTS 公開版 v5-20261130-01 の female2pf・man2pf）。
# pf 前の female2-v5-int8.bin・man2-v5-int8.bin は同じディレクトリに残るが、組のユーザー辞書が v4（pf の声は v5-20261129d）で、声と辞書の組が
# 変わる（学習時の ids が違う）ので、書き込み画面の一覧には出さない（idf.py の -DNK_MODEL_BIN では今までどおり選べる）。
# 公開版（nonkiai）には、pf 前の重みと v4 のユーザー辞書を入れない（tools/public_manifest.txt。DLS-260）。
VOICES = (("female2pf", "female2pf-v5-int8.bin"), ("man2pf", "man2pf-v5-int8.bin"))
RUN_PREFIX = "local-"          # 中継サーバの run の名前（model-builder の run と重ならない）
DEFAULT_VNOISE = 0.03          # voice_params.h の NK_VP_DEFAULT_VNOISE、コアの NONKI_EXC_VNOISE（改名前は SAAN_EXC_VNOISE）と同じ
FIXED_TIME = (2026, 11, 13, 0, 0, 0)
README = """sanoTTS-jp v5（案 c）の声 {voice} の bundle（手元の重みから tools/local_bundles.py が作ったもの）。

model-int8.bin   重み（{bytes} B。SHA-256 は build-flags.json の blobSha256）
build-flags.json モデルのフラグ（512,1,{phrase},{tail},1）と声の値（f0Shape なし = k=1、voice.vnoise = 0.03）

v5 のアプリ（NKFLAGS1512,1,0,0,1）に書く。v2-excite のアプリには書けない（画面が断る）。
"""


def _check_voice_flags():
    path = str(ROOT / "firmware/cmake")
    if path not in sys.path:
        sys.path.insert(0, path)
    import check_voice_flags
    return check_voice_flags


def build_flags(blob, vocab, voice):
    """build-flags.json の中身。model-builder の bundle と同じキー（run / label / blobSha256 / blobBytes / model / voice）。"""
    required = _check_voice_flags().required_flags(vocab)
    return {
        "run": f"{voice}-v5",
        "label": f"{voice}-v5",
        "blobSha256": hashlib.sha256(blob).hexdigest(),
        "blobBytes": len(blob),
        "model": {
            "SAAN_DEC_HEAD": "512",
            "SAAN_G_EXCITE": "1",
            "SAAN_PHRASE_RULE_SBV2": str(required["phrase"]),
            "SAAN_TAIL_PAUSE": str(required["tail"]),
            "SAAN_INT8_ACT": "1",
        },
        "voice": {"vnoise": DEFAULT_VNOISE},
        "weightsVocab": vocab,
        "note": "model のフラグは、このモデルを鳴らすファームで必ずそろえてください。食い違ってもエラーは出ずに、別の音になります。",
    }


def bundle_zip(blob, flags):
    """ZIP（無圧縮・日時固定）。同じ入力からは同じバイト列になる。"""
    model = flags["model"]
    files = (
        ("model-int8.bin", blob),
        ("build-flags.json", (json.dumps(flags, ensure_ascii=False, indent=2) + "\n").encode("utf-8")),
        ("README.txt", README.format(voice=flags["run"], bytes=len(blob), phrase=model["SAAN_PHRASE_RULE_SBV2"],
                                     tail=model["SAAN_TAIL_PAUSE"]).encode("utf-8")),
    )
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_STORED) as archive:
        for name, data in files:
            info = zipfile.ZipInfo(name, date_time=FIXED_TIME)
            info.compress_type = zipfile.ZIP_STORED
            info.create_system = 3
            info.external_attr = 0o644 << 16
            archive.writestr(info, data)
    return out.getvalue()


def voices(directory=V5_DIR, warnings=None):
    """directory にある v5 の重みを 1 本ずつ {"id", "voice", "path", "flags", "updatedAt"} にして返す。
    無いもの・v5 でない（語彙 57 行）・読めないものは warnings に理由を足して飛ばす。"""
    warnings = [] if warnings is None else warnings
    found = []
    for voice, filename in VOICES:
        path = Path(directory) / filename
        if not path.is_file():
            continue
        try:
            blob = path.read_bytes()
            vocab = _check_voice_flags().weights_vocab(path)
            if vocab <= _check_voice_flags().VOCAB_V4:
                raise ValueError(f"重みの語彙が {vocab} 行で、v5（58 行以上）ではありません")
            flags = build_flags(blob, vocab, voice)
            found.append({"id": RUN_PREFIX + flags["run"], "voice": flags["run"], "path": path, "flags": flags,
                          "updatedAt": int(path.stat().st_mtime)})
        except (OSError, ValueError, _check_voice_flags().BlobError) as error:
            warnings.append(f"{filename}：{error}")
    return found


def find(directory, run_id):
    return next((item for item in voices(directory) if item["id"] == run_id), None)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("out", nargs="?", type=Path, help="bundle の .zip を書くディレクトリ（省略すると書かずに一覧だけ出す）")
    parser.add_argument("--weights", type=Path, default=V5_DIR, help="v5 の重みのディレクトリ（既定：firmware/data/sanotts/v5）")
    args = parser.parse_args(argv)
    warnings = []
    items = voices(args.weights, warnings)
    for warning in warnings:
        print("警告：" + warning, file=sys.stderr)
    if not items:
        print(f"v5 の重みが {args.weights} にありません", file=sys.stderr)
        return 1
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
    for item in items:
        flags = item["flags"]
        line = f"{item['voice']}: {flags['blobBytes']:,} B  SHA-256 {flags['blobSha256']}  フラグ " + ",".join(flags["model"].values())
        if args.out:
            target = args.out / f"{item['voice']}-bundle.zip"
            data = bundle_zip(item["path"].read_bytes(), flags)
            target.write_bytes(data)
            line += f"  -> {target} ({len(data):,} B)"
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""声の blob（model パーティションに書く重み）とビルドフラグの組を照らす。firmware/CMakeLists.txt が configure のたびに呼ぶ。

声ごとに、ids の作り方・話す速さ・間の取り方のフラグが違う（data/sanotts/v5/PORTING.md §2.1・§4）:

  重みの語彙 58 行以上（案 c = v5）: NONKI_PHRASE_RULE_SBV2=0 / NONKI_TAIL_PAUSE=0 / NONKI_S_V=1.04f
  重みの語彙 57 行（旧い声の系統）   : NONKI_PHRASE_RULE_SBV2=1 / NONKI_TAIL_PAUSE=1 / NONKI_S_V=1.0f

57 行の系統は v2-excite の声だった（重みは 2026-12-03 にリポジトリから消した）。ファームと同じ規則で 57 行の blob を見分けて止める処理だけを残してあり、
PHRASE=1 の組は、写したコアが PHRASE_RULE_SBV2 を実装しないので firmware/CMakeLists.txt が別に止める。

食い違っても止まらずに、音だけが黙って変わる。NK_MODEL_BIN も NONKI_* も CMake のキャッシュ変数なので、既存の build
ディレクトリでは前の値が CMakeLists.txt の既定値より優先され、片方だけ変わった組ができやすい。そこで configure のたびに照らす。

語彙の読み方はファームの nonki_weights_vocab（third_party/sanoTTS-jp/csrc/nonkitts.c）と同じ: duration.emb.weight と
acoustic.emb.weight の行数の小さい方。表が無い・fp32 でない・行数が [57, 64] の外・大きさが合わない、のどれかなら 57。
ファームの起動時の照合（sanotts_embed/include/nk_flags_check.h）と同じ規則（語彙 > 57 なら PHRASE / TAIL は 0 と S_V は 1.04、でなければ 1 と 1.0。
S_V は 1e-4 の許容幅で比べる）。

usage: check_voice_flags.py <blob> <phrase 0|1> <tail 0|1> <s_v>
  phrase / tail は CMake の真偽を 0 か 1 にしたもの。s_v は NONKI_S_V の文字列（1.04f など）。
exit 0 = 合っている（標準出力に 1 行）/ 1 = 食い違い（標準エラーに説明と直し方）/ 2 = blob を読めない / 引数が不正
"""
import struct
import sys
from pathlib import Path

NAME_LEN = 64
HDR_ENT = NAME_LEN + 4 + 4 + 16 + 8 + 8          # nonkitts.c の HDR_ENT
VOCAB_V4 = 57                                    # NONKI_VOCAB
VOCAB_CAP = 64                                   # NONKI_VOCAB_CAP
S_V_TOLERANCE = 1e-4                             # nk_flags_check.h の NK_S_V_TOLERANCE と同じ
FIRMWARE = Path(__file__).resolve().parents[1]
V5_EXAMPLE = FIRMWARE / "data/sanotts/v5/female2pf-v5-int8.bin"   # 既定の声（DLS-247 から pf の女声。それまでは female2-v5-int8.bin）


class BlobError(Exception):
    pass


def read_tensors(path):
    """重みの blob の表（テンソルの名前 -> (dtype, d0, d1, nbytes)）。"""
    data = Path(path).read_bytes()
    if len(data) < 16 or data[:4] != b"SAAN":
        raise BlobError("先頭が SAAN でない（重みの blob ではない）")
    version, count = struct.unpack_from("<II", data, 4)
    if version not in (1, 2):
        raise BlobError(f"重みの版 {version} に対応していない")
    if 16 + count * HDR_ENT > len(data):
        raise BlobError("テンソルの表が blob より大きい")
    tensors = {}
    for i in range(count):
        entry = 16 + i * HDR_ENT
        name = data[entry:entry + NAME_LEN].split(b"\0", 1)[0].decode("ascii", "replace")
        dtype, _flags, d0, d1, _d2, _d3, _offset, nbytes = struct.unpack_from("<IIIIIIQQ", data, entry + NAME_LEN)
        tensors[name] = (dtype, d0, d1, nbytes)
    return tensors


def weights_is_pf(path):
    """pf の声（予測器が採る形 = 残差ブロック 3 段 + 両方向 GRU。DLS-247）か。ファームの nonki_mora_f0_gru と同じく、blob に pred.gru.f.wh が在れば真。"""
    return "pred.gru.f.wh" in read_tensors(path)


def weights_vocab(path):
    """nonki_weights_vocab と同じ規則で、重みの語彙（埋め込みの行数）を返す。"""
    tensors = read_tensors(path)
    vocab = VOCAB_CAP + 1
    for name in ("duration.emb.weight", "acoustic.emb.weight"):
        t = tensors.get(name)
        if t is None:
            return VOCAB_V4
        dtype, d0, d1, nbytes = t
        if dtype != 0 or d0 < VOCAB_V4 or d0 > VOCAB_CAP or d1 == 0 or nbytes != d0 * d1 * 4:
            return VOCAB_V4
        vocab = min(vocab, d0)
    return vocab


def required_flags(vocab):
    """この語彙の声に要る組。"""
    if vocab > VOCAB_V4:
        return {"family": "案 c（v5）", "phrase": 0, "tail": 0, "s_v": 1.04, "s_v_text": "1.04f"}
    return {"family": "v2-excite の系統", "phrase": 1, "tail": 1, "s_v": 1.0, "s_v_text": "1.0f"}   # 57 行の系統の呼び名（ファームの起動ログ・書き込み画面と同じ。v2-excite の重みは消した）


def parse_s_v(text):
    try:
        return float(str(text).strip().rstrip("fF"))
    except ValueError:
        return None


def d_flags(phrase, tail, s_v_text):
    return f"-DNONKI_PHRASE_RULE_SBV2={phrase} -DNONKI_TAIL_PAUSE={tail} -DNONKI_S_V={s_v_text}"


def check(blob, phrase, tail, s_v_text):
    """(合っているか, 説明) を返す。"""
    vocab = weights_vocab(blob)
    want = required_flags(vocab)
    now_s_v = parse_s_v(s_v_text)
    wrong = []
    if int(phrase) != want["phrase"]:
        wrong.append(f"NONKI_PHRASE_RULE_SBV2（今 {phrase} / 要る {want['phrase']}）")
    if int(tail) != want["tail"]:
        wrong.append(f"NONKI_TAIL_PAUSE（今 {tail} / 要る {want['tail']}）")
    if now_s_v is None or not abs(now_s_v - want["s_v"]) <= S_V_TOLERANCE:   # NaN は食い違い
        wrong.append(f"NONKI_S_V（今 {s_v_text or '空'} / 要る {want['s_v_text']}）")
    if not wrong:
        # pf の声かどうかも 1 行に添える（既存の build ディレクトリは前の NK_MODEL_BIN がキャッシュに残り、既定の pf に変わらずに pf 前の声が書かれうる。DLS-247）
        if vocab > VOCAB_V4:
            voice = ("。pf の声（予測器が採る形）" if weights_is_pf(blob)
                     else "。pf 前の v5 の声（予測器は従来の形。pf は data/sanotts/v5/female2pf-v5-int8.bin）")
        else:
            voice = ""
        return True, (f"声の blob（重みの語彙 {vocab} 行 = {want['family']}{voice}）とフラグ"
                      f"（PHRASE={phrase} / TAIL={tail} / S_V={s_v_text}）の組は合っている")
    # もう一方の声は、v5 の blob には無い（v2-excite の重みは消した）。57 行の blob には、既定の声（pf の女声）を案内する
    other = (V5_EXAMPLE, 0, 0, "1.04f") if want["phrase"] == 1 else None
    # CMake の message() は字下げの無い段落を、バイト数で折り返して読みにくくする。全行を字下げして整形を保つ。
    lines = [
        "  声の blob とビルドフラグの組が合っていない。止まらずに、ids の作り方・話す速さ・間の取り方が学習と違う声になるので、"
        "ここで止める（data/sanotts/v5/PORTING.md §4）。",
        f"  声の blob      : {blob}（重みの語彙 {vocab} 行 = {want['family']}）",
        f"  この声に要る組 : PHRASE={want['phrase']} / TAIL={want['tail']} / S_V={want['s_v_text']}",
        f"  今の組         : PHRASE={phrase} / TAIL={tail} / S_V={s_v_text or '空'}",
        f"  食い違い       : {'、'.join(wrong)}",
        "  既存の build ディレクトリでは、前の configure のキャッシュ値（NK_MODEL_BIN / NONKI_*）が CMakeLists.txt の既定値より優先される。",
        "  -D は 4 つとも付けること。直し方" + ("（どちらかを選ぶ）:" if other else ":"),
        f"    この声に合わせる: idf.py -DNK_MODEL_BIN={blob} {d_flags(want['phrase'], want['tail'], want['s_v_text'])} build",
    ]
    if other:
        lines.append(f"    もう一方の声にする: idf.py -DNK_MODEL_BIN={other[0]} {d_flags(other[1], other[2], other[3])} build")
    lines.append("  意図した組なら -DNK_VOICE_FLAG_CHECK=OFF で照合を飛ばせる（キャッシュに残るので、configure のたびに警告が出る）。")
    return False, "\n".join(lines)


def main(argv):
    if len(argv) != 5 or argv[2] not in ("0", "1") or argv[3] not in ("0", "1"):
        print(__doc__.split("usage:", 1)[1].strip(), file=sys.stderr)
        return 2
    try:
        ok, text = check(argv[1], argv[2], argv[3], argv[4])
    except (BlobError, OSError) as error:
        print(f"声の blob を読めない: {argv[1]}: {error}", file=sys.stderr)
        return 2
    print(text, file=sys.stdout if ok else sys.stderr)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

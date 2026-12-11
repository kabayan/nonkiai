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

もう 1 つ、復号器 G の頭の幅（DLS-278）を照らす。重みの decoder.hdown.weight の出力幅（dims の先頭）と decoder.hout.weight の入力幅（dims の 2 番目）が、
どちらもアプリのビルドの NONKI_DEC_HEAD と同じであること。幅が違うと、コアは合成のとき NONKI_ERR_SHAPE で止まる（起動時の照合は sanotts_embed/include/nk_dec_head.h）。
幅 256 の声（artifacts/tts-r256/）と 512 の声（data/sanotts/v5/）は同じ blob の形で、この 2 つのテンソルの形だけが違う。

usage: check_voice_flags.py <blob> <phrase 0|1> <tail 0|1> <s_v> [<dec_head>]
       check_voice_flags.py --dec-head <blob> <dec_head>   （幅だけを照らす。NK_VOICE_FLAG_CHECK=OFF でも CMake が呼ぶ）
  phrase / tail は CMake の真偽を 0 か 1 にしたもの。s_v は NONKI_S_V の文字列（1.04f など）。dec_head は NONKI_DEC_HEAD（10 進の正の整数。省くと幅は照らさない）。
exit 0 = 合っている（標準出力に 1〜2 行）/ 1 = 食い違い（標準エラーに説明と直し方）/ 2 = blob を読めない / 引数が不正
"""
import struct
import sys
from pathlib import Path

NAME_LEN = 64
HDR_ENT = NAME_LEN + 4 + 4 + 16 + 8 + 8          # nonkitts.c の HDR_ENT
VOCAB_V4 = 57                                    # NONKI_VOCAB
VOCAB_CAP = 96                                   # NONKI_VOCAB_CAP（写したコアの値。英語の語彙 85 行 = NONKI_VOCAB_EN が入る。DLS-306）
VOCAB_EN = 85                                    # NONKI_VOCAB_EN。この語彙の声は英語（dict 区画も英語の前処理のイメージ。DLS-305）
                                                 # 画面の JS（webui/model-flasher-core.js の VOCAB_CAP・VOCAB_EN）と tools/test_voice_flags_js.py が突き合わせる。
S_V_TOLERANCE = 1e-4                             # nk_flags_check.h の NK_S_V_TOLERANCE と同じ
FIRMWARE = Path(__file__).resolve().parents[1]
ARTIFACTS_R256 = FIRMWARE.parent / "artifacts/tts-r256"             # 幅 256 の声（DLS-278。man6qx・female2pf）
DEFAULT_DEC_HEAD = 256                                               # firmware/CMakeLists.txt の NONKI_DEC_HEAD の既定（DLS-278）
V5_EXAMPLE = ARTIFACTS_R256 / "female2pf-v5-r256-int8.bin"           # 既定の声（DLS-278 から幅 256 の pf の女声。DLS-247 からは幅 512 の data/sanotts/v5/female2pf-v5-int8.bin、それまでは female2-v5-int8.bin）
HEAD_TENSORS = ("decoder.hdown.weight", "decoder.hout.weight")      # nonkitts_stream.c の nonki_w(w, "decoder.hdown.weight") と同じ名前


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


def weights_dec_head(path):
    """重みの復号器の頭の幅 = (decoder.hdown.weight の出力幅, decoder.hout.weight の入力幅)。表に無い・幅が 0 の方は None。

    どちらも dims（d0, d1, k）の読み方は同じ: hdown は (出力, 入力 76, 1)、hout は (出力 1539, 入力, 1)。int8 の v2 は入力を 16 に切り上げて持つが、dims は切り上げ前の値。"""
    tensors = read_tensors(path)
    down, out = (tensors.get(name) for name in HEAD_TENSORS)
    return (down[1] if down is not None and down[1] > 0 else None,
            out[2] if out is not None and out[2] > 0 else None)


def check_dec_head(blob, expected):
    """(合っているか, 説明)。expected はアプリのビルドの NONKI_DEC_HEAD。ファームの起動時の照合（nk_dec_head.h）と同じ規則。"""
    down, out = weights_dec_head(blob)
    def shown(width):
        return "読めない（表に無い）" if width is None else str(width)

    if down == expected and out == expected:
        return True, (f"声の blob の復号器の頭の幅（decoder.hdown の出力 {down} / decoder.hout の入力 {out}）と"
                      f"アプリの NONKI_DEC_HEAD={expected} は合っている")
    lines = [
        "  声の blob とアプリの復号器の頭の幅（NONKI_DEC_HEAD）が合っていない（DLS-278）。幅が違う重みを読むと、コアが合成のときに NONKI_ERR_SHAPE で止まり、"
        "起動時の照合で TTS の初期化も止まる（声が出ない）ので、ここで止める。",
        f"  声の blob      : {blob}",
        f"  重みの幅       : decoder.hdown.weight の出力 {shown(down)} / decoder.hout.weight の入力 {shown(out)}",
        f"  アプリの幅     : NONKI_DEC_HEAD={expected}",
    ]
    if down is not None and down == out:
        lines += [
            "  既存の build ディレクトリでは、前の configure のキャッシュ値（NK_MODEL_BIN / NONKI_DEC_HEAD）が CMakeLists.txt の既定値より優先される。",
            "  直し方（どちらかを選ぶ。-D は 2 つとも付けること）:",
            f"    この声に合わせる: idf.py -DNK_MODEL_BIN={blob} -DNONKI_DEC_HEAD={down} build",
            f"    アプリの幅に合う声にする: idf.py -DNK_MODEL_BIN=<幅 {expected} の声の blob> -DNONKI_DEC_HEAD={expected} build",
            f"      幅 256 の声: {ARTIFACTS_R256}/{{man6qx,female2pf}}-v5-r256-int8.bin",
            f"      幅 512 の声: {FIRMWARE}/data/sanotts/v5/{{female2pf,man2pf}}-v5-int8.bin",
        ]
    else:
        lines.append("  hdown の出力幅と hout の入力幅が同じでない（読めない・食い違う）。この blob はどの幅のアプリでも読めない。声の blob を替えること。")
    lines.append("  幅の照合は -DNK_VOICE_FLAG_CHECK=OFF でも外れない（フラグの照合だけが外れる。幅が違う組はどうしても声が出ないため、origin/main の DLS-276）。")
    return False, "\n".join(lines)


def required_flags(vocab):
    """この語彙の声に要る組。"""
    if vocab == VOCAB_EN:
        return {"family": "英語（v5、語彙 85）", "phrase": 0, "tail": 0, "s_v": 1.04, "s_v_text": "1.04f"}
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
        lines.append(f"    もう一方の声にする: idf.py -DNK_MODEL_BIN={other[0]} -DNONKI_DEC_HEAD={DEFAULT_DEC_HEAD} {d_flags(other[1], other[2], other[3])} build")
    lines.append("  意図した組なら -DNK_VOICE_FLAG_CHECK=OFF で照合を飛ばせる（キャッシュに残るので、configure のたびに警告が出る）。")
    return False, "\n".join(lines)


def main(argv):
    if len(argv) == 4 and argv[1] == "--dec-head":
        # 幅だけの照合（origin/main の DLS-276: フラグの照合を切っても、復号器の幅違いは許さない）
        if not (argv[3].isascii() and argv[3].isdecimal() and int(argv[3]) > 0):
            print(__doc__.split("usage:", 1)[1].strip(), file=sys.stderr)
            return 2
        try:
            head_ok, head_text = check_dec_head(argv[2], int(argv[3]))
        except (BlobError, OSError) as error:
            print(f"声の blob を読めない: {argv[2]}: {error}", file=sys.stderr)
            return 2
        print(head_text, file=sys.stdout if head_ok else sys.stderr)
        return 0 if head_ok else 1
    if len(argv) not in (5, 6) or argv[2] not in ("0", "1") or argv[3] not in ("0", "1") \
            or (len(argv) == 6 and not (argv[5].isascii() and argv[5].isdecimal() and int(argv[5]) > 0)):
        print(__doc__.split("usage:", 1)[1].strip(), file=sys.stderr)
        return 2
    try:
        ok, text = check(argv[1], argv[2], argv[3], argv[4])
        head_ok, head_text = check_dec_head(argv[1], int(argv[5])) if len(argv) == 6 else (True, None)
    except (BlobError, OSError) as error:
        print(f"声の blob を読めない: {argv[1]}: {error}", file=sys.stderr)
        return 2
    if ok and head_ok:
        print(text if head_text is None else f"{text}\n{head_text}", file=sys.stdout)
        return 0
    # 食い違いは、フラグと幅の両方を 1 回で出す（片方を直してから、もう片方で止まり直さなくて済むように）
    print("\n".join(t for t, good in ((text, ok), (head_text, head_ok)) if not good), file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

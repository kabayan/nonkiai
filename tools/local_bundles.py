#!/usr/bin/env python3
"""手元の声の重み（artifacts/tts-r256/*-v5-r256-int8.bin。出力頭の幅 256 の日本語の声）から、書き込み画面用の bundle を作る。標準ライブラリのみ。

bundle は model-builder の bundle と同じ形（model-int8.bin + build-flags.json）の ZIP。中継サーバ（model_flasher_server.py）は
この関数で作った情報を、model-builder の run と並べて一覧に出す（ZIP は作らず、重みそのものを /api/runs/<id>/model-int8.bin で配る）。
ZIP が要るとき（「手元のモデル bundle」で選ぶ・別の PC へ渡す）は、このファイルを直接実行して書き出す:

    python3 tools/local_bundles.py out/            # out/female2pf-v5-r256-bundle.zip と man6qx-v5-r256-bundle.zip を書く
    python3 tools/local_bundles.py                 # 書かずに一覧と SHA-256 だけ出す

声の名前と run の名前: 重みのファイル名から -int8.bin を除いたものが声の名前（female2pf-v5-r256 / man6qx-v5-r256。一覧の表示・端末に書く名前・bundle の run と label）で、
中継サーバの run の名前はその前に local- を付ける（local-female2pf-v5-r256 / local-man6qx-v5-r256）。幅 512 の時代の重み（firmware/data/sanotts/v5/ の
female2pf-v5-int8.bin・man2pf-v5-int8.bin。公開版には入れない）と同じ名前にならないよう、声の名前に幅（r256）を入れている。

なぜ ZIP をリポジトリに入れないか: 重みは artifacts/tts-r256/ に既に git の中にある。ZIP は同じバイト列に 1.3 KB の JSON と README を足すだけなので、
入れると同じ大きさの重みが重複する。ここの ZIP は無圧縮（STORED）・日時固定で、同じ重みからいつでも同じバイト列になる（tools/test_local_bundles.py が確かめる）。

フラグの決め方: SAAN_PHRASE_RULE_SBV2 / SAAN_TAIL_PAUSE は重みの語彙の行数から決める（58 行以上 = 0 / 0、57 行 = 1 / 1。
firmware/cmake/check_voice_flags.py と同じ規則を、その実装のまま使う）。SAAN_DEC_HEAD は、固定の値でなく、重みの表にある実際のテンソルの幅
（decoder.hdown.weight の出力数 = decoder.hout.weight の入力数。weights_dec_head）を書く。SAAN_G_EXCITE=1 / SAAN_INT8_ACT=1 は v5 のファームの印と同じで、
tools/test_local_bundles.py が firmware/prebuilt のアプリの印（NKFLAGS1<幅>,1,0,0,1）と突き合わせる。

書き込み画面が書けるのは出力頭の幅 256 の声だけ（DLS-278）。幅が測れない・256 でない重みは、一覧にも bundle にも出さず、理由を warnings に出して飛ばす
（幅 512 の重みも同じ。一覧だけのフィルタにせず、画面の側も書く前に同じ検査で断る）。

メモ: 手元の重みにはモデルのコメント（model-builder の models.py の set_note）の出どころが無いので、build-flags.json に "memo" を入れない
（model-builder の bundle も、コメントが無いモデルは "memo" を入れない。書き込み画面は「メモなし」と出す。DLS-397）。

声の値: 重みと同じ SHA-256 の <声の名前>-voice-meta.json があれば、Model Builder の build-flags.json から取り込んだ
voice.vnoise・voice.f0Sd を bundle と書き込み画面に渡す。従来の重みは vnoise = 0.03、f0Sd の指定なし。

歌い方の値（DLS-291）: 重みの隣に `<声の名前>-sing-meta.json`（例: man6qx-v5-r256-sing-meta.json）があれば、その中身（sing32 の CLI が model-builder の run のフォルダに書く
sing-meta.json と同じ = build-flags.json の voice.sing。vSlope・vIcpt・posHold・vibrato・level・key と、記録に入れない keyAuto・keyByEar・measure）を、そのまま
bundle の build-flags.json の voice.sing に入れる。書き込み画面は 6 値を声の記録の NKVS に書き、端末はその声でその値で歌う。ファイルが無ければ voice.sing を付けず
（今までと同じ bundle）、端末は女性の声 female2pf の値で歌う。ファイルがあって 6 値の検査（tools/make_voice_record.py の sing_values）に通らなければ、その声を理由つきで飛ばす
（一覧に出さない。値が違う声で歌わせないため）。measure.blobSha256 が重みの SHA-256 と違うファイルは、別の重みを測った値なので入れず
（声は一覧に出し、voice.sing を付けない）、理由を警告に出す（model-builder の models.py の v5_sing_meta と同じ扱い）。

歌い方の値の取り込み: 値は手で書かず、nonkiTTS の model-builder がダウンロードで配る bundle（<声>-model-bundle.zip）の
build-flags.json の voice.sing（モデルのメタデータ）から取り込む。model-builder の画面でダウンロードした ZIP をそのまま渡す:

    python3 tools/local_bundles.py --import-sing <声>-model-bundle.zip [...]     # 取り出した build-flags.json でも可

ZIP の model-int8.bin の SHA-256・build-flags.json の blobSha256・voice.sing.measure.blobSha256 が、artifacts/tts-r256/ のどれかの重みと
すべて同じで、voice.sing が検査に通れば、その重みの隣に `<声の名前>-sing-meta.json`（voice.sing のオブジェクトそのもの）を書く。
voice.sing が無い・どの重みとも合わない・検査に通らないものは書かず、理由を出して 1 で終わる。
"""
import argparse
import hashlib
import io
import json
import struct
import sys
import zipfile
from pathlib import Path

from make_voice_record import f0sd_value, sing_values

ROOT = Path(__file__).resolve().parents[1]
# 書き込み画面が配る手元の声の重みの置き場（幅 256。DLS-278・DLS-279）。公開版（nonkiai）にも同じ置き場で入る（tools/public_manifest.txt）。
# 組のユーザー辞書は firmware/data/sanotts/v5/ に置く（docs/tts-r256-port.md §2。tools/model_flasher_server.py の LOCAL_USERDICT_DIR）。
WEIGHTS_DIR = ROOT / "artifacts/tts-r256"
# (声の名前, 重みのファイル名)。一覧にはこの順（名前順。先頭が既定の声）で出す。声の名前 = 重みのファイル名から -int8.bin を除いたもの（nonkiTTS-dev の run
# voice-v5-female2pf-r256-20261206・voice-v5-man6qx-r256-20261206 の export2/model-int8.bin。docs/tts-r256-port.md §2）。
# 幅 512 の時代の pf の重み（firmware/data/sanotts/v5/ の female2pf-v5-int8.bin・man2pf-v5-int8.bin）と、pf 前の重みは、一覧に出さない
# （書き込み画面が書けるのは幅 256 だけ。公開版にも入れない。tools/public_manifest.txt）。ビルドの -DNK_MODEL_BIN では、今までどおり選べる。
VOICES = tuple((f"{name}-v5-r256", f"{name}-v5-r256-int8.bin")
               for name in ("female2pf", "female3", "female4", "female5", "man2", "man3", "man4", "man5", "man6qx"))
EN_VOICES = tuple((f"{name}-en-r256", f"{name}-en-r256-int8.bin")
                  for name in ("female2", "female3", "female4", "man2", "man3", "man4", "man5", "man6"))
# 英語の声（語彙 85。DLS-306）の重みと上流 bundle のフラグを置く。
# englishFront の SHA-256 と大きさで、書き込み画面が組の英語の dict 区画を照らす。
EN_WEIGHTS_DIR = ROOT / "artifacts/tts-en"
RUN_PREFIX = "local-"          # 中継サーバの run の名前（model-builder の run と重ならない）
DEFAULT_VNOISE = 0.03          # voice_params.h の NK_VP_DEFAULT_VNOISE、コアの NONKI_EXC_VNOISE（改名前は SAAN_EXC_VNOISE）と同じ
FIXED_TIME = (2026, 11, 13, 0, 0, 0)
README = """nonkiTTS v5 の声 {voice} の bundle（手元の重みから tools/local_bundles.py が作ったもの）。

model-int8.bin   重み（{bytes} B。SHA-256 は build-flags.json の blobSha256）
build-flags.json モデルのフラグ（{width},1,{phrase},{tail},1。先頭は重みの実テンソルで測った出力頭の幅）と声の値（f0Shape なし = k=1、voice.vnoise = 0.03）

v5 のアプリ（NKFLAGS1{width},1,0,0,1）に書く。出力頭の幅が違うアプリ・v2-excite のアプリには書けない（画面が断る）。
"""

SING_README = "build-flags.json の voice.sing は、この声の歌い方の値（書き込み画面が声の記録の NKVS に書く。無い声は女性の声の値で歌う）。\n"

# ---- 出力頭の幅（DLS-278）----
# 幅 = 復号器 G の出力の頭の幅 = decoder.hdown.weight の出力数（d0）= decoder.hout.weight の入力数（d1）。ファームの NONKI_DEC_HEAD（bundle・アプリの目印では SAAN_DEC_HEAD）。
# 書き込み画面が書ける声は 256 だけ。申告（bundle のフラグ・アプリの目印）でなく、重みの表の実テンソルで測る。
# 表の読み方は webui/model-flasher-core.js の weightsDecHead と同じ（ファームの nonki_tensor / nonki_w_named に合わせる）。tools/test_voice_flags_js.py が本物の blob と壊し方で一致を確かめる。
DEC_HEAD_WRITABLE = 256
DEC_HEAD_DOWN, DEC_HEAD_OUT = b"decoder.hdown.weight", b"decoder.hout.weight"
HDR_ENT = 64 + 4 + 4 + 16 + 8 + 8                # 重みの表の 1 行（firmware/cmake/check_voice_flags.py の HDR_ENT と同じ）
SHP_MAX_CO, SHP_MAX_CI, SHP_MAX_K = 2047, 2047, 1023     # nonkitts_internal.h の NONKI_SHP_MAX_CO / _CI / _K
TABLE_READ_MAX = 1 << 20                         # 表だけを読むときの上限（これより大きい表は、読まずに「大きすぎる」と断る）


def weights_dec_head(data, limit=None):
    """重みの blob（SAAN）の出力頭の幅を、表の実テンソルから測る。戻り値は {"width", "down", "out", "problem"}。
    測れたとき width = down = out・problem は None。測れないとき width は None で problem に理由
    （hdown の出力数と hout の入力数が食い違うときは、down・out にその 2 つの値が入る）。limit = blob の大きさ（既定は data の長さ。表だけを渡すときは全体の大きさを渡す）。
    ファームは同じ名前の最初の 1 個を使うので、表に 2 個以上ある重みは、どれが効くか決められずに断る。"""
    data = bytes(data)

    def fail(problem, down=None, out=None):
        return {"width": None, "down": down, "out": out, "problem": problem}

    if len(data) < 16 or data[:4] != b"SAAN":
        return fail("先頭が SAAN でない（重みの blob ではない）")
    version, count = struct.unpack_from("<II", data, 4)
    if version not in (1, 2):
        return fail(f"重みの版 {version} に対応していない")
    if 16 + count * HDR_ENT > len(data):
        return fail("テンソルの表が blob より大きい")
    found = {DEC_HEAD_DOWN: [], DEC_HEAD_OUT: []}
    for i in range(count):
        at = 16 + i * HDR_ENT
        entries = found.get(data[at:at + 64].split(b"\0", 1)[0])
        if entries is not None:
            entries.append(at)
    bound = len(data) if limit is None else limit

    def tensor(name):
        label = name.decode()
        if not found[name]:
            return {"problem": f"{label} が表にありません"}
        if len(found[name]) > 1:
            return {"problem": f"{label} が表に {len(found[name])} 個あります（ファームは最初の 1 個を使うので、どれが効くか決められません）"}
        dtype, _flags, d0, d1, d2, _d3, offset, nbytes = struct.unpack_from("<IIIIIIQQ", data, found[name][0] + 64)
        if offset + nbytes > bound:
            return {"problem": f"{label} の中身が blob の外にあります"}
        if not (d0 and d1 and d2) or d0 > SHP_MAX_CO or d1 > SHP_MAX_CI or d2 > SHP_MAX_K:
            return {"problem": f"{label} の形（{d0}, {d1}, {d2}）が不正です"}
        want = d0 * d1 * d2 * 4 if dtype == 0 else d0 * d2 * (1 if d1 == 1 else (d1 + 15) // 16 * 16) if dtype == 1 else None   # int8 は NONKI_W_STRIDE（cin を 16 の倍数に詰める）
        if want is None:
            return {"problem": f"{label} の dtype（{dtype}）が重みではありません"}
        if nbytes != want:
            return {"problem": f"{label} の大きさ（{nbytes} B）が形（{d0}, {d1}, {d2}）と合いません（{want} B のはずです）"}
        return {"d0": d0, "d1": d1}

    down, out = tensor(DEC_HEAD_DOWN), tensor(DEC_HEAD_OUT)
    if "problem" in down or "problem" in out:
        return fail(down.get("problem") or out["problem"])
    if down["d0"] != out["d1"]:
        return fail(f"{DEC_HEAD_DOWN.decode()} の出力数（{down['d0']}）と {DEC_HEAD_OUT.decode()} の入力数（{out['d1']}）が食い違います", down["d0"], out["d1"])
    return {"width": down["d0"], "down": down["d0"], "out": out["d1"], "problem": None}


def read_dec_head(stream, size):
    """stream（重みを先頭から読める file-like。zip のメンバーなど）から、表（先頭 16 B + 104 B × テンソル数）だけを読んで、weights_dec_head と同じ戻り値を返す。
    size = 重み全体の大きさ（中身が blob の中にあるかの検査に使う）。重み全体は読まない（展開しない）。"""
    data = stream.read(16)
    if len(data) == 16 and data[:4] == b"SAAN":
        need = struct.unpack_from("<I", data, 8)[0] * HDR_ENT
        if 16 + need <= min(size, TABLE_READ_MAX):
            data += stream.read(need)
    return weights_dec_head(data, size)


def dec_head_pair_problem(app_width, model_width, app, model, fix):
    """アプリ側の幅と声の幅の組。同じなら None。違えば（どちらかが不明でも）、書くと声が鳴らない組なので理由を返す。app・model は文中の呼び名、fix は直し方。
    幅が同じことだけを見る（256 かどうかは dec_head_problem が声の側で見る）。webui/model-flasher-core.js の decHeadPairProblem と同じ。"""
    if app_width is not None and model_width is not None and app_width == model_width:
        return None
    return (f"{app}の出力頭の幅（SAAN_DEC_HEAD）は {'不明' if app_width is None else app_width}、{model}は {'不明' if model_width is None else model_width} で、組になりません。"
            f"幅が違うアプリと声は、書いても声が鳴りません（声の読み込みに失敗します）。{fix}")


def dec_head_problem(measured, declared=None):
    """weights_dec_head の戻り値（と bundle の申告 SAAN_DEC_HEAD。照らさないときは None）から、書けない理由を返す。書けるなら None。
    順に: 測れない → 申告と実測が違う → 256 でない（webui/model-flasher-core.js の checkDecHead と同じ順）。"""
    if measured["problem"]:
        return f"重みの出力頭の幅（decoder.hdown.weight の出力数 = decoder.hout.weight の入力数）を測れません：{measured['problem']}。幅 {DEC_HEAD_WRITABLE} の声だと確かめられないので書きません"
    width = measured["width"]
    if declared is not None and str(declared) != str(width):
        return f"bundle のフラグ（SAAN_DEC_HEAD={declared}）と、重みの実際の出力頭の幅（{width}）が食い違います。申告と中身が違う重みは書きません"
    if width != DEC_HEAD_WRITABLE:
        return (f"この書き込み画面が書ける声は、出力頭の幅が {DEC_HEAD_WRITABLE} のものだけです。この重みは幅 {width} です（幅 {width} の声は書けません）。"
                f"幅 {DEC_HEAD_WRITABLE} に作り直した声を選んでください")
    return None


def _check_voice_flags():
    path = str(ROOT / "firmware/cmake")
    if path not in sys.path:
        sys.path.insert(0, path)
    import check_voice_flags
    return check_voice_flags


SING_META_SUFFIX = "-sing-meta.json"      # 重みの隣に置く歌い方の値（<声の名前>-sing-meta.json）


def read_sing_meta(path):
    """sing-meta.json（build-flags.json の voice.sing と同じ中身。DLS-291）を読んで返す。
    読めない・JSON でない・6 値（vSlope・vIcpt・posHold・vibrato・level・key）の検査に通らないときは ValueError。"""
    try:
        meta = json.loads(Path(path).read_text(encoding="utf-8"))
        sing_values(meta)
    except (ValueError, UnicodeError) as error:
        raise ValueError(f"{Path(path).name} の歌い方の値が不正です（{error}）") from error
    return meta


def measured_sha(meta):
    """sing-meta.json が測った重みの SHA-256（measure.blobSha256）。書いていなければ None。"""
    measure = meta.get("measure")
    return measure.get("blobSha256") if isinstance(measure, dict) else None


def sing_meta(directory, voice, sha256=None, warnings=None):
    """directory の `<声の名前>-sing-meta.json` を読んで返す。ファイルが無ければ None。不正なら ValueError（read_sing_meta）。
    sha256（重みの SHA-256）を渡すと、measure.blobSha256 が違う・無いファイルは別の重みを測った値として入れず None を返し、warnings に理由を足す。"""
    path = Path(directory) / (voice + SING_META_SUFFIX)
    if not path.is_file():
        return None
    meta = read_sing_meta(path)
    if sha256 is not None and measured_sha(meta) != sha256:
        if warnings is not None:
            warnings.append(f"{path.name}：別の重みを測った歌い方の値なので入れません（端末は女性の声の値で歌います）。"
                            f"model-builder の bundle から --import-sing で取り込み直してください")
        return None
    return meta


def import_sing(sources, directory=WEIGHTS_DIR):
    """model-builder のダウンロードの bundle（ZIP）か、その build-flags.json から、voice.sing を同じ重みの隣の `<声の名前>-sing-meta.json` に書く。
    (書いたファイルの一覧, 問題の一覧) を返す。重みは VOICES のファイルを SHA-256 で突き合わせる。"""
    shas = {}
    for voice, filename in VOICES:
        path = Path(directory) / filename
        if path.is_file():
            shas[hashlib.sha256(path.read_bytes()).hexdigest()] = voice
    written, problems = [], []
    for source in map(Path, sources):
        try:
            blob_sha = None
            if zipfile.is_zipfile(source):
                with zipfile.ZipFile(source) as archive:
                    flags = json.loads(archive.read("build-flags.json"))
                    blob_sha = hashlib.sha256(archive.read("model-int8.bin")).hexdigest()
            else:
                flags = json.loads(source.read_text(encoding="utf-8"))
            sing = (flags.get("voice") or {}).get("sing") if isinstance(flags, dict) else None
            if not isinstance(sing, dict):
                raise ValueError("build-flags.json に voice.sing がありません（model-builder がこの声の歌い方の値を測っていない）")
            sing_values(sing)
            shas_named = {flags.get("blobSha256"), measured_sha(sing)} | ({blob_sha} if blob_sha else set())
            if len(shas_named) != 1:
                raise ValueError("重みの SHA-256（model-int8.bin・blobSha256・voice.sing.measure.blobSha256）が食い違っています")
            voice = shas.get(shas_named.pop())
            if voice is None:
                raise ValueError(f"同じ重み（SHA-256 {flags.get('blobSha256')}）が {directory} にありません")
        except (OSError, KeyError, ValueError, zipfile.BadZipFile) as error:
            problems.append(f"{source}：{error}")
            continue
        target = Path(directory) / (voice + SING_META_SUFFIX)
        target.write_text(json.dumps(sing, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        written.append(target)
    return written, problems


def build_flags(blob, vocab, voice, width, sing=None):
    """build-flags.json の中身。model-builder の bundle と同じキー（run / label / blobSha256 / blobBytes / model / voice）。
    voice = 声の名前（VOICES の 1 つ目。female2pf-v5-r256 など）。run と label にそのまま使う（端末に書く名前になる）。
    width = 重みの実テンソルで測った出力頭の幅（weights_dec_head の width）。SAAN_DEC_HEAD はこの値を書く（固定の値は持たない。DLS-278）。
    sing = sing_meta() の中身か None。あれば voice.sing に入れる（無ければ voice.sing の鍵を付けない = 今までと同じ）。"""
    required = _check_voice_flags().required_flags(vocab)
    return {
        "run": voice,
        "label": voice,
        "blobSha256": hashlib.sha256(blob).hexdigest(),
        "blobBytes": len(blob),
        "model": {
            "SAAN_DEC_HEAD": str(width),
            "SAAN_G_EXCITE": "1",
            "SAAN_PHRASE_RULE_SBV2": str(required["phrase"]),
            "SAAN_TAIL_PAUSE": str(required["tail"]),
            "SAAN_INT8_ACT": "1",
        },
        "voice": {"vnoise": DEFAULT_VNOISE, **({"sing": sing} if sing is not None else {})},
        "weightsVocab": vocab,
        "note": "model のフラグは、このモデルを鳴らすファームで必ずそろえてください。食い違ってもエラーは出ずに、別の音になります。",
    }


def bundle_zip(blob, flags):
    """ZIP（無圧縮・日時固定）。同じ入力からは同じバイト列になる。"""
    model = flags["model"]
    files = (
        ("model-int8.bin", blob),
        ("build-flags.json", (json.dumps(flags, ensure_ascii=False, indent=2) + "\n").encode("utf-8")),
        ("README.txt", (README.format(voice=flags["run"], bytes=len(blob), width=model["SAAN_DEC_HEAD"], phrase=model["SAAN_PHRASE_RULE_SBV2"],
                                      tail=model["SAAN_TAIL_PAUSE"]) + (SING_README if "sing" in flags["voice"] else "")).encode("utf-8")),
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


def english_front(path, blob):
    """英語の声の隣の build-flags.json の englishFront を {"dict": {"sha256", "bytes"}, "g2p": {...}} で返す。読めない・重みと合わないときは ValueError。"""
    try:
        flags = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise ValueError(f"英語の声の build-flags.json を読めません（{error}）") from error
    if flags.get("blobSha256") != hashlib.sha256(blob).hexdigest():
        raise ValueError("英語の声の build-flags.json の blobSha256 が重みと違います")
    out = {}
    for key, magic in (("dict", "END1"), ("g2p", "EG2P")):
        item = (flags.get("englishFront") or {}).get(key) or {}
        sha, size = item.get("sha256"), item.get("bytes")
        if not isinstance(sha, str) or len(sha) != 64 or any(c not in "0123456789abcdef" for c in sha.lower()) or type(size) is not int or size <= 0:
            raise ValueError(f"英語の声の build-flags.json の englishFront.{key} が不正です")
        out[key] = {"file": item.get("file") if isinstance(item.get("file"), str) else None, "magic": magic, "sha256": sha.lower(), "bytes": size}
    return out


def voice_meta(path, sha256):
    """上流 bundle から取り込んだ声の値を、同じ SHA-256 の重みにだけ適用する。"""
    if not path.is_file():
        return {}
    meta = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(meta, dict) or meta.get("blobSha256") != sha256:
        raise ValueError(f"{path.name} の blobSha256 が重みと違います")
    voice = meta.get("voice")
    if not isinstance(voice, dict):
        raise ValueError(f"{path.name} の voice が不正です")
    vnoise = voice.get("vnoise")
    if type(vnoise) not in (float, int) or not 0 < vnoise <= 1:
        raise ValueError(f"{path.name} の vnoise が不正です")
    return {"vnoise": vnoise, **({"f0Sd": f0sd_value(voice["f0Sd"])} if voice.get("f0Sd") is not None else {})}


def voices(directory=WEIGHTS_DIR, warnings=None, *, run_id=None):
    """directory にある手元の声の重み（VOICES のファイル名）を 1 本ずつ {"id", "voice", "path", "flags", "updatedAt"} にして返す。
    無いもの・v5 でない（語彙 57 行）・読めないもの・出力頭の幅が測れない / 256 でないもの（DLS-278）は warnings に理由を足して飛ばす。"""
    warnings = [] if warnings is None else warnings
    found = []
    for voice, filename in VOICES + EN_VOICES:
        path = Path(directory) / filename
        if (run_id is not None and RUN_PREFIX + voice != run_id) or not path.is_file():
            continue
        try:
            blob = path.read_bytes()
            vocab = _check_voice_flags().weights_vocab(path)
            if vocab <= _check_voice_flags().VOCAB_V4:
                raise ValueError(f"重みの語彙が {vocab} 行で、v5（58 行以上）ではありません")
            measured = weights_dec_head(blob)
            problem = dec_head_problem(measured)
            if problem:
                raise ValueError(problem)
            digest = hashlib.sha256(blob).hexdigest()
            flags = build_flags(blob, vocab, voice, measured["width"], sing_meta(directory, voice, digest, warnings))
            flags["voice"].update(voice_meta(path.with_name(f"{voice}-voice-meta.json"), digest))
            if vocab == _check_voice_flags().VOCAB_EN:
                # female2 の取り込み時のファイル名を使い続ける。
                flags_name = "build-flags.json" if voice == "female2-en-r256" else f"{voice}-build-flags.json"
                flags["englishFront"] = english_front(path.with_name(flags_name), blob)
            found.append({"id": RUN_PREFIX + flags["run"], "voice": flags["run"], "path": path, "flags": flags,
                          "updatedAt": int(path.stat().st_mtime)})
        except (OSError, ValueError, _check_voice_flags().BlobError) as error:
            warnings.append(f"{filename}：{error}")
    return found


def find(directory, run_id):
    return next(iter(voices(directory, run_id=run_id)), None)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("out", nargs="?", type=Path, help="bundle の .zip を書くディレクトリ（省略すると書かずに一覧だけ出す）")
    parser.add_argument("--weights", type=Path, default=WEIGHTS_DIR, help="手元の声の重みのディレクトリ（既定：artifacts/tts-r256）")
    parser.add_argument("--import-sing", nargs="+", type=Path, metavar="BUNDLE",
                        help="model-builder のダウンロードの bundle（ZIP）か build-flags.json から、voice.sing を同じ重みの隣に取り込む")
    args = parser.parse_args(argv)
    if args.import_sing:
        written, problems = import_sing(args.import_sing, args.weights)
        for target in written:
            print(f"取り込み：{target}")
        for problem in problems:
            print("取り込めません：" + problem, file=sys.stderr)
        return 1 if problems else 0
    warnings = []
    items = voices(args.weights, warnings)
    for warning in warnings:
        print("警告：" + warning, file=sys.stderr)
    if not items:
        print(f"手元の声の重みが {args.weights} にありません", file=sys.stderr)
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

#!/usr/bin/env python3
"""書き込み画面（USB / Bluetooth）の配信と、model-builder・手元の v5 の重み・ビルド済みの一式（firmware/prebuilt）・起動語の重み
（firmware/data/stt32/wake/catalog.json の一覧）の読み取り専用中継。
model-builder の bundle にユーザー辞書（userdict.bin）があれば、一覧の run に記録（userdict）を載せ、SUD1 のヘッダを付けた領域イメージを
/api/runs/<run>/userdict.bin で配る（声のモデルと組で書くため。DLS-236）。
手元の声（bundle が無い。artifacts/tts-r256/ の幅 256 の pf の声 female2pf・man6qx。DLS-278・DLS-279）にも、組のユーザー辞書（firmware/data/sanotts/v5/userdict_v5_20261129d.bin。共通の語表 + 英単語の v4 形式）を同じ形で載せて配る（DLS-237）。
固定の 5 語の領域イメージ（/api/userdict.bin）は、区画表の移行の一式だけが使う。
一覧は /api/runs.json でも同じ応答を返す（/api/runs と同じ。画面は .json の名前で取る。静的なファイルにするとき、/api/runs/<run>/… の
ディレクトリと同じ名前のファイルを置けないため）。
make_handler(static=True) は、GitHub Pages のように静的なファイルだけを配る場所に書き出す応答（tools/export_static.py。DLS-249）を返す:
model-builder は使わず（?builder=・?refresh= は受けない）、/api/config.json に "static": true を載せる。それ以外の応答のバイト列は同じ。
書けるのは出力頭の幅 256 の声だけ（DLS-278）。幅は重みの表の実テンソル（decoder.hdown.weight の出力数 = decoder.hout.weight の入力数）で測り、bundle の申告
（SAAN_DEC_HEAD）でなく、測れない・申告と違う・256 でない run は一覧に出さずに理由を warnings に出す（重みの取得も断る）。「全体を書く」の一式も、アプリの目印の幅と
model の実テンソルの幅が、どちらも 256 で同じものだけを配る。
標準ライブラリのみ。"""

import argparse
import hashlib
import http.client
import io
import json
import math
import os
import tempfile
import re
import subprocess
import struct
import threading
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import build_userdict_region
from check_talk_pack import build_talk_bundle
import local_bundles
import make_en_dict_region
import make_voice_record

DEFAULT_BUILDER = ""
ROOT = Path(__file__).resolve().parents[1]
# 手元の声の重み（幅 256 の pf の声。tools/local_bundles.py の VOICES）の置き場。model-builder が無くても、ここにある声は一覧に出る（DLS-278・DLS-279）。
LOCAL_WEIGHTS_DIR = local_bundles.WEIGHTS_DIR
LOCAL_EN_DIR = local_bundles.EN_WEIGHTS_DIR      # 手元の英語の声（語彙 85。DLS-306）。組の英語の dict 区画は EN_FRONT_DIR の 2 本から作って配る
EN_FRONT_DIR = ROOT / "firmware/data/sanotts/en"
# 組のユーザー辞書（userdict_v5_20261129d.bin / .json。両声で同じ 1 組。docs/tts-r256-port.md §2）と固定の 5 語（userdict_region.bin）の置き場。重みとは別のディレクトリ（既存のファイルを参照する）。
LOCAL_USERDICT_DIR = ROOT / "firmware/data/sanotts/v5"
USERDICT_FILE = "userdict_region.bin"   # 固定の 5 語の領域イメージ（64 KB）。区画表の移行の一式（/api/userdict.bin）だけが使う
USERDICT_NAME = "userdict.bin"   # model-builder の bundle の中のユーザー辞書（SUD1 のヘッダの無い K1D1 の blob）
LOCAL_USERDICT_BLOB = "userdict_v5_20261129d.bin"    # 手元の声（pf）に組で付けるユーザー辞書（nonkiTTS 公開版 v5-20261130-01 のもの。SUD1 のヘッダの無い K1D1 の blob。DLS-237・DLS-247）
LOCAL_USERDICT_INFO = "userdict_v5_20261129d.json"   # その記録。userBinSha256・bytes は blob のもの、dictSha256 は blob が組にしている本辞書の SHA-256
MAX_BLOB_BYTES = 16 * 1024 * 1024
# DLS-308: ディスクの写し（flags/）の形の版。read_flags が読む項目を増やしたら 1 つ上げる（上げると、次の一覧で全部の bundle を 1 回取り直す）。
# 1 = englishFront を読む版（DLS-306）。2 = userdicts を読む版。
FLAGS_FORMAT = 2
TALK_DIR = ROOT / "firmware/data/talk"
MODEL_KEYS = ("SAAN_DEC_HEAD", "SAAN_G_EXCITE", "SAAN_PHRASE_RULE_SBV2", "SAAN_TAIL_PAUSE", "SAAN_INT8_ACT")
RENAMED_PREFIX = "NONKI_"   # nonkiTTS-dev の model-builder の bundle は同じフラグを NONKI_ の名前で書く（値は同じ）


def saan_names(model):
    """bundle の model フラグを、このファームの名前（SAAN_）にそろえる。nonkiTTS-dev の bundle の NONKI_X は SAAN_X と読む（両方あれば SAAN_ を採る）。
    nonkiTTS-dev は SBV2 を切り離して PHRASE_RULE_SBV2 を書かなくなったので、NONKI_ の bundle にそれが無ければ v5 の値 0 とみなす
    （v5 の ids は句の規則なしで作る。firmware/cmake/check_voice_flags.py の語彙 58 行以上 = 0）。それ以外はそのまま返す。"""
    if not isinstance(model, dict) or not any(isinstance(k, str) and k.startswith(RENAMED_PREFIX) for k in model):
        return model
    out = {"SAAN_" + k[len(RENAMED_PREFIX):]: v for k, v in model.items() if isinstance(k, str) and k.startswith(RENAMED_PREFIX)}
    out.update({k: v for k, v in model.items() if not (isinstance(k, str) and k.startswith(RENAMED_PREFIX))})
    out.setdefault("SAAN_PHRASE_RULE_SBV2", "0")
    return out
RUN_ID = re.compile(r"[A-Za-z0-9_-][A-Za-z0-9_.-]{0,159}\Z")
SHA256 = re.compile(r"[0-9a-fA-F]{64}\Z")


class BuilderError(Exception):
    """画面に表示できる中継エラー。"""


NUMBER = re.compile(r"[+-]?\d+(\.\d+)?([eE][+-]?\d+)?\Z")


def number(value):
    """数値または数値の文字列（loHz / hiHz は文字列で来る）を float にする。それ以外は None。"""
    if type(value) in (int, float):
        return float(value)
    if isinstance(value, str) and NUMBER.fullmatch(value.strip()):
        return float(value)
    return None


def read_voice(flags):
    """声ごとの値（f0Shape、voice.vnoise、voice.sing、voice.f0Sd）を画面に通す。判定（励起つきで vnoise 無しの拒否など）は画面側で行う。
    voice.sing（DLS-291）は任意。あれば、声の記録の NKVS に入れる 6 値（vSlope・vIcpt・posHold・vibrato・level・key）だけを検査して sing で通す（keyAuto・keyByEar・measure は通さない）。
    voice.f0Sd があれば、NKVF に入れる float32 の値を f0Sd で通す。
    値が不正な一式は一覧から外す。旧い flags の写しは、一覧の「キャッシュを消して取り直す」で作り直せる。"""
    out = {}
    shape = flags.get("f0Shape")
    if shape is not None:
        if not isinstance(shape, dict):
            raise BuilderError("bundle の f0Shape が不正です")
        values = {key: number(shape.get(key)) for key in ("k", "centerHz", "loHz", "hiHz")}
        values["tauMs"] = 75.0 if shape.get("tauMs") is None else number(shape.get("tauMs"))
        if any(value is None or value != value for value in values.values()):
            raise BuilderError("bundle の f0Shape の数値が不正です")
        out["f0Shape"] = values
    voice = flags.get("voice")
    if isinstance(voice, dict) and voice.get("vnoise") is not None:
        vnoise = number(voice["vnoise"])
        if vnoise is None or not 0 < vnoise <= 1:
            raise BuilderError("bundle の voice.vnoise が不正です")
        out["vnoise"] = vnoise   # 一覧の run では "voice" は声の名前なので、build-flags の voice.vnoise は vnoise で通す
    if isinstance(voice, dict) and voice.get("sing") is not None:
        try:
            out["sing"] = make_voice_record.sing_values(voice["sing"])   # 同じく、build-flags の voice.sing は sing で通す
        except ValueError as error:
            raise BuilderError("bundle の voice.sing が不正です（" + str(error) + "）") from error
    if isinstance(voice, dict) and voice.get("f0Sd") is not None:
        try:
            out["f0Sd"] = make_voice_record.f0sd_value(voice["f0Sd"])
        except ValueError as error:
            raise BuilderError("bundle の voice.f0Sd が不正です（" + str(error) + "）") from error
    return out


MEMO_MAX = 2000


def read_memo(flags):
    """build-flags.json の memo（model-builder のモデルのコメント。DLS-397）。{"text", "updatedAt", "model"} か None（無い・形が違う）。
    メモは読むだけの付記なので、形が違っても重みの一覧は落とさない（メモなしとして扱う）。"""
    memo = flags.get("memo")
    if not isinstance(memo, dict) or not isinstance(memo.get("text"), str) or not memo["text"].strip():
        return None
    updated = number(memo.get("updatedAt"))
    return {"text": memo["text"].strip()[:MEMO_MAX], "updatedAt": updated if updated is not None and math.isfinite(updated) else None,
            "model": memo["model"] if isinstance(memo.get("model"), str) else None}


def userdict_record(value):
    """build-flags.json の userdict 項（と、一覧の写しの userdict）から {sha256, bytes, dictSha256} を読む。形が不正なら None。
    sha256・bytes は bundle の userdict.bin（ヘッダの無い blob）のもの、dictSha256 はその blob が組にしている本辞書の SHA-256。"""
    if not isinstance(value, dict):
        return None
    sha, size, dictionary = value.get("sha256"), value.get("bytes"), value.get("dictSha256")
    if (not isinstance(sha, str) or not SHA256.fullmatch(sha) or type(size) is not int or not 0 < size <= MAX_BLOB_BYTES
            or not isinstance(dictionary, str) or not SHA256.fullmatch(dictionary)):
        return None
    return {"sha256": sha.lower(), "bytes": size, "dictSha256": dictionary.lower()}


def read_userdict(flags, archive, names):
    """build-flags.json の userdict 項と、bundle の userdict.bin の組を読む。項も userdict.bin も無い bundle（v2 系など）は None（モデルだけ）。
    片方だけ・同名が複数・項の形が不正・大きさ違いは BuilderError で、重みや声の値の不正と同じく、その run を一覧から外して理由を warnings に出す
    （黙ってユーザー辞書なしにすると、利用者が組のつもりでモデルだけを書いてしまう）。中身の SHA-256 は、配るとき（ModelBuilder.userdict）に照らす。"""
    entry, count = flags.get("userdict"), names.count(USERDICT_NAME)
    if entry is None:
        if count:
            raise BuilderError("bundle に userdict.bin がありますが、build-flags.json に userdict の項がありません")
        return None
    if count != 1:
        raise BuilderError("build-flags.json に userdict の項がありますが、bundle に userdict.bin が１つありません" if count == 0
                           else "bundle に userdict.bin が複数あります")
    record = userdict_record(entry)
    if record is None:
        raise BuilderError("bundle の build-flags.json の userdict（sha256・bytes・dictSha256）が不正です")
    if archive.getinfo(USERDICT_NAME).file_size != record["bytes"]:
        raise BuilderError("bundle の userdict.bin の大きさと build-flags.json の userdict.bytes が一致しません")
    return record


def userdict_variants(flags, default, archive=None):
    """喋り方の一覧を検査する。bundle を読むときは ZIP 内の名前と大きさも照らす。"""
    if "userdicts" not in flags:
        return None
    rows = flags["userdicts"]
    if not isinstance(rows, list) or not rows:
        raise BuilderError("build-flags.json の userdicts が空または不正です")
    variants, ids = [], set()
    names = archive.namelist() if archive is not None else None
    for index, row in enumerate(rows):
        record = userdict_record(row)
        if record is None:
            raise BuilderError(f"userdicts[{index}] の sha256・bytes・dictSha256 が不正です")
        way, name, file = row.get("id"), row.get("name"), row.get("file")
        if (not isinstance(way, str) or not build_userdict_region.DIALECT_ID.fullmatch(way)
                or way in ids or not isinstance(name, str) or not 1 <= len(name) <= 120
                or not isinstance(file, str) or not file or file.endswith("/")
                or type(row.get("default")) is not bool or type(row.get("pitch")) is not bool):
            raise BuilderError(f"userdicts[{index}] の id・name・file・default・pitch が不正です")
        if names is not None and (names.count(file) != 1 or archive.getinfo(file).file_size != record["bytes"]):
            raise BuilderError(f"userdicts[{index}] の file が bundle に１つないか、大きさが一致しません")
        ids.add(way)
        variants.append({**record, "id": way, "name": name, "file": file, "default": row["default"], "pitch": row["pitch"]})
    defaults = [row for row in variants if row["default"]]
    if len(defaults) != 1 or defaults[0]["file"] != USERDICT_NAME or userdict_record(defaults[0]) != default:
        raise BuilderError("userdicts の default は userdict と同じものが１つ必要です")
    return variants


def userdict_matches(blob, record):
    return len(blob) == record["bytes"] and hashlib.sha256(blob).hexdigest() == record["sha256"]


def userdict_blob(bundle, record):
    """bundle（zip）の userdict.bin を取り出し、build-flags.json の userdict（一覧に載せた記録）の大きさ・SHA-256 と照らす。合わなければ配らない。"""
    file = record.get("file", USERDICT_NAME)
    try:
        with zipfile.ZipFile(io.BytesIO(bundle)) as archive:
            if archive.namelist().count(file) != 1:
                raise BuilderError(f"bundle に {file} が１つありません。一覧を更新してください")
            if archive.getinfo(file).file_size != record["bytes"]:   # 展開する前に大きさを見る
                raise BuilderError(f"bundle の {file} の大きさが build-flags.json の userdict.bytes と違います。一覧を更新してください")
            blob = archive.read(file)
    except (ValueError, KeyError, TypeError, AttributeError, EOFError, zlib.error,
            zipfile.BadZipFile, RuntimeError, NotImplementedError) as error:
        raise BuilderError(f"bundle の {file} を読めません") from error
    if not userdict_matches(blob, record):
        raise BuilderError("取得したユーザー辞書が build-flags.json の userdict の大きさ・SHA-256 と一致しません。一覧を更新してください")
    return blob


def read_english_front(flags):
    """build-flags.json の englishFront（英語の声の組の辞書と G2P。DLS-306）。無ければ None、形が不正なら BuilderError。"""
    front = flags.get("englishFront")
    if front is None:
        return None
    out = {}
    for key, magic in (("dict", "END1"), ("g2p", "EG2P")):
        item = front.get(key) if isinstance(front, dict) else None
        sha, size = (item or {}).get("sha256"), (item or {}).get("bytes")
        if not isinstance(sha, str) or not SHA256.fullmatch(sha) or type(size) is not int or size <= 0:
            raise BuilderError(f"bundle の englishFront.{key} が不正です")
        out[key] = {"file": item.get("file") if isinstance(item.get("file"), str) else None, "magic": magic, "sha256": sha.lower(), "bytes": size}
    return out


def read_flags(bundle):
    """巨大な展開や同名ファイルを拒否し、一覧に必要なメタデータだけを読む。
    userdict は、bundle にユーザー辞書があれば {sha256, bytes, dictSha256}、無ければ None（鍵は必ず持つ。userdict を読む前に作られた旧い写しの flags と見分けるため）。"""
    try:
        with zipfile.ZipFile(io.BytesIO(bundle)) as archive:
            names = archive.namelist()
            if names.count("build-flags.json") != 1 or names.count("model-int8.bin") != 1:
                raise BuilderError("bundle に重みと build-flags.json が１つずつ必要です")
            info = archive.getinfo("build-flags.json")
            if info.file_size > 65536:
                raise BuilderError("build-flags.json が大きすぎます")
            flags = json.loads(archive.read(info))
            size = flags.get("blobBytes")
            sha = flags.get("blobSha256")
            model = saan_names(flags.get("model"))
            if type(size) is not int or not 0 < size <= MAX_BLOB_BYTES:
                raise BuilderError("bundle の blobBytes が不正です")
            if not isinstance(sha, str) or not SHA256.fullmatch(sha):
                raise BuilderError("bundle の blobSha256 が不正です")
            if not isinstance(model, dict) or any(
                not re.fullmatch(r"\d+", str(model.get(key, ""))) for key in MODEL_KEYS
            ):
                raise BuilderError("bundle の model フラグが不足または不正です")
            if archive.getinfo("model-int8.bin").file_size != size:
                raise BuilderError("bundle の重みの大きさと blobBytes が一致しません")
            userdict = read_userdict(flags, archive, names)
            variants = userdict_variants(flags, userdict, archive)
            memo = read_memo(flags)
            # 出力頭の幅は、bundle の申告（SAAN_DEC_HEAD）でなく、重みの表の実テンソルで測る（表だけを読む。重み全体は展開しない）。測った結果（測れなかった理由も）は写しに残し、
            # 書けるかどうかの判定（dec_head_flags_problem）は一覧を作るたびにかける（256 でない bundle を、一覧を作るたびに取り直さない）。
            with archive.open("model-int8.bin") as member:
                measured = local_bundles.read_dec_head(member, size)
            front = read_english_front(flags)
            return {"blobBytes": size, "blobSha256": sha.lower(),
                    "model": {key: str(int(model[key])) for key in MODEL_KEYS}, "userdict": userdict,
                    **({"userdicts": variants} if variants else {}),
                    **({"englishFront": front} if front else {}),
                    "decHead": {"width": measured["width"], "problem": measured["problem"]},
                    **read_voice(flags), **({"memo": memo} if memo else {})}
    except (ValueError, KeyError, TypeError, AttributeError, EOFError, zlib.error,
            zipfile.BadZipFile, RuntimeError, NotImplementedError) as error:
        raise BuilderError("bundle の build-flags.json を読めません") from error


def dec_head_record(value):
    """写しの flags の decHead（{width, problem}）の形。width は int か None、problem は文字列か None で、測れたとき（width が int）は problem が None、測れないときは problem が文字列。"""
    if not isinstance(value, dict) or set(value) != {"width", "problem"}:
        return False
    width, problem = value["width"], value["problem"]
    return (type(width) is int and problem is None) or (width is None and isinstance(problem, str) and bool(problem))


def dec_head_flags_problem(flags):
    """read_flags の戻り値（decHead と model.SAAN_DEC_HEAD）から、この run を一覧に出せない理由を返す。出せるなら None。
    順に: 測れない → bundle の申告と実測が違う → 256 でない（webui/model-flasher-core.js の checkDecHead と同じ）。"""
    record = flags["decHead"]
    return local_bundles.dec_head_problem({"width": record["width"], "problem": record["problem"]}, flags["model"]["SAAN_DEC_HEAD"])


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


class ModelBuilder:
    def __init__(self, base_url=DEFAULT_BUILDER, timeout=15, cache_dir=None):
        parsed = urllib.parse.urlsplit(base_url)
        if base_url and (parsed.scheme not in ("http", "https") or not parsed.netloc or parsed.query or parsed.fragment):
            raise ValueError("model-builder の場所は http または https の URL にしてください")
        self.base_url = base_url.rstrip("/")
        self.timeout = timeout
        self.cache_dir = Path(cache_dir).expanduser() if cache_dir is not None else None
        self.cache = {}
        self.lock = threading.Lock()

    def cache_read(self, path):
        if self.cache_dir is not None:
            try:
                return (self.cache_dir / path).read_bytes()
            except OSError:
                pass
        return None

    def cache_write(self, path, data):
        if self.cache_dir is None:
            return
        temporary = None
        try:
            target = self.cache_dir / path
            target.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as stream:
                temporary = stream.name
                stream.write(data)
            os.replace(temporary, target)
        except OSError:
            pass
        finally:
            if temporary is not None:
                try:
                    os.unlink(temporary)
                except OSError:
                    pass

    def cached_flags(self, path):
        data = self.cache_read(path)
        if data is None:
            return None
        try:
            flags = json.loads(data)
            # DLS-308: 形の版が今と違う写し（古い版の中継サーバが作った写し）は使わずに bundle から読み直す。鍵の有無では見分けられない
            # 項目（englishFront は日本語の声には無いのが正しい）があるため。版は写しにだけ書き、一覧（runs.json）には出さない。
            if not isinstance(flags, dict) or flags.pop("flagsFormat", None) != FLAGS_FORMAT:
                return None
            if (type(flags.get("blobBytes")) is not int
                    or not 0 < flags["blobBytes"] <= MAX_BLOB_BYTES
                    or not isinstance(flags.get("blobSha256"), str)
                    or not SHA256.fullmatch(flags["blobSha256"])
                    or not isinstance(flags.get("model"), dict)
                    or any(not re.fullmatch(r"\d+", str(flags["model"].get(key, ""))) for key in MODEL_KEYS)
                    # userdict の鍵が無い写し = ユーザー辞書を読む前に作った flags（キーは run・updatedAt・大きさなので、bundle にユーザー辞書が
                    # あっても気づけない）。形の崩れた userdict と同じく、使わずに bundle から取り直す。
                    or "userdict" not in flags
                    or (flags["userdict"] is not None and userdict_record(flags["userdict"]) != flags["userdict"])
                    # decHead の鍵が無い写し = 出力頭の幅を測る前に作った flags（DLS-278。キーは run・updatedAt・大きさなので、幅が 512 でも気づけない）。使わずに bundle から測り直す。
                    or "decHead" not in flags or not dec_head_record(flags["decHead"])):
                return None
            if userdict_variants(flags, flags["userdict"]) != flags.get("userdicts"):
                return None
            return flags
        except (ValueError, UnicodeError, BuilderError):
            return None

    def fetch(self, path, limit):
        if not self.base_url:
            raise BuilderError("model-builder の URL が未設定です（--builder で指定）")
        request = urllib.request.Request(self.base_url + "/" + path, headers={"Accept": "*/*"}, method="GET")
        try:
            with urllib.request.build_opener(NoRedirect()).open(request, timeout=self.timeout) as response:
                data = response.read(limit + 1)
        except urllib.error.HTTPError as error:
            if 300 <= error.code < 400:
                raise BuilderError("model-builder がリダイレクトを返しました") from error
            raise BuilderError("model-builder に届きません。起動状態と接続先を確認してください（" + self.base_url + "）") from error
        except (urllib.error.URLError, TimeoutError, OSError, http.client.HTTPException) as error:
            raise BuilderError("model-builder に届きません。起動状態と接続先を確認してください（" + self.base_url + "）") from error
        if len(data) > limit:
            raise BuilderError("model-builder の応答が大きすぎます")
        return data

    def runs(self, refresh=False):
        """一覧に出す run と、その flags（bundle の build-flags.json から読んだもの）。
        refresh=True のときは、メモリの写しもディスクの写し（flags/）も使わず、bundle を取り直して読み、ディスクの写しを上書きする
        （read_voice が voice.vnoise を読むようになる前に作られた旧い flags は、キー〔run・updatedAt・大きさ〕が変わらないので、
        これでしか作り直せない）。重みの写し（weights/）は読むたびに大きさと SHA-256 を確かめているので、ここでは触らない。"""
        try:
            catalog = json.loads(self.fetch("api/models", 4 * 1024 * 1024))
            models = {str(model["id"]): model for model in catalog.get("models", [])}
            source_runs = catalog["v2Runs"]
            if not isinstance(source_runs, list):
                raise ValueError()
        except (ValueError, KeyError, TypeError, AttributeError) as error:
            raise BuilderError("model-builder の一覧を読めません") from error
        runs, warnings = [], []
        for run in source_runs:
            if not isinstance(run, dict) or not run.get("complete") or run.get("failed"):
                continue
            identifier = run.get("run", "")
            blob = run.get("model")
            if not isinstance(identifier, str) or not RUN_ID.fullmatch(identifier):
                continue
            if not isinstance(blob, dict) or not isinstance(blob.get("bytes"), (int, float)) or blob["bytes"] <= 0:
                continue
            key = (self.base_url, identifier, run.get("updatedAt", ""), blob["bytes"])
            # メモ（モデルのコメント）は run の updatedAt に出ない。一覧の models の note の本文の SHA-256 と noteRev（変えるたびに +1。消したときも増える）を
            # 鍵に足し、メモを変えたら取り直す。本文だけだと A → B → A で最初の A の写し（古い memo.updatedAt）に戻り、秒単位の時刻だと同じ秒の 2 回の変更を区別できない。
            # メモが無く noteRev も無い（0・無し）旧いモデルの鍵は従来のまま（ディスクの写しを捨てない）。
            owner = models.get(str(run.get("modelId")), {})
            note, rev = owner.get("note"), owner.get("noteRev")
            note = note.strip() if isinstance(note, str) else ""
            rev = rev if type(rev) is int and rev > 0 else 0
            if note or rev:
                key += (hashlib.sha256(note.encode()).hexdigest()[:16] if note else "", rev)
            if isinstance(run.get("userdictRev"), str):
                key += (run["userdictRev"],)
            flags_path = "flags/" + hashlib.sha256(json.dumps(key, ensure_ascii=False).encode()).hexdigest() + ".json"
            with self.lock:
                flags = None if refresh else self.cache.get(key)
            try:
                if flags is None and not refresh:
                    flags = self.cached_flags(flags_path)
                fetched = flags is None
                if fetched:
                    flags = read_flags(self.fetch("api/models/runs/" + identifier + "/model-bundle.zip", MAX_BLOB_BYTES + 1024 * 1024))
                # 大きさが一覧と合うことを確かめてから写しを更新する（取り直しで合わない bundle が来ても、前の良い写しを残す）。
                if flags["blobBytes"] != blob["bytes"]:
                    raise BuilderError("一覧と bundle の重みの大きさが一致しません")
                if fetched:
                    self.cache_write(flags_path, json.dumps({**flags, "flagsFormat": FLAGS_FORMAT}).encode())
                with self.lock:
                    # 同じ run の更新前のキャッシュを残さない。
                    self.cache = {k: v for k, v in self.cache.items() if k[1] != identifier}
                    self.cache[key] = flags
                # 書けるのは出力頭の幅 256 の声だけ（DLS-278）。測れない・bundle の申告と違う・256 でない run は、一覧に出さず理由を出す
                # （測った結果は上で写しに残してあるので、次の一覧でも同じ理由で外し、bundle を取り直さない。画面も選んだ重みを同じ検査で断る）。
                problem = dec_head_flags_problem(flags)
                if problem:
                    raise BuilderError(problem)
            except BuilderError as error:
                warnings.append(identifier + "：" + str(error))
                continue
            model = models.get(str(run.get("modelId")), {})
            entry = {"run": identifier, "voice": model.get("label") or model.get("name") or run.get("modelId") or "名前なし",
                     "label": run.get("label") or identifier, "updatedAt": run.get("updatedAt"),
                     **{key: value for key, value in flags.items() if key not in ("decHead", "userdicts")},     # decHead（測った幅の記録）は一覧に載せない（書けるものだけを載せる）
                     "downloadUrl": "/api/runs/" + identifier + "/model-int8.bin"}
            # bundle にユーザー辞書があれば、声のモデルと組で書けるように記録（sha256・bytes・dictSha256）と配る URL を載せる。無い run には鍵を付けない
            # （写しの flags は userdict: None を持つ）。
            if flags.get("userdict") and not flags.get("englishFront"):   # 英語の声には付けない（端末がユーザー辞書を開かない。DLS-316）
                entry["userdict"] = {**flags["userdict"], "url": "/api/runs/" + identifier + "/userdict.bin"}
                if flags.get("userdicts"):
                    entry["userdicts"] = [{**row, "url": f"/api/runs/{identifier}/userdict-{row['id']}.bin"}
                                          for row in flags["userdicts"]]
            else:
                entry.pop("userdict", None)
            # 英語の声（englishFront を持つ bundle）には、組の英語の dict 区画を付ける（中継サーバの firmware/data/sanotts/en の 2 本が組と同じときだけ。DLS-306）
            if flags.get("englishFront"):
                try:
                    entry["enDict"] = {**en_dict_record(en_dict_region(flags["englishFront"])), "url": "/api/runs/" + identifier + "/dict.bin"}
                except BuilderError as error:
                    warnings.append(identifier + "：" + str(error))
                    continue
            runs.append(entry)
        # updatedAt は Unix 秒。文字列比較では 9 と 10 の順序が逆になる。
        def timestamp(run):
            value = number(run.get("updatedAt"))
            return value if value is not None and math.isfinite(value) else float("-inf")
        runs.sort(key=timestamp, reverse=True)
        return {"runs": runs, "warnings": warnings}

    def en_dict(self, identifier):
        """英語の声の run の組の dict 区画のイメージ（一覧の enDict が指すもの）。英語の声でなければ BuilderError。"""
        if not RUN_ID.fullmatch(identifier):
            raise BuilderError("run の名前が不正です")
        selected = next((run for run in self.runs()["runs"] if run["run"] == identifier), None)
        if selected is None or not selected.get("englishFront"):
            raise BuilderError("この run には組の英語の辞書がありません。一覧を更新してください")
        return en_dict_region(selected["englishFront"])

    def model(self, identifier):
        if not RUN_ID.fullmatch(identifier):
            raise BuilderError("run の名前が不正です")
        selected = next((run for run in self.runs()["runs"] if run["run"] == identifier), None)
        if selected is None:
            raise BuilderError("この run には書き込める重みがありません。一覧を更新してください")
        weights_path = "weights/" + selected["blobSha256"] + ".bin"
        data = self.cache_read(weights_path)
        if data is not None:
            if len(data) == selected["blobBytes"] and hashlib.sha256(data).hexdigest() == selected["blobSha256"]:
                problem = local_bundles.dec_head_problem(local_bundles.weights_dec_head(data), selected["model"]["SAAN_DEC_HEAD"])
                if problem:
                    raise BuilderError(problem)
                return data
            try:
                (self.cache_dir / weights_path).unlink()
            except OSError:
                pass
        data = self.fetch("api/models/runs/" + identifier + "/model-int8.bin", MAX_BLOB_BYTES)
        if len(data) != selected["blobBytes"] or hashlib.sha256(data).hexdigest() != selected["blobSha256"]:
            raise BuilderError("取得した重みが bundle の大きさ・SHA-256 と一致しません。一覧を更新してください")
        # 配る重みそのものも、実テンソルの幅が 256 で bundle の申告と同じことを確かめてから配る（一覧は bundle の中の重みを測ったもの。ここは実際に配るバイト列。DLS-278）
        problem = local_bundles.dec_head_problem(local_bundles.weights_dec_head(data), selected["model"]["SAAN_DEC_HEAD"])
        if problem:
            raise BuilderError(problem)
        self.cache_write(weights_path, data)
        return data

    def userdict(self, identifier, dialect_id=None):
        """run の bundle のユーザー辞書を、書き込み画面が受ける領域イメージ（SUD1 のヘッダ 64 B + K1D1 の blob。0xFF の詰めなし）にして返す。
        ヘッダは tools/build_userdict_region.py の region_image で付ける（実装を 1 本にする）。重みと同じく、取った blob を build-flags.json の
        大きさ・SHA-256 と照らし、合わなければ配らない。model-builder には userdict.bin だけの取り口が無いので bundle（zip）を取る。
        blob の写し（userdict/<SHA-256>.bin。ヘッダは付けない）は、読むたびに大きさと SHA-256 を確かめる。"""
        if not RUN_ID.fullmatch(identifier):
            raise BuilderError("run の名前が不正です")
        selected = next((run for run in self.runs()["runs"] if run["run"] == identifier), None)
        if selected is None:
            raise BuilderError("この run には書き込める重みがありません。一覧を更新してください")
        record = selected.get("userdict")
        variants = selected.get("userdicts", [])
        if dialect_id is not None:
            record = next((row for row in variants if row["id"] == dialect_id), None)
            if record is None:
                raise BuilderError("指定された喋り方のユーザー辞書がありません")
        elif variants:
            record = next(row for row in variants if row["default"])
        if not record:
            raise BuilderError("この run の bundle にはユーザー辞書がありません")
        path = "userdict/" + record["sha256"] + ".bin"
        blob = self.cache_read(path)
        if blob is not None and not userdict_matches(blob, record):
            try:
                (self.cache_dir / path).unlink()
            except OSError:
                pass
            blob = None
        if blob is None:
            blob = userdict_blob(self.fetch("api/models/runs/" + identifier + "/model-bundle.zip", MAX_BLOB_BYTES + 1024 * 1024), record)
            self.cache_write(path, blob)
        try:
            return build_userdict_region.region_image(blob, dialect_id=record.get("id"))
        except ValueError as error:
            raise BuilderError("bundle の userdict.bin をユーザー辞書の領域イメージにできません：" + str(error)) from error


STATIC_FILES = {
    "/settings.html": ("settings.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/record.html": ("record.html", "text/html; charset=utf-8"),
    "/favicon.ico": ("favicon.ico", "image/x-icon"),
    "/icon-32.png": ("icon-32.png", "image/png"),
    "/icon-180.png": ("icon-180.png", "image/png"),
    "/icon-192.png": ("icon-192.png", "image/png"),
    "/nonki-face.svg": ("nonki-face.svg", "image/svg+xml"),
    "/monitor": ("serial-monitor.html", "text/html; charset=utf-8"),
    "/serial-monitor.js": ("serial-monitor.js", "text/javascript; charset=utf-8"),
    "/": ("model-flasher.html", "text/html; charset=utf-8"),
    "/model-flasher.html": ("model-flasher.html", "text/html; charset=utf-8"),
    "/model-flasher.css": ("model-flasher.css", "text/css; charset=utf-8"),
    "/model-flasher.js": ("model-flasher.js", "text/javascript; charset=utf-8"),
    "/model-flasher-mode.js": ("model-flasher-mode.js", "text/javascript; charset=utf-8"),
    "/model-flasher-core.js": ("model-flasher-core.js", "text/javascript; charset=utf-8"),
    "/model-flasher-serial.js": ("model-flasher-serial.js", "text/javascript; charset=utf-8"),
    "/model-flasher-usb.js": ("model-flasher-usb.js", "text/javascript; charset=utf-8"),
    "/page-version.js": ("page-version.js", "text/javascript; charset=utf-8"),
    "/i18n.js": ("i18n.js", "text/javascript; charset=utf-8"),
    "/i18n-en.js": ("i18n-en.js", "text/javascript; charset=utf-8"),
}


class FullPathError(ValueError):
    """一式の公開範囲外。"""


FULL_VOICE_DIR = "artifacts/tts-r256"     # 一式が firmware の外で指してよい置き場（幅 256 の声の重み。tools/local_bundles.py の WEIGHTS_DIR と同じ）


# 機種ごとの一式（DLS-326）。書き込みは 2 族（AtomS3R 系 = atoms3r、StackChan = stackchan）で決まる（DLS-280・DLS-299 原本 §3）。
# atoms3r は今までどおり /api/full.json・/api/app.*・/api/migration.json で、firmware/build（開発のビルド）があればそれを先に配り、無ければ firmware/prebuilt。
# stackchan は /api/board/stackchan/ の下の同じ名前で、firmware/prebuilt-stackchan だけを配る（開発のビルド build_stackchan は配らない。配るのは作り直して確かめた一式）。
# 機種を URL の道で分ける（?board= にしない）のは、公開サイトの書き出し（tools/export_static.py）が応答をファイルに置くので、問い合わせの文字列では分けられないから。
BOARD_DEFAULT = "atoms3r"
BOARD_SETS = {"atoms3r": ("firmware/build", "firmware/prebuilt"), "stackchan": (None, "firmware/prebuilt-stackchan")}
BOARD_LABELS = {"atoms3r": "AtomS3R 系（AtomS3R・EchoS3R）", "stackchan": "StackChan"}
BOARD_PATH = re.compile(r"/api/board/([a-z0-9]+)(/.*)\Z")
BOARD_SUBPATH = re.compile(r"/(full\.json|full/[A-Za-z0-9_-]+\.bin|app\.json|app\.bin|migration\.json|migration/[A-Za-z0-9_-]+\.bin)\Z")


class BoardSetError(BuilderError):
    """その機種のビルド済みの一式が無い（firmware/prebuilt-stackchan を作っていない）。"""


def board_base(board):
    """機種の一式の URL の頭。atoms3r は今までどおり /api（前の画面・試験・公開サイトの道を変えない）。"""
    return "/api" if board == BOARD_DEFAULT else "/api/board/" + board


def board_dir(board):
    """機種の一式のディレクトリ（flasher_args.json のあるところ）。開発のビルドがあればそれ、無ければビルド済みの一式。どちらも無ければ BoardSetError。"""
    build, prebuilt = BOARD_SETS[board]
    for name in (build, prebuilt):
        if name and (ROOT / name / "flasher_args.json").is_file():
            return (ROOT / name).resolve()
    raise BoardSetError(f"{BOARD_LABELS[board]} のビルド済みの一式（{prebuilt}）がありません。"
                        + ("" if board == BOARD_DEFAULT else
                           f"idf.py -B build_{board} … build の後に tools/make_prebuilt.py --build firmware/build_{board} --out {prebuilt} で作ってください"))


def boards_listing():
    """/api/boards.json: 機種ごとの一式の入口。書き込み画面は、つないだ端末の機種（フラッシュの大きさ、読めなければ残っているアプリの目印）でここから選ぶ。
    一式の無い機種は problem を付けて出す（公開サイトの書き出しは problem の付いた項をたどらない）。"""
    boards = {}
    for board in BOARD_SETS:
        base = board_base(board)
        entry = {"label": BOARD_LABELS[board], "full": base + "/full.json", "app": base + "/app.json",
                 "appBin": base + "/app.bin", "migration": base + "/migration.json"}
        try:
            board_dir(board)
        except BoardSetError as error:
            entry = {"label": BOARD_LABELS[board], "problem": str(error)}
        boards[board] = entry
    return {"default": BOARD_DEFAULT, "boards": boards}


class FullImageError(BuilderError):
    """一式のファイルが、同じ一式の区画表の書く先の区画に収まらない（書くと後ろの区画を壊す）・区画表が読めない。"""


FLASH_SECTOR = 4096
PARTITION_TABLE_ADDRESS = 0x8000
PARTITION_TABLE_BYTES = 0xC00
PARTITION_ROW = struct.Struct("<2sBBII16sI")        # 0xAA50・type・subtype・offset・size・name（16 B）・flags = 32 B


def parse_partition_table(data):
    """ESP-IDF の partition-table.bin（32 B の行 + MD5 の行 + 0xFF 詰め。0xC00 B）の行 [{name, address, size, type, subtype, flags}]。読めなければ ValueError（理由つき）。
    webui/model-flasher-serial.js の parsePartitionRows と同じ規則: MD5 の行・位置と大きさが 4 KB の倍数・名前の重複なし・重ならない・終端の後ろは 0xFF。"""
    data = bytes(data)
    if len(data) != PARTITION_TABLE_BYTES:
        raise ValueError("パーティション表の大きさが不正です")
    rows, ended, checked = [], False, False
    for offset in range(0, len(data), PARTITION_ROW.size):
        row = data[offset:offset + PARTITION_ROW.size]
        if row == b"\xff" * PARTITION_ROW.size:
            if data[offset:] != b"\xff" * (len(data) - offset):
                raise ValueError("表の終端が不正です")
            ended = True
            break
        if row[:2] == b"\xeb\xeb" and not checked and rows and row[2:16] == b"\xff" * 14:
            if row[16:] != hashlib.md5(data[:offset]).digest():
                raise ValueError("パーティション表の MD5 が一致しません")
            checked = True
            continue
        magic, kind, subtype, address, size, label, flags = PARTITION_ROW.unpack(row)
        if magic != b"\xaa\x50" or checked:
            raise ValueError("パーティション表が壊れています")
        name = label.split(b"\0", 1)[0].decode("utf-8", "replace")
        if (not size or address < 0x9000 or address % FLASH_SECTOR or size % FLASH_SECTOR or address + size > 1 << 32
                or any(part["name"] == name or address < part["address"] + part["size"] and part["address"] < address + size for part in rows)):
            raise ValueError("パーティションの位置・大きさ・名前が不正です")
        rows.append({"name": name, "address": address, "size": size, "type": kind, "subtype": subtype, "flags": flags})
    if not ended:
        raise ValueError("パーティション表の終端がありません")
    return rows


# 一式のファイルの名前 → 書く先の区画の名前（full_image の名前は flasher_args.json の key。書かれていない名前は、番地を含む区画だけを見る）。
# 配布する一式の名前と区画。model_record は model の最後のセクタに書く。
FULL_OWNER = {"app": "factory", "model": "model", "model_record": "model", "dict": "dict", "stt32w": "stt32w", "userdict": "userdict", "font": "font"}


def full_image_problem(files):
    """一式の各ファイル（full_image の files。name・address・path）が、同じ一式の区画表（0x8000 のファイル）の、書く先の区画に収まるか。収まらなければ理由、収まれば None。
    一式は端末の今の表でなく、一式の区画表（書き込みの後の表）で書く。区画の大きさを超える中身は、後ろの区画の先頭を上書きして壊す。例: firmware/build に古いビルド
    （DLS-247 の世代の区画表とアプリ）が残り、同じ場所の重み（data/stt32/sing/weights_partition.bin）だけが WKH3 になると、stt32w（0x602000 から 0x193000 = 1,650,688 B）に
    1,651,008 B が 320 B はみ出し、0x795000 のユーザー辞書の先頭を壊す（一式にユーザー辞書は無いので、ファイルどうしの重なりでは見つからない）。
    見るのは: ブートローダー（0x0）は 0x8000 の手前まで・区画表は 1 セクタ・ほかは、先頭の番地を含む区画があり、末尾がその区画の末尾を超えない
    （モデルの重み model は、区画の最後のセクタ = model_record の置き場を侵さない）・名前が指す区画（FULL_OWNER）に書かれる・ファイルどうしが重ならない。
    ブラウザの書き込み（webui/model-flasher-serial.js の fullImageProblem）が、書く前に同じ検査をする（サーバが配る前と、ブラウザが書く前の両方で止める）。"""
    table = next((file for file in files if file["address"] == PARTITION_TABLE_ADDRESS), None)
    if table is None:
        return "一式に区画表（0x8000）がありません。書いた後の区画に収まるかを確かめられません"
    try:
        rows = parse_partition_table(table["path"].read_bytes())
    except ValueError as error:
        return "一式の区画表を読めません（" + str(error) + "）"
    sizes = {file["name"]: file["path"].stat().st_size for file in files}

    def number(value):
        return format(value, ",")

    def at(value):
        return hex(value)

    previous = None
    for file in sorted(files, key=lambda item: item["address"]):
        name, address, length = file["name"], file["address"], sizes[file["name"]]
        end = address + length
        if previous is not None and address < previous[1]:
            return f"{previous[0]} と {name} が重なっています（{at(address)} が {previous[0]} の末尾 {at(previous[1])} より手前です）"
        previous = (name, end)
        if address == PARTITION_TABLE_ADDRESS:
            if end > PARTITION_TABLE_ADDRESS + FLASH_SECTOR:
                return f"区画表（{number(length)} B）が 1 セクタ（{at(PARTITION_TABLE_ADDRESS)} から {number(FLASH_SECTOR)} B）に収まりません"
            continue
        if address == 0:
            if end > PARTITION_TABLE_ADDRESS:
                return f"{name}（{number(length)} B）が区画表の手前（{at(PARTITION_TABLE_ADDRESS)} まで）に収まりません"
            continue
        part = next((row for row in rows if row["address"] <= address < row["address"] + row["size"]), None)
        if part is None:
            return f"{name}（{at(address)} から {number(length)} B）は、一式の区画表のどの区画にも入りません"
        owner = FULL_OWNER.get(name)
        if owner and owner != part["name"]:
            return f"{name}（{at(address)}）は一式の区画表で {part['name']} の中にあり、{owner} ではありません。名前と番地が食い違う一式は書けません"
        part_end = part["address"] + part["size"]
        limit = part_end - (FLASH_SECTOR if name == "model" else 0)
        if end > limit:
            hit = [f"{row['name']}（{at(row['address'])}）" for row in rows if row is not part and row["address"] < end and row["address"] + row["size"] > part_end]
            return (f"{name}（{number(length)} B）が、一式の区画表の {part['name']}（{at(part['address'])} から {number(part['size'])} B"
                    + ("。最後の 4,096 B は記録の置き場" if name == "model" else "") + f"）に {number(end - limit)} B 収まりません。"
                    + (f"超えた分は {'・'.join(hit)}の先頭を上書きして壊します。" if hit else "")
                    + "一式の区画表と中身が合っていません（firmware/build に古いビルドが残っているかもしれません。ビルドし直すか firmware/build を消して、firmware/prebuilt の一式を使ってください）")
    return None


# アプリの先頭 4 KB にあるフラグの目印: NKFLAGS1<DEC_HEAD>,<G_EXCITE>,<PHRASE>,<TAIL>,<INT8> + NUL（firmware/CMakeLists.txt。書き込み画面の readAppFlags と同じ読み方）。
APP_FLAGS_MARK = re.compile(rb"NKFLAGS1(\d+),(\d+),(\d+),(\d+),(\d+)\x00")
FULL_APP_ADDRESS = 0x10000       # 一式のアプリ（factory の先頭。全世代で同じ。書き込み画面の runFull も 0x10000 を必要な番地とする）


def app_dec_head(app):
    """アプリのイメージの先頭 4 KB の目印（NKFLAGS1）から、出力頭の幅（SAAN_DEC_HEAD）を整数で読む。ちょうど 1 つあるときだけ返し、無い（目印の入る前のアプリ）・2 つ以上は None。"""
    found = APP_FLAGS_MARK.findall(bytes(app[:4096]))
    if len(found) != 1 or any(int(value) > 2 ** 53 - 1 for value in found[0]):      # 画面の readAppFlags と同じ（5 つの数が安全な整数でなければ読まない）
        return None
    return int(found[0][0])


def full_image_width_problem(files):
    """一式の（full_image の files。name・address・path）アプリと声の出力頭の幅（DLS-278）。一式は端末の今の中身に関係なく factory・model を書き直すので、書いた後の組 =
    一式のアプリ + 一式の声。一式の区画表（0x8000 のファイル）が指す factory の先頭のファイル（アプリ）の目印（NKFLAGS1）の幅と、model の先頭のファイル（声）の実テンソルの幅
    （decoder.hdown / hout）が、どちらも 256 で同じことを見る。声が無い・幅を測れない・256 でない・アプリに目印が無い・幅が違う一式は理由を返す（配らない）。
    ブラウザの書き込み（webui/model-flasher-serial.js の fullImageWidthProblem）が、書く前に同じ検査をする。問題なければ None。"""
    table = next((file for file in files if file["address"] == PARTITION_TABLE_ADDRESS), None)
    if table is None:
        return "一式に区画表（0x8000）がありません。アプリと声の出力頭の幅を確かめられません"
    try:
        rows = parse_partition_table(table["path"].read_bytes())
    except ValueError as error:
        return "一式の区画表を読めません（" + str(error) + "）"

    def head(name):
        row = next((row for row in rows if row["name"] == name), None)
        return next((file for file in files if row is not None and file["address"] == row["address"]), None)

    app, model = head("factory"), head("model")
    if app is None:
        return "一式に、区画表の factory の先頭に書くアプリがありません。アプリと声の出力頭の幅を確かめられないので書きません"
    if model is None:
        return f"一式に、区画表の model の先頭に書く声の重みがありません。幅 {local_bundles.DEC_HEAD_WRITABLE} の声が入っていると確かめられないので書きません"
    measured = local_bundles.weights_dec_head(model["path"].read_bytes())
    problem = local_bundles.dec_head_problem(measured)
    if problem:
        return f"一式の声（{model['name']}）：{problem}"
    with app["path"].open("rb") as stream:
        width = app_dec_head(stream.read(APP_SECTOR))
    return local_bundles.dec_head_pair_problem(
        width, measured["width"], f"一式のアプリ（{app['name']}）", f"一式の声（{model['name']}）",
        f"アプリは、幅 {local_bundles.DEC_HEAD_WRITABLE} の声と組の、目印 NKFLAGS1{local_bundles.DEC_HEAD_WRITABLE},… を持つビルドにしてください"
        "（firmware/build に古いビルドが残っているかもしれません。ビルドし直すか firmware/build を消して、firmware/prebuilt の一式を使ってください）")


def full_image(board=BOARD_DEFAULT):
    build = board_dir(board)
    config = json.loads((build / "flasher_args.json").read_text())
    settings = config["flash_settings"]
    names = {int(config[name]["offset"], 0): name for name in
             ("bootloader", "app", "partition-table", "model", "dict", "stt32w", "model_record", "font")
             if name in config}
    files, paths = [], {}
    for offset, filename in config["flash_files"].items():
        address = int(offset, 0)
        name = names.get(address, offset)
        if not re.fullmatch(r"[A-Za-z0-9_-]+", name):
            raise ValueError("不正なファイル名")
        # flash_files の ../data は IDF の正規出力。firmware の外は公開しない（例外は、既定の声の置き場 artifacts/tts-r256/。
        # 既定の NK_MODEL_BIN が ../artifacts/tts-r256/... を指すので、ビルドの一式（firmware/build）もビルド済みの一式（firmware/prebuilt）も ../../artifacts/tts-r256/... を指す。DLS-278・DLS-279）。
        path = (build / filename).resolve()
        if not any(path.is_relative_to(base) for base in (build.parent, (ROOT / FULL_VOICE_DIR).resolve())):
            raise FullPathError("不正なファイルパス")
        paths[name] = path
        files.append({"name": name, "address": address, "path": path})
    # 配る前に、各ファイルが一式の区画表の書く先の区画に収まるかを確かめる（収まらない一式は、書くと後ろの区画を壊す。ブラウザも書く前に同じ検査をする）
    problem = full_image_problem(files) or full_image_width_problem(files)      # アプリと声の出力頭の幅（256 で同じ）も、配る前に確かめる（DLS-278）
    if problem:
        raise FullImageError("書き込みの一式を配れません：" + problem)
    return settings, files, paths


class PrebuiltError(BuilderError):
    """firmware/prebuilt の一式が使えない（無い・build-info.json と実ファイルが合わない）。"""


LOCAL_USERDICT_VARIANTS = {
    "standard": (LOCAL_USERDICT_BLOB, LOCAL_USERDICT_INFO, "standard"),
    "man4-standard": ("userdict_man4_standard.bin", "userdict_man4_standard.json", "standard"),
    "kansai": ("userdict_kansai.bin", "userdict_kansai.json", "kansai"),
}


def local_userdict(reasons=None, *, variant=None):
    """手元の声に組で付けるユーザー辞書（LOCAL_USERDICT_DIR の userdict_v5_20261129d.bin と userdict_v5_20261129d.json）。
    {"record": {sha256, bytes, dictSha256}, "image": 領域イメージ} を返す。record は model-builder の bundle の userdict と同じ形（sha256・bytes は blob の、
    dictSha256 は blob が組にしている本辞書の SHA-256）で、一覧の run に url を足して載せる。image は tools/build_userdict_region.py の region_image(blob)
    （SUD1 のヘッダ 64 B + blob。0xFF の詰めなし。ヘッダを付ける実装は 1 本だけ）。
    どちらのファイルも無いのは普通（公開物に無い場合など）なので、None を返して理由は出さない。片方だけ・読めない・json と blob の SHA-256 や大きさが合わない・
    dictSha256 の形が不正・blob が K1D1 でないときは、None を返し、付けられない理由を reasons に足す（呼び出し側が警告・エラーにする）。"""
    blob_name, info_name, dialect = ((LOCAL_USERDICT_BLOB, LOCAL_USERDICT_INFO, None)
                                     if variant is None else LOCAL_USERDICT_VARIANTS[variant])
    blob_path, info_path = LOCAL_USERDICT_DIR / blob_name, LOCAL_USERDICT_DIR / info_name
    if not blob_path.exists() and not info_path.exists():
        return None

    def refuse(reason):
        if reasons is not None:
            reasons.append(reason)
        return None

    try:
        blob = blob_path.read_bytes()
        info = json.loads(info_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        return refuse(f"{blob_name}・{info_name} を読めません（{error}）")
    if not isinstance(info, dict):
        return refuse(f"{info_name} の形が不正です")
    digest, listed, pair = hashlib.sha256(blob).hexdigest(), info.get("userBinSha256"), info.get("dictSha256")
    if not isinstance(listed, str) or not SHA256.fullmatch(listed) or listed.lower() != digest:
        return refuse(f"{info_name} の userBinSha256 が {blob_name} の SHA-256 と違います")
    if type(info.get("bytes")) is not int or info["bytes"] != len(blob):
        return refuse(f"{info_name} の bytes が {blob_name} の大きさ（{len(blob):,} B）と違います")
    if not isinstance(pair, str) or not SHA256.fullmatch(pair):
        return refuse(f"{info_name} の dictSha256（組の本辞書の SHA-256）が不正です")
    if not 0 < len(blob) <= MAX_BLOB_BYTES:
        return refuse(f"{blob_name} の大きさ（{len(blob):,} B）が不正です")
    try:
        image = build_userdict_region.region_image(blob, dialect_id=dialect)
    except ValueError as error:
        return refuse(f"{blob_name}：{error}")
    return {"record": {"sha256": digest, "bytes": len(blob), "dictSha256": pair.lower()}, "image": image}


def local_runs(english=True):
    """手元の声の重みを /api/runs の run の形にする（model-builder の run と同じキー）。
    build-flags.json は tools/local_bundles.py が作るものと同じ（bundle_zip の中身と一致することを試験が確かめる）。
    手元の声には bundle が無いので、組のユーザー辞書（local_userdict）を、model-builder の bundle のユーザー辞書と同じ形（userdict = {sha256, bytes, dictSha256, url}）で載せる
    （画面は model-builder の run と同じ道で、声と組で選ぶ。付けられないときは付けずに理由を warnings に出す）。"""
    warnings = []
    runs = []
    voices = local_bundles.voices(LOCAL_WEIGHTS_DIR, warnings)
    if not english:                                                    # 日本語の声だけ（画面の試験が日本語の声の一覧で動かす。公開サイトも英語の声を出す、DLS-340）
        voices = [item for item in voices if "englishFront" not in item["flags"]]
    elif Path(LOCAL_EN_DIR) != Path(LOCAL_WEIGHTS_DIR):                  # 同じ置き場なら 1 度だけ探す（voices は日本語と英語の声の両方を探す）
        voices += local_bundles.voices(LOCAL_EN_DIR, warnings)
    reasons = []
    userdict = local_userdict(reasons) if voices else None            # 声が 1 つも無いときは、付ける先が無いので、ユーザー辞書の理由は出さない
    variants = {key: local_userdict(reasons, variant=key) for key in LOCAL_USERDICT_VARIANTS} if userdict else {}
    warnings.extend(reason + "。手元の声にユーザー辞書を付けません" for reason in reasons)
    for item in voices:
        flags = item["flags"]
        english = "englishFront" in flags
        label = f"{item['voice'].removesuffix('-en-r256')} (EN)" if english else "sanoTTS-jp v5（手元の重み）"
        run = {"run": item["id"], "voice": item["voice"], "label": label,
               "updatedAt": item["updatedAt"], "blobBytes": flags["blobBytes"], "blobSha256": flags["blobSha256"],
               "model": dict(flags["model"]), "source": "local",
               "downloadUrl": "/api/runs/" + item["id"] + "/model-int8.bin"}
        try:
            run.update(read_voice(flags))
        except BuilderError as error:
            warnings.append(f"{item['id']}：{error}")
            continue
        if english:
            # 英語の声には組の英語の dict 区画を付ける（ユーザー辞書は日本語の本辞書の組なので付けない）。作れなければ声を出さずに理由を出す
            try:
                run["englishFront"] = flags["englishFront"]
                record = en_dict_record(en_dict_region(flags["englishFront"]))
                run["enDict"] = {**record, "url": f"/api/dict-en/{record['sha256']}.bin"}
            except BuilderError as error:
                warnings.append(f"{item['id']}：{error}")
                continue
        elif userdict:
            standard_key = "man4-standard" if item["voice"] == "man4-v5-r256" and variants["man4-standard"] else "standard"
            standard = variants[standard_key]
            run["userdict"] = {**standard["record"], "url": f"/api/userdict/{standard_key}.bin"}
            if kansai := variants["kansai"]:
                run["userdicts"] = [
                    {**run["userdict"], "id": "standard", "name": "標準語", "default": True, "pitch": False},
                    {**kansai["record"], "url": "/api/userdict/kansai.bin",
                     "id": "kansai", "name": "関西弁", "default": False, "pitch": True},
                ]
        runs.append(run)
    return {"runs": runs, "warnings": warnings}


def local_find(identifier):
    """手元の声（日本語の置き場と英語の置き場）から run の名前で探す。無ければ None。"""
    if not identifier.startswith(local_bundles.RUN_PREFIX):
        return None
    return local_bundles.find(LOCAL_WEIGHTS_DIR, identifier) or local_bundles.find(LOCAL_EN_DIR, identifier)


def en_dict_region(front):
    """英語の声の組の dict 区画のイメージ（tools/make_en_dict_region.py の build。DLS-305・DLS-306）。
    EN_FRONT_DIR の辞書と G2P の大きさ・SHA-256 が、声の englishFront（学習の ids を作った 2 本）と同じときだけ作る。違えば BuilderError（別の版では別の音になる）。"""
    blobs = []
    for key, name in (("dict", "en_dict.bin"), ("g2p", "en_g2p.bin")):
        path = EN_FRONT_DIR / name
        try:
            data = path.read_bytes()
        except OSError as error:
            raise BuilderError(f"英語の{'辞書' if key == 'dict' else ' G2P'}（{path}）を読めません") from error
        want = front.get(key) or {}
        if len(data) != want.get("bytes") or hashlib.sha256(data).hexdigest() != want.get("sha256"):
            raise BuilderError(f"{path} の大きさ・SHA-256 が、英語の声の組（englishFront.{key}）と違います")
        blobs.append(data)
    try:
        return make_en_dict_region.build(*blobs)
    except ValueError as error:
        raise BuilderError("英語の dict 区画のイメージを作れません：" + str(error)) from error


def en_dict_record(image):
    return {"sha256": hashlib.sha256(image).hexdigest(), "bytes": len(image)}


def local_en_dict_region(identifier):
    """手元の英語の声に組で付ける dict 区画のイメージ。手元の声でなければ None。手元の声でも英語でなければ BuilderError。"""
    item = local_find(identifier)
    if item is None:
        return None
    front = item["flags"].get("englishFront")
    if not front:
        raise BuilderError("この声は英語の声ではありません（組の英語の辞書がありません）")
    return en_dict_region(front)


def local_model(identifier):
    """手元の声の重みを返す。無ければ None。読み直して SHA-256 を確かめる（一覧を作った後に差し替わった重みは配らない）。"""
    item = local_find(identifier)
    if item is None:
        return None
    data = item["path"].read_bytes()
    if len(data) != item["flags"]["blobBytes"] or hashlib.sha256(data).hexdigest() != item["flags"]["blobSha256"]:
        raise BuilderError("手元の重みが読み込み中に変わりました。一覧を更新してください")
    return data


def local_userdict_region(identifier):
    """手元の声に組で付けるユーザー辞書を、画面が受ける領域イメージ（SUD1 のヘッダ 64 B + blob）で返す。手元の声でなければ None（model-builder の run として扱う）。
    手元の声なのに組のユーザー辞書が無い・合わないときは BuilderError（一覧に載せなかったユーザー辞書は配らない）。読み直して照合するので、一覧を作った後に
    差し替わったものは、画面が一覧の記録（sha256・bytes）と違うと見て断る。"""
    item = local_find(identifier)
    if item is None:
        return None
    if "englishFront" in item["flags"]:
        raise BuilderError("英語の声にはユーザー辞書がありません")
    reasons = []
    userdict = (local_userdict(reasons, variant="man4-standard") if item["voice"] == "man4-v5-r256" else None)
    if userdict is None:
        userdict = local_userdict(reasons)
    if userdict is None:
        raise BuilderError("この声に組のユーザー辞書がありません" + ("（" + "。".join(reasons) + "）" if reasons else ""))
    return userdict["image"]


def prebuilt_migration(board=BOARD_DEFAULT):
    """旧い区画表の端末を新しい区画表へ移すための、区画表とアプリ（firmware/prebuilt のもの）を build-info.json と突き合わせて返す。
    build-info.json の大きさ・SHA-256 とファイルが合わなければ配らない（make_prebuilt.py で作り直す前の古い一式を書かせない）。"""
    prebuilt = (ROOT / BOARD_SETS[board][1]).resolve()
    try:
        config = json.loads((prebuilt / "flasher_args.json").read_text(encoding="utf-8"))
        info = json.loads((prebuilt / "build-info.json").read_text(encoding="utf-8"))
        records = {entry["name"]: entry for entry in info["files"]}
        files = {}
        for key, name in (("partition-table", "table"), ("app", "app")):
            offset = int(config[key]["offset"], 0)
            path = (prebuilt / config[key]["file"]).resolve()
            if not path.is_relative_to(prebuilt):
                raise PrebuiltError("prebuilt の一覧がディレクトリの外を指しています")
            data = path.read_bytes()
            record = records.get(config[key]["file"])
            if (record is None or int(record["address"], 0) != offset or record["bytes"] != len(data)
                    or record["sha256"] != hashlib.sha256(data).hexdigest()):
                raise PrebuiltError(BOARD_SETS[board][1] + " の " + config[key]["file"] + " が build-info.json と合いません。"
                                    "tools/make_prebuilt.py で作り直してください")
            files[name] = (path, offset, data)
    except PrebuiltError:
        raise
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        raise PrebuiltError(f"{BOARD_SETS[board][1]} の一式を読めません。ビルドして tools/make_prebuilt.py を実行してください") from error
    return files, info


# ---- 起動語（端末が呼びかけで聞き取りを始める語）の重み。stt32w 区画に書く WKH3 のイメージ（stt32 DLS-1117、nonkiact2 DLS-229。WKH2 は書かない）----
# 一覧の正本は firmware/data/stt32/wake/catalog.json（各モデルの id・表示名・状態の文・file・大きさ・SHA-256。file は firmware/data/stt32/ からの相対パス）。
# 配る前に、実ファイルを一覧と、アプリに焼く qlayout.h に照らす。アプリの量子化の表（layout_id）と違う重みは端末が開かず、聞き取りが始まらない。
# 合わないものは一覧に理由つきで出し、重みの取得は断る。
WAKE_DIR = "firmware/data/stt32"
WAKE_CATALOG = "wake/catalog.json"
# アプリに焼く qlayout.h（WAKE_DIR からの相対パス）。firmware/CMakeLists.txt が使う 19 出力の組（sing/）で、一覧の 3 本（のんきちゃん・ずんだもん・
# つくよみちゃん）の重みもこの組の WKH3（のんきちゃんは sing/、あとの 2 本は wake/）。ずんだもん・つくよみちゃんは、のんきちゃんと同じ qlayout.h で、起動語の重みだけが違う。
# 18 出力の組と WKH2 の重みは、2026-12-04 に使わないと決めて消した（利用者の決定）。書き込み画面が書くのは WKH3 だけ。
# 公開版（nonkiai）には、この 2 つの重み（wake/zundamon/・wake/tsukuyomi/）を入れず、一覧ものんきちゃんの 1 件にする（公開の同期が一覧から外す。DLS-260）。
# CMakeLists.txt の既定を替えたら、ここも同時に替える（tools/test_stt32_integration.py が、CMakeLists.txt の既定・ここ・一覧ののんきちゃんの重みが同じ組を指すことを確かめる）。
WAKE_LAYOUT = "sing/qlayout.h"
WAKE_ID = re.compile(r"[a-z0-9][a-z0-9_]{0,15}\Z")    # 見出しの起動語 id は ASCII 16 B（NUL 詰め）に入るもの
WAKE_HEADER = 512                                     # WKH3 の見出し長（WKH2 は 128 B。stt32 の tools/wkh2.py の HDR3）
WAKE_NNET = 10                                        # ファームの STT32_WH_NETS（NNET がこれと違う重みは開かない）
WAKE_NSHIFT = 39                                      # 見出し 20 B 目からのシフト（右シフト 1〜62、3 番目の SN は乗数で 1〜255）
WAKE_SN_INDEX = 2
WAKE_ID_AT, WAKE_ID_BYTES = 59, 16
WAKE_NAME_BYTES = 32                                  # 見出しの表示名（UTF-8、NUL 詰め）に入る長さ
WAKE_NAMES_CRC_AT = 108                               # u32 名前の領域（128〜511）の CRC32。ファームは見ない（書く側が確かめる）
WAKE_NAMES_AT = 128                                   # 名前の領域 = 128〜511（384 B）: u8 個数（= NC）、続けて名前ごとに u8 長さ + UTF-8 の本体（出力番号順）、残りは 0
WAKE_MIN_NC, WAKE_MAX_NC = 17, 32                     # 可変 intent 数対応（DLS-273）の対応範囲（nonkikws_wakehubert.h）
WAKE_ENCODER_BYTES = 999424 + 128 * 4
WAKE_ENC_OFFSETS = (
    0, 256, 512, 66048, 67072, 966144, 998912, 999424,
    68096, 139008, 209920, 280832, 69376, 140288, 211200, 282112, 70400, 141312, 212224, 283136,
    71424, 142336, 213248, 284160, 136960, 207872, 278784, 349696, 137984, 208896, 279808, 350720,
    351744, 505344, 658944, 812544, 450048, 603648, 757248, 910848, 499200, 652800, 806400, 960000,
    500736, 654336, 807936, 961536, 502272, 655872, 809472, 963072, 503808, 657408, 811008, 964608,
)


def calc_wake_layout(nc, encoder_version=1):
    """WKH3 エンコーダ構造版 1（nonkiKWS-dev wakehubert.cpp）の NC から期待 layout_id・必要 blob 長を算出する（DLS-273）。"""
    if encoder_version != 1 or type(nc) is not int or not (WAKE_MIN_NC <= nc <= WAKE_MAX_NC):
        return None
    out_bytes = nc * 4
    sizes = (64 * 640, 64 * 4, 64 * 4, 64 * 320, 64 * 4, 64 * 4, nc * 128, out_bytes, out_bytes)
    cls_offsets, cursor = [], 0
    for sz in sizes:
        cls_offsets.append(cursor)
        cursor = (cursor + sz + 15) & ~15
    stride = cursor
    need = WAKE_ENCODER_BYTES + (WAKE_NNET - 1) * stride + cls_offsets[-1] + out_bytes
    blob_bytes = (need + 15) & ~15
    words = [nc, *WAKE_ENC_OFFSETS]
    for off in cls_offsets:
        for n in range(WAKE_NNET):
            words.append(WAKE_ENCODER_BYTES + n * stride + off)
    payload = struct.pack(f"<{len(words)}I", *words)
    return {"nc": nc, "encoderVersion": encoder_version, "layoutId": zlib.crc32(payload) & 0xffffffff,
            "need": need, "blobBytes": blob_bytes, "imageBytes": WAKE_HEADER + blob_bytes}


class WakeError(BuilderError):
    """起動語の一覧・qlayout.h を読めない（画面に理由をそのまま出す）。"""


def wake_layout():
    """アプリに焼く qlayout.h（WAKE_DIR / WAKE_LAYOUT。今は firmware/data/stt32/sing/qlayout.h）の NC・layout_id と、blob の最低の長さ
    （ファームの wakehubert.cpp の need = OFF_N_LFC の最後 + NC * 4。stt32 の tools/wkh2.py need_from_text と同じ）。"""
    path = ROOT / WAKE_DIR / WAKE_LAYOUT
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as error:
        raise WakeError("アプリに焼く qlayout.h（%s/%s）を読めません" % (WAKE_DIR, WAKE_LAYOUT)) from error
    nc = re.search(r"^#define (?:NONKIKWS|STT32)_WH_NC (\d+)", text, re.M)
    layout_id = re.search(r"^#define (?:NONKIKWS|STT32)_WH_LAYOUT_ID 0x([0-9A-Fa-f]+)u", text, re.M)
    last = re.search(r"\bOFF_N_LFC\[\]\s*=\s*\{([^}]*)\}", text)
    offsets = [int(value) for value in re.findall(r"\d+", last.group(1))] if last else []
    if not nc or not layout_id or not offsets:
        raise WakeError("qlayout.h（%s/%s）に NONKIKWS_WH_NC/STT32_WH_NC・LAYOUT_ID・OFF_N_LFC のどれかがありません（旧い形式の qlayout.h かもしれません。"
                        "nonkiKWS-dev の tools/regen_wakehubert_weights.py で作り直してください）" % (WAKE_DIR, WAKE_LAYOUT))
    return {"nc": int(nc.group(1)), "layoutId": int(layout_id.group(1), 16), "need": offsets[-1] + int(nc.group(1)) * 4}


def wake_catalog():
    """firmware/data/stt32/wake/catalog.json の各モデル（id・name・status・file・bytes・sha256）。形が違えば一覧ごと断る。"""
    try:
        catalog = json.loads((ROOT / WAKE_DIR / WAKE_CATALOG).read_text(encoding="utf-8"))
        models = catalog["models"]
        if not isinstance(models, list) or not models:
            raise ValueError()
    except (OSError, ValueError, KeyError, TypeError, UnicodeError) as error:
        raise WakeError("起動語の一覧（firmware/data/stt32/wake/catalog.json）を読めません") from error
    seen = set()
    for index, entry in enumerate(models, 1):
        where = "起動語の一覧の " + str(index) + " 件目"
        if not isinstance(entry, dict):
            raise WakeError(where + "の形が違います")
        identifier = entry.get("id")
        if not isinstance(identifier, str) or not WAKE_ID.fullmatch(identifier) or identifier in seen:
            raise WakeError(where + "の id が不正か重なっています（小文字の英数字と _ の 16 文字まで）")
        seen.add(identifier)
        name = entry.get("name")
        if not isinstance(name, str) or not name.strip() or len(name.encode("utf-8")) > WAKE_NAME_BYTES:
            raise WakeError(where + "（" + identifier + "）の表示名が不正です（空でない UTF-8 で 32 B 以内）")
        if not isinstance(entry.get("status"), str) or not entry["status"].strip():
            raise WakeError(where + "（" + identifier + "）の状態の文がありません")
        if not isinstance(entry.get("file"), str) or not entry["file"]:
            raise WakeError(where + "（" + identifier + "）の file がありません")
        if type(entry.get("bytes")) is not int or not 0 < entry["bytes"] <= MAX_BLOB_BYTES:
            raise WakeError(where + "（" + identifier + "）の bytes が不正です")
        if not isinstance(entry.get("sha256"), str) or not SHA256.fullmatch(entry["sha256"]):
            raise WakeError(where + "（" + identifier + "）の sha256 が不正です")
    return [{**entry, "sha256": entry["sha256"].lower()} for entry in models]


def wake_names(area, nc):
    """WKH3 の名前の領域（見出しの 128〜511、384 B）を読む。(名前の一覧, 理由)。読めれば理由は None。stt32 の tools/wkh2.py の _parse_names と同じ規則:
    先頭 1 B が個数（NC と同じ）、続けて名前ごとに u8 長さ + UTF-8 の本体（出力番号順）。名前の後ろは 0。"""
    count = area[0]
    if count != nc:
        return None, "名前の個数 %d が NC %d と違います" % (count, nc)
    names, position = [], 1
    for index in range(count):
        if position >= len(area):
            return None, "名前 #%d の長さの位置が領域の外です" % index
        length = area[position]
        if position + 1 + length > len(area):
            return None, "名前 #%d（%d B）が領域に入りません" % (index, length)
        try:
            names.append(bytes(area[position + 1:position + 1 + length]).decode("utf-8"))
        except UnicodeDecodeError:
            return None, "名前 #%d が UTF-8 ではありません" % index
        position += 1 + length
    if any(area[position:]):
        return None, "名前の後ろの領域が 0 ではありません"
    return names, None


def wake_problem(data, entry, layout, var_nc=None):
    """重みのイメージを一覧の 1 件と qlayout.h（または可変 NC 対応アプリでは算出レイアウト）に照らす。(理由, 見出しの layout_id, 見出しの nc)。合えば理由は None。
    var_nc が None（旧アプリ）のときは qlayout.h の単一 NC・layout_id と一致を要求する。var_nc がある（可変 NC 対応アプリ、DLS-273）ときは
    許容 NC 範囲内かつ calc_wake_layout(nc) の期待 layout_id・need と一致する WKH3 を許可する。"""
    is_wkh3 = len(data) >= 16 and data[:4] == b"WKH3"
    lid = struct.unpack_from("<I", data, 12)[0] if is_wkh3 else None      # 一覧に出す見出しの値。WKH2・WKH1 は中身を読まない（理由だけ出す）
    hdr_nc = data[10] if is_wkh3 else None
    if len(data) != entry["bytes"]:
        return "大きさが一覧と違います（ファイル %s B、一覧 %s B）" % (format(len(data), ","), format(entry["bytes"], ",")), lid, hdr_nc
    digest = hashlib.sha256(data).hexdigest()
    if digest != entry["sha256"]:
        return "SHA-256 が一覧と違います（ファイル %s…、一覧 %s…）" % (digest[:12], entry["sha256"][:12]), lid, hdr_nc
    if data[:4] == b"WKH1":
        return "旧い形式（WKH1）のイメージです。書き込み画面が書くのは WKH3 のイメージだけです（stt32 の weights_partition_wkh3.bin）", lid, hdr_nc
    if data[:4] == b"WKH2":
        return ("WKH2 のイメージです。書き込み画面が書くのは WKH3（見出し 512 B。起動語と intent の名前の一覧を持つ）のイメージだけです"
                "（stt32 の weights_partition_wkh3.bin）"), lid, hdr_nc
    if data[:4] != b"WKH3":
        return "WKH3 のイメージではありません（先頭が WKH3 ではありません）", lid, hdr_nc
    if len(data) < WAKE_HEADER:
        return "見出し（%d B）より短いイメージです" % WAKE_HEADER, lid, hdr_nc
    blob, header, nc, nnet, lid, crc = struct.unpack_from("<IHBBII", data, 4)
    if header != WAKE_HEADER:
        return "見出し長が %d です（%d が要ります）" % (header, WAKE_HEADER), lid, nc
    if nnet != WAKE_NNET:
        return "NNET が %d です（ファームは %d だけ受け付けます）" % (nnet, WAKE_NNET), lid, nc
    if var_nc is not None:
        if not (var_nc["minNc"] <= nc <= var_nc["maxNc"]):
            return "NC %d がアプリの対応範囲（%d〜%d）の外です" % (nc, var_nc["minNc"], var_nc["maxNc"]), lid, nc
        expected = calc_wake_layout(nc, var_nc["encoderVersion"])
        if expected is None:
            return "エンコーダ構造版 %d に対応していません" % var_nc["encoderVersion"], lid, nc
        if lid != expected["layoutId"]:
            return ("layout_id が NC %d の期待値と違います（イメージ 0x%08x、期待 0x%08x）。構造が違う別世代または壊れた重みです"
                    % (nc, lid, expected["layoutId"])), lid, nc
        need = expected["need"]
    else:
        if nc != layout["nc"]:
            return ("NC が qlayout.h と違います（イメージ %d、qlayout.h %d）。アプリが開くのは出力の数（NC）が %d のモデルだけです。この起動語は、出力の数が %d のモデルに作り直すまで書けません"
                    % (nc, layout["nc"], layout["nc"], layout["nc"])), lid, nc
        if lid != layout["layoutId"]:
            return ("layout_id が qlayout.h と違います（イメージ 0x%08x、qlayout.h 0x%08x）。アプリに焼いた量子化の表と違う重みは、端末が開かず聞き取りが始まりません"
                    % (lid, layout["layoutId"])), lid, nc
        need = layout["need"]
    if WAKE_HEADER + blob != len(data):
        return "blob 長 %s B と見出し %d B の合計が、ファイルの大きさ %s B と合いません" % (format(blob, ","), WAKE_HEADER, format(len(data), ",")), lid, nc
    if blob < need or blob % 16:
        return "blob 長 %s B が不正です（%s B 以上の 16 の倍数が要ります）" % (format(blob, ","), format(need, ",")), lid, nc
    actual = zlib.crc32(data[WAKE_HEADER:]) & 0xffffffff
    if actual != crc:
        return "blob の CRC32 が見出しと合いません（見出し 0x%08x、blob 0x%08x）。ファームは CRC32 を見ないので、ここで止めます" % (crc, actual), lid, nc
    for index, value in enumerate(data[20:20 + WAKE_NSHIFT]):
        top = 255 if index == WAKE_SN_INDEX else 62
        if not 1 <= value <= top:
            return "シフトの %d 番目が %d で、1〜%d の外です" % (index + 1, value, top), lid, nc
    if data[107] or any(data[WAKE_NAMES_CRC_AT + 4:WAKE_NAMES_AT]):         # 108〜111 は名前の領域の CRC32
        return "見出しの予約領域（107 と 112〜127）が 0 ではありません", lid, nc
    area = data[WAKE_NAMES_AT:WAKE_HEADER]
    names_crc = struct.unpack_from("<I", data, WAKE_NAMES_CRC_AT)[0]
    actual = zlib.crc32(area) & 0xffffffff
    if actual != names_crc:
        return ("名前の領域（128〜511）の CRC32 が見出しと合いません（見出し 0x%08x、領域 0x%08x）。ファームは CRC32 を見ないので、ここで止めます"
                % (names_crc, actual)), lid, nc
    why = wake_names(area, nc)[1]
    if why:
        return "名前の領域が不正です：" + why, lid, nc
    if data[WAKE_ID_AT:WAKE_ID_AT + WAKE_ID_BYTES] != entry["id"].encode("ascii").ljust(WAKE_ID_BYTES, b"\0"):
        found = data[WAKE_ID_AT:WAKE_ID_AT + WAKE_ID_BYTES].split(b"\0")[0].decode("ascii", "replace")
        return "起動語 id が一覧と違います（イメージ %r、一覧 %r）" % (found, entry["id"]), lid, nc
    return None, lid, nc


def wake_check(entry, layout, var_nc=None):
    """一覧の 1 件の実ファイルを読んで照らす。(重み, 理由, 見出しの layout_id, 見出しの nc)。理由が None のときだけ重みを配れる。"""
    base = (ROOT / WAKE_DIR).resolve()
    try:
        path = (base / entry["file"]).resolve()
    except (OSError, ValueError):
        return None, "ファイルの場所（" + entry["file"].encode("unicode_escape").decode("ascii") + "）が不正です", None, None
    # file は firmware/data/stt32 の中だけ（../ や絶対パス、外を指すリンクは配らない）
    if not path.is_relative_to(base):
        return None, "ファイルの場所（" + entry["file"] + "）が firmware/data/stt32 の外です", None, None
    try:
        if path.stat().st_size > MAX_BLOB_BYTES:
            return None, "ファイル（" + entry["file"] + "）が大きすぎます", None, None
        data = path.read_bytes()
    except OSError:
        return None, "重みのファイル（" + entry["file"] + "）を読めません", None, None
    problem, lid, nc = wake_problem(data, entry, layout, var_nc=var_nc)
    return (None if problem else data), problem, lid, nc


def wake_listing():
    """/api/wake.json: 一覧の全件。配れないもの（problem あり）も理由つきで出す。layoutId はイメージの見出しの値（読めなければ null）。
    names は、配れる重み（problem なし）の見出しにある intent の名前の一覧（出力番号の順。WKH3 の 128〜511）で、配れないものは null（画面が一覧と書くイメージの両方で同じ名前を見る）。
    appLayoutId は、/api/app.bin が配るアプリの目印（NKSTT32L）の値（無ければ null）、appWakeFormats は、そのアプリが読める起動語の重みの形式の目印（NKSTT32WKH3 など。
    目印が無いと []、アプリが読めないと null）、appWakeVarNc は可変 intent 数対応の目印（NKSTT32V、無ければ null）、appPairs はそのアプリと組になれるか。"""
    layout = wake_layout()
    app_id = app_stt32_layout_id()
    app_formats = app_stt32_wake_formats()
    app_var_nc = app_stt32_wake_var_nc()
    reads = app_formats is not None and WAKE_WRITE_FORMAT in app_formats
    models = []
    for entry in wake_catalog():
        data, problem, lid, nc = wake_check(entry, layout, var_nc=app_var_nc)
        names = wake_names(data[WAKE_NAMES_AT:WAKE_HEADER], nc)[0] if data is not None else None      # data があるのは、名前の領域も合っているとき
        if app_var_nc is not None:
            pairs = problem is None and app_id is not None and reads
        else:
            pairs = problem is None and app_id is not None and app_id == lid and reads
        model_row = {"id": entry["id"], "name": entry["name"], "status": entry["status"], "bytes": entry["bytes"],
                     "sha256": entry["sha256"], "layoutId": lid, "names": names, "url": "/api/wake/" + entry["id"] + ".bin", "problem": problem,
                     "appPairs": pairs}
        if app_var_nc is not None or (nc is not None and nc != layout["nc"]):
            model_row["nc"] = nc
        models.append(model_row)
    result = {"layoutId": layout["layoutId"], "nc": layout["nc"], "nnet": WAKE_NNET, "headerBytes": WAKE_HEADER,
              "appLayoutId": app_id, "appWakeFormats": app_formats, "models": models}
    if app_var_nc is not None:
        result["appWakeVarNc"] = app_var_nc
    return result


def wake_image(identifier):
    """/api/wake/<id>.bin の中身。一覧に無い id は None。配る直前に読み直して照らし、合わないものは WakeError（理由つき）で断る。"""
    entry = next((e for e in wake_catalog() if e["id"] == identifier), None)
    if entry is None:
        return None
    data, problem, _lid, _nc = wake_check(entry, wake_layout(), var_nc=app_stt32_wake_var_nc())
    if problem:
        raise WakeError(entry["name"] + "（" + entry["id"] + "）は配れません：" + problem)
    return data


# アプリの先頭 4 KB にある、起動語の量子化の表の目印: NKSTT32L + 8 桁の 16 進（小文字、0x なし）+ NUL（firmware/main/app_stt32_layout.c）。
# 値は qlayout.h の STT32_WH_LAYOUT_ID（アプリに焼いた量子化の表の版）。書き込み画面（webui/model-flasher-serial.js の readAppLayout）と同じ読み方。
APP_SECTOR = 4096
STT32_LAYOUT_MARK = re.compile(rb"NKSTT32L([0-9a-f]{8})\x00")


def stt32_layout_id(app):
    """アプリのイメージの先頭 4 KB から、起動語の量子化の表の目印の値（整数）を読む。ちょうど 1 つあるときだけ返し、無い（目印の入る前のアプリ）・2 つ以上は None。"""
    found = STT32_LAYOUT_MARK.findall(bytes(app[:APP_SECTOR]))
    return int(found[0], 16) if len(found) == 1 else None


# アプリの先頭 4 KB にある、読める起動語の重みの形式の目印: "NKSTT32" + 形式の名前（WKH + 1 桁。今は WKH3）+ NUL（firmware/main/app_stt32_layout.c の nk_app_stt32_wake_format。DLS-268）。
# WKH2 までしか読めない前のアプリ（2026-12-04 より前に配った prebuilt）は、NKSTT32L を同じ値（49294d29）で持っていても、この目印を持たない。
# 書き込み画面（webui/model-flasher-serial.js の readAppWakeFormats）と同じ読み方。
STT32_WAKE_FORMAT_MARK = re.compile(rb"NKSTT32(WKH[0-9])\x00")
WAKE_WRITE_FORMAT = "WKH3"      # 書き込み画面が書く起動語の重みの形式。組になれるアプリは、この形式を読める目印を持つ


def stt32_wake_formats(app):
    """アプリのイメージの先頭 4 KB から、読める起動語の重みの形式の目印を読む。見つけた形式の名前の配列（重複なし・並べ替え済み）。目印の入る前のアプリは []。"""
    return sorted({match.decode("ascii") for match in STT32_WAKE_FORMAT_MARK.findall(bytes(app[:APP_SECTOR]))})


STT32_WAKE_VAR_NC_MARK = re.compile(rb"NKSTT32V(\d+),(\d+),(\d+),(\d+)\x00")


def stt32_wake_var_nc(app):
    """アプリの先頭 4 KB から可変 intent 数対応の目印（NKSTT32V<enc>,<min>,<max>,<app_intents>）を読む。
    ちょうど 1 つで妥当なら {encoderVersion, minNc, maxNc, appIntents} を返す。無い・2 つ以上・不正なら None。"""
    found = STT32_WAKE_VAR_NC_MARK.findall(bytes(app[:APP_SECTOR]))
    if len(found) != 1:
        return None
    enc, min_nc, max_nc, app_intents = (int(v) for v in found[0])
    if not (enc >= 1 and 1 <= min_nc <= max_nc <= WAKE_MAX_NC and 1 <= app_intents <= max_nc):
        return None
    return {"encoderVersion": enc, "minNc": min_nc, "maxNc": max_nc, "appIntents": app_intents}


# アプリの先頭 4 KB にある、アプリのイメージが想定する機種の族の目印: "NKBOARD1" + kind + NUL（firmware/main/app_board_kind.c。DLS-280）。
# kind は小文字の英数字 1〜32 文字（このリポジトリのアプリは atoms3r = AtomS3R と EchoS3R。StackChan のアプリは stackchan）。
# 書き込み画面（webui/model-flasher-serial.js の readAppBoard）と同じ読み方: 目印が無ければ count 0、ちょうど 1 つで形が正しければ kind、2 つ以上・NUL で終わらない・kind の形が違うものは invalid（読めない扱い）。
APP_BOARD_PREFIX = b"NKBOARD1"
APP_BOARD_MARK = re.compile(rb"NKBOARD1([^\x00]*)\x00")
APP_BOARD_KIND = re.compile(rb"[a-z0-9]{1,32}")


def app_board(app):
    """アプリのイメージの先頭 4 KB の機種の目印を読む。{"count": "NKBOARD1" の出現数, "invalid": 読めない形か, "kind": 読めた kind（無い・読めないは None）}。"""
    head = bytes(app[:APP_SECTOR])
    starts = head.count(APP_BOARD_PREFIX)
    if not starts:
        return {"count": 0, "invalid": False, "kind": None}
    found = APP_BOARD_MARK.findall(head)
    if starts == 1 and len(found) == 1 and APP_BOARD_KIND.fullmatch(found[0]):
        return {"count": 1, "invalid": False, "kind": found[0].decode("ascii")}
    return {"count": starts, "invalid": True, "kind": None}


def app_board_kind(app):
    """アプリの機種の目印の kind（atoms3r など）。目印が無い（古いビルド）・読めない形は None。/api/app.json・/api/full.json・/api/migration.json の board。"""
    return app_board(app)["kind"]


def app_board_notice(app=None):
    """配るアプリの機種の目印（NKBOARD1）についての、起動時の一言（止めずに配る。目印の無い・不正なアプリは、書き込み画面が書かずに断る。DLS-280）。
    配るのを止めないのは、書くことを止めるのが書き込み画面（S.check・S.run・S.runFull。手元のファイルも一式も同じ入口）だから。配る側が止めても安全は増えず、理由の見える画面を失う。
    目印がある（読める形）ときは None。app は配るアプリの先頭 4 KB（省略すると app_file() の中身。読めなければ None）。"""
    if app is None:
        try:
            with app_file().open("rb") as stream:
                app = stream.read(APP_SECTOR)
        except OSError:
            return None
    mark = app_board(app)
    if mark["kind"]:
        return None
    if mark["invalid"]:
        return (f"配るアプリの機種の目印（NKBOARD1）が不正です（{mark['count']} 個ある、または形が違います）。書き込み画面は、このアプリを書く前に断ります。"
                "機種の目印が 1 つだけ入ったビルドに替えてください")
    return ("配るアプリに機種の目印（NKBOARD1）がありません（目印が入る前の古いビルド）。止めずに配りますが、書き込み画面はこのアプリを書けません（どの機種向けか確かめられないので、書く前に断ります）。"
            "ビルドして tools/make_prebuilt.py で firmware/prebuilt を作り直すと、目印が入ります")


def app_file(board=BOARD_DEFAULT):
    """/api/app.bin が配るアプリ: firmware/build の今のビルド、無ければ firmware/prebuilt のもの。
    stackchan（/api/board/stackchan/app.bin）は firmware/prebuilt-stackchan のもの（DLS-326）。"""
    build, prebuilt = BOARD_SETS[board]
    if board != BOARD_DEFAULT:
        board_dir(board)          # 一式が無ければ、作り方を添えて断る（BoardSetError）
    path = ROOT / build / "nonkiact2_sampler.bin" if build else None
    return path if path is not None and path.is_file() else ROOT / prebuilt / "nonkiact2_sampler.bin"


def app_stt32_layout_id():
    """配るアプリ（app_file）の目印の値。アプリが読めない・目印が無い・2 つ以上は None。"""
    try:
        with app_file().open("rb") as stream:
            return stt32_layout_id(stream.read(APP_SECTOR))
    except OSError:
        return None


def app_stt32_wake_formats():
    """配るアプリ（app_file）が読める起動語の重みの形式の目印。アプリが読めないときは None（目印が無い [] とは区別する）。"""
    try:
        with app_file().open("rb") as stream:
            return stt32_wake_formats(stream.read(APP_SECTOR))
    except OSError:
        return None


def app_stt32_wake_var_nc():
    """配るアプリ（app_file）の可変 intent 数対応の目印（NKSTT32V）。無い・読めない・不正・重複は None。"""
    try:
        with app_file().open("rb") as stream:
            return stt32_wake_var_nc(stream.read(APP_SECTOR))
    except OSError:
        return None


def app_version(data):
    """ESP イメージヘッダ 24 B + セグメントヘッダ 8 B の後に esp_app_desc_t がある。"""
    if len(data) >= 80 and data[0] == 0xe9 and data[32:36] == b"\x32\x54\xcd\xab":
        return data[48:80].split(b"\0", 1)[0].decode("utf-8", errors="replace")
    return None


def default_builder_url(override=None):
    if override is not None:
        return override
    path = ROOT / "tools/model_builder_url.txt"
    if path.exists():
        lines = path.read_text(encoding="utf-8").splitlines()
        return lines[0].strip() if lines else ""
    return DEFAULT_BUILDER


# 要求の記録に出す前に制御文字を \xNN にする（端末のエスケープシーケンスを実行させない）
LOG_CONTROL_CHARS = {c: rf"\x{c:02x}" for c in (*range(0x20), *range(0x7f, 0xa0))}


VERSION_RE = re.compile(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,63}")


def page_version(root=ROOT):
    """画面の版（DLS-298）: ファームの版（ESP-IDF の既定）と同じ `git describe --always --tags --dirty`。git が無い・読めない・形が違えば None。
    問い合わせのたびに読む（中継サーバを動かしたままコミットしても、開き直せば新しい版になる）。"""
    try:
        done = subprocess.run(["git", "-C", str(root), "describe", "--always", "--tags", "--dirty"],
                              capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    text = done.stdout.strip()
    return text if done.returncode == 0 and VERSION_RE.fullmatch(text) else None


def talk_bundle():
    try:
        return build_talk_bundle(TALK_DIR)
    except (OSError, ValueError) as error:
        raise BuilderError(f"台本を配れません：{error}") from error


def talk_listing():
    if not any(TALK_DIR.glob("*.bin")):
        return {"packs": []}
    data, packs = talk_bundle()
    return {"packs": [{"id": "bundle", "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                       "dialects": list(packs), "count": packs["standard"][0], "url": "/api/talk/bundle.bin"}]}


def make_handler(builder, host="127.0.0.1", port=8095, static=False, version=None):
    """version: /api/version.json が返す画面の版。None なら問い合わせのたびに page_version() で git から読む（DLS-298。公開サイトの書き出しは
    .git の無い木で動くので、tools/export_static.py が元のコミットの版を渡す）。
    static=True のときは、静的なファイルに書き出す応答（公開サイト用）を返す。model-builder は使わず、builder・refresh の指定も受けない。
    公開用の違い: /api/config.json は {"builder": "", "static": true}（画面が model-builder の欄を出さない目印）、
    /api/runs.json は手元の声だけ（model-builder が未設定という警告も出さない）。手元の声でない run の重みとユーザー辞書は 404。"""
    builders = {builder.base_url: builder}
    builders_lock = threading.Lock()
    allowed_hosts = {"localhost", "127.0.0.1", "::1", host.strip("[]").lower()}
    class Handler(BaseHTTPRequestHandler):
        def parse_request(self):
            if not super().parse_request():
                return False
            hosts = self.headers.get_all("Host", [])
            valid = False
            if len(hosts) == 1:
                authority = hosts[0]
                try:
                    parsed = urllib.parse.urlsplit("//" + authority)
                    expected_port = port or self.server.server_port
                    valid = (
                        parsed.hostname in allowed_hosts
                        and (parsed.port if parsed.port is not None else 80) == expected_port
                        and parsed.username is None and parsed.password is None
                        and not parsed.path and not parsed.query and not parsed.fragment
                        and not any(c.isspace() for c in authority)
                    )
                except ValueError:
                    pass
            if not valid:
                self.send_json(403, {"error": "許可されていない Host です"})
                return False
            return True


        def send_data(self, code, data, content_type):
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(data)

        def send_json(self, code, obj):
            self.send_data(code, json.dumps(obj, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")

        def from_external_page(self):
            # Sec-Fetch-Site が same-origin / none 以外なら、利用者が開いた別のページから送られた要求。ヘッダが無い（古いブラウザ・curl）ものは外部と見なさない。
            return self.headers.get("Sec-Fetch-Site") not in (None, "same-origin", "none")

        def request_builder(self):
            params = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query, keep_blank_values=True)
            if "builder" not in params:
                return builder
            if self.from_external_page():
                raise PermissionError("外部ページからの builder 指定は受け付けません")
            url = params["builder"][0]
            with builders_lock:
                if url not in builders:
                    builders[url] = ModelBuilder(url, timeout=builder.timeout, cache_dir=builder.cache_dir)
                return builders[url]

        def request_refresh(self):
            """`?refresh=1` のとき True（一覧の flags を、手元の写しを使わず bundle から取り直す）。
            全 run の bundle を取り直させる重い要求なので、builder の指定と同じく外部ページからは受け付けない。"""
            params = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query, keep_blank_values=True)
            if params.get("refresh", [""])[0] != "1":
                return False
            if self.from_external_page():
                raise PermissionError("外部ページからのキャッシュの取り直しは受け付けません")
            return True

        def do_GET(self):
            path = urllib.parse.urlsplit(self.path).path
            try:
                board = BOARD_DEFAULT
                if match := BOARD_PATH.match(path):
                    # /api/board/<機種>/… は、機種の一式（full・app・migration）だけ（DLS-326）。辞書・声・起動語は機種に依らないので /api/… のまま
                    if match.group(1) not in BOARD_SETS or not BOARD_SUBPATH.match(match.group(2)):
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    board, path = match.group(1), "/api" + match.group(2)
                base = board_base(board)
                if path in STATIC_FILES:
                    name, mime = STATIC_FILES[path]
                    self.send_data(200, (ROOT / "webui" / name).read_bytes(), mime)
                elif path == "/api/boards.json":
                    self.send_json(200, boards_listing())
                elif path == "/api/full.json" or path.startswith("/api/full/"):
                    name = path[len("/api/full/"):-4] if path.endswith(".bin") else None
                    if path != "/api/full.json" and (not name or not re.fullmatch(r"[A-Za-z0-9_-]+", name)):
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    settings, files, paths = full_image(board)
                    if path == "/api/full.json":
                        listing, board = [], None
                        for file in files:
                            data = file["path"].read_bytes()
                            if file["address"] == FULL_APP_ADDRESS:
                                board = app_board_kind(data)
                            listing.append({"name": file["name"], "address": file["address"], "bytes": len(data),
                                            "sha256": hashlib.sha256(data).hexdigest(),
                                            "url": base + "/full/" + file["name"] + ".bin"})
                        # board: 一式のアプリ（0x10000）の機種の目印 NKBOARD1 の kind（目印が無い古いビルドは null。止めずに配るが、書き込み画面は目印の無いアプリを書けない。DLS-280）
                        self.send_json(200, {"flashMode": settings["flash_mode"], "flashFreq": settings["flash_freq"],
                                             "flashSize": settings["flash_size"], "board": board, "files": listing})
                    elif name in paths:
                        self.send_data(200, paths[name].read_bytes(), "application/octet-stream")
                    else:
                        self.send_json(404, {"error": "指定されたページはありません"})
                elif path == "/api/version.json":
                    self.send_json(200, {"version": version if version is not None else page_version()})
                elif path == "/api/config.json":
                    self.send_json(200, {"builder": "", "static": True} if static else {"builder": builder.base_url})
                elif path in ("/api/runs", "/api/runs.json"):
                    if static:
                        self.send_json(200, local_runs())          # 公開サイトにも英語の声を出す（英語の重みと辞書も公開物に入れた。DLS-340）
                        return
                    try:
                        selected_builder = self.request_builder()
                    except ValueError as error:
                        self.send_json(400, {"error": str(error)})
                        return
                    refresh = self.request_refresh()
                    # 手元の v5 の声は model-builder に左右されずに出す。model-builder が未設定・届かないときは、
                    # 理由を warnings に添えて手元の声だけの一覧にする（手元の声が 1 つも無いときは今までどおりエラー）。
                    local = local_runs()
                    try:
                        catalog = selected_builder.runs(refresh=refresh)
                    except BuilderError as error:
                        if not local["runs"]:
                            if local["warnings"]:
                                # 手元の声が全部出せないとき（幅 256 でない・測れないなど。DLS-278）は、builder のエラーに、手元の声を出せない理由も添える（理由が見えなくなるのを避ける）
                                raise BuilderError(f"{error}。手元の声も出せません：" + "。".join(local["warnings"])) from error
                            raise
                        catalog = {"runs": [], "warnings": [str(error)]}
                    self.send_json(200, {"runs": local["runs"] + catalog["runs"],
                                         "warnings": local["warnings"] + catalog["warnings"]})
                elif path == "/api/userdict.bin":
                    filename = LOCAL_USERDICT_DIR / USERDICT_FILE
                    if not filename.is_file():
                        self.send_json(404, {"error": "ユーザー辞書（" + USERDICT_FILE + "）が見つかりません"})
                        return
                    self.send_data(200, filename.read_bytes(), "application/octet-stream")
                elif (match := re.fullmatch(r"/api/userdict/([a-z0-9-]+)\.bin", path)):
                    key = match[1]
                    record = local_userdict(variant=key) if key in LOCAL_USERDICT_VARIANTS else None
                    if record is None:
                        self.send_json(404, {"error": "指定されたユーザー辞書はありません"})
                    else:
                        self.send_data(200, record["image"], "application/octet-stream")
                elif (match := re.fullmatch(r"/api/dict-en/([0-9a-f]{64})\.bin", path)):
                    # 同じ英語の前処理を使う声は、ハッシュで同じ配布ファイルを参照する。
                    catalog = local_runs()
                    run = next((r for r in catalog["runs"] if r.get("enDict", {}).get("sha256") == match[1]), None)
                    if run is None:
                        self.send_json(404, {"error": "指定された英語の辞書はありません"})
                    else:
                        data = en_dict_region(run["englishFront"])
                        self.send_data(200, data, "application/octet-stream")
                elif path == "/api/talk.json":
                    self.send_json(200, talk_listing())
                elif path.startswith("/api/talk/"):
                    if path != "/api/talk/bundle.bin" or not any(TALK_DIR.glob("*.bin")):
                        self.send_json(404, {"error": "指定された台本がありません"})
                    else:
                        data, _ = talk_bundle()
                        self.send_data(200, data, "application/octet-stream")
                elif path == "/api/wake.json":
                    self.send_json(200, wake_listing())
                elif path.startswith("/api/wake/"):
                    # 起動語の重み。id は一覧（catalog.json）にあるものだけ（形は WAKE_ID）。一覧・qlayout.h と合わない重みは理由つきで断る（502）。
                    name = path[len("/api/wake/"):]
                    identifier = name[:-4] if name.endswith(".bin") else ""
                    data = wake_image(identifier) if WAKE_ID.fullmatch(identifier) else None
                    if data is None:
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    self.send_data(200, data, "application/octet-stream")
                elif path == "/api/migration.json" or path.startswith("/api/migration/"):
                    files, info = prebuilt_migration(board)
                    if path == "/api/migration.json":
                        listing = {}
                        for name, (_path, offset, data) in files.items():
                            listing[name] = {"address": offset, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                                             "url": base + "/migration/" + name + ".bin"}
                        listing["app"]["version"] = app_version(files["app"][2])
                        listing["app"]["board"] = app_board_kind(files["app"][2])      # 機種の目印 NKBOARD1 の kind（目印が無い古いビルドは null。書き込み画面は目印の無いアプリを書けない。DLS-280）
                        self.send_json(200, {"sourceCommit": info.get("sourceCommit"), "sourceDirty": info.get("sourceDirty"), **listing})
                    else:
                        name = path[len("/api/migration/"):-4] if path.endswith(".bin") else None
                        if name not in files:
                            self.send_json(404, {"error": "指定されたページはありません"})
                            return
                        self.send_data(200, files[name][2], "application/octet-stream")
                elif path in ("/api/app.bin", "/api/app.json", "/api/dict.bin"):
                    filename = ROOT / "firmware/data/sanotts/k1_dict_4mb.bin" if path == "/api/dict.bin" else app_file(board)
                    data = filename.read_bytes()
                    if path == "/api/app.json":
                        # stt32LayoutId: アプリの目印 NKSTT32L の値（整数。無い・2 つ以上は null）。起動語の重みの layout_id と同じなら、一緒に書ける目安
                        # stt32WakeFormats: アプリが読める起動語の重みの形式の目印（NKSTT32WKH3 など。無いと []）。WKH3 が無いアプリには、NKSTT32L が同じ値でも WKH3 の起動語を書けない
                        # board: アプリの機種の目印 NKBOARD1 の kind（atoms3r・stackchan。目印が無い古いビルド・読めない形は null。止めずに配るが、書き込み画面は書けない。DLS-280）
                        payload = {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(), "version": app_version(data),
                                   "stt32LayoutId": stt32_layout_id(data), "stt32WakeFormats": stt32_wake_formats(data), "board": app_board_kind(data)}
                        var_nc = stt32_wake_var_nc(data)
                        if var_nc is not None:
                            payload["stt32WakeVarNc"] = var_nc
                        self.send_json(200, payload)
                    else:
                        self.send_data(200, data, "application/octet-stream")
                elif path.startswith("/api/runs/") and path.endswith("/model-int8.bin"):
                    identifier = path[len("/api/runs/"):-len("/model-int8.bin")]
                    if not RUN_ID.fullmatch(identifier):
                        self.send_json(400, {"error": "run の名前が不正です"})
                        return
                    local = local_model(identifier)
                    if local is not None:
                        self.send_data(200, local, "application/octet-stream")
                        return
                    if static:
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    try:
                        selected_builder = self.request_builder()
                    except ValueError as error:
                        self.send_json(400, {"error": str(error)})
                        return
                    self.send_data(200, selected_builder.model(identifier), "application/octet-stream")
                elif path.startswith("/api/runs/") and path.endswith("/dict.bin"):
                    # 英語の声の組の dict 区画のイメージ（DLS-306）。一覧の run の enDict.url が指す。手元の英語の声と、englishFront を持つ model-builder の run
                    identifier = path[len("/api/runs/"):-len("/dict.bin")]
                    if not RUN_ID.fullmatch(identifier):
                        self.send_json(400, {"error": "run の名前が不正です"})
                        return
                    local = local_en_dict_region(identifier)
                    if local is not None:
                        self.send_data(200, local, "application/octet-stream")
                        return
                    if static:
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    try:
                        selected_builder = self.request_builder()
                    except ValueError as error:
                        self.send_json(400, {"error": str(error)})
                        return
                    self.send_data(200, selected_builder.en_dict(identifier), "application/octet-stream")
                elif (userdict := re.fullmatch(r"/api/runs/(?:(.*)/)?userdict(?:-([^/]+))?\.bin", path)):
                    # model-builder の bundle のユーザー辞書（SUD1 のヘッダを付けた領域イメージ）。一覧の run の userdict.url が指す。
                    # 大きさ・SHA-256 が build-flags.json と合わない・K1D1 でないときは理由つきで断る（502）。
                    # 手元の声（local-…）は model-builder に取りに行かず、手元の組のユーザー辞書（userdict_v5_20261129d.bin）を同じ形で配る（重みと同じ）。
                    identifier, dialect_id = userdict.groups()
                    identifier = identifier or ""
                    if not RUN_ID.fullmatch(identifier):
                        self.send_json(400, {"error": "run の名前が不正です"})
                        return
                    local = local_userdict_region(identifier) if dialect_id is None else None
                    if local is not None:
                        self.send_data(200, local, "application/octet-stream")
                        return
                    if static:
                        self.send_json(404, {"error": "指定されたページはありません"})
                        return
                    try:
                        selected_builder = self.request_builder()
                    except ValueError as error:
                        self.send_json(400, {"error": str(error)})
                        return
                    self.send_data(200, selected_builder.userdict(identifier, dialect_id), "application/octet-stream")
                else:
                    self.send_json(404, {"error": "指定されたページはありません"})
            except PermissionError as error:
                self.send_json(403, {"error": str(error)})
            except FullPathError:
                self.send_json(404, {"error": "指定されたページはありません"})
            except BoardSetError as error:
                self.send_json(404, {"error": str(error)})
            except BuilderError as error:
                self.send_json(502, {"error": str(error)})
            except (OSError, ValueError, KeyError, TypeError):
                self.send_json(500, {"error": "画面またはモデルの読み込みに失敗しました"})

        do_HEAD = do_GET

        def do_POST(self):
            self.send_json(405, {"error": "この中継は読み取り専用です"})

        do_PUT = do_DELETE = do_PATCH = do_POST

        def log_request(self, code="-", size="-"):
            command = (self.command or "").translate(LOG_CONTROL_CHARS)
            path = (getattr(self, "path", None) or "").translate(LOG_CONTROL_CHARS)
            print("要求：" + command + " " + path + "　応答：" + str(code), flush=True)

        def log_message(self, format, *args):
            print("通信の処理中にエラーがありました", flush=True)

    return Handler


def main():
    parser = argparse.ArgumentParser(description="声モデルの書き込み画面を localhost で開きます")
    parser.add_argument("--host", default="127.0.0.1", help="待ち受け先（既定：127.0.0.1）")
    parser.add_argument("--port", type=int, default=8095, help="ポート番号（既定：8095）")
    parser.add_argument("--builder", default=None, help="model-builder の URL（未指定なら tools/model_builder_url.txt）")
    parser.add_argument("--cache-dir", default=str(Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "nonkiact2/model-flasher"), help="モデルのディスクキャッシュの置き場")
    args = parser.parse_args()
    try:
        builder = ModelBuilder(default_builder_url(args.builder), cache_dir=args.cache_dir)
        server = ThreadingHTTPServer((args.host, args.port), make_handler(builder, args.host, args.port))
    except (OSError, ValueError) as error:
        parser.exit(1, "中継サーバを起動できません。待ち受け先・ポート・接続先を確認してください：" + str(error) + "\n")
    print(f"書き込み画面（USB / Bluetooth）：http://localhost:{server.server_port}/\n"
          f"手元の声：{LOCAL_WEIGHTS_DIR}（組のユーザー辞書：{LOCAL_USERDICT_DIR}）\nモデルの取得先：{builder.base_url or '（未設定）'}\nキャッシュの置き場：{builder.cache_dir}", flush=True)
    if notice := app_board_notice():
        print("注意：" + notice, flush=True)
    for board, entry in boards_listing()["boards"].items():      # 一式の無い機種（StackChan など）は、書き込み画面がその機種にアプリ・全体を書けない（DLS-326）
        if "problem" in entry:
            print("注意：" + entry["problem"], flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n中継サーバを終了します", flush=True)
    finally:
        server.server_close()


if __name__ == "__main__":
    main()

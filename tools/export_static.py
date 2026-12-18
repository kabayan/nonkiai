#!/usr/bin/env python3
"""設定・書き込みの画面（webui/）と、中継サーバ（model_flasher_server.py）の応答を、静的なファイルに書き出す。GitHub Pages のように、
静的なファイルしか配れない場所で画面を動かすため（DLS-249）。標準ライブラリのみ。

    python3 tools/export_static.py OUT_DIR          # OUT_DIR は、無いか空のディレクトリ
    python3 tools/export_static.py --strict OUT_DIR # 公開の同期（tools/sync_public.py）が付ける。下の「書かない」項や、配るアプリと組にならない起動語、機種の目印（NKBOARD1）が無い・不正な配るアプリがあれば、何も書かずに止まる

OUT_DIR に書くもの:
  - 画面のファイル: 中継サーバが配る webui/ の画面・JS・CSS・画像を、ファイル名のまま。index.html が設定の画面、model-flasher.html が書き込みの画面
    （中継サーバは / で書き込みの画面を配るが、Pages の入口は index.html なので、設定の画面になる。どちらの画面にも、相手へのリンクがある）。
  - api/…: 中継サーバが /api/… で返す応答。パスは同じ（/api/runs.json → OUT_DIR/api/runs.json）。model-builder は使わず（手元の声だけ）、
    config.json に "static": true が載る。画面はこれを見て、model-builder の欄を出さない。画面は api/… を、ページのある場所からの相対パスで取る。
  - .nojekyll: Pages が Jekyll を通さない（ファイルを加工しない）目印。

応答は、中継サーバのハンドラ（model_flasher_server.make_handler(static=True)）を、ソケットを使わずに呼んで作る。応答を作る実装は中継サーバの 1 本だけで、
ここには持たない（tools/test_export_static.py が、実際に起動した中継サーバの応答とバイト一致することを確かめる）。
どの api/… を書くかは、固定の入口（SEEDS）から、応答の JSON が指す "/api/…" の文字列をたどって決める（画面が取りに行く道と同じ）。配れない理由（problem）が
付いたもの（起動語の重みで、アプリの量子化の表と合わないものなど）は書かない（画面は選べなくしている）。手元の声が 1 つも無い・一覧に警告がある・
応答が 200 でないときは、止まる（壊れた公開物を黙って作らない）。
読む元は、このファイルがあるリポジトリの中だけ。公開の同期（tools/sync_public.py）は、HEAD から取り出した公開物の木の中のこのファイルを実行するので、
作業ツリーの未コミットの中身も、firmware/build も混ざらない。
"""
import argparse
import io
import json
import re
import sys
from pathlib import Path

import model_flasher_server as relay

PORT = 8095   # ハンドラの Host の検査に合わせる値（ソケットは使わない）
SEEDS = ("/api/config.json", "/api/runs.json", "/api/full.json", "/api/app.json", "/api/app.bin", "/api/dict.bin",
         "/api/userdict.bin", "/api/wake.json", "/api/migration.json", "/api/version.json",
         "/api/boards.json", "/api/talk.json")      # 機種ごとの一式の入口（DLS-326。StackChan の一式 /api/board/stackchan/… はここからたどる）
API_PATH = re.compile(r"/api/[A-Za-z0-9_-]+(\.[A-Za-z0-9]+)?(/[A-Za-z0-9_.-]+)*\Z")


class ExportError(Exception):
    """書き出せない（理由を画面に出す）。"""


class MemorySocket:
    """ソケットの代わりに、要求を読ませて応答を溜める。ハンドラの HTTP の解析・応答の作り方はそのまま通る。"""

    def __init__(self, request):
        self.input = io.BytesIO(request)
        self.output = io.BytesIO()

    def makefile(self, *args, **kwargs):
        return self.input

    def sendall(self, data):
        self.output.write(data)


def quiet(handler):
    """要求の記録（1 件ごとの行）を出さないハンドラ。"""
    class Quiet(handler):
        def log_request(self, code="-", size="-"):
            pass

        def log_message(self, format, *args):
            pass
    return Quiet


def fetch(handler, path):
    """path の応答の本文。200 でなければ ExportError（中継サーバが返した理由つき）。"""
    connection = MemorySocket(f"GET {path} HTTP/1.0\r\nHost: 127.0.0.1:{PORT}\r\n\r\n".encode())
    handler(connection, ("127.0.0.1", 0), None)
    head, _, body = connection.output.getvalue().partition(b"\r\n\r\n")
    status = int(head.split(b" ", 2)[1])
    if status != 200:
        try:
            reason = json.loads(body)["error"]
        except (ValueError, KeyError, TypeError):
            reason = body[:200].decode("utf-8", "replace")
        raise ExportError(f"{path}：応答が {status} です（{reason}）")
    length = re.search(rb"(?im)^content-length:\s*(\d+)", head)
    if not length or int(length.group(1)) != len(body):
        raise ExportError(f"{path}：応答の大きさが Content-Length と合いません")
    return body


def api_paths(value, skipped):
    """JSON の値の中の "/api/…" の文字列（画面が fetch するもの）。problem が付いた項（配れない理由つき）は skipped に足して飛ばす。"""
    if isinstance(value, str):
        if value.startswith("/api/"):
            yield value
    elif isinstance(value, list):
        for item in value:
            yield from api_paths(item, skipped)
    elif isinstance(value, dict):
        if value.get("problem"):
            skipped.append(f"{value.get('url') or value.get('id') or value.get('label')}：{value['problem']}")
            return
        for item in value.values():
            yield from api_paths(item, skipped)


def collect(version=None):
    """書き出すファイル {OUT_DIR からの相対パス: 中身} と、書かなかったもの（理由つき）。
    version: api/version.json に書く画面の版（DLS-298）。None ならこのリポジトリの git から読む（.git が無ければ null）。"""
    handler = quiet(relay.make_handler(relay.ModelBuilder(), "127.0.0.1", PORT, static=True, version=version))
    files, skipped = {}, []
    for url, (name, _mime) in relay.STATIC_FILES.items():
        if name not in files:                       # / と /model-flasher.html は同じファイル。/monitor は serial-monitor.html
            files[name] = fetch(handler, url)
    queue, seen = list(SEEDS), set()
    while queue:
        path = queue.pop(0)
        if path in seen:
            continue
        seen.add(path)
        if not API_PATH.fullmatch(path) or ".." in path.split("/"):
            raise ExportError(f"{path}：書き出せないパスです")
        files[path[1:]] = fetch(handler, path)
        if path.endswith(".json"):
            queue.extend(api_paths(json.loads(files[path[1:]]), skipped))
    listing = json.loads(files["api/runs.json"])
    if not listing["runs"]:
        raise ExportError("手元の声が 1 つもありません（artifacts/tts-r256 に幅 256 の声の重みが要ります）" +
                          ("：" + "。".join(listing["warnings"]) if listing["warnings"] else ""))
    if listing["warnings"]:
        raise ExportError("手元の声の一覧に警告があります：" + "。".join(listing["warnings"]))
    return files, skipped


def hex32(value):
    return "なし" if value is None else "0x%08x" % value


def strict_problems(files):
    """公開サイト用の検査（--strict）。起動語の一覧（api/wake.json）に、選べない項（配れない理由 problem がある）か、配るアプリ（api/app.bin。firmware/prebuilt）と
    組にならない項（appPairs が真でない。量子化の表の目印 NKSTT32L が無い・値が違う、または WKH3 を読める目印 NKSTT32WKH3 が無い）があれば、その理由の並びを返す。
    WKH2 までしか読めない前のアプリは NKSTT32L を同じ値で持つので、NKSTT32L の値だけでは組と言えない（DLS-268）。
    公開サイトは、選べない項を出さず、配るアプリと一緒に書ける起動語だけを出す（本体の中継サーバのように、理由つきで選べない項を並べない。DLS-260）。"""
    wake = json.loads(files["api/wake.json"])
    problems = []
    formats = wake.get("appWakeFormats")
    var_nc = wake.get("appWakeVarNc")
    for model in wake["models"]:
        label = f"起動語 {model['id']}（{model['name']}）"
        if model["problem"]:
            problems.append(f"{label}は選べません：{model['problem']}")
        elif not isinstance(formats, list) or relay.WAKE_WRITE_FORMAT not in formats:      # 中継サーバの appPairs だけを信じず、アプリが WKH3 を読める目印も照らす
            problems.append(f"{label}は、配るアプリ（firmware/prebuilt）が {relay.WAKE_WRITE_FORMAT} の重みを読める目印 NKSTT32{relay.WAKE_WRITE_FORMAT} を持たないので、一緒に書けません"
                            f"（{'アプリを読めません' if formats is None else '目印がありません。WKH2 までしか読めない前のアプリです'}。量子化の表の目印 NKSTT32L が同じ値でも、"
                            f"{relay.WAKE_WRITE_FORMAT} の重みは開かれず、聞き取りが始まりません）。既定のビルドで firmware/prebuilt を作り直してください（tools/make_prebuilt.py）")
        elif isinstance(var_nc, dict):
            model_nc = model.get("nc", wake.get("nc"))
            expected = relay.calc_wake_layout(model_nc, var_nc.get("encoderVersion")) if isinstance(model_nc, int) else None
            if (not model["appPairs"] or expected is None or expected["layoutId"] != model["layoutId"]
                    or not (var_nc.get("minNc", 99) <= model_nc <= var_nc.get("maxNc", 0))):
                problems.append(f"{label}（NC {model_nc}・layout_id {hex32(model['layoutId'])}）が、配るアプリの可変 intent 数対応の目印 NKSTT32V と合いません。"
                                "一緒に書けません。既定のビルドで firmware/prebuilt を作り直してください（tools/make_prebuilt.py）")
        elif not model["appPairs"] or wake["appLayoutId"] is None or wake["appLayoutId"] != model["layoutId"]:      # 中継サーバの appPairs だけを信じず、layout_id も照らす
            problems.append(f"{label}の layout_id {hex32(model['layoutId'])} が、配るアプリ（firmware/prebuilt）の目印 NKSTT32L {hex32(wake['appLayoutId'])} と合いません。"
                            "一緒に書けません。既定のビルドで firmware/prebuilt を作り直してください（tools/make_prebuilt.py）")
    return problems


# 配るアプリ（中継サーバが /api/app.bin・一式・移行用の一式で配るもの）の、書き出したパス。機種の目印（NKBOARD1）を読む（DLS-280）。
APP_PATHS = ("api/app.bin", "api/full/app.bin", "api/migration/app.bin",
             "api/board/stackchan/app.bin", "api/board/stackchan/full/app.bin", "api/board/stackchan/migration/app.bin")      # StackChan の一式（DLS-326）


def board_report(files):
    """配るアプリ（APP_PATHS のうち書き出したもの）の機種の目印（NKBOARD1。firmware/main/app_board_kind.c。DLS-280）を、中継サーバと同じ読み方（relay.app_board）で調べる。
    {"notices": 止めずに知らせる文, "problems": 公開（--strict）を止める理由}。
    書き込み画面は、機種の目印が無い・読めない形のアプリを、書く前に断る（どの機種向けか確かめられない。S.check・S.run・S.runFull。手元のファイルも一式も同じ）。
    公開サイトにそのアプリを置くと、「アプリを書く」「全体を書く」が必ず断られる。そこで、次のどちらも notices と problems の両方に入れる（書き出しは止めない。--strict が止める）:
      - 目印が無い（目印が入る前の古いビルド）
      - 目印はあるが読めない形（2 つ以上・NUL で終わらない・kind の形が違う）"""
    unmarked, invalid = [], []
    for name in APP_PATHS:
        if name not in files:
            continue
        mark = relay.app_board(files[name])
        if mark["invalid"]:
            invalid.append(f"{name}（{mark['count']} 個）")
        elif mark["kind"] is None:
            unmarked.append(name)
    notices = []
    if invalid:
        notices.append(f"{'・'.join(invalid)}の機種の目印（NKBOARD1）が不正です（2 つ以上ある、または形が違います）。書き込み画面は、このアプリを書く前に断ります")
    if unmarked:
        notices.append(f"{'・'.join(unmarked)}に機種の目印（NKBOARD1）がありません（目印が入る前の古いビルド）。書き込み画面は、このアプリを書く前に断ります（どの機種向けか確かめられません）。"
                       "ビルドして tools/make_prebuilt.py で firmware/prebuilt を作り直すと、目印が入ります")
    return {"notices": notices, "problems": list(notices)}


def export(out, strict=False, notices=None, version=None):
    """out（無いか空のディレクトリ）に書く。{相対パス: 大きさ} と、書かなかったものを返す。
    strict なら、起動語の一覧に選べない項・配るアプリと組にならない項があるときは、何も書かずに止まる（strict_problems）。配るアプリの機種の目印が無い・読めない形のときも止まる
    （board_report。書き込み画面がそのアプリを書けない）。notices にリストを渡すと、止めずに知らせる文（board_report の notices）を足す。"""
    out = Path(out)
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        raise ExportError(f"{out} は空のディレクトリではありません")
    files, skipped = collect(version)
    if strict and (problems := strict_problems(files)):
        raise ExportError("公開サイトの起動語に、選べない項か、配るアプリと組にならない項があります（--strict）：" + "。".join(problems))
    board = board_report(files)
    if strict and board["problems"]:
        raise ExportError("公開サイトのアプリを、書き込み画面は書けません（機種の目印 NKBOARD1 が無いか不正。--strict）：" + "。".join(board["problems"]))
    if notices is not None:
        notices.extend(board["notices"])
    files[".nojekyll"] = b""
    for name, data in sorted(files.items()):
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    return {name: len(data) for name, data in files.items()}, skipped


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("out", type=Path, help="書き出し先（無いか空のディレクトリ）")
    parser.add_argument("--strict", action="store_true",
                        help="起動語の一覧に、選べない項・配るアプリと組にならない項が 1 つでもあるか、配るアプリに機種の目印（NKBOARD1）が無い・不正なら、何も書かずに止まる（公開の同期用。tools/sync_public.py が付ける）")
    parser.add_argument("--version", help="画面の版（api/version.json。DLS-298）。省略するとこのリポジトリの git describe（.git が無ければ出さない）。tools/sync_public.py が元のコミットの版を渡す")
    args = parser.parse_args(argv)
    notices = []
    try:
        written, skipped = export(args.out, strict=args.strict, notices=notices, version=args.version)
    except ExportError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    for reason in skipped:
        print(f"書かなかったもの（配れない理由つき）：{reason}", file=sys.stderr)
    for notice in notices:
        print(f"注意：{notice}", file=sys.stderr)
    api = [name for name in written if name.startswith("api/")]
    print(f"{args.out} に {len(written)} ファイル、{sum(written.values()):,} B を書きました（画面 {len(written) - len(api) - 1}、api/ {len(api)}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())

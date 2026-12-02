#!/usr/bin/env python3
"""設定・書き込みの画面（webui/）と、中継サーバ（model_flasher_server.py）の応答を、静的なファイルに書き出す。GitHub Pages のように、
静的なファイルしか配れない場所で画面を動かすため（DLS-249）。標準ライブラリのみ。

    python3 tools/export_static.py OUT_DIR          # OUT_DIR は、無いか空のディレクトリ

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
         "/api/userdict.bin", "/api/wake.json", "/api/migration.json")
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
            skipped.append(f"{value.get('url') or value.get('id')}：{value['problem']}")
            return
        for item in value.values():
            yield from api_paths(item, skipped)


def collect():
    """書き出すファイル {OUT_DIR からの相対パス: 中身} と、書かなかったもの（理由つき）。"""
    handler = quiet(relay.make_handler(relay.ModelBuilder(), "127.0.0.1", PORT, static=True))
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
        raise ExportError("手元の声が 1 つもありません（firmware/data/sanotts/v5 に v5 の重みが要ります）" +
                          ("：" + "。".join(listing["warnings"]) if listing["warnings"] else ""))
    if listing["warnings"]:
        raise ExportError("手元の声の一覧に警告があります：" + "。".join(listing["warnings"]))
    return files, skipped


def export(out):
    """out（無いか空のディレクトリ）に書く。{相対パス: 大きさ} と、書かなかったものを返す。"""
    out = Path(out)
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        raise ExportError(f"{out} は空のディレクトリではありません")
    files, skipped = collect()
    files[".nojekyll"] = b""
    for name, data in sorted(files.items()):
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    return {name: len(data) for name, data in files.items()}, skipped


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("out", type=Path, help="書き出し先（無いか空のディレクトリ）")
    args = parser.parse_args(argv)
    try:
        written, skipped = export(args.out)
    except ExportError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    for reason in skipped:
        print(f"書かなかったもの（配れない理由つき）：{reason}", file=sys.stderr)
    api = [name for name in written if name.startswith("api/")]
    print(f"{args.out} に {len(written)} ファイル、{sum(written.values()):,} B を書きました（画面 {len(written) - len(api) - 1}、api/ {len(api)}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())

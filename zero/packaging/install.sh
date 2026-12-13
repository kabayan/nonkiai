#!/bin/sh
# Cardputer Zero に nonkiai を入れる（実機の上で、リポジトリの直下から）: sudo sh zero/packaging/install.sh <データのディレクトリ>
# データのディレクトリには model.bin・dict.bin・userdict.bin（区画と同じ大きさまで 0xFF で埋めたもの。zero/DESIGN.md）を置いておく。
# 入れる先: /usr/share/nonkiai（アプリとデータ）、/usr/share/APPLaunch/applications/nonkiai.desktop（ランチャーの一覧）、
#           /usr/share/APPLaunch/share/images/nonkiai.png（アイコン）
set -eu
DATA=${1:?usage: install.sh <data dir>}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN=$ROOT/build-zero/nonkiai-zero
[ -x "$BIN" ] || { echo "先にビルドする: cmake -S zero -B build-zero && cmake --build build-zero -j4"; exit 1; }
python3 -c "import PIL" 2>/dev/null || { echo "アイコンを作るのに Pillow が要る: sudo apt install python3-pil"; exit 1; }
install -d /usr/share/nonkiai/bin
install -m 755 "$BIN" /usr/share/nonkiai/bin/nonkiai-zero
install -m 755 "$ROOT/build-zero/nonkiai-say" /usr/share/nonkiai/bin/nonkiai-say
for f in model.bin dict.bin stt32w.bin; do install -m 644 "$DATA/$f" /usr/share/nonkiai/$f; done
# ユーザー辞書は、すでに入っていれば残す
[ -f /usr/share/nonkiai/userdict.bin ] || install -m 644 "$DATA/userdict.bin" /usr/share/nonkiai/userdict.bin
install -d /usr/share/nonkiai/songs
install -m 644 "$ROOT"/firmware/data/songs/S0*.txt /usr/share/nonkiai/songs/   # 歌（日本語の 3 曲）
install -m 644 "$HERE/nonkiai.desktop" /usr/share/APPLaunch/applications/nonkiai.desktop
# アイコン: Web 画面のアイコン（docs/icon-192.png）をランチャーの大きさ（90×90）にする
python3 -c "from PIL import Image; Image.open('$ROOT/docs/icon-192.png').convert('RGBA').resize((90, 90), Image.LANCZOS).save('/usr/share/APPLaunch/share/images/nonkiai.png')"
echo "入れた。ランチャーの一覧に出なければ: systemctl --user restart APPLaunch（pi のユーザーで）"

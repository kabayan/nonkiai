// 書き込みの画面の機種の照合（model-flasher-serial.js の boardPair・readFlashSize）の試験。node webui/model-flasher-board.test.cjs
// AtomS3R・EchoS3R と Cardputer はどちらもフラッシュ 8 MB。PSRAM の無い Cardputer に AtomS3R のアプリ（PSRAM 前提）を書くと起動しなくなるので、
// チップに入った PSRAM の有無（getPsramCap）で分け、分けられなければ端末に残るアプリの目印、それも無ければ書かない
'use strict';
const assert = require('assert');
const S = require('./model-flasher-serial.js');

const app = kind => { const b = new Uint8Array(4096); if (kind) b.set(Buffer.from(`NKBOARD1${kind}\0`), 64); return b; };
const ok = r => !r.problem && !r.needFlash;
const MB8 = 8192, MB16 = 16384;

// AtomS3R（PSRAM あり）: AtomS3R のアプリは書ける、Cardputer のアプリは断る
assert(ok(S.boardPair(app('atoms3r'), app(null), {kb:MB8, psram:1})));
assert(S.boardPair(app('cardputer'), app(null), {kb:MB8, psram:1}).problem);
// Cardputer（PSRAM なし）: 工場出荷のまま（目印なし）でも、AtomS3R のアプリは断る（この会話の発端の事故）。Cardputer のアプリは書ける
assert(S.boardPair(app('atoms3r'), app(null), {kb:MB8, psram:0}).problem);
assert(ok(S.boardPair(app('cardputer'), app(null), {kb:MB8, psram:0})));
// Cardputer に AtomS3R のアプリが書かれたまま（起動しない端末）: Cardputer のアプリで戻せる
assert(ok(S.boardPair(app('cardputer'), app('atoms3r'), {kb:MB8, psram:0})));
// PSRAM が読めない 8 MB: 残るアプリの目印で決める。目印が無ければ書かない
assert(ok(S.boardPair(app('cardputer'), app('cardputer'), {kb:MB8, psram:null})));
assert(S.boardPair(app('atoms3r'), app('cardputer'), {kb:MB8, psram:null}).problem);
assert(ok(S.boardPair(app('atoms3r'), app('atoms3r'), {kb:MB8, psram:null})));
assert(S.boardPair(app('atoms3r'), app(null), {kb:MB8, psram:null}).problem);
// 16 MB は StackChan（PSRAM の有無では分けない）
assert(ok(S.boardPair(app('stackchan'), app(null), {kb:MB16, psram:0})));
assert(S.boardPair(app('atoms3r'), app(null), {kb:MB16, psram:1}).problem);
// 機種の一覧（画面の表示と一式の選び方が使う）
assert.deepStrictEqual(S.boardKindsOf({kb:MB8, psram:1}), ['atoms3r']);
assert.deepStrictEqual(S.boardKindsOf({kb:MB8, psram:0}), ['cardputer']);
assert.deepStrictEqual(S.boardKindsOf({kb:MB8, psram:null}).sort(), ['atoms3r', 'cardputer']);

// readFlashSize が PSRAM の容量の符号も返す（読めなければ null）
(async () => {
  const loader = (psram) => ({getFlashSize: async () => MB8, chip: psram === undefined ? {} : {getPsramCap: async () => psram}});
  assert.deepStrictEqual(await S.readFlashSize(loader(1)), {kb:MB8, problem:null, psram:1});
  assert.deepStrictEqual(await S.readFlashSize(loader(0)), {kb:MB8, problem:null, psram:0});
  assert.deepStrictEqual(await S.readFlashSize(loader(undefined)), {kb:MB8, problem:null, psram:null});
  console.log('ok');
})().catch(e => { console.error(e); process.exit(1); });

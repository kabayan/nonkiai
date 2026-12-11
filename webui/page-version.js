'use strict';
// 画面の版（DLS-298）: 画面のコードのコミット。ファームの版と同じ git describe の形（未コミットの変更があれば -dirty）。
// 中継サーバ（tools/model_flasher_server.py）が api/version.json で返し、GitHub Pages の書き出しは同期した元のコミットを書く。
// 読めない・版が無い（git を読めないサーバ）・形が違うときは何も出さない。前置きは付けない（利用者「画面はいらない」）。
// 使い方: <span id="pageVersion"></span> を置き、このファイルを読み込む。data-prefix があれば版の前に付ける（のんきちゃんの画面の「 · 」）。
// 文字は textContent だけで入れる。
(() => {
  const VERSION_RE = /^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$/;

  async function readVersion(fetchFn) {
    const response = await fetchFn('api/version.json', { cache: 'no-store' });
    if (!response.ok) return '';
    const body = await response.json();
    const version = body && typeof body.version === 'string' ? body.version : '';
    return VERSION_RE.test(version) ? version : '';
  }

  async function render(el, fetchFn, prefix = '') {
    let version = '';
    try { version = await readVersion(fetchFn); } catch (_) { /* 読めなければ出さない */ }
    el.textContent = version ? prefix + version : '';
  }

  globalThis.nkPageVersion = { readVersion, render };
  const el = globalThis.document?.getElementById('pageVersion');
  if (el && typeof globalThis.fetch === 'function') render(el, globalThis.fetch.bind(globalThis), el.dataset?.prefix || '');
})();

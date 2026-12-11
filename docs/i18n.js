'use strict';
// 画面の日英の切り替え（DLS-323、DLS-288 の 3-A）。
// 日本語の文そのものを鍵にして英語の表（i18n-en.js の window.NK_I18N_EN.exact）を引く。各画面のコードは日本語のまま書き、
// 英語のときだけ、このファイルが DOM の文字・placeholder・title・aria-label・ボタンの value・<title> と alert / confirm / prompt を
// 英語に置き換える。JS が組み立てる文（「書き込み 3/16」など）は、文全体が表に無ければ表の断片を長い順に置き換える。
// 端末へ送る文（JS の変数・入力欄の値）は触らない。translate="no" の要素の中も触らない。
// 言語はブラウザ（localStorage の nk-lang）に覚え、既定は日本語。切り替えると画面を読み込み直す。
// ボタンで選んでいないときは、つないだ端末の声の言語（STATUS 0xA6）に合わせ、英語ならその場で英語にする（nkI18n.followDevice、
// 接続を切らないので読み込み直さない。覚えもしない）。ボタンで選んだ言語があればそちらを使う。
// 使い方: <head> に <script src="i18n.js"></script>（defer を付けない。ページのコードより先に alert を包む）。
// 表に無い断片は tools/i18n_extract.py --missing で見る。
(() => {
  const KEY = 'nk-lang';
  const JA = /[぀-ヿ㐀-鿿！-｠]/;
  const ATTRS = ['placeholder', 'title', 'aria-label', 'alt'];
  const SKIP = new Set(['SCRIPT', 'STYLE', 'TEXTAREA']);   // <pre> は状態の表示にも使うので訳す
  const store = (() => { try { return globalThis.localStorage; } catch (_) { return null; } })();
  const saved = store?.getItem(KEY);
  const chosen = saved === 'en' || saved === 'ja';   // ボタンで選んだことがある
  let lang = saved === 'en' ? 'en' : 'ja';
  let exact = null, pattern = null, patterns = [];

  function norm(s) { return s.replace(/\s+/g, ' ').trim(); }

  function load(table) {
    exact = new Map(Object.entries(table?.exact || {}));
    // 数の入る型（「残り 51 バイト」など）。[正規表現, 置き換え] の組。型で訳した残りの日本語は断片で置き換える
    patterns = (table?.patterns || []).map(([re, to]) => [new RegExp(re), to]);
    const keys = [...exact.keys()].filter(k => k.length > 1)   // 1 字の鍵（「上」など）は文全体が一致したときだけ使う（ほかの語の中を置き換えない）
     .sort((a, b) => b.length - a.length);
    pattern = keys.length ? new RegExp(keys.map(k => k.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('|'), 'g') : null;
  }

  // 1 つの文を訳す。表が無い・日本語が無い文はそのまま返す。
  function tr(s) {
    if (lang !== 'en' || !exact || typeof s !== 'string' || !JA.test(s)) return s;
    const lead = s.match(/^\s*/)[0], trail = s.match(/\s*$/)[0], core = norm(s);
    const hit = exact.get(core);
    if (hit !== undefined) return lead + hit + trail;
    let text = core;
    for (const [re, to] of patterns) if (re.test(text)) { text = text.replace(re, to); break; }
    if (!pattern || !JA.test(text)) return lead + text + trail;
    // 断片の境で英字どうしが詰まらないように空白を入れる（\u0001 は境の印）
    const out = text.replace(pattern, k => '\u0001' + exact.get(k) + '\u0001')
      .replace(/(\S)\u0001(?=\S)/g, (m, a) => /[A-Za-z0-9)\]%.,:;!?]/.test(a) ? a + ' ' : a)
      .replace(/\u0001/g, '')
      .replace(/（/g, ' (').replace(/）/g, ')').replace(/：/g, ': ')   // 1 字の鍵は断片に使わないので、残った全角の括弧・コロンをここで直す
      .replace(/ +([,.:;!?)])/g, '$1').replace(/ {2,}/g, ' ').replace(/^ /, '');
    return lead + out + trail;
  }

  function skipped(el) {
    for (let e = el; e; e = e.parentElement) {
      if (SKIP.has(e.tagName) || e.getAttribute?.('translate') === 'no' || e.isContentEditable) return true;
    }
    return false;
  }

  // 属性は要素そのものが textarea でも訳す（aria-label など）。値（入力の中身）は触らない
  function translateElement(el) {
    if (!el.getAttribute || el.getAttribute('translate') === 'no' || (el.parentElement && skipped(el.parentElement))) return;
    for (const a of ATTRS) {
      const v = el.getAttribute(a);
      if (v && JA.test(v)) { const t = tr(v); if (t !== v) el.setAttribute(a, t); }
    }
    if (el.tagName === 'INPUT' && /^(button|submit|reset)$/i.test(el.type) && JA.test(el.value)) el.value = tr(el.value);
  }

  function translateText(node) {
    const v = node.nodeValue;
    if (!v || !JA.test(v) || !node.parentElement || skipped(node.parentElement)) return;
    const t = tr(v);
    if (t !== v) node.nodeValue = t;
  }

  function walk(root) {
    if (root.nodeType === 3) { translateText(root); return; }
    if (root.nodeType !== 1 && root.nodeType !== 9) return;
    if (root.nodeType === 1) { if (root.getAttribute('translate') === 'no') return; translateElement(root); }
    // script・style・textarea の中の文字は translateText が飛ばす（要素の属性は訳すので、ここでは除かない）
    const it = document.createTreeWalker(root, 5 /* ELEMENT | TEXT */, {
      acceptNode: n => n.getAttribute?.('translate') === 'no' ? 2 /* REJECT */ : 1 /* ACCEPT */,
    });
    for (let n = it.nextNode(); n; n = it.nextNode()) n.nodeType === 3 ? translateText(n) : translateElement(n);
  }

  function start() {
    if (document.title && JA.test(document.title)) document.title = tr(document.title);
    if (document.body) walk(document.body);
    new MutationObserver(records => {
      for (const r of records) {
        if (r.type === 'characterData') translateText(r.target);
        else if (r.type === 'attributes') translateElement(r.target);
        else for (const n of r.addedNodes) walk(n);
      }
    }).observe(document.documentElement, { childList: true, subtree: true, characterData: true, attributes: true,
      attributeFilter: ATTRS.concat('value') });
    document.documentElement.classList.remove('nk-i18n-wait');
  }

  function setLang(next) {
    if (next !== 'en' && next !== 'ja') return;
    try { store?.setItem(KEY, next); } catch (_) { /* 覚えられなくても切り替えはしない */ }
    globalThis.location?.reload();
  }

  // 右上の切り替え。英語のときは「日本語」、日本語のときは「English」と出す（どちらの言葉の人も読める）
  function label(b) {
    b.textContent = lang === 'en' ? '日本語' : 'English';
    b.title = lang === 'en' ? '日本語に切り替える（画面を読み込み直します）' : 'Switch to English (reloads the page)';
  }

  function addSwitch() {
    if (!document.body || document.getElementById('nkLangSwitch')) return;
    const b = document.createElement('button');
    b.id = 'nkLangSwitch'; b.type = 'button'; b.setAttribute('translate', 'no');
    label(b);
    b.style.cssText = 'margin:0;font:12px system-ui,sans-serif;'
      + 'padding:3px 8px;border:1px solid #8888;border-radius:6px;background:#fffc;color:#333;cursor:pointer';
    b.addEventListener('click', () => setLang(lang === 'en' ? 'ja' : 'en'));
    const row = document.createElement('div');
    row.style.cssText = 'display:flex;justify-content:flex-end;margin-bottom:8px';
    row.append(b);
    const container = document.querySelector('main') || document.body;
    container.prepend(row);
  }

  const ready = fn => document.readyState === 'loading' ? document.addEventListener('DOMContentLoaded', fn) : fn();

  // 英語にする（読み込み時と、端末に合わせるとき）。日本語に戻すのは読み込み直しだけ
  function enableEnglish() {
    lang = 'en';
    if (globalThis.nkI18n) globalThis.nkI18n.lang = 'en';
    document.documentElement.lang = 'en';
    const b = document.getElementById('nkLangSwitch'); if (b) label(b);
    for (const name of ['alert', 'confirm', 'prompt']) {
      const orig = globalThis[name];
      if (typeof orig === 'function') globalThis[name] = (msg, ...rest) => orig.call(globalThis, tr(String(msg ?? '')), ...rest);
    }
    // 読み込み中は、表を読み終えるまで日本語がちらつかないように隠す（読めなくても 1.5 秒で出す）。端末に合わせるときは隠さない
    const hide = document.readyState === 'loading';
    if (hide) {
      const style = document.createElement('style');
      style.textContent = 'html.nk-i18n-wait body{visibility:hidden}';
      document.head?.append(style);
      document.documentElement.classList.add('nk-i18n-wait');
    }
    const fallback = setTimeout(() => document.documentElement.classList.remove('nk-i18n-wait'), 1500);
    const s = document.createElement('script');
    s.src = 'i18n-en.js';
    s.onload = () => { clearTimeout(fallback); load(globalThis.NK_I18N_EN); ready(start); };
    s.onerror = () => { clearTimeout(fallback); document.documentElement.classList.remove('nk-i18n-wait'); };
    document.head?.append(s);
  }

  // 端末の声の言語に合わせる。isEnglish は STATUS 0xA6 が英語（2）か。ボタンで選んだ言語があるときと、もう英語のときは何もしない
  function followDevice(isEnglish) {
    if (chosen || lang === 'en' || !isEnglish || typeof document === 'undefined') return false;
    enableEnglish();
    return true;
  }

  globalThis.nkI18n = { lang, tr, setLang, load, norm, followDevice };
  if (typeof document === 'undefined') return;
  document.documentElement.lang = lang;
  ready(addSwitch);
  if (lang === 'en') enableEnglish();
})();

'use strict';
// 接続と表示だけを担当し、検証・比較・書き込みは段階 A の核に任せる。
const C = ModelFlasherCore, S = ModelFlasherSerial;
const $ = id => document.getElementById(id);
const names = {app:'アプリ',model:'モデル',dict:'共通辞書',userdict:'ユーザー辞書',wake:'起動語',table:'区画表',params:'声の値の記録'};   // dict = 共通辞書（本辞書。すべての声で同じ）、userdict = 声ごと（声と組）
const FILE_KINDS = ['app','model','dict','userdict'];   // 手元のファイルを選べる対象。「書く」のチェックもこの 4 つにある（区画表はビルド済みのものだけ。「上書きする」のチェックが、一式の取得と選択を決める）
const USE_KINDS = [...FILE_KINDS,'wake'];               // 「書く」のチェックがある対象。起動語は手元のファイルを選べず、中継サーバの一覧（/api/wake.json）から選ぶだけ
let loader = null, transport = null, device = null, busy = false, checked = false, checkedMigration = false, generation = 0;   // checkedMigration: 照合で、区画表を実際に書き換えて model の置き場が動く（旧い表 → 新しい表）と分かった
let runs = [], runsBuilder = '', fullImage = null, wakeList = [];
let staticSite = false;   // 公開サイト（GitHub Pages）の静的なファイルで開いている（/api/config.json の static）。model-builder は使えず、builder・取り直しの指定は効かない
const selected = {};
const migrationItems = {};
// 5 段の案内（DLS-299・DLS-328）の状態。board = つないだ端末の機種（2 族: atoms3r / stackchan。null = 決まらない）、lang = 2 段目で選んだ言語、loading = 一覧の取得中
const wz = {board:null, lang:null, loading:false};   // 「上書きする」で選んだ一式（区画表・アプリ・ユーザー辞書）の項目。手で選び直すと別の object になるので、そちらは外さない
const size = n => `${Number(n).toLocaleString('ja-JP')} B`;
const supported = Boolean(navigator.serial && window.isSecureContext);
let moduleError = null;
// 画面を開いた時点で取得する。接続ボタンの同期処理では先にポート選択を始める。
const esptoolReady = supported ? import('https://unpkg.com/esptool-js@0.5.5/bundle.js').catch(error => {
  moduleError = error;
  $('support').hidden = false;
  $('support').textContent = '接続モジュールを取得できません：'+(error.message || error);
  update();
  return null;
}) : Promise.resolve(null);
const log = text => { $('log').textContent += text + '\n'; };
// アプリの起動語の量子化の表の目印（NKSTT32L。S.readAppLayout の戻り値）の表示。起動語は、書き込みの後に端末に載るアプリの目印が、書く起動語の layout_id と同じときだけ書ける。
const layoutText = mark => mark.count === 1 ? C.hex32(mark.layoutId) : mark.count === 0 ? 'なし（目印が入る前のアプリ）' : `${mark.count} 個（${mark.ids.map(C.hex32).join('、')}）で、値を決められません`;
// アプリの機種の目印（NKBOARD1。S.readAppBoard の戻り値）の表示（DLS-280）。書くアプリが端末の機種に合うかは、書く前に S.check・S.run・S.runFull が確かめる
// （端末の機種は、端末のフラッシュの大きさで決める。書くアプリに目印が無い・不正なら、書かずに断る）。device = 端末に残っているアプリの表示か（true）、書くアプリの表示か（false）。
const boardText = (mark, device) => mark.invalid ? `不正（${mark.count} 個ある、または形が違います）${device ? '' : '。このアプリは書けません'}`
  : mark.kind ?? (device ? 'なし（目印が入る前のアプリ、または空。端末の機種は、フラッシュの大きさで決めます）'
    : 'なし（このアプリは書けません。どの機種向けか確かめられないので、新しいビルドか、作り直した一式を選んでください）');
// 端末のフラッシュの大きさ（S.readFlashSize の戻り値 {kb, problem, psram}）の表示。端末の機種は、この大きさと PSRAM の有無で決める（S.BOARD_FLASH_KB。8 MB = atoms3r・cardputer、16 MB = stackchan）。
const flashText = flash => {
  if (!flash?.kb) return `読めません（${flash?.problem ?? '不明'}）。端末のアプリの目印があれば、それで機種を見ます`;
  const text = (flash.kb >= 1024 ? `${flash.kb / 1024} MB` : `${flash.kb} KB`) + (flash.psram == null ? '' : flash.psram > 0 ? '・PSRAM あり' : '・PSRAM なし'),
    kinds = S.boardKindsOf(flash);
  return kinds.length ? `${text}（機種 ${kinds.join('・')}）` : `${text}（この画面が知っている機種の大きさではありません。端末のアプリの目印があれば、それで機種を見ます）`;
};
// アプリが読める起動語の重みの形式の目印（NKSTT32WKH3。S.readAppWakeFormats の戻り値）の表示。この画面が書く起動語は WKH3 だけなので、WKH3 を読める目印が無いアプリには起動語を書けない
// （前のアプリは NKSTT32L を同じ値で持つが、WKH2 までしか読めない）。
const formatText = formats => formats.length ? formats.join('・') : 'なし（WKH2 までしか読めない前のアプリ、または目印が入る前のアプリ）';
// 可変 intent 数（NC）対応の目印（NKSTT32V。S.readAppWakeVarNc の戻り値）の表示（DLS-273）。目印が無い旧アプリでは空文字を返し、既存表示を変えない。
const varNcLine = varNc => !varNc || varNc.count === 0 ? ''
  : varNc.invalid ? `\n可変 intent 数対応（目印 NKSTT32V）：不正または重複（${varNc.count} 個）`
    : `\n可変 intent 数対応（目印 NKSTT32V）：エンコーダ版 ${varNc.encoderVersion}・${varNc.minNc}〜${varNc.maxNc} 出力（アプリ対応 ${varNc.appIntents}）`;
// 区画表が今の世代でない端末（旧い世代 = factory 0x1C0000・model 0x1D0000・0x170000、前の世代 = factory 0x1A0000・model 0x1B0000、
// DLS-234 の世代 = factory 0x1C0000・model 0x1D0000・0x190000・dict 0x360000、DLS-247 の世代 = factory 0x178000・model 0x188000・dict 0x322000・stt32w 0x602000）をつないでいる。
// 区画表の欄（移行、またはできないときの「全体を書く」の案内）を出すのは、このときだけ。今の世代（DLS-268）は dict・音声認識の重み（DLS-247 の世代からは 0x1000 だけ）も動くので、
// アプリとモデルだけを書いて表を替える移行にはできない。ビルド済みの区画表では、loadMigration が端末の表と並べて断り、案内を出す。
const staleDevice = () => Boolean(device) && S.isStaleLayout(device.layout);
// 出力頭の幅（decoder.hdown.weight の出力数 = decoder.hout.weight の入力数。ファームの NONKI_DEC_HEAD）の行。書けるのは幅 256 の声だけ（DLS-278）。
// アプリの幅は目印（NKFLAGS1）、声の幅は端末の model から読んだ実テンソルの幅。どちらかが 256 でない端末は、幅 256 のアプリと声を組にして書いて移す。
const widthLine = info => {
  const app = info.flags?.SAAN_DEC_HEAD ?? null, voice = info.modelWidth;
  const voiceText = !voice || voice.state === 'none' ? 'なし（空か書きかけ）' : voice.width !== null ? String(voice.width) : `測れません（${voice.problem}）`;
  const migrate = app !== C.DEC_HEAD_WRITABLE || (voice?.width ?? C.DEC_HEAD_WRITABLE) !== C.DEC_HEAD_WRITABLE
    ? `。この画面が書けるのは幅 ${C.DEC_HEAD_WRITABLE} の声だけです。幅が 256 でない端末は、幅 ${C.DEC_HEAD_WRITABLE} のアプリと幅 ${C.DEC_HEAD_WRITABLE} の声を組にして書いて移します（アプリとモデルをいっしょに、または「全体を書く」）` : '';
  return `出力頭の幅：アプリ ${app ?? '不明（目印なし）'} / 声 ${voiceText}${migrate}`;
};
// 「書く」のチェック。区画表には無く、区画表は「上書きする」のチェックが書くかどうかを決める。
const setUse = (kind, on) => { if (USE_KINDS.includes(kind)) $('use'+kind).checked = on; };
const isUsed = kind => kind === 'table' ? $('overwriteTable').checked : $('use'+kind).checked;
function items() { return Object.keys(selected).filter(isUsed).map(k => selected[k]); }
// 「上書きする」で選んだ一式を外す（外したものがあれば true）。手で選び直したものは、別の object なので外さない。
function dropMigration() {
  let dropped = false;
  for (const kind of Object.keys(migrationItems)) {
    if (selected[kind] === migrationItems[kind]) { delete selected[kind]; setUse(kind,false); $(kind+'State').textContent = '未選択'; dropped = true; }
    delete migrationItems[kind];
  }
  return dropped;
}
// 区画表の欄は、今の世代でない（旧い世代・前の世代の）端末をつないでいるときだけ出す。未接続・今の世代・ほかの端末では隠し、一式を外す
// （新しい表の端末に、ビルド済みの古いアプリが黙って書かれたことがある。つなぎ直しても、前の接続で選んだ一式は持ち越さない）。
function syncMigration() {
  const stale = staleDevice();
  $('tableTarget').hidden = !stale;
  if (!stale && dropMigration()) { checked = false; checkedMigration = false; }
}
// 端末の見出しにある intent の名前の一覧（WKH3 の 128〜511）の 1 行。読めないとき（WKH3 でない・名前の領域が不正）は空。出力番号は、端末が返す intent の番号と同じ（17 は起動語、18 は「歌って」）。
const wakeNamesLine = head => { const text = C.wakeNamesText(head); return text ? `\n名前（出力番号:名前）：${text}` : ''; };
// 起動語（stt32w）は、新しい世代の表で stt32w のある端末にだけ書ける。書けない理由を返す（未接続は null = 選べる。書けるかは照合で確かめる）。
function wakeProblem() {
  if (!device) return null;
  if (device.layout === 'legacy') return '旧い区画表の端末には、起動語は書けません（旧い世代のアプリは旧い形式の重み用のためです）。「全体を書く」で今の区画表とアプリにして、つなぎ直してください';
  if (!device.partitions.stt32w) return 'この端末の区画表に起動語の領域（stt32w）がありません。起動語は書けません';
  return null;
}
// 端末の今の起動語を出す。書けない端末（旧い世代・stt32w なし）では、選んでいた起動語を外して理由を出す（syncMigration と同じく、つなぎ直しても前の選択を持ち越さない）。
function syncWake() {
  const problem = wakeProblem();
  if (problem && selected.wake) { delete selected.wake; setUse('wake',false); $('wakeState').textContent = '未選択'; checked = false; checkedMigration = false; }
  $('wakeDevice').textContent = !device ? '端末の今の起動語：未接続（つなぐと、端末の stt32w から読んで表示します）'
    : `端末の今の起動語：${device.wake ? C.wakeText(device.wake) : '読めません（stt32w の区画がありません）'}` + wakeNamesLine(device.wake) + (problem ? '\n' + problem : '');
  return problem;
}
function update() {
  syncMigration();
  const wakeBlocked = Boolean(syncWake());
  $('btnFullFetch').disabled = busy;
  $('btnFullWrite').disabled = !loader || !fullImage || busy;
  $('btnConnect').disabled = !supported || Boolean(moduleError) || busy || Boolean(loader);
  $('btnDisconnect').disabled = !transport || busy && (Boolean(device) || Boolean(fullImage));
  $('btnCheck').disabled = !device || busy || !items().length;
  $('btnWrite').disabled = !device || busy || !checked;
  wizardUpdate();
  for (const k of FILE_KINDS) $('use'+k).disabled = busy;
  for (const id of ['usewake','btnRefreshWake','wakes']) $(id).disabled = busy || wakeBlocked;
  $('overwriteTable').disabled = busy || !staleDevice();
  for (const k of FILE_KINDS) $(k+'File').disabled = busy;
  for (const id of ['btnApp','btnDict','btnRefreshRuns','refreshCache','btnLoadRun','runs']) $(id).disabled = busy;
}
function invalidate() { checked = false; checkedMigration = false; $('hashResult').textContent = '照合待ち'; update(); }
async function release() {
  ++generation; const old = transport; loader = null; transport = null; device = null; checked = false; wz.board = null; $('wzBoard').textContent = '機種：未接続';
  try { await old?.disconnect(); } finally { update(); }
}
function setConnectionState(message, state = '') {
  const badge = $('connection');
  badge.textContent = message;
  badge.className = state ? `connection-state ${state}` : 'connection-state';
}
async function connect() {
  if (!supported || moduleError || busy) return;
  busy = true; update(); let timer;
  const token = ++generation;
  try {
    const portRequest = navigator.serial.requestPort({filters:[{usbVendorId:0x303a}]});
    const port = await portRequest;
    const esptool = await esptoolReady;
    if (!esptool) throw moduleError || Error('接続モジュールを取得できません');
    const {ESPLoader,Transport} = esptool;
    if (token !== generation) return;
    transport = new Transport(port,true); update();
    loader = new ESPLoader({transport,baudrate:921600,romBaudrate:115200,
      terminal:{clean(){},write:log,writeLine:log}});
    setConnectionState('USB Serial/JTAG をリセットして接続しています', 'busy');
    // esptool-js 自身のリセットと再試行を打ち切らず、切断で中止できる。
    timer = setTimeout(() => {
      if (token === generation) setConnectionState('接続を再試行中です。中止する場合は「切断」', 'busy');
    },20000);
    const current = loader;
    await current.main();
    if (token !== generation) return;
    let inspectError = null;
    try { device = await S.inspect(current); } catch (error) { device = null; inspectError = error; }
    if (token !== generation) return;
    if (inspectError) {      // 区画表の無い端末も、5 段の案内（全体を書く）に進めるよう、ここで抜けない
      $('deviceInfo').textContent = '未取得';
      setConnectionState(`端末に nonkiact2 のパーティション表がありません（${inspectError.message}）。「5. 書く」か、詳しい設定の『全体を書く』で idf.py flash と同じ一式を書けます`, 'error');
    } else {
    $('deviceInfo').textContent = `アプリの版：${device.version}\nアプリの機種（目印 NKBOARD1）：${boardText(device.board, true)}\nフラッシュの大きさ：${flashText(device.flash)}\n区画表：${S.layoutText(device.partitions)}\n` +
      Object.entries(device.partitions).map(([k,p]) => `${k}：0x${p.address.toString(16)} / ${size(p.size)}`).join('\n') + '\n' +
      `声（model）：${device.voice ? `重みの語彙 ${device.voice.vocab} 行（${device.voice.family}）` : '読めません（空、または書きかけ）'}\n` +
      `${widthLine(device)}\n` +
      `アプリが読める声の言語（目印 NKLANG1）：${langText(S.readAppLangs(device.app))}\n` +
      `アプリが読める起動語の重みの形式（目印 NKSTT32WKH3）：${formatText(S.readAppWakeFormats(device.app))}\n` +
      `アプリの起動語の量子化の表（目印 NKSTT32L）：${layoutText(S.readAppLayout(device.app))}\n` +
      `起動語（stt32w）：${device.wake ? C.wakeText(device.wake) + (device.wake.format === 'WKH3' ? `、layout_id ${C.hex32(device.wake.layoutId)}` : '') + wakeNamesLine(device.wake) : '区画がありません'}` +
      varNcLine(S.readAppWakeVarNc(device.app)) +
      (device.wake?.format === 'WKH3' && S.readAppWakeVarNc(device.app).count === 1 && !S.readAppWakeVarNc(device.app).invalid
        ? `\n起動語とアプリの intent 数：${S.wakeNcDiffNote(device.wake.nc, S.readAppWakeVarNc(device.app).appIntents)}` : '') + '\n' +
      C.KEYS.map(k => `${k}=${device.flags?.[k] ?? '不明'}`).join('\n');
    setConnectionState('接続しました（115200 → 921600）' +
      (S.isStaleLayout(device.layout) ? '。区画表が今の世代ではありません。今の区画表への移し方（移行か「全体を書く」か）は、下の「区画表の移行」の欄に出ます' : ''), 'ok');
    }
  } catch (error) {
    setConnectionState('接続できません：'+error.message, 'error');
    await release();
  } finally { clearTimeout(timer); busy = false; update(); }
  // 今の世代でない端末をつないだら、「上書きする」のチェックに合わせて一式を選ぶ（入っていれば、ボタンを押さなくても取得して選ぶ。移行にできない表なら案内を出す）。
  if (token === generation && staleDevice()) await applyOverwrite();
  if (token === generation && loader) await wizardConnected();
}
async function fetchLocal(url) {
  const response = await fetch(C.relayUrl(url),{cache:'no-store'});   // /api/… は api/…（画面からの相対）にして取る
  if (!response.ok) { let detail; try { detail = (await response.json()).error; } catch (_) {} throw Error(detail || `${staticSite ? '公開サイト' : '中継サーバ'}の応答：${response.status}`); }
  return response;
}
// 中継サーバの本辞書（/api/dict.bin）。model-builder の bundle のユーザー辞書を、辞書を書かずに書くとき、端末に載る本辞書が組の本辞書と同じかを
// 確かめる材料として、照合と書き込みが取る（同じ操作で辞書も書くときは取らない。S.check / S.run の options.relayDict）。
const relayDict = async () => new Uint8Array(await (await fetchLocal('/api/dict.bin')).arrayBuffer());
// DLS-309: アプリが読める声の言語（NKLANG1）。目印の無いアプリは英語の声に対応する前の版
function langText(read) {
  if (read.invalid) return '目印が不正（読める言語を確かめられません）';
  const text = read.langs.map(l => ({ja:'日本語', en:'英語'})[l] || l).join('・');
  return read.marker ? text : `${text}だけ（目印なし。英語の声に対応する前のアプリ）`;
}
async function select(kind, read, name, manifest, displayName = S.fileDisplayName(name)) {
  if (busy) return;
  delete selected[kind]; setUse(kind,false); invalidate(); busy = true; update();
  try {
    const source = await read(), bytes = new Uint8Array(source.bytes ?? source);
    let item;
    if (kind === 'model') item = await C.prepareModel(bytes,name,manifest);
    else if (kind === 'dict') {
      item = await C.prepareDict(bytes,name);
      // manifest = 英語の声の run の enDict（組の英語の dict 区画。DLS-306）。一覧の大きさ・SHA-256 と同じものだけを選ぶ
      if (manifest) {
        if (bytes.length !== manifest.bytes || item.sha !== manifest.sha256) throw Error('英語の辞書のイメージの大きさ・SHA-256 が一覧と違います。一覧を更新してください');
        item.enRun = manifest.run;
      }
    }
    else if (kind === 'userdict') item = await C.prepareUserdict(bytes,name,manifest);   // manifest = model-builder の run の userdict（bundle のユーザー辞書）。手元のファイルなどは無し
    else if (kind === 'wake') item = await C.prepareWake(bytes,name,manifest);
    else if (kind === 'table') {
      // 区画表として読めるか（MD5・重なり・必須区画）をここで確かめる。移行できるかは、端末の表と並べる照合で決まる。
      S.parsePartitionRows(bytes); item = {kind,bytes,sha:await C.sha256(bytes)};
    }
    else { const problem = await S.appProblem(bytes); if (problem) throw Error(problem); item = {kind,bytes,sha:await C.sha256(bytes)}; }
    const state = [`${name}：${size(bytes.length)}`, `SHA-256（書込データ）${item.sha.slice(0,12)}…`];
    if (kind === 'app') {
      const flags = S.readAppFlags(bytes);
      state.push(`版：${source.version ?? S.appVersion(bytes)}`);
      state.push(flags ? `フラグ目印：あり（${C.KEYS.map(k => `${k}=${flags[k]}`).join('、')}）` : 'フラグ目印：なし');
      state.push(`機種（目印 NKBOARD1）：${boardText(S.readAppBoard(bytes), false)}`);
      state.push(`読める声の言語（目印 NKLANG1）：${langText(S.readAppLangs(bytes))}`);
      state.push(`読める起動語の重みの形式（目印 NKSTT32WKH3）：${formatText(S.readAppWakeFormats(bytes))}`);
      state.push(`起動語の量子化の表（目印 NKSTT32L）：${layoutText(S.readAppLayout(bytes))}`);
      const varNc = S.readAppWakeVarNc(bytes);
      if (varNc.count > 0) state.push(varNcLine(varNc).slice(1));
    }
    if (kind === 'table') {
      const rows = S.parsePartitionRows(bytes).filter(p => ['factory','model'].includes(p.name));
      state.push('移行後の表：' + rows.map(p => `${p.name} 0x${p.address.toString(16)} / ${size(p.size)}`).join('、'));
    }
    if (kind === 'model') {
      if (/\.zip$/i.test(name)) state.push(`書込モデル：${size(item.bytes.length)}`);
      const voice = C.checkVoiceFlags(item.bytes, item.manifest.model);
      if (voice.vocab) state.push(`重みの語彙：${voice.vocab} 行（${voice.required.family}）。フラグの組は合っています`);
      state.push(`出力頭の幅：${C.weightsDecHead(item.bytes).width}（重みの実テンソルで測った値。bundle の申告と同じです）`);
      state.push('メモ：'+C.memoText(item.manifest.memo));       // モデルのコメント（無ければ「メモなし」）。textContent に入れるので HTML として解釈されない
      state.push(C.KEYS.map(k => `${k}=${item.manifest.model[k]}`).join('\n'));
      state.push('声の値：'+JSON.stringify(item.manifest.voice));
      state.push('歌い方の値：'+C.singText(item.manifest.voice.sing));       // voice.sing（DLS-291）。声の記録の NKVS に書く（USB の書き込みだけ。Bluetooth は NKVP の 96 B だけを書く）
      item.displayName = displayName;
      state.push('端末に書く名前：'+(displayName || '名前なし'));
    }
    if (kind === 'dict') {
      if (item.lang === 'en') {
        const head = C.readEnDictHeader(item.bytes, item.bytes.length);
        state.push(`英語の辞書のイメージ（NKEN）：辞書 ${head.dict.sha256.slice(0,12)}…・G2P ${head.g2p.sha256.slice(0,12)}…（英語の声と組で書きます。「照合」で、書いた後の声と組か確かめます）`);
      } else state.push('漢字辞書（K1D1）');
    }
    if (kind === 'userdict' && item.bundle) {
      state.push(`組の本辞書 SHA-256（dictSha256）${item.bundle.dictSha256.slice(0,12)}…（「照合」で、書いた後に端末に載る本辞書と同じと確かめられたときだけ書きます）`);
    }
    if (kind === 'wake') {
      state.push(`状態：${manifest.status}`);
      state.push(`layout_id ${C.hex32(manifest.layoutId)}（アプリの量子化の表と同じでないと、端末は聞き取りを始めません。「照合」で、アプリとの組を確かめます）`);
      const names = C.wakeNamesText({format:'WKH3', names:item.wake.names});
      if (names) state.push(`名前（出力番号:名前）：${names}`);
      const activeApp = (selected.app && isUsed('app') ? selected.app.bytes : device?.app) || null;
      const activeVarNc = activeApp ? S.readAppWakeVarNc(activeApp) : null;
      if (activeVarNc && activeVarNc.count === 1 && !activeVarNc.invalid && item.wake.nc)
        state.push(`intent 数の差：${S.wakeNcDiffNote(item.wake.nc, activeVarNc.appIntents)}`);
    }
    selected[kind] = {...item,kind}; setUse(kind,true);
    $(kind+'State').textContent = state.join('\n');
  } catch (error) { $(kind+'State').textContent = error.message; }
  finally { busy = false; update(); }
}
// refresh: 中継サーバに、保存してある一覧の情報（flags）を使わず bundle から取り直させる（「キャッシュを消して取り直す」）。一覧の要求だけに付ける。
function builderRequest(path, builder = $('builderUrl').value.trim(), refresh = false) {
  if (staticSite) return path;   // 静的なファイルに問い合わせの値は効かない（model-builder は使えない）。付けない
  return path + (path.includes('?') ? '&' : '?') + 'builder=' + encodeURIComponent(builder) + (refresh ? '&refresh=1' : '');
}
// 公開サイトの静的なファイルで開いているとき（/api/config.json の static が true）。model-builder の URL の欄と「キャッシュを消して取り直す」は使えないので隠し、説明を出す。
function enterStaticSite() {
  staticSite = true;
  $('builderUrl').value = '';
  for (const id of ['builderRow','refreshCacheLabel','modelNote']) $(id).hidden = true;   // modelNote = model-builder の run が先に出るという説明（公開サイトには当てはまらない。staticNote が代わりに説明する）
  $('staticNote').hidden = false;
}
$('builderUrl').addEventListener('input',() => {
  runs = []; runsBuilder = ''; $('runs').textContent = '';
  const option = document.createElement('option'); option.value = ''; option.textContent = 'モデルを選んでください';
  $('runs').appendChild(option); $('runs').value = '';
  $('catalogState').textContent = 'URL を変えたので一覧を取り直してください';
});
fetchLocal('/api/config.json').then(response => response.json()).then(config => {
  if (config.static === true) return enterStaticSite();
  if (!$('builderUrl').value) $('builderUrl').value = config.builder;
}).catch(error => { $('catalogState').textContent = error.message; });
async function refreshRuns() {
  if (busy) return;
  busy = true; update();
  try {
    const builder = $('builderUrl').value.trim();
    const catalog = await (await fetchLocal(builderRequest('/api/runs.json',builder,$('refreshCache').checked))).json();
    if (builder !== $('builderUrl').value.trim()) return;
    runs = catalog.runs; runsBuilder = builder;
    $('runs').textContent = '';
    const empty = document.createElement('option'); empty.value = ''; empty.textContent = 'モデルを選んでください'; $('runs').appendChild(empty);
    runs.forEach((r,i) => {
      const option = document.createElement('option'); option.value = String(i);
      option.textContent = `${r.voice} / ${r.label} / ${Number.isFinite(r.updatedAt) ? new Date(r.updatedAt*1000).toLocaleString('ja-JP') : '日時不明'} / ${size(r.blobBytes)}`;
      $('runs').appendChild(option);
    });
    $('catalogState').textContent = `${runs.length} 件。${(catalog.warnings || []).join('。')}`;
    // 取り直しは 1 回きりにする。チェックを残すと、次からの「声の一覧を取得」も毎回すべての bundle を取り直して遅くなる。失敗したときは残す（そのまま取り直せる）。
    $('refreshCache').checked = false;
  } catch (error) { $('catalogState').textContent = error.message; }
  finally { busy = false; update(); }
}
async function check() {
  if (!device || busy || !items().length) return null;
  let checkedResult = null;
  checked = false; checkedMigration = false; busy = true; update();
  try {
    const result = await S.check(loader,items(),{relayDict});
    $('hashResult').textContent = result.skipped.map(k => `${names[k]}：書き込み不要`).concat(result.changed.map(p => `${names[p.target]}：違います（書き込み対象）`)).join('\n');
    $('compatibility').textContent = ['形・容量・モデルのフラグを確認しました', ...(result.notes || []),
      ...(result.migration ? ['区画表を新しくします（旧い表 → 新しい表）。書き始めに、旧い表が指す model の先頭を無効にします（アプリを書いた後に切れても、旧い声を新しいアプリのフラグで鳴らさないため）。途中で止まると、もう一度書くまで声が出ません'] : []),
      ...(result.warnings || [])].join('\n'); checked = true; checkedMigration = result.migration; checkedResult = result;
  } catch (error) { $('compatibility').textContent = '書き込めません：'+error.message; }
  finally { busy = false; update(); }
  return checkedResult;
}
async function write() {
  if (!device || busy || !checked) return;
  // 区画表を実際に書き換えるのは、照合で分かった移行のときだけ。端末と同じ区画表を付けただけなら移行ではない（確認も出さない）。
  const migrating = checkedMigration;
  if (migrating && !confirm('区画表を新しい世代に書き換えます。書き始めに、旧い表が指す model の先頭を無効にするので、途中で止まると、もう一度書くまで声が出ません。' +
      '今のアプリ・モデル（旧い声）は新しいものに置き換わり、元には戻せません。辞書・音声認識の重み・設定は残ります。' +
      '区画表は最後に書くので、途中で失敗しても旧い表のまま、もう一度書けます。書きますか？')) return;
  busy = true; checked = false; update();
  try {
    const result = await S.run(loader,items(),{relayDict,onProgress:p => {
      $('phase').textContent = names[p.target]+'を書き込み中'; $('progress').value = 100*p.bytes/p.total;
      $('progressText').textContent = `${size(p.bytes)} / ${size(p.total)}（${Math.round(100*p.bytes/p.total)}%）`;
      $('rate').textContent = `${size(Math.round(p.speed))}/秒・残り約 ${Math.ceil(p.remaining)} 秒`;
    }});
    $('hashResult').textContent = result.invalidated.map(i => `旧い model の先頭 4 KB（0x${i.address.toString(16)}）：書き込みの前に無効にしました`)
      .concat(result.skipped.map(k => `${names[k]}：${result.recommitted.includes(k) ? '本体の書き込み不要・先頭 4 KB の再確定・全体 MD5 照合成功' : '書き込み不要'}`))
      .concat(result.completed.map(k => `${names[k]}：書き込み・MD5 照合成功`)).join('\n');
    $('compatibility').textContent = [...(result.notes || []),...(result.warnings || [])].join('\n');
    if (!result.ok) {
      // 区画表を移すときの案内。区画表は最後に書くので、その前の失敗では旧い表のまま（旧い model は無効にしてあるので、声は出ない）。
      // 表そのものの書き込み中の失敗だけが、起動しない恐れがある。
      const tableHint = !migrating ? '' : result.phase === 'table'
        ? '。区画表の書き込み中に失敗しました。区画表が壊れると端末が起動しません。起動しないときは「全体を書く」で書き直してください'
        : result.pending.includes('table') ? `。区画表はまだ書いていません（旧いまま）。${result.invalidated.length ? '旧い声は無効にしたので、書き直すまで声は出ません。'
          : result.phase === '旧い model の無効化' ? '旧い声が使えなくなっているかもしれません。' : ''}つなぎ直して「照合」からやり直せます` : '';
      throw Error(`${result.phase}：${result.error.message}。未完了：${result.pending.map(k => names[k]).join('、')}${tableHint}`);
    }
    $('result').textContent = '完了しました。端末をリセットしました。新しい中身での起動を確認してください' +
      (migrating ? '。区画表も新しくなりました（再接続すると「新しい世代」と出ます）' : '') +
      (result.completed.includes('wake') ? '。起動語は、書いた語で呼びかけて聞き取りが始まるか確かめてください' : '');
    $('phase').textContent = '完了'; await release(); setConnectionState('リセット後は再接続してください');
  } catch (error) { $('result').textContent = '完了できません：'+error.message; }
  finally { busy = false; update(); }
}
// 機種ごとの一式（DLS-326）。中継サーバは AtomS3R 系の一式を /api/full.json・/api/app.*・/api/migration.json で、StackChan の一式を
// /api/board/stackchan/… で配り、入口の一覧を /api/boards.json に出す。つないだ端末の機種（フラッシュの大きさ。決まらなければ端末に残るアプリの目印）で選ぶ。
// AtomS3R 系は今までどおり /api/… を取る（boards.json は取らない）。つないでいない・機種が決まらないときは取らず、先につなぐよう求める（DLS-327。利用者の決定。
// 推測で AtomS3R 系の一式を取ると、StackChan に書こうとして断られるまで取り違えに気づけない）。書く前には S.check・S.runFull も機種を照らす。
const BOARD_DEFAULT = 'atoms3r';
const DEFAULT_SET = {kind:BOARD_DEFAULT, full:'/api/full.json', app:'/api/app.json', appBin:'/api/app.bin', migration:'/api/migration.json'};
async function deviceBoard() {
  let flash = device?.flash, mark = device?.board?.kind ?? null;
  if (!device && loader) {                                   // 区画表の無い端末（全体を書く前）: 大きさを読み、残っているアプリの目印も読む
    flash = await S.readFlashSize(loader);
    try { mark = S.readAppBoard(await loader.readFlash(0x10000,4096)).kind; } catch (_) { /* 目印の無い端末として扱う */ }
  }
  const kinds = S.boardKindsOf(flash);                       // 大きさと PSRAM の有無で決まる機種（決まらなければ、残っているアプリの目印がその中にあるときだけ使う）
  return kinds.length === 1 ? kinds[0] : kinds.length > 1 ? (kinds.includes(mark) ? mark : null) : mark;
}
async function boardSet() {
  if (!loader) throw Error('先に端末をつないでください（つないだ端末の機種〔AtomS3R 系・StackChan〕の一式を取ります）');
  const kind = await deviceBoard();
  if (!kind) throw Error('端末の機種を決められません（フラッシュの大きさが読めず、端末に残っているアプリにも機種の目印がありません）。端末をつなぎ直してから、もう一度取ってください');
  if (kind === BOARD_DEFAULT) return DEFAULT_SET;
  const listing = await (await fetchLocal('/api/boards.json')).json(), entry = listing.boards?.[kind];
  if (!entry) throw Error(`${staticSite ? '公開サイト' : '中継サーバ'}は、端末の機種（${kind}）の一式を持っていません`);
  if (entry.problem) throw Error(entry.problem);
  return {...entry, kind};
}
async function fetchFull() {
  if (busy) return;
  fullImage = null; busy = true; update(); $('fullState').textContent = '一式を取得中';
  try {
    const set = await boardSet();
    const meta = await (await fetchLocal(set.full)).json(), files = [];
    if (!Array.isArray(meta.files) || !meta.files.length) throw Error('一式が空です');
    for (const file of meta.files) {
      const bytes = new Uint8Array(await (await fetchLocal(file.url)).arrayBuffer());
      if (bytes.length !== file.bytes || await C.sha256(bytes) !== file.sha256) throw Error(file.name+' の大きさ・SHA-256 が一致しません');
      files.push({...file,bytes});
    }
    fullImage = {...meta,files,set};
    // 一式の各ファイルが、一式の区画表の書く先の区画に収まるか。収まらない一式は、書くと後ろの区画（ユーザー辞書など）を壊すので、取得したときに知らせる（書く操作でも S.runFull が止める）
    // アプリと声の出力頭の幅（256 で同じ）も、取得したときに知らせる（DLS-278。書く操作でも S.runFull が止める）
    const fit = S.fullImageProblem(fullImage) || S.fullImageWidthProblem(fullImage);
    $('fullState').textContent = `一式の機種：${meta.board ?? '不明'}\n` + files.map(f => `${f.name} / 0x${f.address.toString(16)} / ${size(f.bytes.length)} / SHA-256 ${f.sha256.slice(0,12)}`).join('\n') + (fit ? '\n⚠️ この一式は書けません：' + fit : '');
  } catch (error) { $('fullState').textContent = '取得できません：'+error.message; }
  finally { busy = false; update(); }
}
// 「全体を書く」でユーザー辞書が残るか。端末の世代だけでは決めない: 中継サーバは firmware/build を先に配るので、古いビルドが残っていると
// 旧い世代の一式（末尾まで littlefs）が来て、今の userdict（0x795000）を上書きしうる（/dls-review の指摘）。配られた一式の区画表の userdict の行が
// 端末の行と位置・大きさとも同じで、一式のどのファイルもその範囲に書かないときだけ「残る」とする。
function userdictKept(image) {
  const now = device && device.partitions && device.partitions.userdict;
  const tableFile = image.files.find(f => f.name === 'partition-table');
  if (!now || !tableFile) return false;
  let next;
  try { next = S.parsePartitions(tableFile.bytes).userdict; } catch (error) { return false; }
  if (!next || next.address !== now.address || next.size !== now.size) return false;
  return !image.files.some(f => f.address < now.address + now.size && f.address + f.bytes.length > now.address);
}
function fullImageLayout(image) {
  const tableFile = image.files.find(f => f.name === 'partition-table');
  try { return tableFile ? S.layoutOf(S.parsePartitions(tableFile.bytes)) : null; } catch (error) { return null; }
}
async function writeFull() {
  if (!loader || !fullImage || busy) return;
  // 一式の各ファイルが、一式の区画表の書く先の区画に収まるかを、確認の前に確かめる（収まらない分は後ろの区画を上書きして壊す。S.fullImageProblem。S.runFull も同じ検査で止める）。
  // アプリと声の出力頭の幅（256 で同じ）も確かめる（DLS-278。S.runFull も同じ検査で止める）。
  const fit = S.fullImageProblem(fullImage) || S.fullImageWidthProblem(fullImage);
  if (fit) { $('result').textContent = '完了できません：' + fit; return; }
  // 一式のアプリが端末の機種に合うか（DLS-280。S.runFull も、消す前に同じ検査で止める）を、確認の前に確かめる。機種の目印の無い一式・別の機種の一式は、確認を出さずに断る。
  // 通ったときの board.note（どの機種と見たか。大きさを読めず目印で決めた・別の機種のアプリが残っていた、も言う）は、確認の文に入れる（この経路には照合の欄が無い）。
  busy = true; update(); let board;
  try { board = await S.fullBoardCheck(loader,fullImage.files.find(f => f.address === 0x10000)?.bytes); } finally { busy = false; update(); }
  if (board.problem) { $('result').textContent = '完了できません：' + board.problem + '。端末をつないだまま「中継サーバの一式を取得」を押し直すと、端末の機種の一式を取ります'; return; }
  // 今の世代の端末に、今の世代の一式を書くなら userdict は位置が同じで残る。DLS-247 の世代（userdict 0x795000 / 0x6B000）も同じ位置・大きさなので、新しい表でも残る（userdictKept が一式の表と端末の表で確かめる）。
  // 旧い世代・前の世代・DLS-234 の世代・独自の表では、新しい表で userdict が 0x795000 へ動き、
  // 旧い位置は、旧い世代・前の世代（0x620000）なら新しい stt32w の中になって上書きされ、DLS-234 の世代（0x7E0000）なら新しい userdict の区画の途中に残骸として残る（区画の先頭が SUD1 でないので使われない）。
  // どちらも書き込み済みのユーザー辞書は残らない（書いた後に別に書く）。
  const staleNote = fullImageLayout(fullImage) === 'current' ? ''
    : '⚠️ 取得した一式の区画表は今の世代ではありません（firmware/build が古いビルドのままかもしれません）。';
  const userdictNote = userdictKept(fullImage) ? '設定（nvs）とユーザー辞書（userdict）は残ります。'
    : device && device.layout === 'current' ? '設定（nvs）は残ります。ユーザー辞書は、この一式が userdict の範囲にも書くので残りません。書いた後に、ユーザー辞書を別に書いてください。'
    : device && device.layout === 'dls247' ? '設定（nvs）は残ります。ユーザー辞書は、この一式が userdict の範囲にも書くか、一式の区画表の userdict の位置が端末と違うので残りません。書いた後に、ユーザー辞書を別に書いてください。'
    : '設定（nvs）は残ります。ユーザー辞書は、新しい区画表では置き場所（0x795000、438,272 B）が変わるので残りません。書いた後に、ユーザー辞書を別に書いてください。';
  const boardNote = board.note ? board.note + '。' : '';
  if (!confirm(device === null
    ? '端末の今のファーム・設定・データは上書きまたは消去され、元に戻せません（nvs・phy_init・userdict も空にします）。' + boardNote + '保存せずに全体を書きますか？'
    : staleNote + 'idf.py flash と同じ一式を書きます。今のアプリ・モデル・辞書・音声認識の重みは上書きされ元に戻せません。' + userdictNote + boardNote + '書きますか？')) return;
  busy = true; checked = false; update();
  try {
    const result = await S.runFull(loader,fullImage,{eraseUncovered:device === null,onProgress:p => {
      $('phase').textContent = p.target+'を書き込み中'; $('progress').value = 100*p.bytes/p.total;
      $('progressText').textContent = `${size(p.bytes)} / ${size(p.total)}（${Math.round(100*p.bytes/p.total)}%）`;
      $('rate').textContent = `${size(Math.round(p.speed))}/秒・残り約 ${Math.ceil(p.remaining)} 秒`;
    }});
    $('hashResult').textContent = result.completed.map(k => `${k}：書き込み・MD5 照合成功`).join('\n');
    if (!result.ok) throw Error(`${result.phase}：${result.error.message}。未完了：${result.pending.join('、')}`);
    $('result').textContent = '完了しました。端末をリセットしました。新しい中身での起動を確認してください';
    $('phase').textContent = '完了';
  } catch (error) { $('result').textContent = '完了できません：'+error.message; }
  finally {
    try { await release(); setConnectionState('リセット後は再接続してください'); }
    finally { busy = false; update(); }
  }
}
$('btnFullFetch').addEventListener('click',fetchFull);
$('btnFullWrite').addEventListener('click',writeFull);
$('btnConnect').addEventListener('click',connect);
$('btnDisconnect').addEventListener('click',async () => { try { await release(); } catch (e) { log(e.message); } setConnectionState('切断しました'); });
$('btnCheck').addEventListener('click',check); $('btnWrite').addEventListener('click',write);
for (const kind of USE_KINDS) $('use'+kind).addEventListener('change',invalidate);
for (const kind of FILE_KINDS) {
  $(kind+'File').addEventListener('change',() => {
    const file = $(kind+'File').files[0];
    if (file) return select(kind,() => file.arrayBuffer(),file.name);
    delete selected[kind]; invalidate();
  });
}
const selectRelayApp = () => select('app',async () => {
  const set = await boardSet();                             // つないだ端末の機種のアプリ（DLS-326）
  const meta = await (await fetchLocal(set.app)).json();
  const bytes = await (await fetchLocal(set.appBin)).arrayBuffer();
  if (bytes.byteLength !== meta.bytes || await C.sha256(new Uint8Array(bytes)) !== meta.sha256) throw Error('アプリの大きさ・SHA-256 が一致しません');
  return {bytes,version:meta.version};
},'app.bin（中継サーバ）');
$('btnApp').addEventListener('click',selectRelayApp);
$('btnDict').addEventListener('click',() => select('dict',async () => (await fetchLocal('/api/dict.bin')).arrayBuffer(),'dict.bin（中継サーバ）'));
// 今の世代でない端末の表を、アプリとモデルの位置だけが動く新しい表に移す一式。区画表とアプリは firmware/prebuilt のもの（build-info.json と合うものだけを中継サーバが配る）。
// 取得すると区画表・アプリ・ユーザー辞書が選ばれ、モデル（v5 の声）は「モデル」で選ぶ。3 つとも取れて選べたときだけ選ぶ（一部だけ選ばない）。
// 取れなかったとき・選べなかったときは tableState に理由を出し、チェックは入れたままにする（外して入れ直すと取り直す）。
// 配られた区画表が移行にできない表（factory と model 以外も動く表。DLS-234 のビルド済みの表は、旧い世代・前の世代から dict・stt32w・userdict も動く）のときは、
// 端末の表と並べて先に断り（区画表だけを取って確かめ、アプリとユーザー辞書は取らない）、何も選ばずに「全体を書く」を案内する。
async function loadMigration() {
  if (busy || !staleDevice() || !$('overwriteTable').checked) return;
  busy = true; update(); $('tableState').textContent = '一式を取得中';
  let got;
  try {
    const meta = await (await fetchLocal((await boardSet()).migration)).json();    // 端末の機種の一式の区画表とアプリ（DLS-326）
    const part = async entry => {
      const bytes = await (await fetchLocal(entry.url)).arrayBuffer();
      if (bytes.byteLength !== entry.bytes || await C.sha256(new Uint8Array(bytes)) !== entry.sha256) throw Error(entry.url+' の大きさ・SHA-256 が一致しません');
      return bytes;
    };
    const table = await part(meta.table);
    let problem = null;
    try { problem = S.migrationProblem(device.rows, new Uint8Array(table)); }
    catch (_) { /* 壊れた区画表は、下の select('table') が理由を出す */ }
    if (problem) { $('tableState').textContent = '区画表の移行にはできません：' + problem; return; }
    got = {meta, table, app:await part(meta.app), userdict:await (await fetchLocal('/api/userdict.bin')).arrayBuffer()};
  } catch (error) { $('tableState').textContent = '取得できません：'+error.message+'。チェックを外して入れ直すと、取り直します'; return; }
  finally { busy = false; update(); }
  await select('app',async () => ({bytes:got.app,version:got.meta.app.version}),'app.bin（firmware/prebuilt）');
  await select('userdict',async () => got.userdict,'userdict_region.bin（中継サーバ）');
  await select('table',async () => got.table,'partition-table.bin（firmware/prebuilt）');
  if (selected.app && selected.userdict && selected.table) {
    for (const kind of ['app','userdict','table']) migrationItems[kind] = selected[kind];
    $('tableState').textContent += `\nビルド元：${got.meta.sourceCommit ? got.meta.sourceCommit.slice(0,10) : '不明'}${got.meta.sourceDirty ? '（未コミットの変更を含む）' : ''}\n` +
      'アプリ・ユーザー辞書も選びました。モデルは上で v5 の声を選び、「照合」→「書き込む」を押します（上書きしないときは、チェックを外します）';
  } else {
    const reasons = ['app','userdict','table'].filter(k => !selected[k]).map(k => `${names[k]}：${$(k+'State').textContent}`);
    for (const kind of ['app','userdict','table']) { delete selected[kind]; setUse(kind,false); }
    invalidate();
    $('tableState').textContent = '移行の一式を選べませんでした（どれも選んでいません）。\n' + reasons.join('\n');
  }
}
// 「上書きする」のチェックに合わせる（今の世代でない端末をつないでいるときだけ）。入っていれば一式を取得して選び、外れていれば一式を外す。
async function applyOverwrite() {
  if (busy || !staleDevice()) return;
  if ($('overwriteTable').checked) return loadMigration();
  const dropped = dropMigration();
  $('tableState').textContent = '上書きしません（区画表・アプリ・ユーザー辞書は選んでいません）';
  if (dropped) invalidate();
}
$('overwriteTable').addEventListener('change',applyOverwrite);
// 起動語の一覧（中継サーバの /api/wake.json）。配れないもの（problem あり）は理由つきで出し、選べなくする。
async function refreshWake() {
  if (busy) return;
  busy = true; update();
  try {
    const list = await (await fetchLocal('/api/wake.json')).json();
    if (!Array.isArray(list.models)) throw Error('起動語の一覧を読めません');
    wakeList = list.models.map(model => ({...model,nc:model.nc ?? list.nc}));
    $('wakes').textContent = '';
    const empty = document.createElement('option'); empty.value = ''; empty.textContent = '起動語を選んでください'; $('wakes').appendChild(empty);
    wakeList.forEach((model,i) => {
      const option = document.createElement('option'); option.value = String(i); option.disabled = Boolean(model.problem);
      option.textContent = `${model.name} / ${model.status}` + (model.problem ? ` / 使えません：${model.problem}` : '');
      $('wakes').appendChild(option);
    });
    const current = selected.wake ? wakeList.findIndex(model => model.id === selected.wake.wake.id) : -1;    // 選んでいた起動語があれば、一覧を取り直しても選んだままにする
    $('wakes').value = current >= 0 ? String(current) : '';
    // 中継サーバが配るアプリ（/api/app.bin）の目印。一緒に書く（同じ操作でアプリも書く）ときの目安（書けるかは、選んだアプリのイメージの目印で、照合のときに決まる）
    const relayVarNc = list.appWakeVarNc && typeof list.appWakeVarNc === 'object'
      ? `\n中継サーバのアプリ（/api/app.bin）は可変 intent 数対応（目印 NKSTT32V、エンコーダ版 ${list.appWakeVarNc.encoderVersion}・${list.appWakeVarNc.minNc}〜${list.appWakeVarNc.maxNc} 出力・アプリ対応 ${list.appWakeVarNc.appIntents}）です`
      : '';
    const relayMark = relayVarNc ? relayVarNc : list.appLayoutId === undefined ? '' : list.appLayoutId === null
      ? '\n中継サーバのアプリ（/api/app.bin）の起動語の量子化の表の目印（NKSTT32L）を読めません（目印が入る前の古いビルド、または目印が 2 つ以上）。起動語と一緒に書けないので、アプリをビルドし直してください'
      : `\n中継サーバのアプリ（/api/app.bin）の起動語の量子化の表の目印：${C.hex32(list.appLayoutId)}（一覧の起動語の layout_id ${C.hex32(list.layoutId)} と${list.appLayoutId === list.layoutId ? '同じです' : '違います。一緒に書けません'}）`;
    // 中継サーバのアプリが WKH3 を読める目印（NKSTT32WKH3）を持つか（一覧の appWakeFormats）。WKH2 までしか読めない前のビルドは、量子化の表の目印が同じ値でも、WKH3 の起動語と一緒に書けない
    // 量子化の表の目印が読めないとき（上の 1 行目）は、同じ「ビルドし直す」案内なので、重ねて出さない
    const relayFormats = (relayVarNc || list.appLayoutId !== null) && Array.isArray(list.appWakeFormats) && !list.appWakeFormats.includes('WKH3')
      ? '\n中継サーバのアプリ（/api/app.bin）は WKH3 の起動語の重みを読めません（読める重みの形式の目印 NKSTT32WKH3 がありません。WKH2 までしか読めない前のビルドです）。起動語と一緒に書けないので、アプリをビルドし直してください' : '';
    $('wakeListState').textContent = `${wakeList.length} 件。一覧から選ぶと、起動語を書く対象になります${relayMark}${relayFormats}`;
  } catch (error) { $('wakeListState').textContent = error.message; }
  finally { busy = false; update(); }
}
$('btnRefreshWake').addEventListener('click',refreshWake);
// 一覧から 1 つ選ぶと、その重みを取得して stt32w に書く対象にする。「起動語を選んでください」に戻すと、選びを外す。
$('wakes').addEventListener('change',() => {
  const model = wakeList[Number($('wakes').value)];
  if (!$('wakes').value || !model) { delete selected.wake; setUse('wake',false); $('wakeState').textContent = '未選択'; return invalidate(); }
  return select('wake',async () => {
    if (model.problem) throw Error('この起動語は使えません：'+model.problem);
    return (await fetchLocal(model.url)).arrayBuffer();
  },`${model.name}（${model.id}）`,model);
});
$('btnRefreshRuns').addEventListener('click',refreshRuns);
// 前の run の bundle から選んだユーザー辞書（item.bundle があるもの）を外す（外したら true）。手元のファイルや、区画表の移行の一式の userdict_region.bin（中継サーバの固定の 5 語。声と組ではない）を選んでいたら、そのまま。
function dropBundleUserdict() {
  if (!selected.userdict?.bundle) return false;
  delete selected.userdict; setUse('userdict',false); $('userdictState').textContent = '未選択'; invalidate();
  return true;
}
// run を選んで取得すると、モデルを選び、run にユーザー辞書があれば、組としていっしょに取得して選ぶ（DLS-236。今のユーザー辞書の選びは置き換わる）。
// 一覧の run の userdict は、model-builder の run では bundle のもの、手元の v5 の声（local-…）では中継サーバが付ける組の v4（共通の語表 + 英単語）で、同じ形・同じ道（DLS-237）。
// 書くかどうかは「照合」が決める: ユーザー辞書の組の本辞書（dictSha256）が、書いた後に端末に載る本辞書と同じと確かめられたときだけ書ける。
// ユーザー辞書の無い run、またはモデルを選べなかったときは、前の run の bundle から選んだユーザー辞書だけを外す（組のモデルが無くなるため）。
$('btnLoadRun').addEventListener('click',() => loadRun(runs[Number($('runs').value)]));
async function loadRun(run) {
  if (busy || !run) return;
  await select('model',async () => (await fetchLocal(builderRequest(run.downloadUrl,runsBuilder))).arrayBuffer(),run.run+'.bin',
    C.runManifest(run), S.runDisplayName(run));
  // 英語の声（DLS-306）は、組の英語の dict 区画（run.enDict）もいっしょに選ぶ。英語でない run を選んだら、前の英語の run から選んだ辞書を外す
  if (run.enDict && selected.model) {
    await select('dict',async () => (await fetchLocal(builderRequest(run.enDict.url,runsBuilder))).arrayBuffer(),`dict.bin（${run.run} の英語の辞書）`,{...run.enDict,run:run.run});
    if (!selected.dict) $('dictState').textContent = `${run.run} の英語の辞書を選べませんでした（英語の声は組の辞書がないと書けません）：${$('dictState').textContent}`;
  } else if (selected.dict?.enRun) { delete selected.dict; setUse('dict',false); $('dictState').textContent = '未選択'; invalidate(); }
  if (run.userdict && selected.model && !run.enDict) {   // 英語の声にはユーザー辞書を組にしない（DLS-316。端末が開かない）
    await select('userdict',async () => (await fetchLocal(builderRequest(run.userdict.url,runsBuilder))).arrayBuffer(),`userdict.bin（${run.run} の bundle）`,run.userdict);
    // 選べなかったとき（取得の失敗・大きさや SHA-256 が一覧と違う・SUD1 や K1D1 でない）は、どの run のユーザー辞書かと、モデルだけなら書けることを添える
    if (!selected.userdict) $('userdictState').textContent = `${run.run} の bundle のユーザー辞書を選べませんでした（モデルは選んであります。ユーザー辞書なしで書くこともできます）：${$('userdictState').textContent}`;
  } else dropBundleUserdict();
}
// ---- 5 段の案内（DLS-299・DLS-328）: つなぐ → 言語 → 声 → 起動語 → 書く ----
// 書く対象は、端末の今の中身と選んだ目標の差から決める。下の個別の欄（詳しい設定）の選びと照合（S.check）・書き込み（S.run）・全体書き（S.runFull）をそのまま使い、
// 同じ中身を書かないのも S.check に任せる。アプリだけは、端末のアプリで足りないとき（機種・幅・言語・起動語の目印）に限って中継サーバのものを書く
// （端末に手で入れた新しいビルドを、中継サーバの一式で黙って戻さないため）。区画表が今の世代でない端末・nonkiact2 でない端末は、先に全体を書く。
const LANG_NAMES = {ja:'日本語', en:'英語'};
// 画面の英語の表（i18n-en.js）が文全体で引けるように、言語の入る文は組み立てずに言語ごとに持つ
const LANG_TEXT = {
  ja:{chosen:'日本語を選んでいます', loading:'日本語を選びました。声と起動語の一覧を取得しています', none:'日本語の声がありません', unreadable:'端末のアプリは日本語の声を読めません', rewrite:'（端末の今の声は英語です。声と辞書を書き直します）'},
  en:{chosen:'英語を選んでいます', loading:'英語を選びました。声と起動語の一覧を取得しています', none:'英語の声がありません', unreadable:'端末のアプリは英語の声を読めません', rewrite:'（端末の今の声は日本語です。声と辞書を書き直します）'},
};
const BOARD_NAMES = {atoms3r:'AtomS3R 系（AtomS3R + Echo Base・EchoS3R。どちらかは起動後にアプリが見分けます）', stackchan:'StackChan'};
const runLang = run => run.enDict ? 'en' : 'ja';                                  // 英語の声の run は組の英語の dict 区画（enDict）を持つ（DLS-306）
const deviceLang = () => device?.voice ? C.langOfVocab(device.voice.vocab) : null;   // 重みの語彙で決まる（85 = 英語、DLS-286）
function wizardUpdate() {
  const ready = Boolean(loader) && !busy && !wz.loading;
  $('wzLangJa').disabled = !ready; $('wzLangEn').disabled = !ready;
  $('wzVoice').disabled = !ready || !wz.lang; $('wzWake').disabled = !ready || !wz.lang;
  $('wzWrite').disabled = !ready || !wz.lang || !$('wzVoice').value || !$('wzWake').value;
}
async function wizardConnected() {
  try { wz.board = await deviceBoard(); } catch (_) { wz.board = null; }
  const now = deviceLang();
  $('wzBoard').textContent = `つないだ端末の機種：${wz.board ? BOARD_NAMES[wz.board] ?? wz.board : '決められません（フラッシュの大きさが読めず、端末のアプリにも機種の目印がありません）'}` +
    (device ? `\n端末の今の声：${now ? LANG_NAMES[now] : '空（声がありません）'}` : '\nこの端末には nonkiact2 の区画表がありません。「5. 書く」で全体を書きます');
  $('wzLangState').textContent = wz.lang ? LANG_TEXT[wz.lang].chosen : '話す言語を選んでください';
  update();
}
function fillSelect(id, entries, empty, {listbox = false} = {}) {
  const select = $(id);
  select.textContent = '';
  if (listbox) select.size = Math.max(2, Math.min(8, entries.length));
  const rows = listbox && entries.length ? entries : [['', empty, listbox], ...entries];
  for (const [value, text, disabled] of rows) {
    const option = document.createElement('option'); option.value = value; option.textContent = text; option.disabled = Boolean(disabled); select.appendChild(option);
  }
  const first = entries.find(entry => !entry[2]);
  select.value = first ? first[0] : '';
}
async function chooseLang(lang) {
  if (!loader || busy || wz.loading) return;
  wz.lang = lang; wz.loading = true; update();
  const now = deviceLang();
  $('wzLangState').textContent = LANG_TEXT[lang].loading;
  try { await refreshRuns(); await refreshWake(); }
  finally { wz.loading = false; }
  const voices = runs.map((run, i) => [run, i]).filter(([run]) => runLang(run) === lang);
  fillSelect('wzVoice', voices.map(([run, i]) => [String(i), `${run.voice} / ${run.label}`]), LANG_TEXT[lang].none, {listbox: true});
  $('wzVoiceState').textContent = voices.length ? `${voices.length} 件` : $('catalogState').textContent;
  fillSelect('wzWake', wakeList.map((model, i) => [String(i), `${model.name} / ${model.status}` + (model.problem ? ` / 使えません：${model.problem}` : ''), model.problem]), '起動語を選んでください');
  $('wzWakeState').textContent = wakeList.length ? '起動語は日本語の呼びかけです（英語の声でも同じです）' : $('wakeListState').textContent;
  $('wzLangState').textContent = LANG_TEXT[lang].chosen + (now && now !== lang ? LANG_TEXT[lang].rewrite : '');
  update();
}
// 端末のアプリのままでは足りない理由（足りていれば null）。足りないときだけ中継サーバのアプリを書く。書けるかは S.check が照らす
function wizardAppReason(run, wake) {
  const app = device.app, board = S.readAppBoard(app), langs = S.readAppLangs(app), layout = S.readAppLayout(app);
  if (!board.kind || board.invalid) return '端末のアプリに機種の目印がありません';
  if (wz.board && board.kind !== wz.board) return `端末のアプリは別の機種（${board.kind}）向けです`;
  if (device.flags?.SAAN_DEC_HEAD !== C.DEC_HEAD_WRITABLE) return `端末のアプリの出力頭の幅が ${C.DEC_HEAD_WRITABLE} ではありません`;
  if (langs.invalid || !langs.langs.includes(runLang(run))) return LANG_TEXT[runLang(run)].unreadable;
  if (!S.readAppWakeFormats(app).includes('WKH3') || layout.count !== 1 || layout.layoutId !== wake.layoutId) return '端末のアプリが選んだ起動語の重みに合いません';
  return null;
}
async function wizardWrite() {
  if (!loader || busy || wz.loading) return;
  const run = runs[Number($('wzVoice').value)], wake = wakeList[Number($('wzWake').value)];
  if (!$('wzVoice').value || !run || !$('wzWake').value || !wake) return;
  const plan = text => { $('wzPlan').textContent = text; };
  if (!device || staleDevice()) {
    plan((device ? 'この端末の区画表は今の世代ではありません。' : 'この端末には nonkiact2 の区画表がありません。') +
      '先に全体（区画表・アプリ・同梱の声と辞書・起動語）を書きます。書いた後につなぎ直して、もう一度「書く」を押すと、選んだ声と起動語を書きます');
    await fetchFull();
    if (!fullImage) return plan($('wzPlan').textContent + '\n' + $('fullState').textContent);
    return writeFull();
  }
  dropMigration();
  for (const kind of Object.keys(selected)) { delete selected[kind]; setUse(kind,false); $(kind+'State').textContent = '未選択'; }
  invalidate();
  const fail = (what, id) => plan(`${what}を選べません：${$(id).textContent}`);
  const appReason = wizardAppReason(run, wake);
  if (appReason) { await selectRelayApp(); if (!selected.app) return fail('アプリ', 'appState'); }
  await loadRun(run);
  if (!selected.model) return fail('声', 'modelState');
  if (runLang(run) === 'en' && !selected.dict) return fail('英語の辞書', 'dictState');
  if (runLang(run) === 'ja') { await select('dict',async () => (await fetchLocal('/api/dict.bin')).arrayBuffer(),'dict.bin（中継サーバ）'); if (!selected.dict) return fail('辞書', 'dictState'); }
  await select('wake',async () => (await fetchLocal(wake.url)).arrayBuffer(),`${wake.name}（${wake.id}）`,wake);
  if (!selected.wake) return fail('起動語', 'wakeState');
  const result = await check();
  if (!result) return plan('書けません：' + $('compatibility').textContent.replace(/^書き込めません：/, ''));
  const changed = result.changed.map(p => names[p.target]), skipped = result.skipped.map(k => names[k]);
  const text = (appReason ? `アプリも書きます（${appReason}）\n` : '') + (changed.length ? `書くもの：${changed.join('、')}\n` : '') + (skipped.length ? `書かないもの（端末と同じ中身）：${skipped.join('、')}` : '') +
    [...(result.notes || []), ...(result.warnings || [])].map(line => '\n' + line).join('');
  if (!changed.length) return plan(text + '\n書くものはありません。端末はもう選んだ言語・声・起動語です');
  plan(text);
  if (!confirm(`次を端末に書きます：${changed.join('、')}。書いている間は USB を抜かないでください。書きますか？`)) return;
  await write();
  plan(text + '\n' + $('result').textContent);
}
$('wzLangJa').addEventListener('click',() => chooseLang('ja'));
$('wzLangEn').addEventListener('click',() => chooseLang('en'));
$('wzVoice').addEventListener('change',update);
$('wzWake').addEventListener('change',update);
$('wzWrite').addEventListener('click',wizardWrite);
if (!supported) { $('support').hidden = false; $('support').textContent = 'Web Serial が使えません。PC の Chrome / Edge で、HTTPS のページか手元の中継サーバ（http://localhost:8095/）を開いてください（安全な接続が必要です）'; }
update();

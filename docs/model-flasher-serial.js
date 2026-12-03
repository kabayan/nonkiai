'use strict';
// 接続と画面を持たない USB 書き込み処理。ESPLoader の接続は呼び出し側が行う。
(function (root, factory) {
  const api = factory(typeof module === 'object' && module.exports ? require('./model-flasher-core.js') : root.ModelFlasherCore);
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.ModelFlasherSerial = api;
})(globalThis, function (core) {
  const SECTOR = 4096;
  const TABLE_ADDRESS = 0x8000, TABLE_BYTES = 0xc00;
  const fmt = n => Number(n).toLocaleString('ja-JP');
  const KINDS = ['app', 'model', 'dict', 'userdict', 'wake', 'table'];    // 書く順（区画表は必ず最後）
  const LABELS = {app:'アプリ', model:'モデル', dict:'辞書', userdict:'ユーザー辞書', wake:'起動語（stt32w）', table:'区画表'};
  const PARTITION = {app:'factory', wake:'stt32w'};                        // 書く対象 → 区画の名前（書かれていないものは対象と同じ名前）
  // 区画表の世代（firmware/partitions.csv の冒頭に同じ説明がある）。名前の表示と案内にだけ使い、書き込みの安全は実際の表の行で決める。
  //   legacy  旧い世代（v2-excite まで）: model 枠に v5 の重み（1,576,544 B）が入らない。dict 以降は v5 と同じ位置（0x340000 から）
  //   v5      前の世代: factory を縮め model を広げて v5 の重みが入る。userdict は 64 KB（0x620000）で、v4 のユーザー辞書（118,929 B）は入らない。LittleFS が末尾にある
  //   dls234  DLS-234 の世代: factory 0x1C0000・model 0x1D0000 のうえ、dict（0x360000）・stt32w・userdict（0x7E0000、128 KB）がすべて動き、LittleFS が無い。
  //           v4 のユーザー辞書は入るが、pf の重み（1,671,600 B。model 枠は記録を除いて 1,634,304 B）と v5-20261129d のユーザー辞書（437,441 B）は入らない
  //   current 今の世代（DLS-247）: factory 0x178000・model 0x188000（0x19A000）のうえ、dict（0x322000）・stt32w（0x602000、0x193000）・userdict（0x795000、0x6B000 = 438,272 B）が
  //           すべて動く。LittleFS は無いまま。pf の重みと v5-20261129d のユーザー辞書が入る
  // legacy と v5 は factory と model の位置と大きさだけで見分ける（dict 以降は 2 世代で同じ）。dls234 と current は dict と userdict も照らす
  // （dict 以降が前の 2 世代と違うので、model 枠だけで決めると、dict の位置が違う表をこの 2 世代と取り違える）。
  const LAYOUT = {
    legacy:{factory:{address:0x10000, size:0x1c0000}, model:{address:0x1d0000, size:0x170000}},
    v5:{factory:{address:0x10000, size:0x1a0000}, model:{address:0x1b0000, size:0x190000}},
    dls234:{factory:{address:0x10000, size:0x1c0000}, model:{address:0x1d0000, size:0x190000},
      dict:{address:0x360000, size:0x2e0000}, userdict:{address:0x7e0000, size:0x20000}},
    current:{factory:{address:0x10000, size:0x178000}, model:{address:0x188000, size:0x19a000},
      dict:{address:0x322000, size:0x2e0000}, userdict:{address:0x795000, size:0x6b000}},
  };
  function bytes(input) {
    if (typeof input === 'string') return Uint8Array.from(input, c => c.charCodeAt(0));
    return input instanceof Uint8Array ? input : new Uint8Array(input);
  }
  // 呼び出し元の配列と別の、素の Uint8Array にする（Node の Buffer は slice() が同じ領域を指す。書き込みの途中で先頭を 0 にした写しを作るので、共有しない）。
  const copy = input => new Uint8Array(bytes(input));
  function hex(data) { return Array.from(data, b => b.toString(16).padStart(2, '0')).join(''); }
  // RFC 1321。Web Crypto が提供しない MD5 をブラウザでも計算する。
  function md5(input) {
    const src = bytes(input), n = Math.ceil((src.length + 9) / 64) * 64;
    const data = new Uint8Array(n); data.set(src); data[src.length] = 128;
    const view = new DataView(data.buffer);
    view.setUint32(n - 8, (src.length * 8) >>> 0, true);
    view.setUint32(n - 4, Math.floor(src.length / 0x20000000), true);
    const shifts = [[7,12,17,22], [5,9,14,20], [4,11,16,23], [6,10,15,21]];
    let a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    for (let offset = 0; offset < n; offset += 64) {
      let a = a0, b = b0, c = c0, d = d0;
      for (let i = 0; i < 64; i++) {
        const round = i >>> 4;
        const f = round === 0 ? (b & c) | (~b & d) : round === 1 ? (d & b) | (~d & c) : round === 2 ? b ^ c ^ d : c ^ (b | ~d);
        const g = round === 0 ? i : round === 1 ? (5*i+1)%16 : round === 2 ? (3*i+5)%16 : (7*i)%16;
        const sum = (a + f + Math.floor(Math.abs(Math.sin(i+1))*0x100000000) + view.getUint32(offset + 4*g, true)) | 0;
        const shift = shifts[round][i%4], next = (b + ((sum << shift) | (sum >>> (32-shift)))) | 0;
        a = d; d = c; c = b; b = next;
      }
      a0 = (a0+a)|0; b0 = (b0+b)|0; c0 = (c0+c)|0; d0 = (d0+d)|0;
    }
    const out = new Uint8Array(16), v = new DataView(out.buffer);
    [a0,b0,c0,d0].forEach((x,i) => v.setUint32(i*4,x,true)); return hex(out);
  }
  function parsePartitionRows(input) {
    const data = bytes(input);
    if (data.length !== 0xc00) throw new Error('パーティション表の大きさが不正です');
    const v = new DataView(data.buffer, data.byteOffset, data.length), all = [], found = {};
    let ended = false, checked = false;
    const wanted = ['factory','model','dict','userdict'];
    for (let offset = 0; offset < data.length; offset += 32) {
      const row = data.subarray(offset, offset+32), magic = v.getUint16(offset,true);
      if (row.every(b => b === 255)) { ended = true; if (!data.subarray(offset).every(b => b === 255)) throw new Error('表の終端が不正です'); break; }
      if (magic === 0xebeb && !checked && all.length && row.subarray(2,16).every(b => b === 255)) {
        if (hex(row.subarray(16)) !== md5(data.subarray(0,offset))) throw new Error('パーティション表の MD5 が一致しません');
        checked = true; continue;
      }
      if (magic !== 0x50aa || checked) throw new Error('パーティション表が壊れています');
      const address = v.getUint32(offset+4,true), size = v.getUint32(offset+8,true);
      const label = row.subarray(12,28), zero = label.indexOf(0);
      const name = new TextDecoder().decode(zero < 0 ? label : label.subarray(0,zero));
      const type = row[2], subtype = row[3], flags = v.getUint32(offset+28,true);
      if (!size || address < 0x9000 || address%SECTOR || size%SECTOR || address+size > 0x100000000 ||
          all.some(p => p.name === name || address < p.address+p.size && p.address < address+size)) throw new Error('パーティションの位置・大きさ・名前が不正です');
      const part = {name,address,size,type,subtype,flags}; all.push(part);
      if (wanted.includes(name)) found[name] = part;
    }
    if (!ended || ['factory','model','dict'].some(name => !found[name])) throw new Error('必要なパーティションまたは終端がありません');
    if (found.factory.type !== 0 || found.factory.subtype !== 0 || found.factory.address%0x10000 ||
        found.model.type !== 1 || found.model.subtype !== 0x40 || found.dict.type !== 1 || found.dict.subtype !== 0x41 ||
        (found.userdict && (found.userdict.type !== 1 || found.userdict.subtype !== 0x42)) || Object.values(found).some(p => p.flags !== 0))
      throw new Error('書き込み先の種類または属性が不正です');
    return all;
  }
  const pickPartitions = rows => Object.fromEntries(rows.filter(p => ['factory','model','dict','userdict','stt32w'].includes(p.name)).map(p => [p.name,p]));
  function parsePartitions(input) { return pickPartitions(parsePartitionRows(input)); }
  // 'legacy'（旧い世代）/ 'v5'（前の世代）/ 'dls234'（DLS-234 の世代）/ 'current'（今の世代）/ 'other'（ほか）。LAYOUT の行がすべて合うもので決める。
  function layoutOf(partitions) {
    const same = (p, q) => Boolean(p) && p.address === q.address && p.size === q.size;
    return Object.keys(LAYOUT).find(name => Object.keys(LAYOUT[name]).every(key => same(partitions?.[key], LAYOUT[name][key]))) || 'other';
  }
  // 今の世代ではない、見分けのつく表（旧い世代・前の世代・DLS-234 の世代）。新しい区画表へは「全体を書く」でだけ移れる（dict・音声認識の重み・ユーザー辞書の位置が動く）。
  const isStaleLayout = layout => layout === 'legacy' || layout === 'v5' || layout === 'dls234';
  function layoutText(partitions) {
    const layout = layoutOf(partitions), capacity = partitions.model.size - SECTOR, fmt = n => n.toLocaleString('ja-JP');
    return layout === 'current' ? `今の世代（factory 0x178000・model 0x188000・dict 0x322000・userdict 0x795000 / ${fmt(partitions.userdict.size)} B。pf の重みと v5-20261129d のユーザー辞書が入る。model 枠 ${fmt(capacity)} B）`
      : layout === 'dls234' ? `DLS-234 の世代（factory 0x1C0000・model 0x1D0000・dict 0x360000・userdict 0x7E0000 / ${fmt(partitions.userdict.size)} B。pf の重みと v5-20261129d のユーザー辞書は入らない。model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
        : layout === 'v5' ? `前の世代（factory 0x1A0000・model 0x1B0000。pf 前の v5 の重みは入る（pf の重みは入らない）。userdict は 64 KB で、v4 のユーザー辞書は入らない。model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
          : layout === 'legacy' ? `旧い世代（factory 0x1C0000・model 0x1D0000・0x170000。v5 の重みは入らない。model 枠 ${fmt(capacity)} B）。v5 の声は「全体を書く」で入れます`
            : `独自の表（model 枠 ${fmt(capacity)} B）`;
  }
  const legacyHint = partitions => layoutOf(partitions) === 'legacy'
    ? '端末の区画表は旧い世代（factory 0x1C0000・model 0x1D0000・0x170000）です。v5 の声は「全体を書く」（区画表ごと書き直す）でだけ入れられます' : '';
  // アプリの先頭 4 KB にある、起動語の量子化の表の目印: NKSTT32L + 8 桁の 16 進（小文字、0x なし）+ NUL（firmware/main/app_stt32_layout.c。例 NKSTT32L0f777cc1）。
  // 値は qlayout.h の STT32_WH_LAYOUT_ID（stt32_wakehubert が起動時に、stt32w の重みの見出しの layout_id と照らす、アプリに焼いた量子化の表の版）。
  // 戻り値 = {count: 見つけた数, layoutId: ちょうど 1 つのときの値（u32）、それ以外は null, ids: 見つけた値の全部}。目印の入る前のアプリは count 0。
  function readAppLayout(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    const ids = [...text.matchAll(/NKSTT32L([0-9a-f]{8})\x00/g)].map(match => parseInt(match[1],16));
    return {count:ids.length, layoutId:ids.length === 1 ? ids[0] : null, ids};
  }
  // 起動語とアプリの組。起動語の重み（WKH2）は、アプリに焼いた量子化の表（layout_id）と同じ表のものでないと、端末が開かず聞き取りを始めない
  // （アプリが起動時に ESP_LOGE を出して断る）。アプリは自分の layout_id を目印（NKSTT32L）で持つので、書き込みの後に端末に載るアプリの目印を読み、
  // 書く起動語のイメージの layout_id と照らす:
  //  - 同じ操作でアプリも書く → 書くアプリのイメージの目印（中継サーバのアプリでも手元のファイルでも同じ扱い。書く前の古いアプリではなく、交換後のアプリを見る）
  //  - アプリを書かない → 端末の factory の先頭 4 KB（今のアプリ。currentApp）の目印
  // 目印がちょうど 1 つあり、その値が起動語の layout_id と同じときだけ書ける。目印が無い（目印の入る前のアプリ・WKH1 時代のアプリ）・2 つ以上・違う値は書かない。
  // 端末の stt32w の見出し（今の起動語）は、この判定に使わない（表示と「同じなら書かない」にだけ使う）。
  // 満たすときは画面に出す確認の文を返し、そうでなければ理由を投げる。
  function wakePair(wake, app, currentApp) {
    const want = core.readWakeHeader(wake.bytes).layoutId, hex = core.hex32, written = Boolean(app);
    const mark = readAppLayout(written ? app.bytes : currentApp), subject = written ? '選んだアプリ' : '端末のアプリ';
    if (mark.count === 1 && mark.layoutId === want)
      return `起動語とアプリの組：${written ? '同じ操作で書くアプリ' : '端末のアプリ'}の起動語の量子化の表の目印（NKSTT32L）が layout_id ${hex(want)} で、書く起動語のイメージと同じなので合います`;
    const alsoApp = '中継サーバのアプリも一緒に書いてください（「中継サーバのアプリを取得（本体のビルド）」を選んで「アプリを書く」にチェックを入れます）';
    const why = mark.count === 0
      ? `${subject}に起動語の量子化の表の目印がありません（NKSTT32L。${written ? '目印が入る前の古いビルドです' : '目印が入る前のアプリ、または WKH1 時代のアプリです'}）`
      : mark.count > 1 ? `${subject}に起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります（${mark.ids.map(hex).join('、')}）。どれがこのアプリの値か決められません`
        : `${subject}の起動語の量子化の表（layout_id ${hex(mark.layoutId)}）は、書く起動語のイメージ（${hex(want)}）と違います`;
    throw new Error(`起動語を書けません。${why}。起動語の重みは、アプリの量子化の表（layout_id）と合わないと端末が聞き取りを始めません。` +
      (written ? '目印の入った、この起動語に合うアプリ（ビルドし直した中継サーバのアプリ）を選んでください' : alsoApp));
  }
  // アプリだけ（起動語は書かない）を書くときの、端末に残る起動語の重みとの組（DLS-260）。wakePair が「書く起動語と、書き込みの後に載るアプリ」を照らすのに対し、
  // こちらは「書くアプリと、端末の stt32w に残る起動語」を照らす。アプリを替えて起動語を替えないと、アプリの量子化の表（layout_id）と端末に残る重みが合わなくなり、
  // 端末は起動語を開かず聞き取りを始めない（出力の数（NC）の違う 18 出力の重みと 19 出力のアプリなど。ファームは起動時に ESP_LOGE を出して断る）。
  // deviceWake = 端末の stt32w の見出し（core.readWakeHeader の戻り値。区画が無ければ null）。戻り値は {note} か {warning}、起動語を持たない端末は null。決められなければ理由を投げる。
  //  - 目印がちょうど 1 つで、端末の起動語（WKH2）の layout_id と同じ → note（合う）
  //  - 目印がちょうど 1 つで、端末の起動語（WKH2）の layout_id と違う / 端末の起動語が旧い形式（WKH1）→ 書かない。このアプリに合う起動語も一緒に書く（投げる）
  //  - 端末の起動語（WKH2・WKH1）に対して、目印が 2 つ以上 → 書かない（どれがこのアプリの値か決められない。投げる）
  //  - 目印が無い（目印の入る前のアプリ）、または端末の起動語が空・読めない → warning（組を確かめられない。書いても、今の端末の状態を悪くするとは言えないので止めない）
  function appWakePair(app, deviceWake) {
    if (!deviceWake) return null;
    const mark = readAppLayout(app.bytes), hex = core.hex32, head = deviceWake;
    const have = head.format === 'WKH2' ? `${core.wakeText(head)}、layout_id ${hex(head.layoutId)}` : head.format === 'WKH1' ? '旧い形式（WKH1）' : null;
    const alsoWake = '起動語も一緒に書いてください（「起動語」の欄でこのアプリの layout_id と同じ起動語を選び、「起動語を書く」にチェックを入れて、照合し直します）';
    const reason = '起動語の重みは、アプリの量子化の表（layout_id）と合わないと端末が聞き取りを始めません。';
    if (mark.count === 1 && head.format === 'WKH2') {
      if (mark.layoutId === head.layoutId)
        return {note:`起動語とアプリの組：書くアプリの起動語の量子化の表の目印（NKSTT32L）は layout_id ${hex(mark.layoutId)}で、端末に残る起動語（${have}）と同じなので合います`};
      throw new Error(`アプリだけを書けません。書くアプリの起動語の量子化の表の layout_id（${hex(mark.layoutId)}）が、端末に残る起動語（${have}）と違います。${reason}${alsoWake}`);
    }
    if (mark.count === 1 && head.format === 'WKH1')
      throw new Error(`アプリだけを書けません。端末に残る起動語は旧い形式（WKH1）で、書くアプリ（layout_id ${hex(mark.layoutId)}）は WKH2 の重みだけを開きます。${reason}${alsoWake}`);
    if (mark.count > 1 && have)
      throw new Error(`アプリだけを書けません。書くアプリに起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります（${mark.ids.map(hex).join('、')}）。` +
        `どれがこのアプリの値か決められず、端末に残る起動語（${have}）との組を確かめられません。目印がちょうど 1 つのアプリを選ぶか、${alsoWake}`);
    const cause = mark.count === 0 ? '書くアプリに起動語の量子化の表の目印（NKSTT32L）がありません（目印が入る前の古いビルドです）'
      : mark.count > 1 ? `書くアプリに起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります` : null;
    const there = have ? `端末に残る起動語（${have}）との組を確かめられません。聞き取りが始まらないときは、${alsoWake}`
      : `端末の起動語（stt32w）が空か、読めません。組を確かめる起動語がないので、アプリに合う起動語を書くまで聞き取りは始まりません。${alsoWake}`;
    return {warning:`起動語とアプリの組：${cause ? cause + '。' : ''}${there}`};
  }
  // ユーザー辞書（model-builder の bundle のもの。core.prepareUserdict が item.bundle を付ける。DLS-236）と本辞書の組。ユーザー辞書の blob は本辞書の KeyCodec で作る
  // （nonki_dict.c）ので、組の本辞書でない端末では開けないか、読みが合わない。build-flags.json の userdict.dictSha256（item.bundle.dictSha256）が、
  // 書き込みの後に端末に載る本辞書の SHA-256 と同じと確かめられたときだけ書く:
  //  - 同じ操作で辞書も書く → 書く辞書のイメージの SHA-256（中継サーバの辞書でも手元のファイルでも同じ扱い。書く前の古い辞書ではなく、交換後の辞書を見る）
  //  - 辞書を書かない → 中継サーバの本辞書（/api/dict.bin）の SHA-256 が dictSha256 と同じで、端末の dict 区画の先頭からその長さぶんの MD5 が、中継サーバの本辞書の MD5 と同じ
  //    （readDictPair が端末から読んだ relay。取れない・読めないときは relay.problem に理由が入っている）
  // どれかが確かめられなければ書かない。満たすときは画面に出す確認の文を返し、そうでなければ理由を投げる（wakePair と同じ形）。
  async function userdictPair(userdict, dict, relay) {
    const want = userdict.bundle.dictSha256, brief = sha => sha.slice(0, 12) + '…';
    const uncheck = '「ユーザー辞書を書く」のチェックを外すと、ユーザー辞書なしで書けます';
    const refuse = (why, advice) => { throw new Error(`ユーザー辞書を書けません。${why}。この bundle のユーザー辞書は、本辞書（dictSha256 ${brief(want)}）に合わせて作ったものです` +
      `（違う本辞書の端末では、開けないか読みが合いません）。${advice}`); };
    if (dict) {
      const have = await core.sha256(copy(dict.bytes));
      if (have !== want) refuse(`同じ操作で書く辞書のイメージの SHA-256（${brief(have)}）が、組の本辞書（${brief(want)}）と違います`,
        `書く辞書を、SHA-256 が dictSha256 と同じ組の本辞書にするか、${uncheck}`);
      return `ユーザー辞書と本辞書の組：同じ操作で書く辞書のイメージの SHA-256（${brief(have)}）が、ユーザー辞書（bundle）の dictSha256 と同じなので合います`;
    }
    if (!relay) refuse('書き込みの後に端末に載る本辞書を確かめる材料（中継サーバの本辞書と端末の dict 区画の MD5）がありません', uncheck);
    if (relay.problem) refuse(`書き込みの後に端末に載る本辞書を確かめられません：${relay.problem}`, `中継サーバと端末を確かめて照合し直すか、${uncheck}`);
    if (relay.sha256 !== want) refuse(`中継サーバの本辞書（/api/dict.bin）の SHA-256（${brief(relay.sha256)}）が、組の本辞書（${brief(want)}）と違います`,
      `組の本辞書のファイルを、辞書として選んで一緒に書くか、${uncheck}`);
    if (relay.deviceMd5 !== relay.md5)
      refuse(`端末の dict 区画の先頭 ${fmt(relay.length)} B の MD5 が、中継サーバの本辞書（組の本辞書）と違います。端末の本辞書が、組の本辞書と同じと確かめられません`,
        `中継サーバの辞書を、辞書として選んで一緒に書くか（書いた後の端末の本辞書が組の本辞書になります）、${uncheck}`);
    return `ユーザー辞書と本辞書の組：中継サーバの本辞書（/api/dict.bin）の SHA-256（${brief(relay.sha256)}）がユーザー辞書（bundle）の dictSha256 と同じで、` +
      `端末の dict 区画の先頭 ${fmt(relay.length)} B の MD5 も中継サーバの本辞書と同じなので、端末に残る本辞書と合います`;
  }
  async function appProblem(input) {
    const data = bytes(input);
    if (data.length < 24 || data[0] !== 0xe9) return 'ESP アプリイメージではありません';
    if ((data[12] | data[13]<<8) !== 9) return 'ESP32-S3 のアプリではありません';
    const v = new DataView(data.buffer,data.byteOffset,data.length);
    if (data[23] !== 0 && data[23] !== 1) return 'アプリの hash_appended が不正です';
    const segments = data[1];
    if (!segments || segments > 16) return 'アプリのセグメント数が不正です';
    let offset = 24, checksum = 0xef;
    for (let i = 0; i < segments; i++) {
      if (offset + 8 > data.length) return 'アプリのセグメントヘッダが切り詰められています';
      const length = v.getUint32(offset+4,true);
      offset += 8;
      if (i === 0 && (length < 256 || offset + 256 > data.length || v.getUint32(offset,true) !== 0xabcd5432))
        return 'アプリ記述の magic_word が不正です';
      if (length > data.length - offset) return 'アプリのセグメントが切り詰められています';
      for (const value of data.subarray(offset,offset+length)) checksum ^= value;
      offset += length;
    }
    // ESP イメージの末尾には 16 B 境界までのパディングとチェックサムがある。
    const imageEnd = Math.ceil((offset + 1) / 16) * 16;
    if (data.length < imageEnd + (data[23] === 1 ? 32 : 0)) return 'アプリの末尾が切り詰められています';
    if (data[imageEnd-1] !== checksum) return 'アプリのチェックサムが一致しません';
    if (data[23] === 1 && await core.sha256(data.subarray(0,imageEnd)) !== hex(data.subarray(imageEnd,imageEnd+32)))
      return 'アプリの SHA-256 が一致しません';
    return null;
  }
  function readAppFlags(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    const matches = [...text.matchAll(/NKFLAGS1(\d+),(\d+),(\d+),(\d+),(\d+)\x00/g)];
    if (matches.length !== 1) return null;
    const values = matches[0].slice(1).map(Number);
    return values.every(Number.isSafeInteger) ? Object.fromEntries(core.KEYS.map((key,i) => [key,values[i]])) : null;
  }
  function validDisplayName(name) {
    return typeof name === 'string' && /^[\x20-\x7e]{1,31}$/.test(name) ? name : null;
  }
  function runDisplayName(run) {
    return [run.voice,run.label,run.run].map(validDisplayName).find(Boolean) || null;
  }
  function fileDisplayName(name) { return validDisplayName(name.replace(/\.[^.]*$/, '')); }
  function encodeVoiceSector(modelBytes, sha, voice, name) {
    if (!Number.isSafeInteger(modelBytes) || modelBytes <= 0 || modelBytes > 0xffffffff || !/^[a-f0-9]{64}$/i.test(sha) ||
        !voice || ![voice.k,voice.centerHz,voice.loHz,voice.hiHz,voice.tauMs,voice.vnoise].every(Number.isFinite) ||
        !(voice.k >= 0 && voice.k <= 3 && Math.fround(voice.vnoise) > 0 && Math.fround(voice.vnoise) <= 1) ||
        (voice.k !== 1 && !(voice.centerHz > 0 && voice.loHz > 0 && voice.loHz < voice.centerHz && voice.hiHz > voice.centerHz && voice.tauMs > 0)))
      throw new Error('声の値の記録が不正です');
    const out = new Uint8Array(SECTOR).fill(255), v = new DataView(out.buffer); out.fill(0,0,96);
    out.set([78,75,86,80,1]); v.setUint32(8,modelBytes,true);
    out.set(core.paramsTail(sha,voice),16); v.setUint32(92,core.crc32(out.subarray(0,92)),true);
    if (validDisplayName(name)) {
      out.fill(0,96,136); out.set([78,75,86,78,name.length],96);
      out.set(new TextEncoder().encode(name),101);
      v.setUint32(132,core.crc32(out.subarray(96,132)),true);
    }
    return out;
  }
  // 区画表を書き換える書き込みの検査。書き換えで位置・大きさが変わってよいのは factory（アプリ）と model（モデルと記録）だけで、
  // その 2 つは同じ書き込みで必ず書き直す。ほかの区画（nvs・phy_init・dict・userdict・stt32w など）は位置も大きさも同じで、
  // 中身に触れない。それ以外が変わる表は、この書き込みでは扱わず「全体を書く」へ回す。
  // 今の世代（DLS-247）の表は、旧い世代・前の世代・DLS-234 の世代から dict・stt32w・userdict がすべて動く（littlefs は前の世代から無くなる）ので、この検査が必ず断る
  // （アプリとモデルだけを書いて表を替えると、辞書・音声認識の重み・ユーザー辞書が新しい位置に無いまま、読めなくなる）。
  function tablePlanProblem(deviceRows, newRows, items) {
    const same = (a, b) => ['address','size','type','subtype','flags'].every(k => a[k] === b[k]);
    const oldBy = new Map(deviceRows.map(p => [p.name, p])), newBy = new Map(newRows.map(p => [p.name, p]));
    const changed = [], moved = [];
    for (const name of new Set([...oldBy.keys(), ...newBy.keys()])) {
      const a = oldBy.get(name), b = newBy.get(name);
      if (a && b && same(a, b)) continue;
      (!a || !b || !['factory','model'].includes(name) ? moved : changed).push(name);
    }
    if (moved.length)
      return `新しい区画表では ${moved.join('・')} の位置・大きさ・有無が今と違います。この画面で移せるのは factory（アプリ）と model（モデル）の位置が変わる表だけです` +
        '（辞書・音声認識の重み・ユーザー辞書の位置が動く表へ、アプリとモデルだけを書いて表を替えると、それらが新しい位置に無いまま読めなくなります）。' +
        '「全体を書く（idf.py flash と同じ）」で区画表ごと書き直してください';
    const missing = changed.filter(name => !items.some(i => i.kind === (name === 'factory' ? 'app' : 'model')));
    if (missing.length) return `区画表を書き換えると、${missing.map(n => n === 'factory' ? 'アプリ（factory）' : 'モデル（model）').join('・')}の位置が変わるので、` +
      'アプリとモデルをいっしょに書いてください（区画表だけを書くと、今のアプリとモデルが読めなくなります）';
    return null;
  }
  // 端末の表（deviceRows）と書こうとしている区画表（tableBytes）を並べて、アプリとモデルだけで移れる区画表の移行（表を書き換えて、
  // factory と model の位置だけを動かす書き込み）にできるかを、書く前に確かめる。できなければ理由、できるなら null。壊れた区画表は throw する。
  function migrationProblem(deviceRows, tableBytes) {
    return tablePlanProblem(deviceRows, parsePartitionRows(tableBytes), [{kind:'app'}, {kind:'model'}]);
  }
  // ユーザー辞書の領域イメージが userdict 区画に入らないときの案内。v4（SUD1 のヘッダ込みで 118,929 B）は旧い 64 KB の区画に入らず、
  // v5-20261129d（同じく 437,441 B）は DLS-234 の世代の 128 KB の区画にも入らない。今の区画表の userdict（438,272 B）に入る大きさなら「全体を書く」を案内する。
  const userdictSlotProblem = (length, capacity, layout) => `ユーザー辞書の領域イメージ（${length.toLocaleString('ja-JP')} B）が端末の userdict 区画（${capacity.toLocaleString('ja-JP')} B）に収まりません。` +
    (isStaleLayout(layout) && length <= LAYOUT.current.userdict.size
      ? `今の区画表の userdict 区画は ${LAYOUT.current.userdict.size.toLocaleString('ja-JP')} B（v5-20261129d のユーザー辞書は SUD1 のヘッダ込みで 437,441 B）で、入ります。「全体を書く」で今の区画表に書き直してください` : '');
  // 全対象を検証してから返す。モデルの最後のセクタを重みが侵食しない。
  // device = {rows, modelVocab}：端末の表の全行と、端末の model に入っている声の語彙（読めたとき）。区画表を書くときは rows が要る。
  async function createPlan(partitions, items, currentApp, device = {}) {
    if (!Array.isArray(items) || !items.length || new Set(items.map(i => i.kind)).size !== items.length) throw new Error('書く対象が空または重複しています');
    if (items.some(i => !KINDS.includes(i.kind))) throw new Error('書く対象が不正です');
    const app = items.find(i => i.kind === 'app'), tableItem = items.find(i => i.kind === 'table'), plan = [];
    plan.warnings = [];
    // 書き込み先の番地は端末の表で決める。区画表もいっしょに書くときだけ、書いた後の表（新しい表）で決める。
    let target = partitions;
    if (tableItem) {
      if (!device.rows) throw new Error('端末の区画表を読めていないため、区画表を書けません');
      const newRows = parsePartitionRows(tableItem.bytes);
      const problem = tablePlanProblem(device.rows, newRows, items);
      if (problem) throw new Error(problem);
      target = pickPartitions(newRows);
    }
    // 起動語（stt32w）。旧い世代の端末にはアプリが WKH1 用なので書かない。書くのは、イメージが自己整合で、書き込みの後に端末に載るアプリの目印と layout_id が同じときだけ。
    plan.notes = [];
    const wake = items.find(i => i.kind === 'wake');
    if (wake) {
      if (layoutOf(partitions) === 'legacy')
        throw new Error('旧い区画表の端末には起動語を書けません（旧い世代のアプリは旧い形式の重み WKH1 用です）。「全体を書く」で今の区画表とアプリにして、つなぎ直してから書いてください');
      const slot = target.stt32w;
      if (!slot) throw new Error('端末の区画表に起動語の領域（stt32w）がありません。この端末には起動語を書けません');
      if (slot.type !== 1 || slot.subtype !== 0x43 || slot.flags !== 0) throw new Error('起動語の領域（stt32w）の種類または属性が不正です');
      const problem = core.wakeImageProblem(wake.bytes);
      if (problem) throw new Error(problem);
      plan.notes.push(wakePair(wake, app, currentApp));
    }
    // アプリだけ（起動語は書かない）を書くときは、端末に残る起動語（stt32w）との組も照らす（DLS-260）。device.wake は readDevice が読む（無ければ照らさない）。
    // 旧い世代の端末は、アプリが WKH1 用で起動語（WKH2）を書けないので、この組の検査の対象にしない（アプリのフラグの検査と「全体を書く」の案内が先に止める）。
    if (app && !wake && device.wake !== undefined && layoutOf(partitions) !== 'legacy') {
      const pair = appWakePair(app, device.wake);
      if (pair?.note) plan.notes.push(pair.note);
      if (pair?.warning) plan.warnings.push(pair.warning);
    }
    // bundle 由来のユーザー辞書は、書き込みの後に端末に載る本辞書が組の本辞書（dictSha256）と同じときだけ書く（手元のファイルや中継サーバの userdict_region.bin には、この組はない）。
    const userdict = items.find(i => i.kind === 'userdict');
    if (userdict?.bundle) plan.notes.push(await userdictPair(userdict, items.find(i => i.kind === 'dict'), device?.dictPair));
    if (app && !items.some(i => i.kind === 'model')) {
      const current = readAppFlags(currentApp), next = readAppFlags(app.bytes);
      if (current && next) {
        const differences = core.KEYS.filter(k => current[k] !== next[k]).map(k => `${k}：今=${current[k]}、新=${next[k]}`);
        if (differences.length) throw new Error('アプリのフラグが変わるので、新しいアプリに合うモデルも選んでください：' + differences.join('、') +
          (legacyHint(partitions) ? '。' + legacyHint(partitions) : ''));
      }
      if (!current) plan.warnings.push('今の端末のアプリはフラグの目印を持たないため、端末のモデルとの照合ができません。声がおかしければモデルも書き直してください');
      if (!next) plan.warnings.push('新しいアプリはフラグの目印を持たないため、端末のモデルとの照合ができません。声がおかしければモデルも書き直してください');
      // 今のアプリの目印が無く、フラグの変わり方を比べられないときは、端末の model に入っている声の語彙で代わりに確かめる
      // （旧い声のまま v5 のフラグのアプリにすると、止まらずに音だけが黙って変わる）。
      if (!current && next && device.modelVocab) {
        const want = core.requiredFlags(device.modelVocab);
        if (next.SAAN_PHRASE_RULE_SBV2 !== want.phrase || next.SAAN_TAIL_PAUSE !== want.tail)
          throw new Error(`新しいアプリのフラグ（PHRASE=${next.SAAN_PHRASE_RULE_SBV2}・TAIL=${next.SAAN_TAIL_PAUSE}）は、端末の声（重みの語彙 ${device.modelVocab} 行 = ${want.family}）に` +
            `要る組（PHRASE=${want.phrase}・TAIL=${want.tail}）と違います。アプリだけを書くと声が旧いまま食い違い、音が黙って変わります。新しいアプリに合うモデルもいっしょに選んでください` +
            (legacyHint(partitions) ? '。' + legacyHint(partitions) : ''));
      }
    }
    for (const item of [...items].sort((a,b) => KINDS.indexOf(a.kind) - KINDS.indexOf(b.kind))) {
      if (item.kind === 'table') continue;                     // 最後に足す
      const data = copy(item.bytes), p = target[PARTITION[item.kind] || item.kind];
      if (!p) throw new Error(`端末の区画表に ${LABELS[item.kind]} の領域がありません`);
      const capacity = p.size - (item.kind === 'model' ? SECTOR : 0);
      if (!data.length || data.length > capacity) throw new Error((item.kind === 'model' && data.length &&
        core.slotProblem({capacity, blobBytes:data.length, route:'usb', legacy:layoutOf(target) === 'legacy'})) ||
        (item.kind === 'wake' && data.length && `起動語の重み（${data.length.toLocaleString('ja-JP')} B）が stt32w（${capacity.toLocaleString('ja-JP')} B）に収まりません`) ||
        (item.kind === 'userdict' && data.length && userdictSlotProblem(data.length, capacity, layoutOf(target))) || `${item.kind} が領域に収まりません`);
      if (item.kind === 'app') { const problem = await appProblem(data); if (problem) throw new Error(problem); }
      if (item.kind === 'dict' && core.dictFormatProblem(data)) throw new Error(core.dictFormatProblem(data));
      if (item.kind === 'userdict') { const problem = await core.userdictProblem(data); if (problem) throw new Error(problem); }
      plan.push({target:item.kind,address:p.address,bytes:data});
      if (item.kind === 'model') {
        const manifest = core.validateManifest(item.manifest);
        if (manifest.blobBytes !== data.length || manifest.blobSha256 !== await core.sha256(data)) throw new Error('bundle の大きさ・SHA-256 が一致しません');
        const flags = readAppFlags(app ? app.bytes : currentApp);
        if (!flags) throw new Error('アプリのフラグを読めないためモデルを書けません');
        const differences = core.compareFlags(flags,manifest.model);
        if (differences.length) throw new Error('モデルのフラグが一致しません：' + differences.join('、'));
        const pairProblem = core.voiceFlagsProblem(data, manifest.model);
        if (pairProblem) throw new Error(pairProblem);
        plan.push({target:'params',address:p.address+capacity,bytes:encodeVoiceSector(data.length,manifest.blobSha256,manifest.voice,item.displayName)});
      }
    }
    if (tableItem) plan.push({target:'table',address:TABLE_ADDRESS,bytes:copy(tableItem.bytes)});
    return plan;
  }
  function appVersion(input) {
    const data = bytes(input);
    if (data.length < 80 || new DataView(data.buffer,data.byteOffset,data.length).getUint32(32,true) !== 0xabcd5432) return '不明';
    return new TextDecoder().decode(data.subarray(48,80)).split('\0')[0];
  }
  // 端末の model に入っている声の語彙（重みの行数）。blob の先頭（SAAN）から表の終わりまでだけを読む。読めない・空なら null。
  async function readModelVocab(loader, model) {
    try {
      const head = bytes(await loader.readFlash(model.address,16));
      if (head.length < 16 || String.fromCharCode(...head.subarray(0,4)) !== 'SAAN') return null;
      const count = new DataView(head.buffer,head.byteOffset,head.length).getUint32(8,true), need = 16 + count * 104;
      if (!count || need > Math.min(model.size - SECTOR, 1 << 20)) return null;
      return core.weightsVocab(bytes(await loader.readFlash(model.address,need)));
    } catch (_) { return null; }
  }
  async function readTable(loader) {
    const rows = parsePartitionRows(await loader.readFlash(TABLE_ADDRESS,TABLE_BYTES));
    return {rows, partitions:pickPartitions(rows)};
  }
  // 端末の stt32w の先頭の見出し（128 B）。区画が無ければ null。読めなかったときは、空や WKH でないのと同じ 'unknown' にする。画面の「端末の今の起動語」の表示にだけ使う（アプリとの組の判定には使わない）。
  async function readWake(loader, part) {
    if (!part) return null;
    try { return core.readWakeHeader(bytes(await loader.readFlash(part.address,core.WAKE_HEADER))); }
    catch (_) { return {format:'unknown'}; }
  }
  async function inspect(loader) {
    const {rows, partitions} = await readTable(loader);
    const app = bytes(await loader.readFlash(partitions.factory.address,SECTOR));
    const vocab = await readModelVocab(loader, partitions.model);
    return {rows,partitions,app,version:appVersion(app),flags:readAppFlags(app),layout:layoutOf(partitions),
      voice:vocab ? {vocab,family:core.requiredFlags(vocab).family} : null, wake:await readWake(loader, partitions.stt32w)};
  }
  // 書く前に端末から読むもの。アプリを変えるだけのとき（モデルは書かない）は、端末の model の声の語彙も読む。
  // 端末の factory の先頭 4 KB（今のアプリ）は、モデルかアプリか起動語を書くときに読む（起動語は、アプリを書かないとき、今のアプリの目印で組を確かめる）。
  // アプリを書いて起動語を書かないときは、端末の stt32w の見出し（今の起動語）も読む（新しいアプリの目印と組か、createPlan が照らす。DLS-260）。
  // bundle 由来のユーザー辞書を、辞書を書かずに書くときだけ、端末に載っている本辞書を確かめる材料（dictPair）も読む。
  // 同じ操作で辞書も書くなら、その辞書のイメージで照らすので要らない（中継サーバの辞書も取らない）。options.relayDict() は中継サーバの /api/dict.bin の中身を返す。
  async function readDevice(loader, items, options = {}) {
    const {rows, partitions} = await readTable(loader);
    const withApp = items.some(i => i.kind === 'model' || i.kind === 'app' || i.kind === 'wake');
    const app = withApp ? bytes(await loader.readFlash(partitions.factory.address,SECTOR)) : new Uint8Array();
    const appOnly = items.some(i => i.kind === 'app') && !items.some(i => i.kind === 'model');
    const pairing = items.some(i => i.kind === 'userdict' && i.bundle) && !items.some(i => i.kind === 'dict');
    const appWithoutWake = items.some(i => i.kind === 'app') && !items.some(i => i.kind === 'wake') && layoutOf(partitions) !== 'legacy';   // 旧い世代は createPlan も照らさない
    return {rows, partitions, app, modelVocab:appOnly ? await readModelVocab(loader, partitions.model) : null,
      dictPair:pairing ? await readDictPair(loader, partitions, options) : null,
      wake:appWithoutWake ? await readWake(loader, partitions.stt32w) : undefined};
  }
  // 辞書を書かないときの、端末に載っている本辞書の材料。中継サーバの本辞書（options.relayDict() の /api/dict.bin）の SHA-256・MD5 と、端末の dict 区画の先頭から
  // 同じ長さぶんの MD5（flashMd5sum）を並べて返す。取れない・収まらない・読めないときは problem に理由を入れて返す（createPlan が、書かずに理由を投げる）。
  async function readDictPair(loader, partitions, options) {
    if (typeof options.relayDict !== 'function') return {problem:'中継サーバの本辞書（/api/dict.bin）を取る手段がありません'};
    let relay;
    try { relay = bytes(await options.relayDict()); }
    catch (error) { return {problem:`中継サーバの本辞書（/api/dict.bin）を取得できません（${error.message}）`}; }
    const slot = partitions.dict;
    if (!slot) return {problem:'端末の区画表に辞書の領域（dict）がありません'};
    if (!relay.length) return {problem:'中継サーバの本辞書（/api/dict.bin）が空です'};
    if (relay.length > slot.size) return {problem:`中継サーバの本辞書（${fmt(relay.length)} B）が端末の dict 区画（${fmt(slot.size)} B）に収まりません`};
    try {
      return {length:relay.length, sha256:await core.sha256(relay), md5:md5(relay), deviceMd5:String(await loader.flashMd5sum(slot.address,relay.length)).toLowerCase()};
    } catch (error) { return {problem:`端末の dict 区画の MD5 を読めません（${error.message}）`}; }
  }
  async function comparePlan(loader, plan) {
    const changed = [], skipped = [];
    for (const part of plan) {
      if (String(await loader.flashMd5sum(part.address,part.bytes.length)).toLowerCase() === md5(part.bytes)) skipped.push(part.target);
      else changed.push(part);
    }
    return {changed,skipped};
  }
  // 区画表を実際に書き換え、model の置き場が動く書き込み（旧い表 → 新しい表）か。区画表の項目があっても、端末の表と同じ（MD5 が一致して書かない）、
  // または model の番地が変わらない表は移行として扱わない（既存の「アプリを変える間は今のモデルの先頭を無効にする」流れのままにする）。
  function movesModel(device, plan, compared) {
    const model = plan.find(p => p.target === 'model');
    return Boolean(model) && compared.changed.some(p => p.target === 'table') && model.address !== device.partitions.model.address;
  }
  async function check(loader, items, options = {}) {
    const device = await readDevice(loader, items, options);
    const plan = await createPlan(device.partitions,items,device.app,device);
    const compared = await comparePlan(loader,plan);
    return {...compared,warnings:plan.warnings,notes:plan.notes,migration:movesModel(device,plan,compared)};
  }
  function binaryString(data) {
    let out = ''; for (let i = 0; i < data.length; i += 8192) out += String.fromCharCode(...data.subarray(i,i+8192)); return out;
  }
  // 1 回の書き込み（対象のセクタを消してから書く）。進捗は出さない。
  async function writeRaw(loader, address, data) {
    await loader.writeFlash({fileArray:[{address,data:binaryString(data)}],flashSize:'keep',compress:true,eraseAll:false,flashMode:'keep',flashFreq:'keep',
      calculateMD5Hash: input => md5(bytes(input)),reportProgress: () => {}});
  }
  function firstSector(data, invalid) {
    const sector = new Uint8Array(SECTOR).fill(255);
    sector.set(data.subarray(0,SECTOR));
    if (invalid) sector.fill(0,0,4);
    return sector;
  }
  // items: [{kind:'app'|'model'|'dict'|'userdict'|'wake'|'table', bytes:Uint8Array, manifest?:検証対象のbundle情報}]
  // model は core.prepareModel の戻り値をそのまま渡せる。未展開の ZIP は受け付けない。
  // wake（起動語の重み。stt32w）は core.prepareWake の戻り値を渡せる。アプリとの組は createPlan が、書き込みの後に端末に載るアプリの目印（NKSTT32L）で確かめる。
  // notes は、書く前に確かめて満たしたことの文（起動語とアプリの組）。
  // options.onProgress({target,bytes,total,elapsed,speed,remaining}) は秒・B/秒。
  // options.relayDict() は中継サーバの本辞書（/api/dict.bin）の中身を返す。bundle 由来のユーザー辞書（core.prepareUserdict の item.bundle）を辞書なしで書くときに、
  // 端末に載る本辞書が組の本辞書と同じかを確かめるのに使う（check にも同じ options を渡す）。
  // options.reset(loader) を指定しなければ ESPLoader.after('hard_reset') で再起動する。
  // 失敗も {ok:false,error,phase,completed,skipped,recommitted,invalidated,pending} として返す。
  // params はモデル末尾の記録を示す。pending は照合成功まで終わっていない対象。
  // recommitted は本文を省略し、先頭の再確定と全体照合を終えた skipped の対象。
  // invalidated は移行（区画表を書き換えて model の置き場が動く書き込み）の前に無効にした、旧い表の model の先頭（[{target,address,bytes}]）。
  async function run(loader, items, options = {}) {
    const completed = [], skipped = [], recommitted = [], invalidated = [], warnings = [], notes = []; let pending = items.map(i => i.kind), phase = '検証';
    try {
      const device = await readDevice(loader, items, options);
      const plan = await createPlan(device.partitions,items,device.app,device); warnings.push(...plan.warnings); notes.push(...plan.notes); pending = plan.map(p => p.target);
      // 書き込み直前にも比較し直す。
      phase = '比較'; const compared = await comparePlan(loader, plan);
      let changed = compared.changed;
      const migrating = movesModel(device, plan, compared);
      // アプリを変える間は今のモデルも開けないようにする（先頭を無効にしてからアプリを書き、モデルを書いて先頭を確定し直す）。同一モデルも確定し直す。
      // 区画表を実際に書き換えて model の置き場が動く移行では別の手順（下）にする: 新しいモデルの置き場は、表を書くまで今のアプリから見えない。
      // 区画表が端末と同じ（書かない）なら移行ではないので、ここで守る。
      const guardedModel = !migrating && changed.some(p => p.target === 'app') ? plan.find(p => p.target === 'model') : null;
      const headerOnlyModel = guardedModel && compared.skipped.includes('model') ? guardedModel : null;
      if (guardedModel) {
        changed = plan.filter(p => compared.changed.includes(p) || p === guardedModel);
      }
      skipped.push(...compared.skipped.filter(t => !changed.some(p => p.target === t)));
      pending = changed.map(p => p.target);
      // 移行では、何かを書く前（アプリより先）に、旧い表が指している model の先頭 4 KB を無効にする（先頭 4 B を 0 にし、残りは今のまま）。
      // アプリを書き終えてからモデルを書き始めるまでの間に切れても、旧い表のまま起動して旧い声を新しいアプリのフラグで鳴らさない（声は出なくなる）。
      // すでに無効（先頭が SAAN でない）なら書かない: 前の実行で済んでいる、または新しいモデルの本文が上書きした後。再実行は済んだことを繰り返さない。
      if (migrating) {
        phase = '旧い model の無効化';
        const old = device.partitions.model, head = bytes(await loader.readFlash(old.address,SECTOR));
        if (String.fromCharCode(...head.subarray(0,4)) === 'SAAN') {
          const invalid = firstSector(head,true);
          await writeRaw(loader,old.address,invalid);
          if (String(await loader.flashMd5sum(old.address,SECTOR)).toLowerCase() !== md5(invalid)) throw new Error('旧い model の先頭を無効にした状態の MD5 が一致しません');
          invalidated.push({target:'model',address:old.address,bytes:SECTOR});
        }
      }
      if (guardedModel) {
        phase = 'model';
        await writeRaw(loader,guardedModel.address,firstSector(guardedModel.bytes,true));
      }
      for (const part of changed) {
        phase = part.target; const started = Date.now();
        // 先頭 4 B（magic）を 0 にして本文を書き、照合してから先頭を確定する対象。起動語（stt32w）の先頭は WKH2 で、0 のままならアプリは開かず聞き取りを始めない（半端な重みでは動かない）。
        const staged = part.target === 'model' || part.target === 'dict' || part.target === 'userdict' || part.target === 'wake';
        const transferTotal = part === headerOnlyModel ? SECTOR*2 : staged ? Math.max(SECTOR,part.bytes.length)+SECTOR : part.bytes.length;
        let transferred = part === guardedModel ? SECTOR : 0;
        async function write(address, data, trackProgress = true) {
          await loader.writeFlash({fileArray:[{address,data:binaryString(data)}],flashSize:'keep',compress:true,
            eraseAll:false, flashMode:'keep', flashFreq:'keep', calculateMD5Hash: input => md5(bytes(input)),
            reportProgress: (_index,written) => {
              if (!trackProgress) return;
              const done = transferred + written;
              const elapsed = Math.max(0.001,(Date.now()-started)/1000);
              options.onProgress?.({target:part.target,bytes:done,total:transferTotal,elapsed,speed:done/elapsed,remaining:(transferTotal-done)/(done/elapsed || 1)});
            }});
          if (trackProgress) transferred += data.length;
        }
        if (staged) {
          const invalid = firstSector(part.bytes,true);
          if (part !== guardedModel) await write(part.address,invalid);
          if (part !== headerOnlyModel && part.bytes.length > SECTOR) await write(part.address+SECTOR,part.bytes.subarray(SECTOR));
          const stagedBytes = part.bytes.slice(); stagedBytes.fill(0,0,4);
          if (String(await loader.flashMd5sum(part.address,part.bytes.length)).toLowerCase() !== md5(stagedBytes))
            throw new Error('先頭を無効にした状態の MD5 が一致しません');
          // writeFlash は対象セクタを消す。先頭の確定も 4 KB 全体を書き直す。
          try {
            await write(part.address,firstSector(part.bytes,false));
            if (String(await loader.flashMd5sum(part.address,part.bytes.length)).toLowerCase() !== md5(part.bytes))
              throw new Error('書き込み後の MD5 が一致しません');
          } catch (error) {
            // 確定中または最終照合で失敗したら、再起動時に開けない先頭へ戻す。
            try { await write(part.address,invalid,false); }
            catch (invalidateError) { throw new Error(`${error.message}。先頭の再無効化も失敗しました：${invalidateError.message}`); }
            throw error;
          }
        } else {
          await write(part.address,part.bytes);
          if (String(await loader.flashMd5sum(part.address,part.bytes.length)).toLowerCase() !== md5(part.bytes)) throw new Error('書き込み後の MD5 が一致しません');
        }
        if (part === headerOnlyModel) { skipped.push(part.target); recommitted.push(part.target); }
        else completed.push(part.target);
        pending = pending.filter(t => t !== part.target);
      }
      phase = 'リセット';
      if (options.reset) await options.reset(loader);
      else await loader.after('hard_reset');
      return {ok:true,warnings,notes,completed,skipped,recommitted,invalidated,pending:[]};
    } catch (error) { return {ok:false,warnings,notes,error,phase,completed,skipped,recommitted,invalidated,pending}; }
  }
  // 全体書き込みは端末の既存パーティション表に依存しない。
  async function runFull(loader, image, options = {}) {
    const completed = [], warnings = []; let pending = [], phase = '検証';
    try {
      const capacity = /^(\d+)(KB|MB)$/i.exec(image?.flashSize);
      if (!capacity || !['dio','qio','dout','qout'].includes(image.flashMode) ||
          !['20m','26m','40m','80m'].includes(image.flashFreq)) throw Error('フラッシュ設定が不正です');
      const limit = Number(capacity[1]) * (capacity[2].toUpperCase() === 'MB' ? 1048576 : 1024);
      if (!Number.isSafeInteger(limit) || limit <= 0 || !Array.isArray(image.files)) throw Error('一式が不正です');
      const plan = image.files.map(f => ({target:f.name,address:f.address,bytes:bytes(f.bytes).slice()}))
        .sort((a,b) => a.address-b.address);
      pending = plan.map(p => p.target);
      if (new Set(pending).size !== plan.length || [0,0x8000,0x10000].some(a => !plan.some(p => p.address === a)))
        throw Error('必要なアドレスがないか名前が重複しています');
      let end = 0, total = 0;
      for (const p of plan) {
        if (!Number.isSafeInteger(p.address) || p.address < end || p.address % SECTOR ||
            !p.bytes.length || p.address+p.bytes.length > limit) throw Error('ファイルの位置・重なり・容量が不正です');
        end = p.address + p.bytes.length; total += p.bytes.length;
      }
      if (total > limit) throw Error('一式がフラッシュに収まりません');
      const boot = plan.find(p => p.address === 0);
      if (boot.bytes.length <= 16) throw Error('ブートローダーが短すぎます');
      const partitions = parsePartitionRows(plan.find(p => p.address === 0x8000).bytes);
      if (options.eraseUncovered) {
        const uncovered = partitions.filter(p => p.type === 1 &&
          !plan.some(f => f.address < p.address+p.size && p.address < f.address+f.bytes.length));
        for (const p of uncovered) {
          if (p.address+p.size > limit || plan.some(f => f.target === p.name)) throw Error('消去領域が不正です');
          plan.push({target:p.name,address:p.address,bytes:new Uint8Array(p.size).fill(255)});
        }
      }
      const problem = await appProblem(plan.find(p => p.address === 0x10000).bytes);
      if (problem) throw Error(problem);
      // 古い表で新しい内容が見える期間を短くするため、表は最後に確定する。
      plan.sort((a,b) => Number(a.address === 0x8000)-Number(b.address === 0x8000));
      pending = plan.map(p => p.target);
      for (const p of plan) {
        phase = p.target; const started = Date.now();
        await loader.writeFlash({fileArray:[{address:p.address,data:binaryString(p.bytes)}],
          flashMode:image.flashMode,flashFreq:image.flashFreq,flashSize:image.flashSize,
          compress:true,eraseAll:false,calculateMD5Hash:input => md5(bytes(input)),
          reportProgress:(_index,written) => {
            const elapsed = Math.max(0.001,(Date.now()-started)/1000), speed = written/elapsed;
            options.onProgress?.({target:p.target,bytes:written,total:p.bytes.length,elapsed,speed,
              remaining:(p.bytes.length-written)/(speed || 1)});
          }});
        // esptool-js はブートローダーの先頭設定を書き換える。先頭16 Bを除いて照合する。
        const skip = p.address === 0 ? 16 : 0;
        if (String(await loader.flashMd5sum(p.address+skip,p.bytes.length-skip)).toLowerCase() !== md5(p.bytes.subarray(skip)))
          throw Error('書き込み後の MD5 が一致しません');
        completed.push(p.target); pending = pending.filter(t => t !== p.target);
      }
      phase = 'リセット';
      if (options.reset) await options.reset(loader); else await loader.after('hard_reset');
      return {ok:true,phase,completed,pending,warnings};
    } catch (error) { return {ok:false,error,phase,completed,pending,warnings}; }
  }
  return {validDisplayName,runDisplayName,fileDisplayName,inspect,check,appVersion,md5,parsePartitions,parsePartitionRows,layoutOf,layoutText,isStaleLayout,migrationProblem,LAYOUT,
    appProblem,readAppFlags,readAppLayout,appWakePair,encodeVoiceSector,createPlan,run,runFull};
});

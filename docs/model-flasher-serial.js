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
  const KINDS = ['app', 'model', 'dict', 'userdict', 'wake', 'talk', 'table'];    // 書く順（区画表は必ず最後）
  const LABELS = {app:'アプリ', model:'モデル', dict:'辞書', userdict:'ユーザー辞書', wake:'起動語（stt32w）', talk:'台本', table:'区画表'};
  const PARTITION = {app:'factory', wake:'stt32w'};                        // 書く対象 → 区画の名前（書かれていないものは対象と同じ名前）
  // 区画表の世代（firmware/partitions.csv の冒頭に同じ説明がある）。名前の表示と案内にだけ使い、書き込みの安全は実際の表の行で決める。
  //   legacy  旧い世代（v2-excite まで）: model 枠に v5 の重み（1,576,544 B）が入らない。dict 以降は v5 と同じ位置（0x340000 から）
  //   v5      前の世代: factory を縮め model を広げて v5 の重みが入る。userdict は 64 KB（0x620000）で、v4 のユーザー辞書（118,929 B）は入らない。LittleFS が末尾にある
  //   dls234  DLS-234 の世代: factory 0x1C0000・model 0x1D0000 のうえ、dict（0x360000）・stt32w・userdict（0x7E0000、128 KB）がすべて動き、LittleFS が無い。
  //           v4 のユーザー辞書は入るが、pf の重み（1,671,600 B。model 枠は記録を除いて 1,634,304 B）と v5-20261129d のユーザー辞書（437,441 B）は入らない
  //   dls247  DLS-247 の世代: factory 0x178000・model 0x188000（0x19A000）のうえ、dict（0x322000）・stt32w（0x602000、0x193000 = 1,650,688 B）・userdict（0x795000、0x6B000 = 438,272 B）が
  //           すべて動く。LittleFS は無いまま。pf の重みと v5-20261129d のユーザー辞書は入るが、WKH3 の起動語の重み（1,652,288 B）は stt32w に 1,600 B 入らない
  //   dls268  DLS-268 の世代: DLS-247 の世代から factory を 0x1000 縮めて stt32w に回した。factory 0x177000・model 0x187000（0x19A000）・dict 0x321000・
  //           stt32w（0x601000、0x194000 = 1,654,784 B。WKH3 の重み 1,652,288 B が 2,496 B の余りで入る）。userdict（0x795000、0x6B000）は動かない
  //   dls312  DLS-312 の世代: DLS-268 の世代から model を縮めて factory に回した。factory 0x1C7000・model 0x1D7000（0x14A000。幅 256 の重みだけが入り、幅 512 は入らない）。
  //           model の終わり 0x321000 と dict・stt32w・userdict は動かない。
  //   current DLS-351 の世代: 両機種に talk を追加し、userdict を 512 KiB へ移す。
  // legacy と v5 は factory と model の位置と大きさだけで見分ける（dict 以降は 2 世代で同じ）。dls234・dls247・dls268・current は dict と userdict も照らす
  // DLS-351 は talk と stt32w の位置・大きさも照らす。
  const LAYOUT = {
    legacy:{factory:{address:0x10000, size:0x1c0000}, model:{address:0x1d0000, size:0x170000}},
    v5:{factory:{address:0x10000, size:0x1a0000}, model:{address:0x1b0000, size:0x190000}},
    dls234:{factory:{address:0x10000, size:0x1c0000}, model:{address:0x1d0000, size:0x190000},
      dict:{address:0x360000, size:0x2e0000}, userdict:{address:0x7e0000, size:0x20000}},
    dls247:{factory:{address:0x10000, size:0x178000}, model:{address:0x188000, size:0x19a000},
      dict:{address:0x322000, size:0x2e0000}, userdict:{address:0x795000, size:0x6b000}},
    dls268:{factory:{address:0x10000, size:0x177000}, model:{address:0x187000, size:0x19a000},
      dict:{address:0x321000, size:0x2e0000}, userdict:{address:0x795000, size:0x6b000}},
    dls312:{factory:{address:0x10000, size:0x1c7000}, model:{address:0x1d7000, size:0x14a000},
      dict:{address:0x321000, size:0x2e0000}, userdict:{address:0x795000, size:0x6b000}},
  };
  LAYOUT.current = {
    factory:{address:0x10000, size:0x196000}, talk:{address:0x1a6000, size:0x2c000},
    model:{address:0x1d2000, size:0x13a000}, dict:{address:0x30c000, size:0x2e0000},
    stt32w:{address:0x5ec000, size:0x194000}, userdict:{address:0x780000, size:0x80000}
  };
  LAYOUT.currentStackChan = {...LAYOUT.dls312, stt32w:{address:0x601000, size:0x194000},
    talk:{address:0x880000, size:0x200000}, userdict:{address:0xa80000, size:0x80000}};

  // NKTP v1 の検査規則は tools/check_talk_pack.py と同じ。
  function readTalkPack(data) {
    const require = (ok, code) => { if (!ok) throw new Error(`台本の束が不正です（${code}）`); };
    require(data && data.length >= 16, 'ERR_ARG');
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const u16 = at => view.getUint16(at, true);
    require(view.getUint32(0, false) === 0x4e4b5450, 'ERR_MAGIC');  // NKTP
    require(u16(4) === 1 && u16(14) === 0, 'ERR_FORMAT');
    const nodes = u16(6), roots = u16(12), crc = view.getUint32(8, true);
    require(roots >= 1 && roots <= nodes && nodes <= 10000, 'ERR_COUNT');
    require(data.length === 16 + 168 * nodes, 'ERR_LENGTH');
    require(core.crc32(data.subarray(16)) === crc, 'ERR_CRC');
    const flow = new Uint8Array(4 + 69 * nodes);
    flow.set(data.subarray(6, 8));
    flow.set(data.subarray(12, 14), 2);
    for (let i = 0; i < nodes; i++) {
      const start = 16 + 168 * i, count = data[start+5];
      require(u16(start) === i, 'ERR_ID');
      require(data[start+167] === 0, 'ERR_TEXT');
      require(count >= 1 && count <= 16 && data[start+2] <= 1 && data[start+3] <= 2 &&
              data[start+4] <= 2 && data[start+70] !== 0, 'ERR_NODE');
      for (let j = 0; j < 16; j++) {
        const edge = start + 6 + 4 * j;
        require(j < count
          ? u16(edge) < nodes && data[edge+2] <= 1 && data[edge+3] >= 1 && data[edge+3] <= 100
          : u16(edge) === 65535, 'ERR_EDGE');
      }
      const offset = 4 + 69 * i;
      flow.set(data.subarray(start, start + 4), offset);
      flow.set(data.subarray(start + 5, start + 70), offset + 4);
    }
    return {nodes, roots, digit:core.crc32(flow) % 10};
  }
  // NKTZ v1. Inflate one dialect at a time and bound output by the directory length.
  async function readTalkBundle(data, capacity = 0x2c000) {
    const require = (ok, code) => { if (!ok) throw Error(`台本の束が不正です（${code}）`); };
    if (data.length > capacity) throw Error('台本の束が talk の領域に収まりません');
    require(data.length >= 16, 'ERR_LENGTH');
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const u16 = at => view.getUint16(at, true), u32 = at => view.getUint32(at, true);
    const count = u16(6);
    let offset = 16 + 32 * count;
    require(u32(0) === 0x5a544b4e && u16(4) === 1 && count && offset < data.length &&
      u32(8) === data.length, 'ERR_FORMAT');
    require(core.crc32(data.subarray(16, offset)) === u32(12), 'ERR_DIRECTORY_CRC');
    const packs = new Map();
    for (let at = 16; at < 16 + 32 * count; at += 32) {
      const field = data.subarray(at, at + 20);
      const id = String.fromCharCode(...field).replace(/\0+$/, '');
      require(/^[a-z0-9]{1,20}$/.test(id) && !packs.has(id), 'ERR_DIALECT');
      const compressed = u32(at + 20), raw = u32(at + 24);
      require(compressed && compressed <= data.length - offset && raw >= 16 && raw <= 1680016, 'ERR_LENGTH');
      const pack = new Uint8Array(raw);
      let written = 0;
      try {
        const reader = new Blob([data.subarray(offset, offset + compressed)]).stream()
          .pipeThrough(new DecompressionStream('deflate')).getReader();
        for (;;) {
          const {done, value} = await reader.read();
          if (done) break;
          if (value.length > raw - written) {
            await reader.cancel();
            throw Error('ERR_LENGTH');
          }
          pack.set(value, written);
          written += value.length;
        }
      } catch (error) {
        throw Error(`台本の束を展開できません（${id}、${error.message}）`);
      }
      require(written === raw && core.crc32(pack) === u32(at + 28), 'ERR_PAYLOAD');
      packs.set(id, readTalkPack(pack));
      offset += compressed;
    }
    require(offset === data.length && packs.has('standard'), 'ERR_DIRECTORY');
    return {...packs.get('standard'), dialects:[...packs.keys()]};
  }
  const STT32W_CURRENT = 0x194000;      // 今の世代の stt32w の大きさ（1,654,784 B）。LAYOUT は stt32w を持たないので、起動語の重みが古い世代の stt32w に入らないときの案内に使う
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
    const wanted = ['factory','model','dict','userdict','talk'];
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
        (found.userdict && (found.userdict.type !== 1 || found.userdict.subtype !== 0x42)) ||
        (found.talk && (found.talk.type !== 1 || found.talk.subtype !== 0x45)) || Object.values(found).some(p => p.flags !== 0))
      throw new Error('書き込み先の種類または属性が不正です');
    return all;
  }
  const pickPartitions = rows => Object.fromEntries(rows.filter(p => ['factory','model','dict','userdict','stt32w','talk'].includes(p.name)).map(p => [p.name,p]));
  function parsePartitions(input) { return pickPartitions(parsePartitionRows(input)); }
  // talk の有無も含めて表の世代を決める。DLS-351 の 2 機種の表はどちらも current。
  function layoutOf(partitions) {
    const same = (p, q) => Boolean(p) && p.address === q.address && p.size === q.size;
    const match = Object.keys(LAYOUT).find(name => {
      const layout = LAYOUT[name];
      return Boolean(partitions?.talk) === Boolean(layout.talk) &&
        Object.keys(layout).every(key => same(partitions?.[key], layout[key]));
    });
    return match === 'currentStackChan' ? 'current' : match || 'other';
  }
  const isStaleLayout = layout => layout === 'legacy' || layout === 'v5' || layout === 'dls234' || layout === 'dls247' || layout === 'dls268' || layout === 'dls312';
  function layoutText(partitions) {
    const layout = layoutOf(partitions), capacity = partitions.model.size - SECTOR, fmt = n => n.toLocaleString('ja-JP');
    const hexSize = n => '0x' + n.toString(16).toUpperCase();
    return layout === 'current' ? `今の世代（factory ${hexSize(partitions.factory.size)}・model ${hexSize(partitions.model.address)}・dict ${hexSize(partitions.dict.address)}・stt32w ${hexSize(partitions.stt32w.address)}・userdict ${hexSize(partitions.userdict.address)} / ${fmt(partitions.userdict.size)} B。幅 256 の声と 512 KiB のユーザー辞書に対応。model 枠 ${fmt(capacity)} B。talk ${hexSize(partitions.talk.address)} / ${hexSize(partitions.talk.size)}）`
      : layout === 'dls312' ? `DLS-312 の世代（factory 0x1C7000・model 0x1D7000、model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
      : layout === 'dls268' ? `DLS-268 の世代（factory 0x177000・model 0x187000・dict 0x321000・stt32w 0x601000・userdict 0x795000 / ${fmt(partitions.userdict.size)} B。model 枠 ${fmt(capacity)} B）。「区画表の移行」で DLS-312 の世代へ移せます（区画表・アプリ・声を書く）。今の世代へ直接移すには「全体を書く」を使います`
      : layout === 'dls247' ? `DLS-247 の世代（factory 0x178000・model 0x188000・dict 0x322000・stt32w 0x602000 / 0x193000・userdict 0x795000 / ${fmt(partitions.userdict.size)} B。pf の重みと v5-20261129d のユーザー辞書は入るが、WKH3 の起動語の重み（1,652,288 B）は stt32w に入らない。model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
      : layout === 'dls234' ? `DLS-234 の世代（factory 0x1C0000・model 0x1D0000・dict 0x360000・userdict 0x7E0000 / ${fmt(partitions.userdict.size)} B。pf の重みと v5-20261129d のユーザー辞書は入らない。model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
        : layout === 'v5' ? `前の世代（factory 0x1A0000・model 0x1B0000。pf 前の v5 の重みは入る（pf の重みは入らない）。userdict は 64 KB で、v4 のユーザー辞書は入らない。model 枠 ${fmt(capacity)} B）。今の世代へは「全体を書く」で移します`
          : layout === 'legacy' ? `旧い世代（factory 0x1C0000・model 0x1D0000・0x170000。v5 の重みは入らない。model 枠 ${fmt(capacity)} B）。v5 の声は「全体を書く」で入れます`
            : `独自の表（model 枠 ${fmt(capacity)} B）`;
  }
  const legacyHint = partitions => layoutOf(partitions) === 'legacy'
    ? '端末の区画表は旧い世代（factory 0x1C0000・model 0x1D0000・0x170000）です。v5 の声は「全体を書く」（区画表ごと書き直す）でだけ入れられます' : '';
  // ---- 機種の目印と、書くアプリが端末の機種に合うかの照合（DLS-280）----
  // アプリの先頭 4 KB にある、アプリのイメージが想定する機種の族の目印: "NKBOARD1" + kind + NUL（firmware/main/app_board_kind.c。例 NKBOARD1atoms3r）。
  // kind は小文字の英数字 1〜32 文字（このリポジトリのアプリは atoms3r = AtomS3R と EchoS3R。StackChan のアプリは stackchan）。実機の判別ではなく、そのアプリが載る族の名前。
  // 戻り値 = {count: 見つけた数（"NKBOARD1" の出現数）, invalid, kind}。目印の無いアプリ（この目印が入る前のビルド・空）は count 0・invalid false・kind null。
  // ちょうど 1 つで形が正しければ invalid false・kind。2 つ以上、NUL で終わらない、kind が小文字の英数字 1〜32 文字でないものは invalid true・kind null（読めない扱い）。
  function readAppBoard(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    const starts = text.split('NKBOARD1').length - 1, matches = [...text.matchAll(/NKBOARD1([^\x00]*)\x00/g)];
    if (!starts) return {count:0, invalid:false, kind:null};
    const kind = matches.length === 1 ? matches[0][1] : null;       // NUL で終わらない（先頭 4 KB の端で切れた）目印は matches に入らない = null（RegExp.test に null を渡すと "null" になるので、文字列のときだけ検査する）
    return starts === 1 && typeof kind === 'string' && /^[a-z0-9]{1,32}$/.test(kind) ? {count:1, invalid:false, kind} : {count:starts, invalid:true, kind:null};
  }
  // DLS-309: アプリの先頭 4 KB にある、読める声の言語の目印: "NKLANG1" + 言語のコンマ区切り + NUL（components/sanotts_embed/nk_tts.c の nk_app_langs。例 NKLANG1ja,en）。
  // 戻り値 = {marker: 目印があるか, invalid, langs}。目印の無いアプリ（DLS-305 より前のビルド）は英語の前処理を持たないので langs ['ja']。
  function readAppLangs(input) {
    const text = new TextDecoder().decode(bytes(input).subarray(0,SECTOR));
    const starts = text.split('NKLANG1').length - 1, matches = [...text.matchAll(/NKLANG1([^\x00]*)\x00/g)];
    if (!starts) return {marker:false, invalid:false, langs:['ja']};
    const list = matches.length === 1 ? matches[0][1].split(',') : [];
    return starts === 1 && list.length && list.every(l => /^[a-z]{2}$/.test(l)) ? {marker:true, invalid:false, langs:list} : {marker:true, invalid:true, langs:[]};
  }
  function readAppPitch(input) {
    return new TextDecoder().decode(bytes(input).subarray(0, SECTOR)).includes('NKPITCH1\0');
  }
  const needsAppPitch = item => item && (item.pitch === true || core.userdictHasPitch(bytes(item.bytes)));
  function userdictPitchProblem(item, app) {
    if (needsAppPitch(item) && !readAppPitch(app))
      return '高低付きのユーザー辞書を書けません。書いた後のアプリに NKPITCH1 の目印が必要です';
    return null;
  }
  const LANG_NAMES = {ja:'日本語', en:'英語'};
  const langNames = langs => langs.map(l => LANG_NAMES[l] || l).join('・');
  // DLS-309: 書いた後に端末に載るアプリが、書いた後に載る声の言語を読めるか。読めない組（例: 英語の前処理の無い古いアプリ + 英語の声）は、
  // アプリが英語の声を日本語として開き dict 区画を漢字辞書として読もうとして TTS を止め、声が全く出ない。消す前に断る。
  //   アプリ = 同じ操作で書くアプリ、無ければ端末のアプリ（device.app。先頭 4 KB）。声 = 同じ操作で書くモデル、無ければ端末の model（アプリだけを書くときの device.modelHead）
  //   どちらかが無い・読めないときは照らさない（声の無い端末にアプリだけを書く、など）。
  function appLangProblem(items, device = {}) {
    const appItem = items.find(i => i.kind === 'app'), model = items.find(i => i.kind === 'model');
    const app = appItem ? appItem.bytes : device.app;
    if (!app || !bytes(app).length || (!appItem && !model)) return null;     // アプリも声も変えない書き込み（辞書だけ等）は組が変わらない
    let vocab = null;
    if (model) { try { vocab = core.weightsVocab(model.bytes); } catch (_) { return null; } }
    else if (device.modelHead?.state === 'ok') vocab = device.modelHead.vocab;
    if (vocab === null || vocab === undefined) return null;
    const voiceLang = core.langOfVocab(vocab), read = readAppLangs(app);
    const appWhere = appItem ? '書くアプリ' : '端末に残るアプリ', voiceWhere = model ? '書く声' : '端末に残る声';
    if (read.invalid) return {problem:`${appWhere}の言語の目印（NKLANG1）が不正です。読める声の言語を確かめられないので書きません`};
    if (read.langs.includes(voiceLang)) return null;
    return {problem:`${voiceWhere}は${LANG_NAMES[voiceLang]}（重みの語彙 ${vocab} 行）ですが、${appWhere}が読める声は${langNames(read.langs)}だけです` +
      `${read.marker ? '' : '（言語の目印 NKLANG1 の無い、英語の声に対応する前のアプリ）'}。この組では声が出ないので書きません。` +
      (appItem ? '英語の声を読めるアプリ（言語の目印に英語があるもの）を選んでください' : '英語の声を読めるアプリもいっしょに書いてください')};
  }
  // 機種（kind）と、その機種のフラッシュの大きさ（KB）。端末の機種を、端末の実際のフラッシュの大きさから決めるのに使う（8 MB = atoms3r、16 MB = stackchan。DLS-280 の review）。
  // この画面が知る機種はここにあるものだけ。ESP イメージのヘッダのフラッシュの大きさ（flash_size）は使わない: 8 MB の設定でビルドした StackChan 用の旧いアプリが、AtomS3R に書けてしまうため。
  const BOARD_FLASH_KB = {atoms3r:8192, stackchan:16384};
  // 端末のフラッシュの大きさ（KB）。esptool-js の ESPLoader.getFlashSize()（JEDEC ID の容量コード → KB。256 KB〜16 MB だけ。表に無い容量は undefined）を使い、
  // 無い・表に無いときは readFlashId() の容量コード（返す整数は メーカー | タイプ << 8 | 容量 << 16 の形で、(id >> 16) & 0xff。0x17 = 8 MB・0x18 = 16 MB）を自分の表（32 MB まで）で読む。読めなければ {kb:null, problem}。投げない。
  const JEDEC_CAPACITY_KB = {0x12:256, 0x13:512, 0x14:1024, 0x15:2048, 0x16:4096, 0x17:8192, 0x18:16384, 0x19:32768};
  async function readFlashSize(loader) {
    try {
      if (typeof loader.getFlashSize === 'function') {
        const kb = await loader.getFlashSize();
        if (Number.isSafeInteger(kb) && kb > 0) return {kb, problem:null};
      }
      if (typeof loader.readFlashId === 'function') {
        const id = Number(await loader.readFlashId()) >>> 0, code = (id >> 16) & 0xff, kb = JEDEC_CAPACITY_KB[code];
        return kb ? {kb, problem:null} : {kb:null, problem:`フラッシュの ID（0x${id.toString(16)}）の容量コード 0x${code.toString(16)} は、この画面が知らない大きさです`};
      }
      return {kb:null, problem:'フラッシュの大きさを読む手段（getFlashSize・readFlashId）がありません'};
    } catch (error) { return {kb:null, problem:`フラッシュの ID を読めません（${error.message}）`}; }
  }
  const BOARD_LABEL = '機種の照合：';                    // 機種の照合の notes の文頭（試験が、ほかの notes と見分ける）
  const sizeText = kb => kb >= 1024 ? `${kb / 1024} MB` : `${kb} KB`;
  const kindsOfSize = kb => Object.keys(BOARD_FLASH_KB).filter(kind => BOARD_FLASH_KB[kind] === kb);
  const knownSizes = () => Object.keys(BOARD_FLASH_KB).map(kind => `${kind} = ${sizeText(BOARD_FLASH_KB[kind])}`).join('、');
  // 書くアプリ（nextBytes）が、端末の機種に合うかを、書く前（何も書かず・消さない前）に確かめる。currentBytes = 端末に残っているアプリ（factory の先頭 4 KB）、
  // flash = 端末のフラッシュの大きさ（readFlashSize の戻り値 {kb, problem}。まだ読んでいなければ undefined）。戻り値 = {needFlash, problem, note}。problem・needFlash が無ければ合う。
  //   needFlash  端末のフラッシュの大きさが要る（flash が未読）。呼び出し側が readFlashSize で読んで、もう一度呼ぶ
  //   problem    書けない理由（目印が無い・不正・違う機種・端末の機種を決められない）。何が合わないかと、どうすればよいかを書く
  //   note       確かめて合った文。端末に残るアプリが別の機種向けのときは、その旨を添える
  // 規則（DLS-280 の review）:
  //   1 書くアプリに機種の目印（NKBOARD1）が無い・不正なら、どの機種向けか決められないので断る。ESP イメージのヘッダのフラッシュの大きさでは決めない
  //     （8 MB の設定でビルドした StackChan 用の旧いアプリが、AtomS3R に書けてしまう）。アプリ単独・アプリと声・全体書き・手元の bin・中継サーバの一式のどれも同じ
  //   2 端末の機種は、端末の実際のフラッシュの大きさで決める（BOARD_FLASH_KB。8 MB = atoms3r、16 MB = stackchan）。読めない・表に無い大きさのときだけ、
  //     端末に残っているアプリの機種の目印を使う。どちらも無ければ断る
  //   3 書くアプリの kind が、端末の機種と同じなら通し、違えば断る。大きさで決めた機種と、端末に残るアプリの目印が食い違うときは、大きさを正とし、
  //     残っているアプリが別の機種向けである旨を添える（別の機種のアプリが書かれたままの端末を、端末の機種向けのアプリで戻せる）
  function boardPair(nextBytes, currentBytes, flash) {
    const next = readAppBoard(nextBytes), remaining = readAppBoard(currentBytes).kind;     // 端末に残るアプリの目印が無い・不正なら null（無いのと同じに扱う）
    if (next.invalid) return {problem:`書くアプリの機種の目印（NKBOARD1）が不正です（${next.count} 個ある、または形が違います）。機種の目印が 1 つだけ入ったビルドのアプリを選んでください`};
    if (!next.kind) return {problem:'このアプリには機種の目印（NKBOARD1）が無く、どの機種向けか確かめられないので書けません。新しいビルドか、作り直した一式を選んでください'};
    if (!flash) return {needFlash:true};
    const bySize = flash.kb ? kindsOfSize(flash.kb) : [];                  // 端末の実際のフラッシュの大きさから決まる機種
    const sizeWhy = flash.kb ? `端末のフラッシュは ${sizeText(flash.kb)} で、この画面が知っている機種の大きさ（${knownSizes()}）のどれでもありません`
      : `端末のフラッシュの大きさを読めません（${flash.problem ?? '不明'}）`;
    if (!bySize.length && !remaining)
      return {problem:`端末の機種を決められません。${sizeWhy}。端末に残っているアプリにも機種の目印（NKBOARD1）が無く、書くアプリ（機種 ${next.kind}）が合うか確かめられないので、書きません。` +
        (flash.kb ? 'この画面が知っている機種の端末につないでください' : '端末をつなぎ直して、もう一度試してください')};
    const device = bySize.length ? bySize : [remaining];                    // 端末の機種（大きさが決まらないときだけ、残っているアプリの目印）
    const basis = bySize.length ? `端末のフラッシュは ${sizeText(flash.kb)}（機種 ${bySize.join('・')} の大きさ）`
      : `${sizeWhy}。そこで、端末に残っているアプリの機種の目印（NKBOARD1）から機種 ${remaining} と見ます`;
    const stale = bySize.length && remaining && !bySize.includes(remaining)
      ? `端末に残っているアプリは機種 ${remaining} 向けで、端末の機種（${bySize.join('・')}）と違います（別の機種のアプリが書かれたままの端末です）` : '';
    if (!device.includes(next.kind))
      return {problem:`書くアプリの機種（${next.kind}）が、端末の機種（${device.join('・')}）と違います。${basis}。別の機種のアプリを書くと、その端末では動かなくなります。` +
        `機種 ${device.join('・')} 向けのアプリ（そのビルド・一式）を選んでください${stale ? `。${stale}。端末の機種向けのアプリで戻せます` : ''}`};
    return {note:`${BOARD_LABEL}書くアプリは ${next.kind}。${basis}${stale ? `。${stale}。書くアプリで置き換わります` : ''}`};
  }
  // アプリの先頭 4 KB にある、起動語の量子化の表の目印: NKSTT32L + 8 桁の 16 進（小文字、0x なし）+ NUL（firmware/main/app_stt32_layout.c。例 NKSTT32L49294d29）。
  // 値は qlayout.h の STT32_WH_LAYOUT_ID（stt32_wakehubert が起動時に、stt32w の重みの見出しの layout_id と照らす、アプリに焼いた量子化の表の版）。
  // 戻り値 = {count: 見つけた数, layoutId: ちょうど 1 つのときの値（u32）、それ以外は null, ids: 見つけた値の全部}。目印の入る前のアプリは count 0。
  function readAppLayout(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    const ids = [...text.matchAll(/NKSTT32L([0-9a-f]{8})\x00/g)].map(match => parseInt(match[1],16));
    return {count:ids.length, layoutId:ids.length === 1 ? ids[0] : null, ids};
  }
  // アプリの先頭 4 KB にある、読める起動語の重みの形式の目印: "NKSTT32" + 形式の名前（WKH + 1 桁。今は WKH3）+ NUL（firmware/main/app_stt32_layout.c の nk_app_stt32_wake_format。DLS-268）。
  // このアプリの stt32_wakehubert が読める重みの形式。WKH2 までしか読めない前のアプリ（2026-12-04 より前に配った prebuilt）は、NKSTT32L を同じ値（49294d29）で持っていても、この目印を持たない。
  // 戻り値 = 見つけた形式の名前の配列（重複なし・並べ替え済み。目印の入る前のアプリは []）。
  function readAppWakeFormats(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    return [...new Set([...text.matchAll(/NKSTT32(WKH[0-9])\x00/g)].map(match => match[1]))].sort();
  }
  // アプリの先頭 4 KB にある、可変 intent 数（NC）対応の目印: "NKSTT32V<enc>,<min>,<max>,<app_intents>" + NUL（firmware/main/app_stt32_layout.c。DLS-273）。
  // count = 見つけた数。ちょうど 1 つで値が妥当なら invalid: false・encoderVersion / minNc / maxNc / appIntents を返す。2 つ以上または値が不正なら invalid: true。
  function readAppWakeVarNc(input) {
    const data = bytes(input).subarray(0,SECTOR), text = new TextDecoder().decode(data);
    const matches = [...text.matchAll(/NKSTT32V(\d+),(\d+),(\d+),(\d+)\x00/g)];
    if (matches.length === 0) return {count:0, invalid:false, encoderVersion:null, minNc:null, maxNc:null, appIntents:null};
    if (matches.length > 1) return {count:matches.length, invalid:true, encoderVersion:null, minNc:null, maxNc:null, appIntents:null};
    const [encoderVersion, minNc, maxNc, appIntents] = matches[0].slice(1).map(Number);
    const ok = [encoderVersion, minNc, maxNc, appIntents].every(Number.isSafeInteger) &&
      encoderVersion >= 1 && minNc >= 1 && minNc <= maxNc && maxNc <= 32 && appIntents >= 1 && appIntents <= maxNc;
    return ok ? {count:1, invalid:false, encoderVersion, minNc, maxNc, appIntents}
      : {count:1, invalid:true, encoderVersion, minNc, maxNc, appIntents};
  }
  // モデル出力数（nc）とアプリ対応数（appIntents）の差を画面へ伝える補足文（DLS-273 §4.2・§5.3）。
  function wakeNcDiffNote(modelNc, appIntents) {
    const base = modelNc === appIntents
      ? `モデルの出力数（${modelNc}）とアプリの対応数（${appIntents}）は同じです`
      : modelNc < appIntents
        ? `モデルの出力数は ${modelNc}、アプリの対応数は ${appIntents} です（モデルに無い intent は反応しませんが、収録済みの intent と起動語はそのまま使えます）`
        : `モデルの出力数は ${modelNc}、アプリの対応数は ${appIntents} です（アプリ未対応の追加 intent は無視されますが、対応済みの intent と起動語はそのまま使えます）`;
    return modelNc === 17 ? `${base}（起動語の出力を持たない 17 出力モデルのため、起動語待受は使えません）` : base;
  }
  const WAKE_FORMAT = 'WKH3';          // この画面が書く起動語の重みの形式（アプリがこの形式を読める目印 NKSTT32WKH3 を持つことが要る）
  // WKH3 を読めない（目印が無い）アプリの理由の文。subject は「選んだアプリ」「端末のアプリ」「書くアプリ」など。
  const noWake3 = subject => `${subject}は ${WAKE_FORMAT} の起動語の重みを読めません（読める重みの形式の目印 NKSTT32${WAKE_FORMAT} がありません。` +
    `WKH2 までしか読めない前のアプリです。量子化の表の目印 NKSTT32L が同じ値でも、このアプリは ${WAKE_FORMAT} の重みを開かず、聞き取りが始まりません）`;
  // 可変 NC 目印（NKSTT32V）を持つアプリと WKH3 見出し（head）の照合。合えば {expected, diff}、合わなければ {error} を返す。
  function checkVarNcWake(varNc, head, subject) {
    const hex = core.hex32;
    if (varNc.invalid) return {error: `${subject}の可変 intent 数対応の目印（NKSTT32V）が不正または重複しています（${varNc.count} 個）`};
    if (head.nc < varNc.minNc || head.nc > varNc.maxNc)
      return {error: `起動語の出力数（NC ${head.nc}）が${subject}の対応範囲（${varNc.minNc}〜${varNc.maxNc}）の外です`};
    const expected = core.calcWakeLayout(head.nc, varNc.encoderVersion);
    if (varNc.encoderVersion !== 1 || !expected)
      return {error: `${subject}のエンコーダ構造版（${varNc.encoderVersion}）にこの書き込み画面が対応していません`};
    if (head.layoutId !== expected.layoutId)
      return {error: `起動語の layout_id（${hex(head.layoutId)}）が、NC ${head.nc} の期待 layout_id（${hex(expected.layoutId)}）と一致しません（構造が違う別世代または壊れた重みです）`};
    if (head.blobBytes < expected.need)
      return {error: `起動語の blob 長（${fmt(head.blobBytes)} B）が、NC ${head.nc} に必要な長さ（${fmt(expected.need)} B）より短いです`};
    return {expected, diff: wakeNcDiffNote(head.nc, varNc.appIntents)};
  }
  // 起動語とアプリの組。
  //  - 可変 NC 目印（NKSTT32V）を持つアプリ（DLS-273）: WKH3 目印（NKSTT32WKH3）があり、見出しの NC が許容範囲内・算出 layout_id 一致・blob 長十分なら許可（19・20・21 出力等）。
  //  - 目印が無い旧アプリ: 従来どおり NKSTT32L の完全一致かつ NKSTT32WKH3 のみ許可。
  function wakePair(wake, app, currentApp) {
    const head = core.readWakeHeader(wake.bytes), want = head.layoutId, hex = core.hex32, written = Boolean(app);
    const source = written ? app.bytes : currentApp, mark = readAppLayout(source), reads = readAppWakeFormats(source).includes(WAKE_FORMAT), varNc = readAppWakeVarNc(source), subject = written ? '選んだアプリ' : '端末のアプリ';
    const alsoApp = '中継サーバのアプリも一緒に書いてください（「中継サーバのアプリを取得（本体のビルド）」を選んで「アプリを書く」にチェックを入れます）';
    const layoutReason = '起動語の重みは、アプリの量子化の表（layout_id）と合わないと端末が聞き取りを始めません。';
    if (varNc.count > 0) {
      if (!reads) {
        throw new Error(`起動語を書けません。${noWake3(subject)}。` + (written
          ? `目印の入った、この起動語に合うアプリ（${WAKE_FORMAT} を読める目印 NKSTT32${WAKE_FORMAT} を持つ、ビルドし直した中継サーバのアプリ）を選んでください`
          : alsoApp));
      }
      const checked = checkVarNcWake(varNc, head, subject);
      if (checked.error) {
        throw new Error(`起動語を書けません。${checked.error}。` + (written
          ? 'この起動語に合うアプリ、または正当な WKH3 の起動語を選び直してください'
          : alsoApp));
      }
      return `起動語とアプリの組：${written ? '同じ操作で書くアプリ' : '端末のアプリ'}は可変 intent 数対応（目印 NKSTT32V、エンコーダ版 ${varNc.encoderVersion}・${varNc.minNc}〜${varNc.maxNc} 出力）で、` +
        `書く起動語（NC ${head.nc}・layout_id ${hex(want)}）は算出 layout_id と一致し、${WAKE_FORMAT} を読める目印（NKSTT32${WAKE_FORMAT}）もあるので合います。${checked.diff}`;
    }
    if (mark.count === 1 && mark.layoutId === want && reads)
      return `起動語とアプリの組：${written ? '同じ操作で書くアプリ' : '端末のアプリ'}の起動語の量子化の表の目印（NKSTT32L）が layout_id ${hex(want)} で、書く起動語のイメージと同じで、` +
        `${WAKE_FORMAT} を読める目印（NKSTT32${WAKE_FORMAT}）もあるので合います`;
    const why = mark.count === 0
      ? `${subject}に起動語の量子化の表の目印がありません（NKSTT32L。${written ? '目印が入る前の古いビルドです' : '目印が入る前のアプリです'}）`
      : mark.count > 1 ? `${subject}に起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります（${mark.ids.map(hex).join('、')}）。どれがこのアプリの値か決められません`
        : mark.layoutId !== want ? `${subject}の起動語の量子化の表（layout_id ${hex(mark.layoutId)}）は、書く起動語のイメージ（${hex(want)}）と違います`
          : noWake3(subject);
    const lead = mark.count === 1 && mark.layoutId === want ? `起動語を書けません。${why}。` : `起動語を書けません。${why}。${layoutReason}`;
    throw new Error(lead + (written
      ? `目印の入った、この起動語に合うアプリ（${WAKE_FORMAT} を読める目印 NKSTT32${WAKE_FORMAT} と、起動語と同じ layout_id の目印 NKSTT32L を持つ、ビルドし直した中継サーバのアプリ）を選んでください`
      : alsoApp));
  }
  // アプリだけ（起動語は書かない）を書くときの、端末に残る起動語の重みとの組（DLS-260 / DLS-273）。
  function appWakePair(app, deviceWake) {
    if (!deviceWake) return null;
    const mark = readAppLayout(app.bytes), hex = core.hex32, head = deviceWake, reads = readAppWakeFormats(app.bytes).includes(WAKE_FORMAT), varNc = readAppWakeVarNc(app.bytes);
    const old = head.format === 'WKH2' || head.format === 'WKH1';
    const have = head.format === 'WKH3' ? `${core.wakeText(head)}、layout_id ${hex(head.layoutId)}` : old ? `旧い形式（${head.format}）` : null;
    const cannotOpen = () => new Error(`アプリだけを書けません。端末に残る起動語（${have}）は ${WAKE_FORMAT} ですが、${noWake3('書くアプリ')}。` +
      `このアプリに替えると、端末は残っている起動語を開かず、聞き取りが始まらなくなります。${WAKE_FORMAT} を読める目印（NKSTT32${WAKE_FORMAT}）の入ったアプリ（ビルドし直した中継サーバのアプリ）を選んでください`);
    const alsoWake = '起動語も一緒に書いてください（「起動語」の欄でこのアプリの layout_id と同じ起動語を選び、「起動語を書く」にチェックを入れて、照合し直します）';
    const reason = '起動語の重みは、アプリの量子化の表（layout_id）と合わないと端末が聞き取りを始めません。';
    if (varNc.count > 0 && head.format === 'WKH3') {
      if (!reads) throw cannotOpen();
      const checked = checkVarNcWake(varNc, head, '書くアプリ');
      if (checked.error) throw new Error(`アプリだけを書けません。端末に残る起動語（${have}）について、${checked.error}。${alsoWake}`);
      return {note: `起動語とアプリの組：書くアプリは可変 intent 数対応（目印 NKSTT32V、エンコーダ版 ${varNc.encoderVersion}・${varNc.minNc}〜${varNc.maxNc} 出力）で、` +
        `端末に残る起動語（${have}、NC ${head.nc}）は算出 layout_id と一致し、${WAKE_FORMAT} を読める目印（NKSTT32${WAKE_FORMAT}）もあるので合います。${checked.diff}`};
    }
    if (varNc.invalid && have)
      throw new Error(`アプリだけを書けません。書くアプリの可変 intent 数対応の目印（NKSTT32V）が不正または重複しています（${varNc.count} 個）。${alsoWake}`);
    if (mark.count === 1 && head.format === 'WKH3') {
      if (mark.layoutId !== head.layoutId)
        throw new Error(`アプリだけを書けません。書くアプリの起動語の量子化の表の layout_id（${hex(mark.layoutId)}）が、端末に残る起動語（${have}）と違います。${reason}${alsoWake}`);
      if (!reads) throw cannotOpen();
      return {note:`起動語とアプリの組：書くアプリの起動語の量子化の表の目印（NKSTT32L）は layout_id ${hex(mark.layoutId)}で、端末に残る起動語（${have}）と同じで、${WAKE_FORMAT} を読める目印（NKSTT32${WAKE_FORMAT}）もあるので合います`};
    }
    if (mark.count === 0 && head.format === 'WKH3' && !reads) throw cannotOpen();
    if (mark.count === 1 && old)
      throw new Error(`アプリだけを書けません。端末に残る起動語は旧い形式（${head.format}）で、中身を読まないので、書くアプリ（layout_id ${hex(mark.layoutId)}）との組を確かめられません（この画面が書く起動語は WKH3 だけです）。${reason}${alsoWake}`);
    if (mark.count > 1 && have)
      throw new Error(`アプリだけを書けません。書くアプリに起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります（${mark.ids.map(hex).join('、')}）。` +
        `どれがこのアプリの値か決められず、端末に残る起動語（${have}）との組を確かめられません。目印がちょうど 1 つのアプリを選ぶか、${alsoWake}`);
    const cause = mark.count === 0 ? '書くアプリに起動語の量子化の表の目印（NKSTT32L）がありません（目印が入る前の古いビルドです）'
      : mark.count > 1 ? `書くアプリに起動語の量子化の表の目印（NKSTT32L）が ${mark.count} 個あります` : null;
    const there = have ? `端末に残る起動語（${have}）との組を確かめられません。聞き取りが始まらないときは、${alsoWake}`
      : `端末の起動語（stt32w）が空か、読めません。組を確かめる起動語がないので、アプリに合う起動語を書くまで聞き取りは始まりません。${alsoWake}`;
    return {warning:`起動語とアプリの組：${cause ? cause + '。' : ''}${there}` +
      (reads ? '' : `。また、${noWake3('書くアプリ')}。この画面が書く起動語は ${WAKE_FORMAT} だけなので、このアプリには起動語を書けません`)};
  }
  // ユーザー辞書（model-builder の bundle のもの。core.prepareUserdict が item.bundle を付ける。DLS-236）と本辞書の組。ユーザー辞書の blob は本辞書の KeyCodec で作る
  // （nonki_dict.c）ので、組の本辞書でない端末では開けないか、読みが合わない。build-flags.json の userdict.dictSha256（item.bundle.dictSha256）が、
  // 書き込みの後に端末に載る本辞書の SHA-256 と同じと確かめられたときだけ書く:
  //  - 同じ操作で辞書も書く → 書く辞書のイメージの SHA-256（中継サーバの辞書でも手元のファイルでも同じ扱い。書く前の古い辞書ではなく、交換後の辞書を見る）
  //  - 辞書を書かない → 中継サーバの本辞書（/api/dict.bin）の SHA-256 が dictSha256 と同じで、端末の dict 区画の先頭からその長さぶんの MD5 が、中継サーバの本辞書の MD5 と同じ
  //    （readDictPair が端末から読んだ relay。取れない・読めないときは relay.problem に理由が入っている）
  // どれかが確かめられなければ書かない。満たすときは画面に出す確認の文を返し、そうでなければ理由を投げる（wakePair と同じ形）。
  // DLS-316: 英語の声（重みの語彙 85）の端末はユーザー辞書を開かない（nk_tts.c。ユーザー辞書は日本語の本辞書の組）。英語の声と同じ操作でユーザー辞書を書くとき、
  // bundle のユーザー辞書（声の組のつもりのもの）は断り（{problem}）、手元のファイル・区画表の移行の一式の userdict_region.bin は書いても読まれないことを添える（{note}）。
  // 英語の声を書かない・ユーザー辞書を書かない・重みを読めない（後の検査が断る）ときは null
  function userdictLangProblem(items) {
    const userdict = items.find(i => i.kind === 'userdict'), model = items.find(i => i.kind === 'model');
    if (!userdict || !model) return null;
    try { if (core.langOfVocab(core.weightsVocab(model.bytes)) !== 'en') return null; } catch (_) { return null; }
    if (userdict.bundle) return {problem:'英語の声はユーザー辞書を使いません（ユーザー辞書は日本語の本辞書の組です）。「ユーザー辞書を書く」のチェックを外して書いてください'};
    return {note:'ユーザー辞書：書く声は英語なので、端末はユーザー辞書を開きません（書いても読まれません）'};
  }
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
    // 歌い方の値 NKVS（DLS-291）。NKVN の次（136〜159）。名前が無くても置く。無ければ 0xFF のまま（歌は女性の声 female2pf の値）。
    if (voice.sing !== undefined && voice.sing !== null) out.set(core.singRecord(voice.sing),136);
    if (voice.f0Sd !== undefined && voice.f0Sd !== null) out.set(core.f0sdRecord(voice.f0Sd),160);
    return out;
  }
  // 区画表を書き換える書き込みの検査。書き換えで位置・大きさが変わってよいのは factory（アプリ）と model（モデルと記録）だけで、
  // その 2 つは同じ書き込みで必ず書き直す。ほかの区画（nvs・phy_init・dict・userdict・stt32w など）は位置も大きさも同じで、
  // 中身に触れない。それ以外が変わる表は、この書き込みでは扱わず「全体を書く」へ回す。
  // DLS-268 の世代の表は、旧い世代・前の世代・DLS-234 の世代から dict・stt32w・userdict がすべて動き、DLS-247 の世代からも dict と stt32w が 0x1000 動く（userdict は動かない）ので、
  // この検査が必ず断る（アプリとモデルだけを書いて表を替えると、辞書・音声認識の重みが新しい位置に無いまま、読めなくなる）。
  // DLS-312 の世代の表は、DLS-268 の世代から factory と model だけが動くので、この検査を通る（区画表の移行で移れる）。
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
      return `新しい区画表では ${moved.join('・')} の位置・大きさ・有無が今と違います。この画面で移せるのは factory（アプリ）・model（モデル）の位置や大きさの変更です` +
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
  // v5-20261129d（同じく 437,441 B）は DLS-234 の世代の 128 KB の区画にも入らない。今の区画表の userdict（524,288 B）に入る大きさなら「全体を書く」を案内する。
  const userdictSlotProblem = (length, capacity, layout) => `ユーザー辞書の領域イメージ（${length.toLocaleString('ja-JP')} B）が端末の userdict 区画（${capacity.toLocaleString('ja-JP')} B）に収まりません。` +
    (isStaleLayout(layout) && length <= LAYOUT.current.userdict.size
      ? `今の区画表の userdict 区画は ${LAYOUT.current.userdict.size.toLocaleString('ja-JP')} B（v5-20261129d のユーザー辞書は SUD1 のヘッダ込みで 437,441 B）で、入ります。「全体を書く」で今の区画表に書き直してください` : '');
  // 起動語の重み（WKH3。1,651,008 B）が stt32w に入らないときの案内。DLS-247 の世代までの stt32w（0x193000 = 1,650,688 B）には 320 B 入らず、今の世代（0x194000 = 1,654,784 B）には入る。
  const wakeSlotProblem = (length, capacity, layout) => `起動語の重み（${fmt(length)} B）が stt32w（${fmt(capacity)} B）に収まりません。` +
    (isStaleLayout(layout) && length <= STT32W_CURRENT
      ? `今の区画表の stt32w は ${fmt(STT32W_CURRENT)} B で、入ります。「全体を書く」で今の区画表に書き直してください` : '');
  // 全対象を検証してから返す。モデルの最後のセクタを重みが侵食しない。
  // device = {rows, modelVocab, modelHead}：端末の表の全行と、端末の model に入っている声の語彙（読めたとき）・声の情報（readModelHead の戻り値。語彙と出力頭の幅）。区画表を書くときは rows が要る。
  // 書いた後の声と dict 区画の言語の組（DLS-306）。戻り値 = {problem} か {note} か null（照らすものが無い）。
  //   書いた後の声 = 同じ操作で書くモデル、無ければ端末の model（device.dictVoice = readModelHead の戻り値。辞書だけを書くときに readDevice が読む）
  //   書いた後の辞書 = 同じ操作で書く辞書、無ければ端末の dict 区画の先頭 128 B（device.dictHead。モデルだけを書くときに readDevice が読む）
  // 英語の声には NKEN の辞書が要り、声の bundle が englishFront を持つときは見出しの 2 本の SHA-256 も同じであること。日本語の声に NKEN の辞書は断る。
  // 日本語の声で、端末の辞書が空・読めないときは今までどおり照らさない（漢字辞書を後から書く流れを止めない）。
  function langPairProblem(items, device = {}) {
    const model = items.find(i => i.kind === 'model'), dict = items.find(i => i.kind === 'dict');
    if (!model && !dict) return null;
    const brief = sha => sha.slice(0, 12) + '…';
    let vocab = null;
    if (model) { try { vocab = core.weightsVocab(model.bytes); } catch (_) { return null; } }   // 読めない重みは、後の検査が断る
    else if (device.dictVoice?.state === 'ok') vocab = device.dictVoice.vocab;
    else return null;   // 辞書だけを書き、端末に声が無い・読めない（組にする相手が無い）
    const voiceLang = core.langOfVocab(vocab);
    const head = dict ? dict.bytes : device.dictHead;
    const dictLang = head ? core.dictLang(head) : null;
    const where = dict ? '同じ操作で書く辞書' : '端末の dict 区画に残る辞書';
    const voiceWhere = model ? '書く声' : '端末に残る声';
    const fixEn = model ? '英語の声の run を選び直すと、組の英語の辞書も選ばれます（いっしょに書いてください）' : '英語の声もいっしょに書くか、漢字辞書を選んでください';
    if (voiceLang === 'ja') {
      if (dictLang === 'en') return {problem:`${voiceWhere}は日本語（重みの語彙 ${vocab} 行）ですが、${where}は英語の辞書（NKEN）です。この組では声が出ないので書きません。` +
        (dict ? '漢字辞書（K1D1）を選んでください' : '漢字辞書（中継サーバの辞書）もいっしょに選んで書いてください')};
      return null;
    }
    if (dictLang !== 'en') return {problem:`${voiceWhere}は英語（重みの語彙 ${vocab} 行）ですが、${where}は英語の辞書（NKEN）ではありません` +
      `（${dictLang === 'ja' ? '漢字辞書 K1D1' : head ? '空か読めない' : '読んでいない'}）。この組では声が出ないので書きません。${fixEn}`};
    let front = null;
    if (model) { try { front = core.englishFrontOf(model.manifest); } catch (error) { return {problem:error.message}; } }
    if (!front) return {note:`声と辞書の組：${voiceWhere}は英語で、${where}は英語の辞書（NKEN）です（端末に残る声の組の辞書の版は確かめられません）`};
    let header;
    try { header = core.readEnDictHeader(head); } catch (error) { return {problem:`${where}の見出しを読めません（${error.message}）。英語の声との組を確かめられないので書きません`}; }
    if (header.dict.sha256 !== front.dictSha256 || header.g2p.sha256 !== front.g2pSha256)
      return {problem:`${where}（英語の辞書 ${brief(header.dict.sha256)}・G2P ${brief(header.g2p.sha256)}）が、書く声の組（辞書 ${brief(front.dictSha256)}・G2P ${brief(front.g2pSha256)}）と違います。` +
        `別の版の辞書では ids が変わり、別の音になるので書きません。${fixEn}`};
    return {note:`声と辞書の組：書く声は英語で、${where}の辞書と G2P の SHA-256 が声の組（englishFront）と同じなので合います`};
  }
  async function createPlan(partitions, items, currentApp, device = {}) {
    if (!Array.isArray(items) || !items.length || new Set(items.map(i => i.kind)).size !== items.length) throw new Error('書く対象が空または重複しています');
    if (items.some(i => !KINDS.includes(i.kind))) throw new Error('書く対象が不正です');
    const app = items.find(i => i.kind === 'app'), tableItem = items.find(i => i.kind === 'table'), plan = [];
    plan.warnings = []; plan.notes = [];
    // 書き込み先の番地は端末の表で決める。区画表もいっしょに書くときだけ、書いた後の表（新しい表）で決める。
    let target = partitions;
    if (tableItem) {
      if (!device.rows) throw new Error('端末の区画表を読めていないため、区画表を書けません');
      const newRows = parsePartitionRows(tableItem.bytes);
      const problem = tablePlanProblem(device.rows, newRows, items);
      if (problem) throw new Error(problem);
      target = pickPartitions(newRows);
    }
    const layout = layoutOf(target);
    const stack = device.flash?.kb === 16384 || (!device.flash?.kb && readAppBoard(currentApp).kind === 'stackchan');
    const currentModelCapacity = layout === 'current' ? target.model.size - SECTOR
      : (stack ? LAYOUT.currentStackChan : LAYOUT.current).model.size - SECTOR;
    if (items.some(i => i.kind === 'talk') && !target.talk)
      throw new Error('端末に台本の領域（talk）がありません。先に「全体を書く」で今の区画表へ移してください');
    // 書くアプリが端末の機種に合うか（DLS-280）。書く前（消す前）に確かめ、機種の目印の無いアプリ・別の機種のアプリは、フラグや幅の検査より前にこれで断る。
    // 端末のフラッシュの大きさ（device.flash）は、アプリを書くときに readDevice が読む。読んでいない呼び出し（device に flash が無い）は、決められないので書かない。
    // 壊れたアプリ・書く先の factory に収まらないアプリは、機種を見ずに、あとの検査（領域の大きさと appProblem）が理由を出して断る（ここで飛ばしても、書けるようにはならない）。
    if (app && target.factory && app.bytes.length && app.bytes.length <= target.factory.size && !await appProblem(app.bytes)) {
      const board = boardPair(app.bytes, currentApp, device.flash);
      if (board.needFlash) throw new Error('端末のフラッシュの大きさを読んでいないので、書くアプリが端末の機種に合うか確かめられません');
      if (board.problem) throw new Error(board.problem);
      if (board.note) plan.notes.push(board.note);
    }
    // 起動語（stt32w）。旧い世代の端末にはアプリが旧い形式の重み用なので書かない。書くのは、イメージが WKH3 で自己整合で、書き込みの後に端末に載るアプリの目印と layout_id が同じときだけ。
    const wake = items.find(i => i.kind === 'wake');
    if (wake) {
      if (layoutOf(partitions) === 'legacy')
        throw new Error('旧い区画表の端末には起動語を書けません（旧い世代のアプリは旧い形式の重み用です）。「全体を書く」で今の区画表とアプリにして、つなぎ直してから書いてください');
      const slot = target.stt32w;
      if (!slot) throw new Error('端末の区画表に起動語の領域（stt32w）がありません。この端末には起動語を書けません');
      if (slot.type !== 1 || slot.subtype !== 0x43 || slot.flags !== 0) throw new Error('起動語の領域（stt32w）の種類または属性が不正です');
      const problem = core.wakeImageProblem(wake.bytes);
      if (problem) throw new Error(problem);
      plan.notes.push(wakePair(wake, app, currentApp));
    }
    // アプリだけ（起動語は書かない）を書くときは、端末に残る起動語（stt32w）との組も照らす（DLS-260）。device.wake は readDevice が読む（無ければ照らさない）。
    // 旧い世代の端末は、アプリが旧い形式の重み用で起動語を書けないので、この組の検査の対象にしない（アプリのフラグの検査と「全体を書く」の案内が先に止める）。
    if (app && !wake && device.wake !== undefined && layoutOf(partitions) !== 'legacy') {
      const pair = appWakePair(app, device.wake);
      if (pair?.note) plan.notes.push(pair.note);
      if (pair?.warning) plan.warnings.push(pair.warning);
    }
    // bundle 由来のユーザー辞書は、書き込みの後に端末に載る本辞書が組の本辞書（dictSha256）と同じときだけ書く（手元のファイルや中継サーバの userdict_region.bin には、この組はない）。
    const userdict = items.find(i => i.kind === 'userdict');
    const pitchProblem = userdictPitchProblem(userdict, app?.bytes ?? currentApp);
    if (pitchProblem) throw new Error(pitchProblem);
    const englishUserdict = userdictLangProblem(items);
    if (englishUserdict?.problem) throw new Error(englishUserdict.problem);
    if (englishUserdict) plan.notes.push(englishUserdict.note);
    else if (userdict?.bundle) plan.notes.push(await userdictPair(userdict, items.find(i => i.kind === 'dict'), device?.dictPair));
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
      // 出力頭の幅（DLS-278）。アプリだけを書くと、書いた後は 新しいアプリ + 端末に残る声 の組になる。残る声の幅は端末の model から直接読み（decoder.hdown / hout の実テンソル）、
      // 新しいアプリの目印（NKFLAGS1）の幅と同じでなければ書かない。端末の model に声が無い（空・書きかけで無効）なら組にする相手が無いので照らさない。
      const widthProblem = appOnlyWidthProblem(next, device.modelHead, legacyHint(partitions));
      if (widthProblem) throw new Error(widthProblem);
    }
    // 声と dict 区画の言語の組（DLS-306）。ファームは、語彙 85 の声なら dict 区画を英語の辞書（NKEN）、ほかの声なら漢字辞書（K1D1）として開き、
    // 開けなければ TTS を止める（声が全く出ない）。書いた後に端末に載る声と辞書がそろわない書き込みは、消す前に断る。
    const langNote = langPairProblem(items, device);
    if (langNote?.problem) throw new Error(langNote.problem);
    const appLang = appLangProblem(items, {...device, app:device.app ?? currentApp});      // DLS-309: アプリが声の言語を読めるか（端末のアプリは createPlan の currentApp）
    if (appLang?.problem) throw new Error(appLang.problem);
    if (langNote?.note) plan.notes.push(langNote.note);
    for (const item of [...items].sort((a,b) => KINDS.indexOf(a.kind) - KINDS.indexOf(b.kind))) {
      if (item.kind === 'table') continue;                     // 最後に足す
      const data = copy(item.bytes), p = target[PARTITION[item.kind] || item.kind];
      if (!p) throw new Error(`端末の区画表に ${LABELS[item.kind]} の領域がありません`);
      const capacity = p.size - (item.kind === 'model' ? SECTOR : 0);
      if (!data.length || data.length > capacity) throw new Error((item.kind === 'model' && data.length &&
        core.slotProblem({capacity, blobBytes:data.length, route:'usb', legacy:layout === 'legacy', currentCapacity:currentModelCapacity})) ||
        (item.kind === 'wake' && data.length && wakeSlotProblem(data.length, capacity, layout)) ||
        (item.kind === 'userdict' && data.length && userdictSlotProblem(data.length, capacity, layout)) || `${item.kind} が領域に収まりません`);
      if (item.kind === 'talk') {
        if (p.type !== 1 || p.subtype !== 0x45 || p.flags !== 0) throw new Error('台本の領域（talk）の種類または属性が不正です');
        await readTalkBundle(data, p.size);
      }
      if (item.kind === 'app') { const problem = await appProblem(data); if (problem) throw new Error(problem); }
      if (item.kind === 'dict') { const problem = await core.usbDictProblem(data); if (problem) throw new Error(problem); }
      if (item.kind === 'userdict') { const problem = await core.userdictProblem(data); if (problem) throw new Error(problem); }
      const part = {target:item.kind,address:p.address,bytes:data};
      plan.push(part);
      if (item.kind === 'model') {
        const manifest = core.validateManifest(item.manifest);
        if (manifest.blobBytes !== data.length || manifest.blobSha256 !== await core.sha256(data)) throw new Error('bundle の大きさ・SHA-256 が一致しません');
        // 出力頭の幅（DLS-278）。書く声の実テンソルの幅が 256 で bundle の申告と同じこと（どの入口から来た声でも、消去の前にここで止める）。
        const widthProblem = core.decHeadProblem(data, manifest.model.SAAN_DEC_HEAD);
        if (widthProblem) throw new Error(widthProblem);
        const flags = readAppFlags(app ? app.bytes : currentApp);
        if (!flags) throw new Error('アプリのフラグを読めないためモデルを書けません');
        // 書いた後の組（同じ操作で書くアプリ、アプリを書かないときは端末のアプリ）と声の幅。アプリだけが 512 のままの端末に 256 の声だけを書くと、声が鳴らなくなる。
        const widthPair = core.decHeadPairProblem(flags.SAAN_DEC_HEAD, core.DEC_HEAD_WRITABLE, app
          ? {app:'書くアプリ', model:`書く声（幅 ${core.DEC_HEAD_WRITABLE}）`, fix:`幅 ${core.DEC_HEAD_WRITABLE} のアプリ（目印 NKFLAGS1${core.DEC_HEAD_WRITABLE},…）を選んでください`}
          : {app:'端末のアプリ', model:`書く声（幅 ${core.DEC_HEAD_WRITABLE}）`,
            fix:`アプリとモデルをいっしょに書いてください（幅 ${core.DEC_HEAD_WRITABLE} のアプリと幅 ${core.DEC_HEAD_WRITABLE} の声の組。旧い幅 512 の端末は、この組を書いて移します）` +
              (legacyHint(partitions) ? '。' + legacyHint(partitions) : '')});
        if (widthPair) throw new Error(widthPair);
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
  // 端末の model に入っている声。blob の先頭（SAAN）から表の終わりまでだけを読み、語彙（重みの行数）と、出力頭の幅（decoder.hdown / hout の実テンソル。DLS-278）を返す。
  // 戻り値 = {state, vocab, width}。width は core.weightsDecHead の戻り値（{width, down, out, problem}）。
  //   state 'none'       先頭が SAAN でない（空・書きかけで無効にした）= 声が無い。vocab・width は null
  //   state 'unreadable' 先頭は SAAN だが、表を読めない（表の大きさが枠に収まらない・読み出しの失敗）。vocab は null、width.problem に理由
  //   state 'ok'         表を読めた。vocab は語彙の行数（版が合わないなど読めなければ null）。width.width は測れたときだけ（測れなければ width.problem に理由）
  async function readModelHead(loader, model) {
    const unreadable = problem => ({state:'unreadable', vocab:null, width:{width:null, down:null, out:null, problem}});
    try {
      const head = bytes(await loader.readFlash(model.address,16));
      if (head.length < 16 || String.fromCharCode(...head.subarray(0,4)) !== 'SAAN') return {state:'none', vocab:null, width:null};
      const count = new DataView(head.buffer,head.byteOffset,head.length).getUint32(8,true), need = 16 + count * 104;
      if (!count || need > Math.min(model.size - SECTOR, 1 << 20)) return unreadable('重みの表の大きさが不正です');
      const table = bytes(await loader.readFlash(model.address,need));
      let vocab = null;
      try { vocab = core.weightsVocab(table); } catch (_) { /* 版が合わないなど。語彙は読めない（幅の側の problem に同じ理由が出る） */ }
      return {state:'ok', vocab, width:core.weightsDecHead(table, model.size - SECTOR)};
    } catch (error) { return unreadable(`端末の model を読めません（${error.message}）`); }
  }
  // アプリだけを書くときの、書いた後に残る声（readModelHead の戻り値。端末の model）との出力頭の幅の組（DLS-278）。書けるなら null、書けないなら理由。
  // remaining が無い（読んでいない）・声が無い（空・書きかけ）ときは照らさない（組にする相手が無い）。声があるのに幅を測れない・新しいアプリに幅の目印が無いときは、組を確かめられないので書かない。
  function appOnlyWidthProblem(next, remaining, hint = '') {
    if (!remaining || remaining.state === 'none') return null;
    const fix = 'モデルもいっしょに選んでください（アプリと声の幅をそろえて書きます。旧い幅 512 の端末は、幅 256 のアプリと幅 256 の声の組を書いて移します）' + (hint ? '。' + hint : '');
    const width = remaining.width?.width ?? null;
    if (width === null)
      return `端末に残る声の出力頭の幅を測れません（${remaining.width?.problem ?? '読めません'}）。新しいアプリとの組を確かめられないので、アプリだけは書けません。${fix}`;
    if (!next)
      return `新しいアプリには出力頭の幅の目印（NKFLAGS1）がなく、端末に残る声（幅 ${width}）との組を確かめられないので、アプリだけは書けません。${fix}`;
    return core.decHeadPairProblem(next.SAAN_DEC_HEAD, width, {app:'新しいアプリ', model:'端末に残る声', fix});
  }
  async function readTable(loader) {
    const rows = parsePartitionRows(await loader.readFlash(TABLE_ADDRESS,TABLE_BYTES));
    return {rows, partitions:pickPartitions(rows)};
  }
  // 端末の stt32w の先頭の見出し（WKH3 は 512 B）。区画が無ければ null。読めなかったときは、空や WKH でないのと同じ 'unknown' にする。旧い形式（WKH2・WKH1）は format だけ。画面の「端末の今の起動語」の表示と、アプリだけを書くときの組の検査（appWakePair）に使う。
  async function readWake(loader, part) {
    if (!part) return null;
    try { return core.readWakeHeader(bytes(await loader.readFlash(part.address,core.WAKE_HEADER))); }
    catch (_) { return {format:'unknown'}; }
  }
  async function readUserdict(loader, part) {
    if (!part) return null;
    try { return core.readUserdictHeader(bytes(await loader.readFlash(part.address, 64))); }
    catch (_) { return undefined; }
  }
  async function inspect(loader) {
    const {rows, partitions} = await readTable(loader);
    const app = bytes(await loader.readFlash(partitions.factory.address,SECTOR));
    const head = await readModelHead(loader, partitions.model), vocab = head.vocab;
    // modelWidth = 端末の声の出力頭の幅（実テンソル）。state は readModelHead の none（声が無い）・unreadable・ok。width は測れたときだけの数、problem は測れない理由
    // board = 端末のアプリの機種の目印（readAppBoard）、flash = 端末のフラッシュの大きさ（readFlashSize の戻り値 {kb, problem}。読めなくても接続は続ける）
    return {rows,partitions,app,version:appVersion(app),flags:readAppFlags(app),board:readAppBoard(app),flash:await readFlashSize(loader),layout:layoutOf(partitions),
      voice:vocab ? {vocab,family:core.requiredFlags(vocab).family} : null,
      modelWidth:{state:head.state, width:head.width?.width ?? null, problem:head.width?.problem ?? null}, wake:await readWake(loader, partitions.stt32w), userdict:await readUserdict(loader, partitions.userdict)};
  }
  // 書く前に端末から読むもの。アプリを変えるだけのとき（モデルは書かない）は、端末の model の声の語彙と出力頭の幅も読む（DLS-278）。
  // モデル・アプリ・起動語・高低付きのユーザー辞書を書くときは、端末のアプリの先頭 4 KB を読む。
  // アプリを書いて起動語を書かないときは、端末の stt32w の見出し（今の起動語）も読む（新しいアプリの目印と組か、createPlan が照らす。DLS-260）。
  // bundle 由来のユーザー辞書を、辞書を書かずに書くときだけ、端末に載っている本辞書を確かめる材料（dictPair）も読む。
  // 同じ操作で辞書も書くなら、その辞書のイメージで照らすので要らない（中継サーバの辞書も取らない）。options.relayDict() は中継サーバの /api/dict.bin の中身を返す。
  async function readDevice(loader, items, options = {}) {
    const {rows, partitions} = await readTable(loader);
    const withApp = items.some(i => i.kind === 'model' || i.kind === 'app' || i.kind === 'wake' ||
      (i.kind === 'userdict' && needsAppPitch(i)));
    const app = withApp ? bytes(await loader.readFlash(partitions.factory.address,SECTOR)) : new Uint8Array();
    const appOnly = items.some(i => i.kind === 'app') && !items.some(i => i.kind === 'model');
    const pairing = items.some(i => i.kind === 'userdict' && i.bundle) && !items.some(i => i.kind === 'dict');
    const appWithoutWake = items.some(i => i.kind === 'app') && !items.some(i => i.kind === 'wake') && layoutOf(partitions) !== 'legacy';   // 旧い世代は createPlan も照らさない
    const modelHead = appOnly ? await readModelHead(loader, partitions.model) : null;
    // 書くアプリの機種の照合（DLS-280）が端末のフラッシュの大きさを要るとき（アプリを書くとき。目印が無い・不正なアプリは、読まずに createPlan が断る）に読む。
    const appItem = items.find(i => i.kind === 'app');
    const flash = appItem && boardPair(appItem.bytes, app).needFlash ? await readFlashSize(loader) : undefined;
    // 声と辞書の言語の組（DLS-306。langPairProblem）: モデルだけを書くなら端末の dict 区画の見出しを、辞書だけを書くなら端末の model の声を読む
    const writesModel = items.some(i => i.kind === 'model'), writesDict = items.some(i => i.kind === 'dict');
    const dictHead = writesModel && !writesDict ? await readDictHead(loader, partitions.dict) : undefined;
    const dictVoice = writesDict && !writesModel ? await readModelHead(loader, partitions.model) : undefined;
    return {rows, partitions, app, flash, modelVocab:modelHead ? modelHead.vocab : null, modelHead, dictHead, dictVoice,
      dictPair:pairing ? await readDictPair(loader, partitions, options) : null,
      wake:appWithoutWake ? await readWake(loader, partitions.stt32w) : undefined};
  }
  // 端末の dict 区画の先頭（英語の辞書の見出しの大きさ 128 B）。区画が無い・読めなければ null。
  async function readDictHead(loader, part) {
    if (!part) return null;
    try { return bytes(await loader.readFlash(part.address, core.EN_DICT_HEADER)); } catch (_) { return null; }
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
    return {...compared,warnings:plan.warnings,notes:plan.notes,tableChanged:compared.changed.some(p => p.target === 'table'),migration:movesModel(device,plan,compared)};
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
  // items: [{kind:'app'|'model'|'dict'|'userdict'|'wake'|'talk'|'table', bytes:Uint8Array, manifest?:検証対象のbundle情報}]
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
        // 先頭 4 B（magic）を 0 にして本文を書き、照合してから先頭を確定する対象。起動語（stt32w）の先頭は WKH3 で、0 のままならアプリは開かず聞き取りを始めない（半端な重みでは動かない）。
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
  // 「全体を書く」の一式（{files:[{name,address,bytes}]}）の各ファイルが、同じ一式の区画表（0x8000 のファイル）の、書く先の区画に収まるか。収まらなければ理由、収まれば null。
  // 一式は端末の今の表でなく、一式の区画表（書き込みの後の表）で書く。区画の大きさを超える中身は、後ろの区画の先頭を上書きして壊す。例: firmware/build に古いビルド
  // （DLS-247 の世代の区画表とアプリ）が残り、同じ場所の重みだけが新しくなると、stt32w（0x602000 から 0x193000 = 1,650,688 B）に WKH3 の重み（1,651,008 B）が 320 B はみ出し、
  // 0x795000 のユーザー辞書の先頭を壊す（一式の中にユーザー辞書は無いので、ファイルどうしの重なり検査では見つからない）。書く前に、一式の全ファイルについて確かめる:
  //  - ブートローダー（0x0）は区画表の手前（0x8000）まで、区画表（0x8000）は 1 セクタ（0x9000）までに収まる
  //  - ほかは、先頭の番地を含む区画が一式の区画表にあり、ファイルの末尾がその区画の末尾を超えない。モデルの重み（model）は、区画の最後のセクタ（model_record の置き場）を侵さない
  //  - 名前が区画を指すもの（app は factory、model・dict・stt32w・userdict は同じ名前、model_record は model）は、その区画に書かれる（名前と番地が食い違う一式は書かない）
  // 区画表が壊れていても、各世代共通の nvs は保持する。
  const NVS_START = TABLE_ADDRESS + SECTOR, NVS_END = 0xe000;
  const FULL_OWNER = {app:'factory', model:'model', model_record:'model', dict:'dict', stt32w:'stt32w', userdict:'userdict', font:'font', talk:'talk'};
  function fullImageProblem(image) {
    if (!Array.isArray(image?.files)) return '一式が不正です';
    const table = image.files.find(f => f.address === TABLE_ADDRESS);
    if (!table) return '一式に区画表（0x8000）がありません。書いた後の区画に収まるかを確かめられません';
    let rows;
    try { rows = parsePartitionRows(table.bytes); } catch (error) { return `一式の区画表を読めません（${error.message}）`; }
    const at = n => '0x' + Number(n).toString(16);
    for (const file of image.files) {
      const length = bytes(file.bytes).length, end = file.address + length;
      if (file.address === TABLE_ADDRESS) { if (end > TABLE_ADDRESS + SECTOR) return `区画表（${fmt(length)} B）が 1 セクタ（${at(TABLE_ADDRESS)} から ${fmt(SECTOR)} B）に収まりません`; continue; }
      if (file.address === 0) { if (end > TABLE_ADDRESS) return `${file.name}（${fmt(length)} B）が区画表の手前（${at(TABLE_ADDRESS)} まで）に収まりません`; continue; }
      if ((file.address < NVS_END && end > NVS_START) ||
          rows.some(p => (p.name === 'nvs' || (p.type === 1 && p.subtype === 2)) &&
            file.address < p.address + p.size && end > p.address))
        return '一式が設定（nvs）の領域と重なっています';
      const part = rows.find(row => row.address <= file.address && file.address < row.address + row.size);
      if (!part) return `${file.name}（${at(file.address)} から ${fmt(length)} B）は、一式の区画表のどの区画にも入りません`;
      const owner = FULL_OWNER[file.name];
      if (owner && owner !== part.name) return `${file.name}（${at(file.address)}）は一式の区画表で ${part.name} の中にあり、${owner} ではありません。名前と番地が食い違う一式は書けません`;
      const limit = part.address + part.size - (file.name === 'model' ? SECTOR : 0);
      if (end > limit) {
        const over = end - limit, hit = rows.filter(row => row !== part && row.address < end && row.address + row.size > part.address + part.size).map(row => `${row.name}（${at(row.address)}）`);
        return `${file.name}（${fmt(length)} B）が、一式の区画表の ${part.name}（${at(part.address)} から ${fmt(part.size)} B${file.name === 'model' ? '。最後の 4,096 B は記録の置き場' : ''}）に ${fmt(over)} B 収まりません。` +
          `${hit.length ? `超えた分は ${hit.join('・')}の先頭を上書きして壊します。` : ''}` +
          '一式の区画表と中身が合っていません（firmware/build に古いビルドが残っているかもしれません。ビルドし直すか firmware/build を消して、firmware/prebuilt の一式を使ってください）';
      }
    }
    return null;
  }
  // 「全体を書く」の一式の、アプリと声の出力頭の幅（DLS-278）。一式は端末の今の中身に関係なく factory・model を書き直すので、書いた後の組 = 一式のアプリ + 一式の声。
  // 一式の区画表（0x8000 のファイル）が指す factory の先頭のファイル（アプリ）の目印（NKFLAGS1）の幅と、model の先頭のファイル（声）の実テンソルの幅（decoder.hdown / hout）が、
  // どちらも 256 で同じことを見る。声が無い・幅を測れない・256 でない・アプリに目印が無い・幅が違う一式は、何も書かずに断る（名前でなく、区画表が指す先頭の番地で探す）。
  // 一式にはフラグの宣言（bundle の SAAN_DEC_HEAD）が無いので、声の側は申告と照らさない。戻り値 = 理由（書けないとき）か null。
  function fullImageWidthProblem(image) {
    if (!Array.isArray(image?.files)) return '一式が不正です';
    const table = image.files.find(f => f.address === TABLE_ADDRESS);
    if (!table) return '一式に区画表（0x8000）がありません。アプリと声の出力頭の幅を確かめられません';
    let rows;
    try { rows = parsePartitionRows(table.bytes); } catch (error) { return `一式の区画表を読めません（${error.message}）`; }
    const head = name => { const row = rows.find(r => r.name === name); return row ? image.files.find(f => f.address === row.address) : undefined; };
    const app = head('factory'), model = head('model');
    if (!app) return '一式に、区画表の factory の先頭に書くアプリがありません。アプリと声の出力頭の幅を確かめられないので書きません';
    if (!model) return `一式に、区画表の model の先頭に書く声の重みがありません。幅 ${core.DEC_HEAD_WRITABLE} の声が入っていると確かめられないので書きません`;
    const voice = core.checkDecHead(bytes(model.bytes));
    if (voice.problem) return `一式の声（${model.name}）：${voice.problem}`;
    const flags = readAppFlags(app.bytes);
    return core.decHeadPairProblem(flags?.SAAN_DEC_HEAD ?? null, voice.width, {app:`一式のアプリ（${app.name}）`, model:`一式の声（${model.name}）`,
      fix:`アプリは、幅 ${core.DEC_HEAD_WRITABLE} の声と組の、目印 NKFLAGS1${core.DEC_HEAD_WRITABLE},… を持つビルドにしてください（firmware/build に古いビルドが残っているかもしれません。ビルドし直すか firmware/build を消して、firmware/prebuilt の一式を使ってください）`});
  }
  // 「全体を書く」の一式のアプリ（0x10000 のファイル。imageApp = そのバイト列）が端末の機種に合うか（DLS-280）を、書く前（消す前）に確かめる。戻り値は boardPair と同じ {problem, note}（needFlash は返さない）。投げない。
  // 端末に載っているアプリは、factory の先頭 4 KB を番地（0x10000。factory は全世代で同じ）で読む（全体書き込みは端末の区画表に依存しないので、表を読まない）。端末の機種は、端末のフラッシュの大きさで決める（読めないときだけ、そのアプリの目印）。
  // 端末のアプリを読めなくても、フラッシュの大きさで機種が決まれば書ける（壊れた端末へ書き直す道を塞がない）。
  async function fullBoardCheck(loader, imageApp) {
    if (!imageApp || !bytes(imageApp).length) return {problem:'一式に、0x10000 のアプリがありません。端末の機種に合うか確かめられないので書きません'};
    let deviceApp = new Uint8Array();
    try { deviceApp = bytes(await loader.readFlash(0x10000,SECTOR)); } catch (_) { /* 目印の無い端末として扱う */ }
    const first = boardPair(imageApp,deviceApp);
    return first.needFlash ? boardPair(imageApp,deviceApp,await readFlashSize(loader)) : first;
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
      // 区画に収まらないファイルは、何も書かずに断る（収まらない分は後ろの区画を上書きして壊す）。eraseUncovered の消去用の行を足す前の、一式そのものを確かめる。
      const fit = fullImageProblem({files:plan.map(p => ({name:p.target,address:p.address,bytes:p.bytes}))});
      if (fit) throw Error(fit);
      const talkPartition = partitions.find(p => p.name === 'talk');
      if (talkPartition) {
        for (const file of plan.filter(p => p.address >= talkPartition.address &&
          p.address < talkPartition.address + talkPartition.size)) {
          if (file.address !== talkPartition.address || talkPartition.type !== 1 ||
              talkPartition.subtype !== 0x45 || talkPartition.flags !== 0)
            throw Error('台本の位置または区画の属性が不正です');
          await readTalkBundle(file.bytes, talkPartition.size);
        }
      }
      // アプリと声の出力頭の幅（256 で同じ）も、何も書く前に確かめる（DLS-278）。eraseUncovered の消去用の行を足す前の、一式そのものを見る。
      const widths = fullImageWidthProblem({files:plan.map(p => ({name:p.target,address:p.address,bytes:p.bytes}))});
      if (widths) throw Error(widths);
      const imageApp = plan.find(p => p.address === 0x10000).bytes;
      const pitchProblem = userdictPitchProblem(image.files.find(f => f.name === 'userdict'), imageApp);
      if (pitchProblem) throw Error(pitchProblem);
      for (const p of partitions) {
        if ((options.keepTalk && p.name === 'talk') || p.type !== 1 || p.name === 'nvs' || p.subtype === 2 ||
            plan.some(f => f.address < p.address+p.size && p.address < f.address+f.bytes.length)) continue;
        const length = options.clearHeaders?.includes(p.name) ? SECTOR : options.eraseUncovered ? p.size : 0;
        if (!length) continue;
        if (p.address < NVS_END || p.address+length > limit || plan.some(f => f.target === p.name)) throw Error('消去領域が不正です');
        plan.push({target:p.name,address:p.address,bytes:new Uint8Array(length).fill(255)});
      }
      const problem = await appProblem(imageApp);
      if (problem) throw Error(problem);
      // 一式のアプリが端末の機種に合うか（DLS-280）。何も書く前（消す前）に確かめる（fullBoardCheck）。
      const board = await fullBoardCheck(loader,imageApp);
      if (board.problem) throw Error(board.problem);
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
  return {readTalkPack,readTalkBundle,validDisplayName,runDisplayName,fileDisplayName,inspect,check,appVersion,md5,parsePartitions,parsePartitionRows,layoutOf,layoutText,isStaleLayout,migrationProblem,LAYOUT,
    appProblem,readAppFlags,readAppBoard,readFlashSize,boardPair,boardKindsOfSize:kindsOfSize,fullBoardCheck,BOARD_FLASH_KB,readAppLayout,readAppWakeFormats,readAppWakeVarNc,wakeNcDiffNote,wakePair,appWakePair,encodeVoiceSector,createPlan,langPairProblem,userdictLangProblem,userdictPitchProblem,readAppPitch,readAppLangs,appLangProblem,run,fullImageProblem,fullImageWidthProblem,runFull};
});

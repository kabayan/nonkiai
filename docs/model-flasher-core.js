'use strict';
// ブラウザとホスト試験で共用する ZIP・照合・モデル転送処理。
(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.ModelFlasherCore = api;
})(globalThis, function () {
  const KEYS = ['SAAN_DEC_HEAD', 'SAAN_G_EXCITE', 'SAAN_PHRASE_RULE_SBV2', 'SAAN_TAIL_PAUSE', 'SAAN_INT8_ACT'];
  const WIRE_VERSION = 3;   // firmware/main/wire_format.h の NK_MODEL_WIRE_VERSION と同じ（MODEL JSON の短縮）
  const OP = {BEGIN:1, DATA:2, END:3, ABORT:4, REBOOT:5, QUERY:6, PARAMS:7, PROBE:8};
  const TARGET = {model:0, dict:1};
  const DICT_MAGIC = [0x4b, 0x31, 0x44, 0x31];   // "K1D1"
  const DICT_VERSIONS = [1, 2];
  const TIMEOUT = {
    model:{begin:60000, end:30000, probe:30000},
    // 辞書は 3 MB 弱。64 KB ずつ消す時間と、Flash を 2 回読み直す時間が model より長い（実機では未測定。余裕を取る）。
    dict:{begin:240000, end:120000, probe:60000},
  };
  const STATE = {IDLE:0, ERASING:1, RECEIVING:2, VERIFYING:3, VERIFIED:4, ABORTED:5, FAILED:6, RESTARTING:7};
  const ERRORS = ['正常', 'コマンドの形が不正です', '重みの大きさが不正です', '端末の音声処理または書き込みが使用中です',
    '転送の番号が一致しません', '受信位置が飛んでいます', '端末の Flash の処理に失敗しました', '端末の SHA-256 が一致しません',
    '重みが最後まで届いていません', '受信待ちが時間切れになりました', '接続が切れました', '中止しました', '照合が成功していないため再起動できません',
    '書き込み先の領域が無い、またはその領域に使えない操作です（辞書は先頭が K1D1 の辞書だけ書けます）'];
  const MAX_BYTES = 16 * 1024 * 1024;
  const numberFlag = value => {
    const text = String(value);
    return /^\d+$/.test(text) && Number.isSafeInteger(Number(text)) ? String(Number(text)) : null;
  };
  const fmt = n => Number(n).toLocaleString('ja-JP');
  // ---- 重みの語彙（埋め込みの行数）と、ids の作り方のフラグの組 ----
  // firmware/cmake/check_voice_flags.py の weights_vocab / required_flags、ファームの saan_weights_vocab と同じ規則
  // （tools/test_voice_flags_js.py が 4 つの実際の blob と壊し方で Python と一致を確かめる）。
  const SAAN_HDR_ENT = 64 + 4 + 4 + 16 + 8 + 8;   // saanotts.c の HDR_ENT（表の 1 個 104 B）
  const VOCAB_V4 = 57, VOCAB_CAP = 64;
  const asciiName = (data, start, length) => {
    let out = '';
    for (let i = 0; i < length && data[start + i] !== 0; i++) out += data[start + i] < 0x80 ? String.fromCharCode(data[start + i]) : '\ufffd';
    return out;
  };
  // 戻り値 = 語彙の行数。duration.emb.weight と acoustic.emb.weight の行数の小さい方。
  // 表が無い・fp32 でない・行数が [57, 64] の外・大きさが合わない、のどれかなら 57。先頭（SAAN・版・表の大きさ）が読めなければ例外。
  function weightsVocab(input) {
    const data = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (data.length < 16 || asciiName(data, 0, 4) !== 'SAAN') throw new Error('先頭が SAAN でない（重みの blob ではない）');
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const version = view.getUint32(4, true), count = view.getUint32(8, true);
    if (version !== 1 && version !== 2) throw new Error(`重みの版 ${version} に対応していない`);
    if (16 + count * SAAN_HDR_ENT > data.length) throw new Error('テンソルの表が blob より大きい');
    const tensors = new Map();
    for (let i = 0; i < count; i++) {
      const entry = 16 + i * SAAN_HDR_ENT;
      tensors.set(asciiName(data, entry, 64), {dtype:view.getUint32(entry + 64, true), d0:view.getUint32(entry + 72, true),
        d1:view.getUint32(entry + 76, true), nbytes:view.getBigUint64(entry + 96, true)});
    }
    let vocab = VOCAB_CAP + 1;
    for (const name of ['duration.emb.weight', 'acoustic.emb.weight']) {
      const t = tensors.get(name);
      if (!t) return VOCAB_V4;
      if (t.dtype !== 0 || t.d0 < VOCAB_V4 || t.d0 > VOCAB_CAP || t.d1 === 0 || t.nbytes !== BigInt(t.d0) * BigInt(t.d1) * 4n) return VOCAB_V4;
      vocab = Math.min(vocab, t.d0);
    }
    return vocab;
  }
  // この語彙の声に要る PHRASE / TAIL の組（S_V はフラグの目印に無いので、画面では見ない）。
  function requiredFlags(vocab) {
    return vocab > VOCAB_V4 ? {family:'案 c（v5）', phrase:0, tail:0} : {family:'v2-excite の系統', phrase:1, tail:1};
  }
  // 重みの語彙と bundle のフラグの組を照らす。読めない重み（先頭が SAAN でない・版が違う）は照合できないので problem は null
  // （そのような重みはファームが開けず、SHA-256 の一致は bundle の側が保証している）。
  function checkVoiceFlags(weights, modelFlags) {
    let vocab;
    try { vocab = weightsVocab(weights); } catch (_) { return {vocab:null, required:null, problem:null}; }
    const required = requiredFlags(vocab);
    const phrase = numberFlag(modelFlags?.SAAN_PHRASE_RULE_SBV2), tail = numberFlag(modelFlags?.SAAN_TAIL_PAUSE);
    if (phrase === String(required.phrase) && tail === String(required.tail)) return {vocab, required, problem:null};
    return {vocab, required, problem:`重みの語彙は ${vocab} 行（${required.family}）で SAAN_PHRASE_RULE_SBV2=${required.phrase}・SAAN_TAIL_PAUSE=${required.tail} の組が要りますが、` +
      `bundle のフラグは ${phrase ?? '不明'}・${tail ?? '不明'} です。食い違った組で書くと、止まらずに ids の作り方・間の取り方が学習と変わり、音が黙って変わるので書きません`};
  }
  const voiceFlagsProblem = (weights, modelFlags) => checkVoiceFlags(weights, modelFlags).problem;
  // ---- model 枠に重みが入るか ----
  // 旧い区画表（factory 0x1C0000 / model 0x1D0000 / 0x170000）の model 枠から、末尾の記録 4 KB を除いた大きさ。v5 の重み（1,576,544 B）は入らない。
  // 前の世代（model 0x190000）と DLS-234 の世代（model も 0x190000）では、同じ重みが 57,760 B の余りで入る（枠 1,634,304 B。pf の重み 1,671,600 B は 37,296 B 超えて入らない）。
  // DLS-247 の世代と今の世代（DLS-268。どちらも model 0x19A000、枠 1,675,264 B）では、pf の重みが 3,664 B の余りで入る。
  const LEGACY_MODEL_CAPACITY = 0x170000 - 4096;
  // capacity = 重みに使える大きさ（記録の 4 KB を除く）。route = 'usb'（区画表を書ける）か 'ble'（書けない）。
  function slotProblem({capacity, blobBytes, route = 'usb', legacy = capacity === LEGACY_MODEL_CAPACITY}) {
    if (!Number.isFinite(capacity) || !(blobBytes > capacity)) return null;
    const lead = `重み（${fmt(blobBytes)} B）が端末の model 枠（末尾の記録 4 KB を除いて ${fmt(capacity)} B）に収まりません。`;
    const why = legacy ? '端末の区画表が旧い世代（factory 0x1C0000・model 0x1D0000）で、v5 の声は入りません。' : '';
    // 新しい区画表は dict・音声認識の重み・ユーザー辞書の位置も動くので、アプリとモデルだけを書く移行では移れない（DLS-234）。区画表ごとの「全体を書く」だけが移せる。
    const how = route === 'ble'
      ? 'Bluetooth では区画表を書けません。USB の経路で「全体を書く」（区画表ごと書き直す）を行ってください'
      : 'この区画表のままでは書けません。「全体を書く」で区画表ごと書き直してください';
    return lead + why + how;
  }
  // ---- ユーザー辞書（userdict 区画のイメージ。nonki_dict.c の nonki_userdict_open が開く形）----
  // 大きさは区画の大きさまで（旧い世代・前の世代は 64 KB、DLS-234 の世代は 128 KB、今の世代は 0x6B000 = 438,272 B。tools/build_userdict_region.py が作る）。端末は blob 長の外を読まない。
  // +0 "SUD1" / +4 blob 長（u32 LE）/ +8 blob の SHA-256（32 B）/ +40 予約（0）/ +64 K1D1 の blob。
  const USERDICT_HEADER = 64;
  async function userdictProblem(bytes) {
    if (!(bytes instanceof Uint8Array) || bytes.length <= USERDICT_HEADER) return 'ユーザー辞書の領域イメージとして小さすぎます';
    if (bytes[0] === 255 && bytes[1] === 255 && bytes[2] === 255 && bytes[3] === 255) return 'ユーザー辞書の領域が空です（先頭が 0xFF）';
    if (asciiName(bytes, 0, 4) !== 'SUD1') return 'ユーザー辞書の領域イメージではありません（先頭が SUD1 ではありません。userdict_region.bin を選んでください）';
    const length = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(4, true);
    if (length === 0 || length > bytes.length - USERDICT_HEADER) return 'ユーザー辞書の blob の長さが領域イメージを超えています（または 0）';
    const blob = bytes.subarray(USERDICT_HEADER, USERDICT_HEADER + length);
    const expected = Array.from(bytes.subarray(8, 40), b => b.toString(16).padStart(2, '0')).join('');
    if (await sha256(blob) !== expected) return 'ユーザー辞書の SHA-256 が一致しません（端末も同じ検査で使いません）';
    return dictFormatProblem(blob);
  }
  // model-builder の bundle のユーザー辞書（中継サーバの一覧の run の userdict = {sha256, bytes, dictSha256, url}。DLS-236）。sha256・bytes は bundle の userdict.bin
  // （ヘッダの無い blob）のもの、dictSha256 はその blob が組にしている本辞書の SHA-256。中継サーバは SUD1 のヘッダ 64 B + blob ちょうどの領域イメージで配る
  // （tools/build_userdict_region.py の region_image(blob)）。一覧の記録と、イメージの大きさ・見出しの blob 長・SHA-256 を照らして、記録（sha256・bytes・dictSha256）を返す。
  // 見出しの SHA-256 が blob のものと同じことは userdictProblem が確かめ済み。
  function bundleUserdict(bytes, entry) {
    const lower = value => typeof value === 'string' ? value.toLowerCase() : '';
    const sha = lower(entry?.sha256), dictSha = lower(entry?.dictSha256), blobBytes = entry?.bytes;
    if (!Number.isSafeInteger(blobBytes) || blobBytes <= 0 || !/^[0-9a-f]{64}$/.test(sha) || !/^[0-9a-f]{64}$/.test(dictSha))
      throw new Error('ユーザー辞書の一覧の記録（sha256・bytes・dictSha256）が不正です');
    const length = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(4, true);
    if (bytes.length !== USERDICT_HEADER + blobBytes || length !== blobBytes)
      throw new Error(`ユーザー辞書の大きさが一覧と違います（イメージ ${fmt(bytes.length)} B・blob ${fmt(length)} B、一覧は blob ${fmt(blobBytes)} B + ヘッダ ${USERDICT_HEADER} B）`);
    if (Array.from(bytes.subarray(8, 40), b => b.toString(16).padStart(2, '0')).join('') !== sha) throw new Error('ユーザー辞書の SHA-256 が一覧（build-flags.json の userdict）と違います');
    return {sha256:sha, bytes:blobBytes, dictSha256:dictSha};
  }
  // entry を渡すと（model-builder の bundle のユーザー辞書）、戻り値に bundle = {sha256, bytes, dictSha256} が付く。書く前の組の照合（serial.js の createPlan）は、これがあるものだけにかける。
  async function prepareUserdict(input, name, entry = null) {
    const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (!bytes.length || bytes.length > MAX_BYTES) throw new Error('ユーザー辞書の大きさが不正です');
    const problem = await userdictProblem(bytes);
    if (problem) throw new Error(problem);
    const item = {kind:'userdict', bytes, name, manifest:null, sha:await sha256(bytes)};
    if (entry) item.bundle = bundleUserdict(bytes, entry);
    return item;
  }
  // ---- 起動語の重みのイメージ（stt32w 区画。WKH3。stt32 DLS-1117 の tools/wkh2.py、ファームの wakehubert.cpp の wh_parse_image が読む形）----
  // 見出し 512 B（リトルエンディアン）+ blob（見出しの後ろにぴったり続く）。0 "WKH3" / 4 u32 blob 長 / 8 u16 見出し長（512）/ 10 u8 NC / 11 u8 NNET / 12 u32 layout_id /
  // 16 u32 blob の CRC32 / 20 u8 x 39 シフト（右シフトは 1〜62、3 番目の SN は乗数で 1〜255）/ 59 起動語 id（ASCII 16 B・NUL 詰め）/ 75 表示名（UTF-8 32 B・NUL 詰め）/ 107 は 0 /
  // 108 u32 名前の領域（128〜511）の CRC32 / 112〜127 は 0 / 128〜511 名前の領域: u8 個数（NC と同じ）、続けて名前ごとに u8 長さ + UTF-8 の本体（出力番号順。
  // 0〜16 は公開ヘッダの intent、17 は起動語、18 は「歌って」）、残りは 0。
  // layout_id は、アプリに焼いた量子化の表（qlayout.h の NC と OFF_*）の版。アプリのと違う重みを端末は開かず、聞き取りが始まらない（ファームは起動時に ESP_LOGE を出して断る）。
  // CRC32 は blob も名前の領域もファームでは見ないので、書く側（ここ）で確かめる。
  // 旧い WKH2（見出し 128 B）・WKH1（見出し 16 B）は、書くイメージとして断り、端末の stt32w から読んだときも中身は読まず「旧い形式」とだけ分かる（利用者の決定 2026-12-04「WKH2 はもう使わない」）。
  const WAKE_HEADER = 512, WAKE_SHIFTS = 39, WAKE_NNET = 10, WAKE_ID_AT = 59, WAKE_NAME_AT = 75, WAKE_NAMES_CRC_AT = 108, WAKE_NAMES_AT = 128;
  // WKH3 エンコーダ構造版 1（nonkiKWS-dev wakehubert.cpp / wakehubert_qlib.py）の固定オフセット表と可変 NC レイアウト算出（DLS-273）。
  // NC (17..32) から 10 分類器のオフセット・必要 blob 長・期待 layout_id（CRC32）を一意に計算する。
  const WAKE_MIN_NC = 17, WAKE_MAX_NC = 32, WAKE_ENCODER_BYTES = 999424 + 128 * 4;
  const WAKE_ENC_OFFSETS = [
    0, 256, 512, 66048, 67072, 966144, 998912, 999424,
    68096, 139008, 209920, 280832, 69376, 140288, 211200, 282112, 70400, 141312, 212224, 283136,
    71424, 142336, 213248, 284160, 136960, 207872, 278784, 349696, 137984, 208896, 279808, 350720,
    351744, 505344, 658944, 812544, 450048, 603648, 757248, 910848, 499200, 652800, 806400, 960000,
    500736, 654336, 807936, 961536, 502272, 655872, 809472, 963072, 503808, 657408, 811008, 964608,
  ];
  const align16 = n => (n + 15) & ~15;
  function calcWakeLayout(nc, encoderVersion = 1) {
    if (encoderVersion !== 1 || !Number.isInteger(nc) || nc < WAKE_MIN_NC || nc > WAKE_MAX_NC) return null;
    const outBytes = nc * 4;
    const sizes = [64 * 640, 64 * 4, 64 * 4, 64 * 320, 64 * 4, 64 * 4, nc * 128, outBytes, outBytes];
    const clsOffsets = [];
    let next = 0;
    for (const sz of sizes) { clsOffsets.push(next); next = align16(next + sz); }
    const stride = next;
    const need = WAKE_ENCODER_BYTES + (WAKE_NNET - 1) * stride + clsOffsets[clsOffsets.length - 1] + outBytes;
    const blobBytes = align16(need);
    const words = [nc, ...WAKE_ENC_OFFSETS];
    for (const off of clsOffsets) for (let n = 0; n < WAKE_NNET; n++) words.push(WAKE_ENCODER_BYTES + n * stride + off);
    const buf = new Uint8Array(words.length * 4), view = new DataView(buf.buffer);
    words.forEach((v, i) => view.setUint32(i * 4, v >>> 0, true));
    return {nc, encoderVersion, layoutId: crc32(buf), need, blobBytes, imageBytes: WAKE_HEADER + blobBytes};
  }
  const hex32 = value => '0x' + (value >>> 0).toString(16).padStart(8, '0');
  const printable = text => text.replace(/[\u0000-\u001f\u007f]/g, '\ufffd');     // 端末の中身は信用しない（textContent に入れる前に制御文字を除く）
  const wakeMagic = data => data.length >= 4 ? String.fromCharCode(data[0], data[1], data[2], data[3]) : '';
  // 名前の領域（128〜511 の 384 B）を読む。{names, problem}: 読めれば names（出力番号順の文字列の配列）、読めなければ problem（理由）。
  // 規則は stt32 の tools/wkh2.py の _parse_names と同じ: 先頭 1 B が個数（NC と同じ）、続けて名前ごとに u8 長さ + UTF-8 の本体。名前の後ろは 0。
  function parseWakeNames(area, nc) {
    if (area[0] !== nc) return {names:null, problem:`名前の個数 ${area[0]} が NC ${nc} と違います`};
    const decoder = new TextDecoder('utf-8', {fatal:true, ignoreBOM:true}), names = [];
    let position = 1;
    for (let index = 0; index < nc; index++) {
      if (position >= area.length) return {names:null, problem:`名前 #${index} の長さの位置が領域の外です`};
      const length = area[position];
      if (position + 1 + length > area.length) return {names:null, problem:`名前 #${index}（${length} B）が領域に入りません`};
      try { names.push(decoder.decode(area.subarray(position + 1, position + 1 + length))); }
      catch (_) { return {names:null, problem:`名前 #${index} が UTF-8 ではありません`}; }
      position += 1 + length;
    }
    if (area.subarray(position).some(b => b !== 0)) return {names:null, problem:'名前の後ろの領域が 0 ではありません'};
    return {names, problem:null};
  }
  // 端末の stt32w（または重みのイメージ）の先頭から見出しを読む。format = 'WKH3'（読めた）/ 'WKH2'・'WKH1'（旧い形式。中身は読まない）/ 'unknown'（空・WKH でない・短い）。値の検査はしない。
  // WKH3 の戻り値の names は名前の領域が読めたときの配列、読めなければ null（理由は namesProblem）。
  function readWakeHeader(input) {
    const data = input instanceof Uint8Array ? input : new Uint8Array(input);
    const magic = wakeMagic(data);
    if (magic === 'WKH1' || magic === 'WKH2') return {format:magic};
    if (magic !== 'WKH3' || data.length < WAKE_HEADER) return {format:'unknown'};
    const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const zero = (start, length) => { const at = data.subarray(start, start + length).indexOf(0); return at < 0 ? start + length : start + at; };
    const names = parseWakeNames(data.subarray(WAKE_NAMES_AT, WAKE_HEADER), data[10]);
    return {format:'WKH3', blobBytes:view.getUint32(4, true), headerBytes:view.getUint16(8, true), nc:data[10], nnet:data[11], layoutId:view.getUint32(12, true),
      crc:view.getUint32(16, true), shifts:Array.from(data.subarray(20, 20 + WAKE_SHIFTS)),
      reservedZero:data[107] === 0 && data.subarray(WAKE_NAMES_CRC_AT + 4, WAKE_NAMES_AT).every(b => b === 0),      // 107 と 112〜127（108〜111 は名前の領域の CRC32）
      namesCrc:view.getUint32(WAKE_NAMES_CRC_AT, true), names:names.names, namesProblem:names.problem,
      id:printable(asciiName(data, WAKE_ID_AT, 16)), name:printable(new TextDecoder('utf-8').decode(data.subarray(WAKE_NAME_AT, zero(WAKE_NAME_AT, 32))))};
  }
  // 画面に出す今の起動語: WKH3 なら「表示名（id）」、WKH2・WKH1 なら「旧い形式（WKH2）」、それ以外は「不明」。
  function wakeText(head) {
    if (head?.format === 'WKH3') return `${head.name || '名前なし'}（${head.id || 'id なし'}）`;
    return head?.format === 'WKH2' || head?.format === 'WKH1' ? `旧い形式（${head.format}）` : '不明';
  }
  // 見出しの名前の一覧の表示（「0:いいえ 1:おはよう … 17:のんきちゃん 18:歌って」）。WKH3 で名前の領域が読めたときだけ。それ以外は空文字。
  function wakeNamesText(head) {
    return head?.format === 'WKH3' && Array.isArray(head.names) ? head.names.map((name, index) => `${index}:${printable(name)}`).join(' ') : '';
  }
  // 書くイメージの検査。理由（文字列）か null。見出しの自己整合（magic・見出し長・NNET・blob 長・CRC32・シフトの値域・予約・名前の領域の CRC32 と中身）と、
  // expected（一覧の 1 件 {id, nc, layoutId, names}）との一致。WKH2・WKH1 は理由をつけて断る。
  // アプリとの組（layout_id がアプリのと同じか）は、アプリのイメージから読めないので、書き込みの計画（serial.js の createPlan）が (a)(b) で確かめる。
  function wakeImageProblem(input, expected = null) {
    const data = input instanceof Uint8Array ? input : new Uint8Array(input);
    const magic = wakeMagic(data);
    if (magic === 'WKH1') return '旧い形式（WKH1）の重みです。この画面が書く起動語は WKH3 のイメージだけです（stt32 の weights_partition_wkh3.bin を選んでください）';
    if (magic === 'WKH2') return 'WKH2 の重みです。この画面が書く起動語は WKH3（見出し 512 B。起動語と intent の名前の一覧を持つ）のイメージだけです（stt32 の weights_partition_wkh3.bin を選んでください）';
    if (data.length < WAKE_HEADER) return `起動語の重みとして短すぎます（${fmt(data.length)} B。見出しだけで ${WAKE_HEADER} B 要ります）`;
    const head = readWakeHeader(data);
    if (head.format !== 'WKH3') return '起動語の重みのイメージではありません（先頭が WKH3 ではありません）';
    if (head.headerBytes !== WAKE_HEADER) return `見出し長が ${head.headerBytes} です（${WAKE_HEADER} が要ります）`;
    if (head.nnet !== WAKE_NNET) return `NNET が ${head.nnet} です（ファームは ${WAKE_NNET} だけ受け付けます）`;
    if (WAKE_HEADER + head.blobBytes !== data.length)
      return `blob 長 ${fmt(head.blobBytes)} B と見出し ${WAKE_HEADER} B の合計が、ファイルの大きさ ${fmt(data.length)} B と合いません`;
    if (head.blobBytes % 16) return `blob 長 ${fmt(head.blobBytes)} B が 16 の倍数ではありません`;
    const crc = crc32(data.subarray(WAKE_HEADER));
    if (crc !== head.crc) return `blob の CRC32 が見出しと合いません（見出し ${hex32(head.crc)}、blob ${hex32(crc)}）。ファームは CRC32 を見ないので、ここで止めます`;
    for (let i = 0; i < WAKE_SHIFTS; i++) {
      const top = i === 2 ? 255 : 62;
      if (!(head.shifts[i] >= 1 && head.shifts[i] <= top)) return `シフトの ${i + 1} 番目が ${head.shifts[i]} で、1〜${top} の外です`;
    }
    if (!head.reservedZero) return '見出しの予約領域（107 と 112〜127）が 0 ではありません';
    const namesCrc = crc32(data.subarray(WAKE_NAMES_AT, WAKE_HEADER));
    if (namesCrc !== head.namesCrc)
      return `名前の領域（128〜511）の CRC32 が見出しと合いません（見出し ${hex32(head.namesCrc)}、領域 ${hex32(namesCrc)}）。ファームは CRC32 を見ないので、ここで止めます`;
    if (head.namesProblem) return `名前の領域が不正です：${head.namesProblem}`;
    if (expected) {
      if (expected.id !== undefined && head.id !== expected.id) return `起動語 id が一覧と違います（イメージ ${head.id}、一覧 ${expected.id}）`;
      if (expected.nc !== undefined && head.nc !== expected.nc) return `NC が一覧と違います（イメージ ${head.nc}、一覧 ${expected.nc}）`;
      if (expected.layoutId !== undefined && head.layoutId !== expected.layoutId)
        return `layout_id が一覧と違います（イメージ ${hex32(head.layoutId)}、一覧 ${hex32(expected.layoutId)}）`;
      if (Array.isArray(expected.names) && JSON.stringify(expected.names) !== JSON.stringify(head.names)) return '名前の一覧が、中継サーバの一覧と違います';
    }
    return null;
  }
  // 中継サーバの一覧（/api/wake.json）から選んだ起動語の重み。一覧の problem（配れない理由）・大きさ・SHA-256 と、見出し・CRC32 を確かめる。
  async function prepareWake(input, name, entry) {
    const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (!entry || typeof entry !== 'object') throw new Error('起動語の一覧の情報がありません');
    if (entry.problem) throw new Error(`この起動語は使えません：${entry.problem}`);
    if (!bytes.length || bytes.length > MAX_BYTES) throw new Error('起動語の重みの大きさが不正です');
    if (bytes.length !== entry.bytes) throw new Error(`起動語の重みの大きさが一覧と違います（${fmt(bytes.length)} B、一覧 ${fmt(entry.bytes)} B）`);
    const sha = await sha256(bytes);
    if (sha !== entry.sha256) throw new Error('起動語の重みの SHA-256 が一覧と違います');
    const problem = wakeImageProblem(bytes, entry);
    if (problem) throw new Error(problem);
    const head = readWakeHeader(bytes);
    return {kind:'wake', bytes, name, manifest:null, sha, wake:{id:entry.id, name:entry.name, status:entry.status, nc:head.nc, layoutId:entry.layoutId, names:head.names}};
  }
  function compareFlags(device, model) {
    return KEYS.flatMap(key => {
      const a = numberFlag(device?.[key]), b = numberFlag(model?.[key]);
      return a !== null && b !== null && a === b ? [] : [`${key}：端末=${a ?? '不明'}、重み=${b ?? '不明'}`];
    });
  }
  const DEFAULT_VNOISE = 0.03, DEFAULT_TAU_MS = 75, K_MAX = 3;
  // build-flags.json の数値は number か数値の文字列（loHz / hiHz は文字列で来る）。それ以外は NaN。
  const toNumber = value => typeof value === 'number' ? value :
    typeof value === 'string' && /^[+-]?\d+(\.\d+)?([eE][+-]?\d+)?$/.test(value.trim()) ? Number(value) : NaN;
  // 声ごとの値。f0Shape が無ければ k=1（整形なし）。励起つきモデルで voice.vnoise が無ければ拒否する。
  function validateVoice(value) {
    const excite = numberFlag(value.model?.SAAN_G_EXCITE) === '1';
    // 検証済みの manifest（voice に k がある）を再び検証しても同じ値になるようにする。
    const done = value.voice && value.voice.k !== undefined ? value.voice : null;
    const shape = value.f0Shape ?? (done ? {k:done.k, centerHz:done.centerHz, loHz:done.loHz, hiHz:done.hiHz, tauMs:done.tauMs} : undefined);
    let k = 1, centerHz = 0, loHz = 0, hiHz = 0, tauMs = DEFAULT_TAU_MS;
    if (shape !== undefined && shape !== null) {
      if (typeof shape !== 'object') throw new Error('build-flags.json の f0Shape が不正です');
      k = toNumber(shape.k); centerHz = toNumber(shape.centerHz); loHz = toNumber(shape.loHz); hiHz = toNumber(shape.hiHz);
      tauMs = shape.tauMs === undefined ? DEFAULT_TAU_MS : toNumber(shape.tauMs);
      if (!(k >= 0 && k <= K_MAX)) throw new Error('build-flags.json の f0Shape.k が範囲外です（0〜3）');
      if (k !== 1 && !(centerHz > 0 && loHz > 0 && loHz < centerHz && hiHz > centerHz && tauMs > 0))
        throw new Error('build-flags.json の f0Shape の中心・範囲・時定数が不正です');
      if (k === 1) { if (!(centerHz >= 0)) centerHz = 0; if (!(loHz >= 0)) loHz = 0; if (!(hiHz >= 0)) hiHz = 0; if (!(tauMs > 0)) tauMs = DEFAULT_TAU_MS; }
    }
    let vnoise = DEFAULT_VNOISE;
    const raw = value.voice?.vnoise;
    if (raw === undefined || raw === null) {
      if (excite) throw new Error('励起つきモデルですが build-flags.json に voice.vnoise がありません。bundle を作り直してください');
    } else {
      vnoise = toNumber(raw);
      if (!(vnoise > 0 && vnoise <= 1)) throw new Error('build-flags.json の voice.vnoise が不正です（0 より大きく 1 以下）');
    }
    return {k, centerHz, loHz, hiHz, tauMs, vnoise: Math.fround(vnoise)};
  }
  // 端末のファームの版と、この画面の版が合っているか。合わなければ止める（黙って別の領域へ書かない）。
  function protocolProblem(device) {
    if (!device || device.protocol === WIRE_VERSION) return null;
    if (Number.isInteger(device.protocol) && device.protocol < WIRE_VERSION)
      return `端末のファームが古い（書き込みの版 ${device.protocol}）ため、この画面（版 ${WIRE_VERSION}）では書けません。ファームを更新してください`;
    return `端末の書き込みの版（${device.protocol ?? '不明'}）が、この画面の版（${WIRE_VERSION}）と違うため書けません。画面を更新してください`;
  }
  // 版 3 の短い JSON を画面・転送処理で使う名前に戻す。別の版は版番号をそのまま検査する。
  function decodeModelInfo(wire) {
    if (!wire || wire.protocol !== WIRE_VERSION) return wire;
    const [source, kSource, k, centerHz, loHz, hiHz, tauMs, vnoise] = wire.p || [];
    const [available, partitionBytes, dirty] = wire.d || [];
    const [request, target, bytes, sha256] = wire.q || [];
    const [state, session, hash, hashBytes, writeTarget] = wire.w || [];
    return {protocol:wire.protocol, available:wire.a === 1 || wire.a === true, partitionBytes:wire.c, maxData:wire.m,
      windowChunks:8, voiceParams:1, paramsBytes:4096, bootReady:wire.b === 1 || wire.b === true, voiceReady:wire.v === 1 || wire.v === true,
      model:Object.fromEntries(KEYS.map((key, i) => [key, wire.f?.[i]])),
      params:{source:source ? 'record' : 'default', kSource:kSource ? 'nvs' : 'record', k, centerHz, loHz, hiHz, tauMs, vnoise},
      state, session, sha256:hash, hashBytes, target:writeTarget,
      dict:{available:available === 1 || available === true, partitionBytes, dirty:dirty === 1 || dirty === true}, probe:{request, target, bytes, sha256}};
  }
  // 辞書として正しい形か。端末が jdict_open で最初に見る先頭の "K1D1" と版だけを確かめる（深い検査は端末が起動時にする）。
  function dictFormatProblem(bytes) {
    if (!(bytes instanceof Uint8Array) || bytes.length < 8) return '辞書として小さすぎます';
    if (DICT_MAGIC.some((b, i) => bytes[i] !== b)) return '辞書ではありません（先頭が K1D1 ではありません）';
    const version = bytes[4] | (bytes[5] << 8);
    if (!DICT_VERSIONS.includes(version)) return `辞書の版（${version}）にこの画面は対応していません`;
    return null;
  }
  async function prepareDict(input, name) {
    const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (!bytes.length || bytes.length > MAX_BYTES) throw new Error('辞書の大きさが不正です');
    const problem = dictFormatProblem(bytes);
    if (problem) throw new Error(problem);
    return {kind:'dict', bytes, name, manifest:null, sha:await sha256(bytes)};
  }
  // 端末の dict 領域に収まるか。収まらない辞書は書かない。
  function dictProblem(device, dict) {
    if (!device?.dict?.available) return '端末のファームに dict 領域がありません';
    if (!Number.isInteger(device.dict.partitionBytes) || dict.bytes.length > device.dict.partitionBytes)
      return `辞書が端末の dict 領域に収まりません（辞書 ${dict.bytes.length.toLocaleString()} B / 領域 ${Number(device.dict.partitionBytes).toLocaleString()} B）`;
    return null;
  }
  // 端末が今使っている声の値が、これから書く bundle の値と同じか（モデル本体が同じでも、値が違えば書き直す）。
  function sameVoiceValues(device, voice) {
    const p = device?.params;
    if (!p || p.source !== 'record' || !voice) return false;
    const near = (a, b, tol) => Number.isFinite(a) && Math.abs(a - b) <= tol;
    // 版 3 は値を十分な有効桁数で返す。既存の比較許容差を保つ。
    return near(p.k, voice.k, 6e-5) && near(p.centerHz, voice.centerHz, 6e-5) && near(p.loHz, voice.loHz, 6e-5) &&
      near(p.hiHz, voice.hiHz, 6e-5) && near(p.tauMs, voice.tauMs, 6e-3) && near(p.vnoise, voice.vnoise, 6e-5);
  }
  // build-flags.json の memo（model-builder のモデルのコメント。DLS-397）。{text, updatedAt, model} か null（無い・形が違う）。
  // 付記なので、形が違っても重みは拒否しない（メモなしとして扱う）。検証済みの値をもう一度通しても同じ値になる。
  const MEMO_MAX = 2000;
  function validateMemo(value) {
    if (!value || typeof value !== 'object' || typeof value.text !== 'string' || !value.text.trim()) return null;
    const updatedAt = toNumber(value.updatedAt);
    return {text:value.text.trim().slice(0, MEMO_MAX), updatedAt:Number.isFinite(updatedAt) ? updatedAt : null,
      model:typeof value.model === 'string' ? value.model : null};
  }
  // 画面に出すメモの文字列（textContent に入れる。HTML としては解釈されない）。
  function memoText(memo) {
    const m = validateMemo(memo);
    if (!m) return 'メモなし';
    const date = m.updatedAt === null ? '' : `（更新 ${new Date(m.updatedAt * 1000).toLocaleString('ja-JP')}）`;
    return `${m.text}${date}`;
  }
  function validateManifest(value) {
    if (!value || !Number.isSafeInteger(value.blobBytes) || value.blobBytes <= 0 || value.blobBytes > MAX_BYTES)
      throw new Error('build-flags.json の blobBytes が不正です');
    if (typeof value.blobSha256 !== 'string' || !/^[0-9a-f]{64}$/i.test(value.blobSha256))
      throw new Error('build-flags.json の blobSha256 が不正です');
    if (KEYS.some(key => numberFlag(value.model?.[key]) === null))
      throw new Error('build-flags.json の model フラグが不足または不正です');
    return {blobBytes:value.blobBytes, blobSha256:value.blobSha256.toLowerCase(),
      model:Object.fromEntries(KEYS.map(key => [key, numberFlag(value.model[key])])), voice:validateVoice(value), memo:validateMemo(value.memo)};
  }
  // 端末が声の値の記録に対応していないのに、bundle が k≠1 か vnoise≠0.03 を持つなら書かない（黙って値を落とさない）。
  function voiceProblem(device, manifest) {
    const voice = manifest?.voice;
    if (!voice || device?.voiceParams === 1) return null;
    const dropped = [];
    if (voice.k !== 1) dropped.push(`k=${voice.k}`);
    if (Math.abs(voice.vnoise - DEFAULT_VNOISE) > 1e-6) dropped.push(`vnoise=${Number(voice.vnoise.toPrecision(6))}`);
    return dropped.length ? `端末のファームが声の値の記録に対応していないため、この声の値（${dropped.join('、')}）が反映されません。ファームを更新してから書いてください` : null;
  }
  function paramsTail(shaHex, voice) {
    const tail = new Uint8Array(76), view = new DataView(tail.buffer);
    for (let i = 0; i < 32; i++) tail[i] = parseInt(shaHex.slice(i*2, i*2+2), 16);
    [voice.k, voice.centerHz, voice.loHz, voice.hiHz, voice.tauMs].forEach((n, i) => view.setFloat64(32 + 8*i, n, true));
    view.setFloat32(72, voice.vnoise, true);
    return tail;
  }
  // 中継サーバの応答（一覧・書き込む一式の記録）が指す取得先は /api/…（ホストの根からの絶対パス）。画面は GitHub Pages のように、サブパス
  // （https://<user>.github.io/<repo>/）の下に静的なファイルとして置かれることもあるので、画面のある場所からの相対パス api/… にして取る
  // （中継サーバが / で配るときも、画面と同じ階層の api/ に当たるので、同じコードで動く）。/api/ で始まらない文字列はそのまま返す。
  const relayUrl = url => typeof url === 'string' && url.startsWith('/api/') ? url.slice(1) : url;
  async function sha256(bytes) {
    if (!globalThis.crypto?.subtle) throw new Error('SHA-256 が使えません。HTTPS か localhost の画面を Chrome / Edge で開いてください');
    const digest = new Uint8Array(await globalThis.crypto.subtle.digest('SHA-256', bytes));
    return Array.from(digest, b => b.toString(16).padStart(2, '0')).join('');
  }
  function crc32(bytes) {
    let crc = 0xffffffff;
    for (const byte of bytes) {
      crc ^= byte;
      for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
    }
    return (crc ^ 0xffffffff) >>> 0;
  }
  async function inflateRaw(bytes, expected) {
    let stream;
    try { stream = new DecompressionStream('deflate-raw'); }
    catch (_) { throw new Error('このブラウザでは ZIP を展開できません。Chrome / Edge を更新するか、ZIP の展開に対応したブラウザを使ってください'); }
    const reader = new Blob([bytes]).stream().pipeThrough(stream).getReader();
    const parts = []; let total = 0;
    try {
      for (;;) {
        const {value, done} = await reader.read();
        if (done) break;
        total += value.length;
        if (total > expected || total > MAX_BYTES) { await reader.cancel(); throw new Error('ZIP の展開後の大きさが不正です'); }
        parts.push(value);
      }
    } catch (_) { throw new Error('ZIP の圧縮データを展開できません'); }
    const out = new Uint8Array(total); let offset = 0;
    for (const part of parts) { out.set(part, offset); offset += part.length; }
    return out;
  }
  async function readBundle(input) {
    const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (bytes.length > MAX_BYTES + 1024 * 1024) throw new Error('ZIP が大きすぎます');
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const range = (offset, size) => {
      if (offset < 0 || size < 0 || offset + size > bytes.length) throw new Error('ZIP が途中で切れています');
    };
    const u16 = offset => { range(offset, 2); return view.getUint16(offset, true); };
    const u32 = offset => { range(offset, 4); return view.getUint32(offset, true); };
    let end = -1;
    for (let i = bytes.length - 22; i >= Math.max(0, bytes.length - 65557); i--) {
      if (u32(i) === 0x06054b50 && i + 22 + u16(i + 20) === bytes.length) { end = i; break; }
    }
    if (end < 0) throw new Error('ZIP の目次がありません');
    const count = u16(end + 10), directory = u32(end + 16), directorySize = u32(end + 12);
    if (u16(end + 4) || u16(end + 6) || u16(end + 8) !== count || count > 64 ||
        directory + directorySize !== end) throw new Error('分割 ZIP・ZIP64 または不正な目次には対応していません');
    const entries = new Map(); let cursor = directory;
    for (let i = 0; i < count; i++) {
      range(cursor, 46);
      if (u32(cursor) !== 0x02014b50) throw new Error('ZIP の目次が不正です');
      const flags = u16(cursor + 8), method = u16(cursor + 10), crc = u32(cursor + 16);
      const compressed = u32(cursor + 20), size = u32(cursor + 24), local = u32(cursor + 42);
      const nameLength = u16(cursor + 28), extra = u16(cursor + 30), comment = u16(cursor + 32);
      range(cursor + 46, nameLength + extra + comment);
      const name = new TextDecoder('utf-8', {fatal:true}).decode(bytes.subarray(cursor + 46, cursor + 46 + nameLength));
      if (entries.has(name)) throw new Error('ZIP に同じ名前のファイルが複数あります');
      if (flags & 1 || ![0, 8].includes(method) || size > MAX_BYTES || compressed > MAX_BYTES || u16(cursor + 34))
        throw new Error('暗号化・未対応の圧縮方式または大きすぎる ZIP です');
      entries.set(name, {flags, method, crc, compressed, size, local});
      cursor += 46 + nameLength + extra + comment;
    }
    if (cursor !== end) throw new Error('ZIP の目次の大きさが不正です');
    async function extract(name, limit) {
      const entry = entries.get(name);
      if (!entry) throw new Error(`ZIP に ${name} がありません`);
      const {local, method, flags, size, compressed, crc} = entry;
      if (size > limit) throw new Error(`${name} が大きすぎます`);
      range(local, 30);
      if (u32(local) !== 0x04034b50 || u16(local + 8) !== method || u16(local + 6) !== flags)
        throw new Error('ZIP の本文と目次が一致しません');
      const nameLength = u16(local + 26), extra = u16(local + 28), start = local + 30 + nameLength + extra;
      range(local + 30, nameLength + extra);
      const localName = new TextDecoder('utf-8', {fatal:true}).decode(bytes.subarray(local + 30, local + 30 + nameLength));
      if (localName !== name || start + compressed > directory) throw new Error('ZIP の本文の位置が不正です');
      const payload = bytes.subarray(start, start + compressed);
      const out = method === 0 ? payload.slice() : await inflateRaw(payload, size);
      if (out.length !== size || crc32(out) !== crc) throw new Error(`${name} の大きさまたは CRC が一致しません`);
      return out;
    }
    let manifest;
    try { manifest = validateManifest(JSON.parse(new TextDecoder('utf-8', {fatal:true}).decode(await extract('build-flags.json', 65536)))); }
    catch (error) { throw new Error(`bundle の情報を読めません：${error.message}`); }
    return {bytes:await extract('model-int8.bin', MAX_BYTES), manifest};
  }
  async function prepareModel(input, name, manifest = null) {
    let bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
    if (/\.zip$/i.test(name)) ({bytes, manifest} = await readBundle(bytes));
    else if (/\.bin$/i.test(name)) {
      if (!manifest) throw new Error('フラグを照合できないので書けません。model-builder の bundle（.zip）を選んでください');
    } else throw new Error('model-builder の bundle（.zip）を選んでください');
    if (!bytes.length || bytes.length > MAX_BYTES) throw new Error('重みの大きさが不正です');
    if (manifest) manifest = validateManifest(manifest);
    const sha = await sha256(bytes);
    if (manifest && (manifest.blobBytes !== bytes.length || manifest.blobSha256 !== sha))
      throw new Error('重みの大きさまたは SHA-256 が build-flags.json と一致しません');
    // 重みの語彙（57 行 = v2-excite の系統 / 58 行以上 = v5）と bundle のフラグの組が食い違えば、選んだ時点で断る。
    if (manifest) {
      const problem = voiceFlagsProblem(bytes, manifest.model);
      if (problem) throw new Error(problem);
    }
    return {kind:'model', bytes, name, manifest, sha};
  }
  function packet(op, session, tail = new Uint8Array()) {
    const bytes = new Uint8Array(5 + tail.length); bytes[0] = op;
    new DataView(bytes.buffer).setUint32(1, session, true); bytes.set(tail, 5); return bytes;
  }
  function parseStatus(input) {
    const v = input instanceof DataView ? input : new DataView(input.buffer, input.byteOffset, input.byteLength);
    if (v.byteLength !== 20 || v.getUint8(0) !== WIRE_VERSION || v.getUint8(1) > 7 || v.getUint8(2) >= ERRORS.length)
      throw new Error('端末のモデル状態を読めません。対応するファームが必要です（書き込みの版 ' + WIRE_VERSION + '）');
    return {state:v.getUint8(1), error:v.getUint8(2), op:v.getUint8(3), session:v.getUint32(4,true),
      next:v.getUint32(8,true), size:v.getUint32(12,true), request:v.getUint32(16,true)};
  }
  class Transfer {
    constructor(transport, options = {}) {
      this.transport = transport; this.options = options;
      this.sleep = options.sleep || (ms => new Promise(resolve => setTimeout(resolve, ms)));
      this.now = options.now || (() => performance.now());
      this.cancelled = false; this.lost = false; this.last = null; this.begun = false;
      const random = new Uint32Array(1); globalThis.crypto.getRandomValues(random); this.session = random[0] || 1;
    }
    acceptStatus(input) { this.last = parseStatus(input); this.options.onStatus?.(this.last); }
    cancel() { this.cancelled = true; }
    connectionLost() { this.lost = true; }
    check(ignoreCancel = false) {
      if (this.lost) throw new Error('接続が切れました。再接続後、最初から書き直してください');
      if (!ignoreCancel && this.cancelled) throw new Error('書き込みを中止しました');
    }
    async wait(predicate, timeout, ignoreCancel = false) {
      const until = this.now() + timeout; let nextRead = this.now() + 500;
      for (;;) {
        this.check(ignoreCancel);
        if (this.last && predicate(this.last)) return this.last;
        if (this.now() >= until) throw new Error('端末の応答が時間切れになりました');
        // 通知の欠落を read で回復する。DATA の送信とは重ねない。
        if (this.now() >= nextRead) {
          this.acceptStatus(await this.transport.readStatus()); nextRead = this.now() + 500;
        }
        await this.sleep(25);
      }
    }
    async control(bytes) {
      for (let attempt = 0; ; attempt++) {
        this.check(bytes[0] === OP.ABORT);
        try { await this.transport.write(bytes, true); return; }
        catch (error) { if (attempt >= 2 || this.lost) throw error; await this.sleep(100); }
      }
    }
    async abort() {
      if (!this.begun || this.lost) return false;
      try {
        await this.control(packet(OP.ABORT, this.session));
        await this.wait(s => s.session === this.session && [STATE.ABORTED, STATE.FAILED].includes(s.state), 5000, true);
        return true;
      } catch (_) { return false; }
    }
    // 書き込み先の先頭 bytes の SHA-256 を端末に計算させて返す（書く前の照合）。
    async probe(target, bytes, timeout) {
      const random = new Uint32Array(1); globalThis.crypto.getRandomValues(random);
      const request = random[0] || 1;
      const tail = new Uint8Array(5); tail[0] = target; new DataView(tail.buffer).setUint32(1, bytes, true);
      await this.control(packet(OP.PROBE, request, tail));
      const ack = await this.wait(s => s.op === OP.PROBE && s.request === request, timeout);
      if (ack.error) throw new Error('端末の中身を照合できません：' + (ERRORS[ack.error] || ack.error));
      const info = await this.transport.readModelInfo();
      const p = info?.probe;
      if (!p || p.request !== request || p.target !== target || p.bytes !== bytes || !/^[0-9a-f]{64}$/.test(p.sha256 || ''))
        throw new Error('端末の照合結果を読めません。接続し直してください');
      return {sha256:p.sha256, info};
    }
    // 端末にすでに同じものが入っているか。辞書は先頭からの SHA-256 が同じなら同じ。
    // モデルは SHA-256 が同じで、かつ声の値の記録も bundle と同じときだけ同じ（値が違えば書き直す）。
    async alreadyInstalled(item, device) {
      const dict = item.kind === 'dict', target = dict ? TARGET.dict : TARGET.model;
      const {sha256: deviceSha, info} = await this.probe(target, item.bytes.length, (dict ? TIMEOUT.dict : TIMEOUT.model).probe);
      const bytesSame = deviceSha === item.sha;
      const valuesSame = dict || !bytesSame || sameVoiceValues(info, item.manifest?.voice);
      return {same:bytesSame && valuesSame, bytesSame, valuesSame, deviceSha};
    }
    async run(item, device, options = {}) {
      const dict = item?.kind === 'dict', timeout = dict ? TIMEOUT.dict : TIMEOUT.model;
      if (!dict && !item?.manifest) throw new Error('フラグを照合できないので書けません。model-builder の bundle（.zip）を選んでください');
      const versionProblem = protocolProblem(device);
      if (versionProblem) throw new Error(versionProblem);
      if (device?.protocol !== WIRE_VERSION || !device.available || device.bootReady === false || !Number.isInteger(device.maxData) ||
          device.maxData < 32 || device.maxData > 235 || !Number.isInteger(device.windowChunks) || device.windowChunks < 1)
        throw new Error('モデル書き込みに対応するファームと十分な MTU が必要です。接続し直してください');
      let manifest = null;
      if (dict) {
        const problem = dictProblem(device, item) || dictFormatProblem(item.bytes);
        if (problem) throw new Error(problem);
        if (await sha256(item.bytes) !== item.sha) throw new Error('転送前の SHA-256 が一致しません');
      } else {
        if (!Number.isInteger(device.partitionBytes) || !item.bytes.length) throw new Error('重みが端末の model パーティションに収まりません');
        const slot = slotProblem({capacity:device.partitionBytes, blobBytes:item.bytes.length, route:'ble'});
        if (slot) throw new Error(slot);
        manifest = validateManifest(item.manifest);
        const differences = compareFlags(device.model, manifest.model);
        const problem = voiceProblem(device, manifest);
        if (problem) throw new Error(problem);
        if (differences.length) throw new Error('モデルのフラグが一致しません：' + differences.join('、'));
        const pairProblem = voiceFlagsProblem(item.bytes, manifest.model);
        if (pairProblem) throw new Error(pairProblem);
        if (manifest.blobBytes !== item.bytes.length || manifest.blobSha256 !== item.sha)
          throw new Error('bundle の大きさ・SHA-256 が一致しません');
        if (await sha256(item.bytes) !== item.sha) throw new Error('転送前の SHA-256 が一致しません');
      }
      // 書く前に端末の中身と照合する。同じなら書かない（Flash を消さず、発話も止めない）。
      if (options.checkFirst !== false) {
        this.options.onPhase?.('端末の中身と照合しています');
        const installed = await this.alreadyInstalled(item, device);
        if (installed.same) return {skipped:true, target:dict ? 'dict' : 'model', sha:item.sha, bytes:item.bytes.length, deviceSha:installed.deviceSha};
        if (installed.bytesSame && !installed.valuesSame) this.options.onLog?.('重みは同じですが、声の値が端末の記録と違うため書き直します');
        else this.options.onLog?.('端末の中身が違うため書き込みます');
      }
      const start = new Uint8Array(37); const startView = new DataView(start.buffer);
      startView.setUint32(0, item.bytes.length, true);
      for (let i = 0; i < 32; i++) start[4+i] = parseInt(item.sha.slice(i*2, i*2+2),16);
      start[36] = dict ? TARGET.dict : TARGET.model;
      try {
        this.check(); this.options.onPhase?.(dict ? '端末の辞書領域を消去しています（発話と聞き取りを止めます）' : '端末のモデル領域を消去しています');
        this.begun = true;
        await this.control(packet(OP.BEGIN, this.session, start));
        const ready = await this.wait(s => s.op === OP.BEGIN &&
          (s.error !== 0 || s.session === this.session && s.state !== STATE.ERASING), timeout.begin);
        if (ready.error || ready.state !== STATE.RECEIVING) {
          if (ready.session !== this.session) this.begun = false;
          throw new Error(ERRORS[ready.error] || '受信を開始できません');
        }
        this.options.onPhase?.(dict ? '辞書を書き込んでいます' : 'モデルを書き込んでいます');
        const started = this.now(); let offset = 0, request = 0, stalls = 0;
        const window = Math.min(8, device.windowChunks), chunk = device.maxData;
        while (offset < item.bytes.length) {
          const before = offset; let sent = offset;
          for (let i = 0; i < window && sent < item.bytes.length; i++) {
            this.check();
            const count = Math.min(chunk, item.bytes.length - sent), tail = new Uint8Array(4 + count);
            new DataView(tail.buffer).setUint32(0, sent, true); tail.set(item.bytes.subarray(sent, sent + count), 4);
            await this.transport.write(packet(OP.DATA, this.session, tail), false); sent += count;
          }
          const tail = new Uint8Array(4); new DataView(tail.buffer).setUint32(0, ++request, true);
          await this.control(packet(OP.QUERY, this.session, tail));
          const ack = await this.wait(s => s.session === this.session && (s.state === STATE.FAILED || s.state === STATE.ABORTED ||
            s.op === OP.QUERY && s.request === request), 5000);
          if (ack.error || ack.state !== STATE.RECEIVING) throw new Error(ERRORS[ack.error] || '端末が受信を終了しました');
          if (ack.next < before || ack.next > sent || ack.size !== item.bytes.length) throw new Error('端末の受信位置が不正です');
          offset = ack.next;
          if (offset === before) { if (++stalls >= 5) throw new Error('重みが届きません。接続し直してください'); }
          else stalls = 0;
          if (offset < sent) this.options.onLog?.(`${offset.toLocaleString()} B から欠けたデータを再送します`);
          const elapsed = Math.max(1, this.now() - started) / 1000;
          this.options.onProgress?.({bytes:offset, total:item.bytes.length, elapsed, speed:offset/elapsed});
        }
        this.options.onPhase?.('端末の Flash を読み直して SHA-256 を照合しています');
        await this.control(packet(OP.END, this.session));
        const done = await this.wait(s => s.session === this.session &&
          [STATE.VERIFIED, STATE.FAILED, STATE.ABORTED].includes(s.state), timeout.end);
        const info = await this.transport.readModelInfo();
        if (done.error || done.state !== STATE.VERIFIED) {
          const error = new Error(ERRORS[done.error] || '端末の照合に失敗しました');
          error.deviceSha = info.sha256; error.browserSha = item.sha; error.hashBytes = info.hashBytes;
          throw error;
        }
        if (info.state !== STATE.VERIFIED || info.session !== this.session || info.hashBytes !== item.bytes.length || info.sha256 !== item.sha ||
            info.target !== (dict ? TARGET.dict : TARGET.model))
          throw new Error('端末が返した SHA-256 とブラウザの SHA-256 が一致しません');
        this.check();
        if (!dict && device.voiceParams === 1) {
          this.options.onPhase?.('声の値（高さの倍率と有声雑音比）を端末に記録しています');
          await this.control(packet(OP.PARAMS, this.session, paramsTail(item.sha, manifest.voice)));
          const stored = await this.wait(s => s.session === this.session && s.op === OP.PARAMS, 10000);
          if (stored.error) throw new Error('声の値を端末に記録できません：' + (ERRORS[stored.error] || stored.error));
        }
        return {target:dict ? 'dict' : 'model', session:this.session, sha:item.sha, bytes:item.bytes.length, elapsed:(this.now()-started)/1000, voice:manifest?.voice};
      } catch (error) {
        const aborted = await this.abort();
        if (this.begun && !this.lost && !aborted)
          error.message += '。中止の応答を確認できません。切断すると端末の書き込みを終了します';
        if (dict && this.begun) error.message += '。辞書の書き込みが完了していないため、端末は電源を入れ直すまで発話を止めたままです。もう一度書くか、USB を一度抜いて差し直し、端末の電源を入れ直してください';
        throw error;
      }
    }
  }
  return {KEYS, OP, STATE, TARGET, WIRE_VERSION, ERRORS, LEGACY_MODEL_CAPACITY, compareFlags, validateManifest, validateMemo, memoText, voiceProblem, protocolProblem, decodeModelInfo, dictFormatProblem, dictProblem,
    weightsVocab, requiredFlags, checkVoiceFlags, voiceFlagsProblem, slotProblem, userdictProblem, prepareUserdict, relayUrl,
    WAKE_HEADER, WAKE_MIN_NC, WAKE_MAX_NC, calcWakeLayout, hex32, readWakeHeader, wakeText, wakeNamesText, wakeImageProblem, prepareWake, sameVoiceValues, paramsTail, sha256, crc32, readBundle, prepareModel, prepareDict, packet, parseStatus, Transfer};
});

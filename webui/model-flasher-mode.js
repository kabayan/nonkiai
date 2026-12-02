'use strict';
// 書き込みの経路（USB / Bluetooth）を切り替える。それぞれの画面は別の JS（model-flasher-usb.js / model-flasher.js）が持ち、
// ここは表示の出し入れだけ。端末は USB で esptool に繋がっている間はアプリが止まり、Bluetooth でつながっている間は
// USB のリセットで切れるので、2 つを同時に使うことはない（使わない側は隠す）。
(() => {
  const $ = id => document.getElementById(id);
  const modes = {usb:{tab:'modeUsb', pane:'paneUsb'}, ble:{tab:'modeBle', pane:'paneBle'}};
  function show(mode) {
    for (const [name, ids] of Object.entries(modes)) {
      const on = name === mode;
      $(ids.pane).hidden = !on;
      $(ids.tab).setAttribute('aria-selected', String(on));
    }
    try { history.replaceState(null, '', '#' + mode); } catch (_) { /* ファイルを直接開いたとき等は URL を変えない */ }
  }
  for (const [name, ids] of Object.entries(modes)) $(ids.tab).addEventListener('click', () => show(name));
  show(globalThis.location?.hash === '#ble' ? 'ble' : 'usb');
})();

#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t nk_ir_init(void);
// DLS-147: nonblocking full-frame repetition (forward/backward 5, right/left 4)
// at a minimum 108,080 us start interval. One result after all TX and final LOW.
esp_err_t nk_ir_request(uint8_t direction, uint32_t request, uint32_t connection_generation);
// Nonblocking hold test: mode 0 sends one full frame then NEC repeats; mode 1
// sends only full frames. count includes the first frame. One final BLE result.
esp_err_t nk_ir_request_hold(uint8_t direction, uint8_t mode, uint8_t count,
                             uint16_t interval_ms, uint32_t request,
                             uint32_t connection_generation);
// DLS-147: automatic send after a voice reply uses the same default repetition,
// worker and busy guard, without BLE results. Busy/unavailable is not retried.
esp_err_t nk_ir_request_auto(uint8_t direction);
// DLS-250: Grove GPIO2 の持ち主の調停。外付け IR の RMT チャネルとサーボの LEDC は、同じ GPIO2 に配線を張るので同時には持てない。
//   - 送信先は要求を受け付けたとき（nk_ir_request* が ESP_OK を返すとき）の ir_pin で決まり、その要求が済むまで替わらない
//     （受け付けた後に設定を内蔵へ替えても、進行中・順番待ちの要求は決めた先へ送る）。
//   - 外付け（GPIO2）へ送る要求は、受け付けた時から、送り終えて最後の LOW まで済むまで GPIO2 を持つ（自動送信・テスト・長押しも同じ）。
//     サーボが LEDC をつないでいる間は、外付けへの要求を受け付けない（ESP_ERR_INVALID_STATE）。内蔵（GPIO47）への要求は GPIO2 を持たない。
//   - 取り合いは持ち主の交換（compare_exchange）で決める。先に取った方が持ち、後の方は待たずに諦める。判定と LEDC の接続の間に隙間が無い。
// 外付けへの送信が進行中か、順番待ちか。読み取りだけ（サーボを有効にする要求を先に断る判定に使う。決着は acquire が付ける）。
bool nk_ir_grove_busy(void);
// サーボが LEDC を GPIO2 につなぐ前に呼ぶ。外付けの送信が進行中・順番待ちなら false（つながない）。取れたら true（サーボが持つ。すでに持っていても true）。
bool nk_ir_grove_acquire_for_servo(void);
// サーボが GPIO2 を放した（PWM を止めた後、または付けるのに失敗したとき）。持ち主を空ける。外付けの RMT チャネルは LEDC に GPIO2 の配線を
// 奪われている（LEDC が配線し直す）ので、次に外付けへ送るとき、worker の中で 1 回だけ GPIO2 へつなぎ直してから送る。
// サーボを使わない端末では呼ばれず、送信の経路は変わらない。どのタスクからでもよい。
void nk_ir_grove_release_from_servo(void);

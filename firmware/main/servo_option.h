#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

// DLS-250: サーボ（Grove GPIO2 の SG90）のオプション。設定（nk_voice_config_get_servo_enabled）にハードを合わせる。冪等。
//   有効にする: LEDC で初期位置 65° の PWM を出し始め、25 ms ごとの動きのタスク（低優先度。初めて有効にするとき 1 回だけ作る）が
//              話している間（voice_player_is_playing）だけ 20–65° を往復させる。話し終えたらその場で止まる（65° へは戻さない）。
//              何もしていないときは、顔の瞬きと同じ時（blink_schedule.h の通し番号が増え、その瞬きが今も続いているとき）に、今の角度から 8° 動いて
//              そのまま止まる（DLS-251。瞬きの寄せだけ 2°/25 ms で、100 ms で着く。往復は 1°/25 ms）。
//              タスクが遅れて目が開いた後・その間に寝た・タップされたときは、その瞬きでは動かさずに捨てる。
//   無効にする: その場で PWM を止めて GPIO2 を放す（タスクの次の周期を待たない）。外付け IR は次にその送信先で送るとき、
//              自分の RMT チャネルを GPIO2 へつなぎ直す（nk_ir_grove_release_from_servo）。
//   無効のまま使わなければ、LEDC もタスクも作らず、GPIO2 に何も出さない（今までの動き。外付け IR を含む）。
//   試しに動かす（DLS-253。設定の画面 webui/settings.html の「サーボ」。BLE の CTRL 0x2A）: nk_servo_goto で、付いているときだけ寄せ先を 20–65° の好きな角度にする。
//              動かすのは 25 ms ごとのタスクで、瞬きの寄せと同じ 2°/25 ms（最大 45° で約 0.6 秒）で寄せ、着いたらその場で止まる（保存しない。
//              無効にして有効に戻せば 65° から）。そこから話す往復・瞬きの動きは今までどおり続き、話している最中なら往復は止まらずに送った角度から続く（sg90_motion.h）。
//   瞬きに合わせて動く設定（DLS-254。BLE の CTRL 0x2B。NVS servo_blink。既定は有効）: 無効の間は、顔が瞬いてもサーボは動かない（番号は覚えて捨て、向きの乱数も引かず、
//              有効に戻しても止めていた間の瞬きでは動かない）。往復・65° への寄せ・nk_servo_goto は変えない。サーボが無効でも変えられる（GPIO2 には何も出さない）。
//              瞬きの寄せの途中で無効にしたら、その寄せは最後まで行って止まる（最大 8° = 4 周期 = 100 ms。sg90_ctl.h）。
// 呼ぶ場所: 起動時と NVS の読み直しは nk_voice_config_load の中、設定の変更は nk_voice_config_change_servo_enabled の中（瞬きの設定は nk_voice_config_change_servo_blink の中）。
// ハードの操作はタスクと排他（mutex）で守る。どのタスクから呼んでもよいが、割り込みからは呼ばない。
// 失敗（動きのタスクを作れない・LEDC の設定に失敗・外付け IR の送信中）は無効のまま。戻り値はその理由。外付け IR が送信中・順番待ちのときは
// ESP_ERR_INVALID_STATE（GPIO2 の持ち主を外付けが持っているので、LEDC をつながない。進行中の送信から GPIO2 を奪わない）。
// 瞬きに合わせて動く設定（nk_voice_config_get_servo_blink）も、同じ排他の中で付ける前に動きの状態へ写す（起動時と NVS の読み直しで、動き出す前に揃う）。
esp_err_t nk_servo_apply_config(void);

// 瞬きに合わせて動く設定だけを、動きの排他（mutex）の中で動きの状態（sg90_ctl）へ写す（DLS-254）。ハードにも付け外しにも触れず（nk_servo_apply_config と違い、
// 付け損ねの付け直しをしない）、付いていなくても持つ。冪等。どのタスクから呼んでもよいが、割り込みからは呼ばない。
void nk_servo_apply_blink_config(void);

// いま有効にしても GPIO2 を取れない見込みなら真: 外付け IR（GPIO2）が送信中、または順番待ち（送信先を内蔵へ替えた後でも、受け付けた送信は外付けへ送り続ける）。
// サーボを有効にする要求を、設定を変える前に断る判定に使う（nk_voice_config_set_servo_enabled）。決着は付けない: 判定と LEDC の接続の間に送信が
// 始まっても、nk_servo_apply_config が付けるとき GPIO2 の持ち主を原子的に取る（取れなければつながない）。
bool nk_servo_enable_blocked(void);

// いま LEDC が GPIO2 に PWM を出しているか（診断用。設定が有効でも、付けるのに失敗していれば偽）。
bool nk_servo_active(void);

// サーボを deg（20〜65°。SG90_MOTION_MIN_DEG / MAX_DEG）へ動かし始める（DLS-253。BLE の CTRL 0x2A）。動きの排他（mutex）の中で寄せ先を替えるだけで、
// 角度を書き出すのは次の周期のタスク。付いていない（無効・付け損ね・外付け IR が GPIO2 を持っている）・範囲外なら何もせず false（GPIO2 に何も出さず、
// 動きの状態にも触れない）。どのタスクから呼んでもよいが、割り込みからは呼ばない。
bool nk_servo_goto(uint8_t deg);

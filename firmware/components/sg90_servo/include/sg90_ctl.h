// サーボのハードの付け外しと、動きの 1 歩の出し方（DLS-250 / DLS-251）。ESP-IDF に依存しない純粋な C で、ハードの操作は関数の組（ops）で渡す。
// ホストの試験は ops に記録用の偽物を渡して「有効・話す・話し終える・瞬き・無効」の順序と、無効のままなら GPIO を一度も触らないことを確かめる。
//   無効のまま          : attach / move / detach のどれも呼ばない（GPIO2 に何も出さない）
//   無効 → 有効          : attach(初期位置 65°) を 1 回。成功してから動かす
//   有効 → 無効          : detach を 1 回。以後 move は呼ばない
// 瞬き（DLS-251）: 呼び手は、顔の瞬きが始まるたびに 1 進む通し番号（blink_seq）と、その瞬きが今も続いているか（blink_live）を毎 tick 渡す。
//   ここが前に見た番号と比べ、増えていて blink_live が真なら、1 回だけ瞬きの動きを起こす（何回分増えていても 1 回。遅れを取り戻して続けて動かさない）。
//   増えていても blink_live が偽（呼び手が遅れて目が開いた後・その間に寝た・タップされた）なら、番号だけ覚えて動かさずに捨てる（あとで動かさない。
//   向きの乱数も引かない）。有効にして最初の tick は、番号を覚えるだけで動かさない（無効の間に進んだ瞬きで、付けた直後に動かない）。
//   blink_live は番号を読んだ後に読むこと（先に読むと、その間に始まった瞬きを捨てる）。
// 試しに動かす（DLS-253。設定の画面の「サーボ」。sg90_ctl_goto）: 付いているときだけ、動きの寄せ先を deg（20–65°）にする。付いていない（無効・付け損ね）・可動域の外なら
//   false で何も替えず、ops（attach / move / detach）は 1 つも呼ばない（GPIO に何も出さない）。通っても goto 自体は move を呼ばない: 角度を書き出すのは、
//   以後の sg90_ctl_tick（25 ms ごと。寄せの歩み・往復中の扱いは sg90_motion.h）。保存はせず、無効にして有効に戻せば初期位置 65° から（attach）。
// 瞬きに合わせて動く設定（DLS-254。sg90_ctl_set_blink_enabled。既定は有効）: 無効の間は、瞬きの番号を毎 tick 覚えて捨て、動かさず、向きの乱数も引かない。
//   有効に戻しても、止めていた間の瞬きでは動かない（戻した後の最初の tick は番号を覚えるだけ）。往復・初期位置 65° への寄せ・goto は変えない。
//   付いていなくても持ち、付け外しでは替えない。瞬きの寄せの途中で無効にしたら、その寄せは最後まで行って止まる（最大 8° = 4 tick = 100 ms。
//   寄せの印 blink_move を goto と共有するので、途中でやめると goto の寄せまで巻き込む）。
// 呼び手は 1 つの排他（mutex）の中でこれを呼ぶ。この部品自体はロックを持たない。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sg90_motion.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int (*attach)(uint8_t initial_deg);   // PWM を出し始める。0 = 成功
    void (*move)(uint8_t deg);            // 角度を替える
    void (*detach)(void);                 // PWM を止めて GPIO を放す
    bool (*blink_toward_max)(void);       // 瞬きで動く向きを引く（乱数）。真 = 大きい角度（65° 側）へ。瞬きを見た tick にだけ呼ぶ
} sg90_hw_ops_t;                          // 4 つとも必須

typedef struct {
    sg90_motion_t motion;
    const sg90_hw_ops_t *hw;
    bool attached;
    uint8_t sent;                         // 最後に move / attach で出した角度（変わらなければ move しない）
    bool blink_primed;                    // 有効にしてから（瞬きの設定を有効に戻してからも）、瞬きの番号を 1 度覚えたか
    uint32_t blink_seen;                  // 最後に見た瞬きの通し番号
    bool blink_enabled;                   // 瞬きに合わせて動く設定（DLS-254）。既定は真。付け外しでは替えない
} sg90_ctl_t;

void sg90_ctl_init(sg90_ctl_t *c, const sg90_hw_ops_t *hw);
// 設定の有効・無効にハードを合わせる。同じ状態への呼び出しは何もしない（冪等）。
// 有効にして attach が失敗したら無効のまま、attach の戻り値（0 以外）を返す。
int sg90_ctl_set_enabled(sg90_ctl_t *c, bool enabled);
// SG90_MOTION_TICK_MS ごとに呼ぶ。付いているときだけ動きを 1 歩進め、角度が変わったら move する。動かしたら true。
// speaking は話しているか、blink_seq は瞬きの通し番号（前の呼び出しから増えていたら瞬き）、blink_live はその瞬きが今も続いているか
// （目を閉じている間か）。付いていないときは、番号も blink_live も見ない。
bool sg90_ctl_tick(sg90_ctl_t *c, bool speaking, uint32_t blink_seq, bool blink_live);
// 付いていて、deg が可動域の中なら寄せ先を deg にして true。付いていない・範囲外なら何もせず false（DLS-253）。
bool sg90_ctl_goto(sg90_ctl_t *c, uint8_t deg);
// 瞬きに合わせて動く設定を替える（DLS-254）。付いていなくても持つ（ops には触れない）。冪等。無効 → 有効に戻したときは、次の tick で番号を覚え直す。
void sg90_ctl_set_blink_enabled(sg90_ctl_t *c, bool enabled);
bool sg90_ctl_blink_enabled(const sg90_ctl_t *c);
bool sg90_ctl_attached(const sg90_ctl_t *c);

#ifdef __cplusplus
}
#endif

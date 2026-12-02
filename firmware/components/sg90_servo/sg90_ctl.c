#include "sg90_ctl.h"

void sg90_ctl_init(sg90_ctl_t *c, const sg90_hw_ops_t *hw)
{
    sg90_motion_init(&c->motion);
    c->hw = hw;
    c->attached = false;
    c->sent = SG90_MOTION_REST_DEG;
    c->blink_primed = false;
    c->blink_seen = 0;
    c->blink_enabled = true;   // 既定は有効（今までの動き。DLS-254）
}

int sg90_ctl_set_enabled(sg90_ctl_t *c, bool enabled)
{
    if (enabled == c->attached) return 0;
    if (enabled) {
        // 電源を入れた（有効にした）ときは、今の位置が分からないので、初期位置 65° の幅をそのまま出す。
        sg90_motion_init(&c->motion);
        const int rc = c->hw->attach(SG90_MOTION_REST_DEG);
        if (rc != 0) return rc;
        c->attached = true;
        c->sent = SG90_MOTION_REST_DEG;
        c->blink_primed = false;   // 無効の間に進んだ瞬きは見ない。最初の tick で今の番号を覚える
        return 0;
    }
    c->attached = false;
    c->hw->detach();
    return 0;
}

bool sg90_ctl_tick(sg90_ctl_t *c, bool speaking, uint32_t blink_seq, bool blink_live)
{
    if (!c->attached) return false;
    sg90_blink_t blink = SG90_BLINK_NONE;
    if (!c->blink_primed) {
        c->blink_primed = true;
    } else if (c->blink_enabled && blink_seq != c->blink_seen && blink_live) {
        // 何回分増えていても 1 回。話している間・保持の間の瞬きは sg90_motion_tick が捨てる（あとで動かさない）
        blink = c->hw->blink_toward_max() ? SG90_BLINK_TOWARD_MAX : SG90_BLINK_TOWARD_MIN;
    }
    // 番号は、動かしても捨てても覚える。続いていない瞬き（呼び手が遅れて目が開いた後・寝た・タップされた）と、設定が無効の間の瞬き（DLS-254）は、動かさずにここで捨てる
    c->blink_seen = blink_seq;
    const uint8_t pos = sg90_motion_tick(&c->motion, speaking, blink);
    if (pos == c->sent) return false;
    c->hw->move(pos);
    c->sent = pos;
    return true;
}

bool sg90_ctl_goto(sg90_ctl_t *c, uint8_t deg)
{
    if (!c->attached) return false;   // 付いていないときは、動きの状態にも ops にも触れない
    return sg90_motion_goto(&c->motion, deg);
}

void sg90_ctl_set_blink_enabled(sg90_ctl_t *c, bool enabled)
{
    if (enabled == c->blink_enabled) return;   // 同じ値は何もしない（続いている瞬きを捨てない）
    c->blink_enabled = enabled;
    // 有効に戻したときは、次の tick で番号を覚えるだけにする（止めていた間に始まって、まだ続いている瞬きで動かない）。無効にしたときは動きの状態に触れない（ヘッダ冒頭）
    if (enabled) c->blink_primed = false;
}

bool sg90_ctl_blink_enabled(const sg90_ctl_t *c)
{
    return c->blink_enabled;
}

bool sg90_ctl_attached(const sg90_ctl_t *c)
{
    return c->attached;
}

#include "sg90_motion.h"

void sg90_motion_init(sg90_motion_t *m)
{
    m->pos = SG90_MOTION_REST_DEG;
    m->target = SG90_MOTION_REST_DEG;
    m->swinging = false;
    m->blink_move = false;
    m->quiet_ticks = 0;
}

// 瞬きの寄せ先: 今の角度から 8°。指された向きが可動域（20–65°）の外へ出るなら逆向き。
static uint8_t blink_target(uint8_t pos, sg90_blink_t blink)
{
    const int toward = (blink == SG90_BLINK_TOWARD_MAX) ? SG90_MOTION_BLINK_DEG : -SG90_MOTION_BLINK_DEG;
    int target = (int)pos + toward;
    if (target > SG90_MOTION_MAX_DEG || target < SG90_MOTION_MIN_DEG) target = (int)pos - toward;
    // 可動域（45°）が 8° の 2 倍より広いので逆向きは必ず範囲内に入る。pos が範囲の外にあっても、サーボを範囲の外へは出さない
    if (target > SG90_MOTION_MAX_DEG) target = SG90_MOTION_MAX_DEG;
    if (target < SG90_MOTION_MIN_DEG) target = SG90_MOTION_MIN_DEG;
    return (uint8_t)target;
}

uint8_t sg90_motion_tick(sg90_motion_t *m, bool speaking, sg90_blink_t blink)
{
    if (speaking) {
        m->quiet_ticks = 0;
        if (!m->swinging) {
            m->swinging = true;
            // 瞬きの寄せの途中で話し始めたら、その寄せ先はやめて往復の速さ（1°/tick）に戻る
            m->blink_move = false;
            // 止まっている角度から、近い側の端でなく遠い側の端へ向かう（65° で止まっていれば 20° へ）。往復の途中なら今の向きのまま続く。
            m->target = (m->pos * 2 >= SG90_MOTION_MIN_DEG + SG90_MOTION_MAX_DEG) ? SG90_MOTION_MIN_DEG
                                                                                  : SG90_MOTION_MAX_DEG;
        }
    } else if (m->swinging) {
        if (++m->quiet_ticks >= SG90_MOTION_QUIET_TICKS) {
            m->swinging = false;
            m->quiet_ticks = 0;
            m->target = m->pos;   // 話し終えたら、その場で止まる（初期位置へは戻さない。DLS-251）
        }
    } else if (blink != SG90_BLINK_NONE) {
        // 話していなくて、往復の保持の間でもない（何もしていない）ときの瞬き。話している間と保持の間の瞬きは、ここへ来ずに捨てる。
        // 瞬きで決めた寄せ先へ向かう間だけ、歩みが 2°/tick になる（途中でもう一度瞬きが立てば、今の角度から寄せ先を決め直して 2°/tick のまま）
        m->target = blink_target(m->pos, blink);
        m->blink_move = true;
    }
    // 端に着いたら折り返す。ただし話している tick だけ（話が切れている間の保持中は、端で待つ。折り返して 3° 戻るのを避ける）
    if (speaking && m->swinging && m->pos == m->target) {
        m->target = (m->target == SG90_MOTION_MIN_DEG) ? SG90_MOTION_MAX_DEG : SG90_MOTION_MIN_DEG;
    }
    // 歩み: 往復（保持の間を含む）は 1°、瞬きの寄せは 2°。着いたら止まる（寄せの印も下ろす）
    const int step = m->blink_move ? SG90_MOTION_BLINK_STEP_DEG : SG90_MOTION_STEP_DEG;
    const int diff = (int)m->target - (int)m->pos;
    if (diff > step) {
        m->pos = (uint8_t)(m->pos + step);
    } else if (diff < -step) {
        m->pos = (uint8_t)(m->pos - step);
    } else {
        m->pos = m->target;
        m->blink_move = false;
    }
    return m->pos;
}

bool sg90_motion_goto(sg90_motion_t *m, uint8_t deg)
{
    if (deg < SG90_MOTION_MIN_DEG || deg > SG90_MOTION_MAX_DEG) return false;
    m->target = deg;
    // 何もしていないときは瞬きの寄せと同じ歩み（2°/tick）で寄せる。寄せの途中でもう一度来れば、今の角度から寄せ先だけが替わる。
    // 往復の間（保持の間を含む）は印を立てない: 歩みは往復の 1°/tick のまま、寄せ先だけが deg になり、往復の規則（端での折り返し・保持が過ぎたら止まる）がそのまま続く。
    // 今の角度と同じ deg は寄せない（印を立てたまま、次の tick まで残さない）
    m->blink_move = !m->swinging && deg != m->pos;
    return true;
}

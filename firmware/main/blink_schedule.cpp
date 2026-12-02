// DLS-251: 瞬きの時刻の本物（1 つだけ）。決め方は blink_schedule.h、乱数はハードの乱数（esp_random）。
// 顔の気分（寝ている・happy）は IMU の今の状態を読む。顔・ふわふわ・瞬きの時刻・サーボが同じ決め方を使う。
#include "blink_schedule.h"

#include "esp_random.h"
#include "esp_timer.h"
#include "imu_sampler.h"

namespace {

// 定数の初期化（コンストラクタが constexpr で、引数は定数）。起動時の静的な初期化の順序に依らず、どのタスクが最初に触れても同じ。
BlinkSchedule s_schedule([]() -> uint32_t { return esp_random(); });

constexpr uint32_t kHappyMs = 800;   // タップの直後、happy の顔を出す時間

} // namespace

FaceMood nk_face_mood(uint32_t now_ms)
{
    const bool asleep = nk_imu_is_sleeping();
    const uint32_t tap_ms = nk_imu_last_tap_ms();
    return {asleep, !asleep && tap_ms != 0 && now_ms - tap_ms < kHappyMs};
}

bool nk_blink_step(uint32_t now_ms, bool asleep, bool happy)
{
    return s_schedule.step(now_ms, asleep, happy);
}

bool nk_blink_closed(uint32_t now_ms, bool asleep, bool happy)
{
    return s_schedule.closed(now_ms, asleep, happy);
}

uint32_t nk_blink_count(void)
{
    return s_schedule.count();
}

bool nk_blink_in_progress(uint32_t seq)
{
    const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    const FaceMood mood = nk_face_mood(now_ms);
    const bool closed = s_schedule.closed(now_ms, mood.asleep, mood.happy);
    return closed && s_schedule.count() == seq;   // 読んでいる間に新しい瞬きが始まっていたら（番号が進んでいたら）、seq の瞬きとしては捨てる
}

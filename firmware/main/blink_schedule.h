// DLS-251: 瞬きの時刻（いつ瞬きを始めるか・目をいつまで閉じるか）を 1 か所で決める。
// 以前は main.cpp の draw_face の中の static で、顔を描いたときしか進まなかった（ふわふわの見た目・画面の無い EchoS3R では止まる）。
// ここへ出して、見た目や画面の有無に関わらず main の周期（50 ms）で進める。顔の目（draw_face）とサーボ（servo_option.cpp）は同じ瞬きを読む。
//   次の瞬き  : 2500 + 乱数 % 3500 ms 後（瞬きを始めたとき、寝る・起きるが替わったときに決め直す。今までの draw_face と同じ）
//   目を閉じる: 瞬きを始めてから 160 ms
//   寝ている間・タップの直後 800 ms（happy）は、瞬きを始めず目も閉じない。happy の間に時刻が過ぎた瞬きは、happy が終わった最初の step で始まる
// どのタスクが呼ぶか:
//   step だけが書く（1 つのタスク。main の周期。draw_face と同じタスク）。状態は排他しない。
//   closed / count はどのタスクからでも読める（until_ms_ と通し番号は atomic）。
//   通し番号は、瞬きを始めるたびに 1 進む。サーボのタスクは、番号が前に見た値から増えていたら、その瞬きが今も続いているか（nk_blink_in_progress）を
//   番号を読んだ後に確かめ、続いていれば 1 回動く。続いていなければ（タスクが遅れて目が開いた後・その間に寝た・タップされた）動かさずに捨てる。
//   until_ms_ を書いてから番号を進める（atomic の順序は seq_cst）ので、番号の増加を見たタスクは、その瞬き（か、より新しい瞬き・決め直し）の
//   until_ms_ を読む。番号が何回分増えていても、読むのは最新の until_ms_ なので、古い瞬きを今の瞬きとして動かすことは無い。
// ESP-IDF に依存しない（乱数は呼び手が渡す）class は、ホストで試験できる（tools/test_blink_schedule.py）。
#pragma once

#include <atomic>
#include <stdint.h>

class BlinkSchedule {
public:
    static constexpr uint32_t kMinIntervalMs = 2500;   // 次の瞬きまでの下限
    static constexpr uint32_t kSpreadMs = 3500;        // 次の瞬きまで = kMinIntervalMs + rand % kSpreadMs（2500〜5999 ms）
    static constexpr uint32_t kClosedMs = 160;         // 目を閉じている時間

    using RandomFn = uint32_t (*)(void);

    // rand は必須（次の瞬きの時刻を決めるときだけ呼ぶ）。
    explicit constexpr BlinkSchedule(RandomFn rand) : rand_(rand) {}

    // main の周期ごとに 1 回（1 つのタスクだけから）。次の瞬きの時刻を進め、瞬きを始めたら通し番号を 1 進めて true を返す。
    bool step(uint32_t now_ms, bool asleep, bool happy)
    {
        if (!initialized_ || asleep != last_asleep_) {
            initialized_ = true;
            last_asleep_ = asleep;
            next_ms_ = now_ms + kMinIntervalMs + rand_() % kSpreadMs;
            // 閉じていない印。0 にすると、起動から 24.8 日（now_ms が 2^31 を超える）後は int32 の差が正になり、起きた直後から次の瞬きまで目が閉じたままになる
            until_ms_.store(now_ms);
        }
        if (!asleep && !happy && static_cast<int32_t>(now_ms - next_ms_) >= 0) {
            until_ms_.store(now_ms + kClosedMs);       // 番号を進める前に書く（番号を見たタスクが、この瞬きの終わりを読めるように）
            next_ms_ = now_ms + kMinIntervalMs + rand_() % kSpreadMs;
            count_.fetch_add(1);
            return true;
        }
        return false;
    }

    // いま目を閉じているか。asleep / happy は呼び手が今見た値（寝ている・happy の間は閉じない）。どのタスクからでも。
    bool closed(uint32_t now_ms, bool asleep, bool happy) const
    {
        return !asleep && !happy && static_cast<int32_t>(until_ms_.load() - now_ms) > 0;
    }

    // 瞬きを始めた回数（通し番号。どのタスクからでも）。
    uint32_t count() const { return count_.load(); }

private:
    RandomFn rand_;
    bool initialized_ = false;
    bool last_asleep_ = false;
    uint32_t next_ms_ = 0;                   // 次の瞬きを始める時刻（step のタスクだけが読み書きする）
    std::atomic<uint32_t> until_ms_{0};      // いまの瞬きで目を閉じている終わりの時刻（step が書き、closed がどのタスクからでも読む）
    std::atomic<uint32_t> count_{0};
};

// 顔の気分: 寝ている / タップの直後 800 ms（happy）。顔・ふわふわ・瞬きの時刻・サーボが同じ決め方を読む（IMU の今の状態を読む。どのタスクからでも）。
struct FaceMood {
    bool asleep;
    bool happy;
};
FaceMood nk_face_mood(uint32_t now_ms);

// 本物の 1 つ（blink_schedule.cpp。乱数は esp_random）。main の周期（app_main のループ）が step を呼び、draw_face が closed を読み、サーボが count を読む。
bool nk_blink_step(uint32_t now_ms, bool asleep, bool happy);
bool nk_blink_closed(uint32_t now_ms, bool asleep, bool happy);
uint32_t nk_blink_count(void);
// いま瞬きの途中か（目を閉じている間）: 今の時刻と、今の寝ている・happy で closed を読む。どのタスクからでも。
// サーボのタスクが、通し番号が増えた瞬きを動かすか捨てるかを決めるのに使う。seq は、先に nk_blink_count() で読んだ通し番号
// （先に呼ぶと、その間に始まった瞬きを捨ててしまうので、番号を読んだ後に呼ぶ）。closed を読んだ後で番号を読み直し、seq から進んでいたら
// （読んでいる間に新しい瞬きが始まった）偽にする: closed が新しい瞬きのものでも、古い seq の瞬きとして動かさず、新しい瞬きは次の周期で扱う。
bool nk_blink_in_progress(uint32_t seq);

// 聞き取りの窓の切り方（zero/src/listen.cpp が使う）。PulseAudio にも ESP にも依らないので、ホストで試せる（zero/tests/test_window_cutter.cpp）。
// 16 kHz の 20 ms（320 標本）ずつ feed し、窓が閉じたら true を返す。窓は window()[0..length())。
// 切り方は nonkikws_service.c（firmware の待受 kStandbyEndHoldMs = 200・聞き取り kListenEndHoldMs = 500・kListenEndMarginDb = 6）と同じ:
//   背景 = 窓の外の直前 1 s（20 ms × 50）の平均二乗の 10 パーセンタイル（下限 4）。立ち上がり = 背景 + 12 dB を超えた 20 ms
//   窓は立ち上がりの 0.5 s 前から。声らしい 20 ms が 0.2 s 以上あったあと、背景 + 6 dB 以下が end_hold 続いたら閉じる（最長 3 s）
// guard（自分の音: 話している間とその残り）の 20 ms は窓にも背景にも入れず、そこから新しい音を数え直す:
//   待受は新しい音が 0.5 s たまるまで立ち上がりを判定しない（窓の頭の 0.5 s に自分の音が入らない）。
//   合図の後の聞き取り（Command）は待たない（すぐ答えた短い言葉を取りこぼさない）。足りない前置きは無音で埋める。
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nk {

class WindowCutter {
public:
    static constexpr size_t kChunk = 320;    // 20 ms
    static constexpr size_t kPre = 8000;     // 立ち上がりの前 0.5 s
    static constexpr size_t kWindow = 48000; // 最長 3 s（nonkikws の窓）
    enum class Mode { Standby, Command };

    // chunk: kChunk 標本。guard: この 20 ms は自分の音（捨てる）。窓が閉じたら true
    bool feed(const int16_t *chunk, bool guard, Mode mode) {
        if (guard) {
            in_win_ = false;
            filled_ = 0;
            return false;
        }
        std::copy(ring_.begin() + kChunk, ring_.end(), ring_.begin());
        std::copy(chunk, chunk + kChunk, ring_.end() - kChunk);
        filled_ = std::min(ring_.size(), filled_ + kChunk);
        uint64_t sum = 0;
        for (size_t i = 0; i < kChunk; ++i) sum += static_cast<uint64_t>(static_cast<int64_t>(chunk[i]) * chunk[i]);
        const uint32_t ms = static_cast<uint32_t>(sum / kChunk);
        if (!in_win_) {
            const bool lead_ok = mode == Mode::Command ? filled_ >= kChunk : filled_ >= kPre + kChunk;
            if (hist_.size() >= 5 && lead_ok && static_cast<uint64_t>(ms) * 100 > static_cast<uint64_t>(background()) * 1585) {
                in_win_ = true;   // 立ち上がり（背景 + 12 dB）
                since_ = kChunk;
                end_thr100_ = static_cast<uint64_t>(background() * 3.981 * 100.0 + 0.5);   // 背景 + 6 dB
                end_run_ = 0;
                voiced_ = 1;
            } else {
                if (hist_.size() < 50) hist_.push_back(ms); else hist_[hist_pos_] = ms;
                hist_pos_ = (hist_pos_ + 1) % 50;
            }
            return false;
        }
        since_ += kChunk;
        const int end_hold = mode == Mode::Standby ? 10 : 25;   // 20 ms の数（0.2 s・0.5 s）
        bool close = false;
        if (static_cast<uint64_t>(ms) * 100 <= end_thr100_) {
            if (voiced_ >= 10 && ++end_run_ >= end_hold) close = true;   // 0.2 s 以上の声のあとの静けさ（クリックは言葉ではない）
        } else {
            end_run_ = 0;
            ++voiced_;
        }
        if (kPre + since_ >= kWindow) close = true;
        if (!close) return false;
        in_win_ = false;
        len_ = std::min(kWindow, kPre + since_);
        const size_t have = std::min(len_, filled_);   // 合図の直後は、窓の頭が新しい音に足りない（無音で埋める）
        std::fill(win_.begin(), win_.begin() + static_cast<long>(len_ - have), int16_t{0});
        std::copy(ring_.end() - static_cast<long>(have), ring_.end(), win_.begin() + static_cast<long>(len_ - have));
        return true;
    }

    const int16_t *window() const { return win_.data(); }
    size_t length() const { return len_; }
    bool in_window() const { return in_win_; }

private:
    uint32_t background() const {
        std::vector<uint32_t> v(hist_);
        std::sort(v.begin(), v.end());
        return std::max<uint32_t>(v[(v.size() * 10 + 99) / 100 - 1], 4);
    }

    std::vector<int16_t> ring_ = std::vector<int16_t>(kWindow + kPre);   // 直近の音（窓 + 前置き）
    std::vector<int16_t> win_ = std::vector<int16_t>(kWindow);
    std::vector<uint32_t> hist_;   // 背景の履歴（窓の外の 20 ms の平均二乗）
    size_t hist_pos_ = 0, filled_ = 0, since_ = 0, len_ = 0;
    bool in_win_ = false;
    uint64_t end_thr100_ = 0;
    int end_run_ = 0, voiced_ = 0;
};

}  // namespace nk

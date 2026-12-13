// Cardputer Zero の聞き取り（listen.cpp）: 起動語を待ち、呼ばれたら次の発話を聞いて返事の文を渡す
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include "nonkikws_backend.h"

// on_reply の返事がこれなら、文ではなく合図の音（firmware の voice_listen.cpp の cue と同じ 2 音）
inline constexpr const char kCueStart[] = "\x01start";   // 聞き始め: 660 Hz 100 ms → 990 Hz 150 ms（ピポ）
inline constexpr const char kCueEnd[] = "\x01end";       // 聞き終わり: 990 Hz 100 ms → 660 Hz 150 ms（ポピ）
inline constexpr const char kSingRequest[] = "\x01sing";  // 「歌って」: 曲を選んで歌う（app_main.cpp）

class Listener {
public:
    enum class State { Standby, Listening };
    // speaking: いま声を出しているか（そのあいだは聞かない）。on_reply(聞いた言葉, 返事): 返事が空なら「聞くのをやめた」
    bool start(std::function<bool()> speaking, std::function<void(const std::string &, const std::string &)> on_reply);
    void stop();
    State state() const { return state_; }

private:
    void run();
    std::string reply_for(const nonkikws_result_t &r, std::string *heard);
    const nonkikws_backend_t *be_ = nullptr;
    struct pa_simple *pa_ = nullptr;   // マイク（start() で開き、run() の終わりで閉じる）
    float gain_ = 8.0f;   // マイク（左のチャンネル）のデジタルの倍率（+18 dB）。人の声で測った: 4 倍では 30 cm で 3/7 を取りこぼし、8 倍で起動語の確率が上がる。12 倍以上は近くの大きな声が割れる
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::atomic<State> state_{State::Standby};
    std::function<bool()> speaking_;
    std::function<void(const std::string &, const std::string &)> on_reply_;
};

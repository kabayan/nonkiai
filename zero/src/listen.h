// Cardputer Zero の聞き取り（listen.cpp）: 起動語を待ち、呼ばれたら次の発話を聞いて返事の文を渡す
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include "nonkikws_backend.h"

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
    float gain_ = 8.0f;   // マイクのデジタルの倍率（+18 dB）
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::atomic<State> state_{State::Standby};
    std::function<bool()> speaking_;
    std::function<void(const std::string &, const std::string &)> on_reply_;
};

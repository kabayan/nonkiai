// Cardputer Zero の聞き取り: 起動語「のんきちゃん」を待ち、呼ばれたら次の発話を 1 つ聞いて返事をする。
// 推論は firmware と同じ nonkikws_wakehubert（重みは stt32w.bin）、判定は nonkikws_policy、返事の文は firmware/main/listen_messages.h。
// 窓の切り方は nonkikws_service と同じ形（音の立ち上がりの 0.5 s 前から 3 s、16 kHz）。nonkikws_service 自体は FreeRTOS なので使わない。
#include "listen.h"

#include <pulse/simple.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <random>
#include <vector>

#include "esp_timer.h"
#include "listen_messages.h"
#include "nonkikws_backend.h"
#include "nonkikws_policy.h"

namespace {
constexpr int kRate = 16000;
constexpr size_t kChunk = 320;                    // 20 ms
constexpr size_t kWindow = NONKIKWS_WINDOW_SAMPLES;   // 3 s
constexpr size_t kPre = kRate / 2;                // 立ち上がりの前 0.5 s も窓に入れる
constexpr float kWakeMinScore = 0.1f;             // firmware/main/voice_listen.cpp と同じ
constexpr uint32_t kWakeMaxRank = 2;
constexpr int64_t kListenTimeoutUs = 8000000;     // 呼ばれてから次の発話を待つ長さ

int64_t local_ms_now() {
    const time_t t = time(nullptr);
    tm lt{};
    localtime_r(&t, &lt);
    return (static_cast<int64_t>(t) + lt.tm_gmtoff) * 1000;
}
}  // namespace

bool Listener::start(std::function<bool()> speaking, std::function<void(const std::string &, const std::string &)> on_reply) {
    speaking_ = std::move(speaking);
    on_reply_ = std::move(on_reply);
    be_ = nonkikws_backend_default();
    nonkikws_backend_config_t cfg{};
    cfg.weights_partition = "stt32w";                  // shim が $NONKIAI_DATA/stt32w.bin を区画として開く
    cfg.weights_copy = NONKIKWS_WEIGHTS_COPY_ALL;      // RAM は足りるので全部写す
    if (be_->init(&cfg) != ESP_OK) { fprintf(stderr, "起動語のモデルを開けない（stt32w.bin）\n"); return false; }
    if (!nonkikws_policy_has_wake_class(be_->semantic_ids(), be_->class_count())) {
        fprintf(stderr, "起動語のモデルに「のんきちゃん」が無い\n");
        return false;
    }
    th_ = std::thread([this] { run(); });
    return true;
}

void Listener::stop() {
    quit_ = true;
    if (th_.joinable()) th_.join();
    if (be_) be_->deinit();
}

std::string Listener::reply_for(const nonkikws_result_t &r, std::string *heard) {
    const uint8_t intent = nk_listen_intent_from_semantic(r.semantic_id);
    *heard = nk_listen_intent_name(intent);
    static std::mt19937 rng(static_cast<uint32_t>(esp_timer_get_time()));
    char out[kListenReplyBytes];
    if (intent == NK_LISTEN_SING) return "ごめんね、ここではまだ歌えないの";
    int index = 0;
    if (intent == NK_LISTEN_STORY) index = static_cast<int>(rng() % kListenStoryCount);
    else if (nk_listen_conversation_row(intent) >= 0 || intent == NK_LISTEN_MORNING || intent == NK_LISTEN_NIGHT)
        index = static_cast<int>(rng() % 10);
    nk_weather_snapshot_t weather{};   // 天気は知らない（「まだわからないの」と答える）
    if (!nk_listen_build_reply(intent, local_ms_now(), &weather, "わたしは、のんきちゃんだよ", out, sizeof out, index))
        return nk_listen_retry(false);
    return out;
}

void Listener::run() {
    // マイク（ES8389）の音は小さい（口元から 30 cm ほどの声でピーク -30 dBFS ほど）ので、デジタルで上げてから聞く。NONKIAI_MIC_GAIN で倍率を変えられる
    if (const char *g = getenv("NONKIAI_MIC_GAIN"); g && atof(g) > 0) gain_ = static_cast<float>(atof(g));
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, kRate, 1};
    int err = 0;
    pa_simple *pa = pa_simple_new(nullptr, "nonkiai", PA_STREAM_RECORD, nullptr, "listen", &ss, nullptr, nullptr, &err);
    if (!pa) { fprintf(stderr, "マイクを開けない: %d\n", err); return; }

    std::vector<int16_t> ring(kWindow + kPre);   // 直近の音（窓 + 前置き）
    size_t filled = 0;
    std::vector<int16_t> win(kWindow);
    std::vector<float> scores(be_->class_count());
    float floor_rms = 200.0f;
    int64_t onset_at = -1, quiet_until = 0, listen_deadline = 0;
    size_t since_onset = 0;
    int16_t buf[kChunk];
    while (!quit_) {
        if (pa_simple_read(pa, buf, sizeof buf, &err) < 0) { fprintf(stderr, "マイクの読み出し: %d\n", err); break; }
        for (int16_t &v : buf) v = static_cast<int16_t>(std::clamp(static_cast<int>(v * gain_), -32768, 32767));
        const int64_t now = esp_timer_get_time();
        std::copy(ring.begin() + kChunk, ring.end(), ring.begin());
        std::copy(buf, buf + kChunk, ring.end() - kChunk);
        filled = std::min(ring.size(), filled + kChunk);
        // 自分の声を聞かない: 話している間とその後 0.4 s は捨てる
        if (speaking_()) { quiet_until = now + 400000; onset_at = -1; continue; }
        if (now < quiet_until) continue;
        if (state_ == State::Listening && onset_at < 0 && now > listen_deadline) {
            state_ = State::Standby;
            on_reply_("", "");   // 画面の「聞いてるよ」を消す
        }
        double sum = 0;
        for (int16_t s : buf) sum += static_cast<double>(s) * s;
        const float rms = static_cast<float>(std::sqrt(sum / kChunk));
        if (onset_at < 0) {
            if (rms > std::max(floor_rms * 4.0f, 400.0f) && filled == ring.size()) { onset_at = now; since_onset = 0; }
            else floor_rms = 0.98f * floor_rms + 0.02f * rms;   // 静かなときの大きさを追う
            continue;
        }
        since_onset += kChunk;
        if (since_onset + kPre < kWindow) continue;   // 立ち上がりの 0.5 s 前から 3 s そろうまで待つ
        onset_at = -1;
        std::copy(ring.end() - kWindow, ring.end(), win.begin());
        const int64_t t0 = esp_timer_get_time();
        const int ir = be_->infer(win.data(), win.size(), scores.data(), scores.size());
        const int64_t infer_ms = (esp_timer_get_time() - t0) / 1000;
        if (ir != 0) continue;   // 窓に声が無かった
        nonkikws_result_t r{};
        if (state_ == State::Standby) {
            nonkikws_policy_decide_wake(scores.data(), scores.size(), be_->semantic_ids(), {kWakeMinScore, 0.0f}, kWakeMaxRank, &r);
            fprintf(stderr, "[WAKE] 判定 %s 確率 %.3f（推論 %lld ms）\n", r.decision != NONKIKWS_REJECTED ? "起動" : "×",
                    r.semantic_score, static_cast<long long>(infer_ms));
            if (r.decision == NONKIKWS_REJECTED) continue;
            state_ = State::Listening;
            listen_deadline = now + kListenTimeoutUs;
            on_reply_("のんきちゃん", "なあに？");
        } else {
            nonkikws_listen_options_t set{};
            set.intent_mask = kListenPlushMask | kListenToyMask;
            set.accept_rule = NONKIKWS_ACCEPT_SET_MAX_SCORE;
            set.set_min_score = kListenPlushMinScore;
            nonkikws_policy_decide_set(scores.data(), scores.size(), be_->semantic_ids(), {0.0f, 0.0f}, &set, &r);
            state_ = State::Standby;
            std::string heard;
            const std::string reply = r.decision != NONKIKWS_REJECTED ? reply_for(r, &heard) : nk_listen_retry(false);
            fprintf(stderr, "[LISTEN] %s（確率 %.3f、推論 %lld ms）→ %s\n", heard.c_str(), r.semantic_score,
                    static_cast<long long>(infer_ms), reply.c_str());
            on_reply_(heard.empty() ? "？" : heard, reply);
        }
    }
    pa_simple_free(pa);
}

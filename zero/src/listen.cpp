// Cardputer Zero の聞き取り: 起動語「のんきちゃん」を待ち、呼ばれたら次の発話を 1 つ聞いて返事をする。
// 推論は firmware と同じ nonkikws_wakehubert（重みは stt32w.bin）、判定は nonkikws_policy、返事の文は firmware/main/listen_messages.h。
// 窓の切り方は nonkikws_service と同じ形（音の立ち上がりの 0.5 s 前から 3 s、16 kHz）。nonkikws_service 自体は FreeRTOS なので使わない。
#include "listen.h"

#include <pulse/simple.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <random>
#include <vector>

#include "esp_timer.h"
#include "listen_messages.h"
#include "window_cutter.h"
#include "nonkikws_backend.h"
#include "nonkikws_policy.h"

namespace {
constexpr int kRate = 16000;
constexpr size_t kChunk = 320;                    // 20 ms
static_assert(nk::WindowCutter::kWindow == NONKIKWS_WINDOW_SAMPLES, "窓の長さは nonkikws の窓と同じ（3 s）");
static_assert(nk::WindowCutter::kChunk * 50 == kRate, "20 ms ずつ");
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

// マイクを開く（2 チャンネル。20 ms ずつ受け取る: 既定のままだと PulseAudio がまとめて渡し、そのぶん判定が遅れる）
static pa_simple *open_mic() {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, kRate, 2};
    pa_buffer_attr ba;
    ba.maxlength = static_cast<uint32_t>(-1);
    ba.tlength = ba.prebuf = ba.minreq = static_cast<uint32_t>(-1);
    ba.fragsize = static_cast<uint32_t>(kChunk * 4);   // 2 チャンネル × 16 ビット
    int err = 0;
    pa_simple *pa = pa_simple_new(nullptr, "nonkiai", PA_STREAM_RECORD, nullptr, "listen", &ss, nullptr, &ba, &err);
    if (!pa) fprintf(stderr, "マイクを開けない: %d\n", err);
    return pa;
}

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
    // マイクはここで開く（開けなければ false を返し、画面は起動語の案内を出さない）
    pa_ = open_mic();
    if (!pa_) {
        be_->deinit();
        be_ = nullptr;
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
    if (intent == NK_LISTEN_SING) return kSingRequest;   // 歌は app_main.cpp が曲を選んで歌う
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
    // マイク（ES8389）は左のチャンネルにだけ入る（右は無音。1 チャンネルで開くと左右の平均で -6 dB になる）ので 2 チャンネルで開いて左を使う。
    // 音は小さい（ピーク -30 dBFS ほど）ので、デジタルで上げてから聞く。NONKIAI_MIC_GAIN で倍率を変えられる
    if (const char *g = getenv("NONKIAI_MIC_GAIN"); g && atof(g) > 0) gain_ = static_cast<float>(atof(g));
    const char *dump_dir = getenv("NONKIAI_DUMP_DIR");   // 試験用: 推論にかけた窓を WAV で残す
    int dump_seq = 0;
    pa_simple *pa = pa_;
    int err = 0;

    // 窓の切り方は window_cutter.h（nonkikws_service.c と同じ。ホストの試験 zero/tests/test_window_cutter.cpp）
    nk::WindowCutter cutter;
    std::vector<float> scores(be_->class_count());
    size_t len = 0;
    int end_hold = 0;
    int64_t quiet_until = 0, listen_deadline = 0, closed_at = 0;
    int16_t buf[kChunk], st[kChunk * 2];
    while (!quit_) {
        if (pa_simple_read(pa, st, sizeof st, &err) < 0) {
            // 読めなくなった（PipeWire の再起動など）: 待受に戻して「聞いてるよ」を消し、1 s ごとに開き直す
            fprintf(stderr, "マイクの読み出し: %d。開き直す\n", err);
            pa_simple_free(pa);
            pa = pa_ = nullptr;
            if (state_ == State::Listening) { state_ = State::Standby; on_reply_("", ""); }
            cutter = nk::WindowCutter{};
            while (!quit_ && !(pa = open_mic())) usleep(1000000);
            pa_ = pa;
            continue;
        }
        for (size_t i = 0; i < kChunk; ++i) buf[i] = static_cast<int16_t>(std::clamp(static_cast<int>(st[2 * i] * gain_), -32768, 32767));
        const int64_t now = esp_timer_get_time();
        // 自分の声を聞かない: 話している間とその後 0.15 s は、窓にも背景にも入れない（cutter の guard）
        if (speaking_()) quiet_until = now + 150000;
        const bool guard = now < quiet_until;
        if (!guard && state_ == State::Listening && !cutter.in_window() && now > listen_deadline) {
            state_ = State::Standby;
            on_reply_("", "");   // 画面の「聞いてるよ」を消す
        }
        const auto mode = state_ == State::Standby ? nk::WindowCutter::Mode::Standby : nk::WindowCutter::Mode::Command;
        end_hold = mode == nk::WindowCutter::Mode::Standby ? 10 : 25;
        if (!cutter.feed(buf, guard, mode)) continue;
        closed_at = now;
        len = cutter.length();
        const int16_t *const win = cutter.window();
        const int64_t t0 = esp_timer_get_time();
        const int ir = be_->infer(win, len, scores.data(), scores.size());
        const int64_t infer_ms = (esp_timer_get_time() - t0) / 1000;
        if (ir != 0) continue;   // 窓に声が無かった
        nonkikws_result_t r{};
        auto dump = [&](const char *kind, const std::string &label, float score) {
            if (!dump_dir) return;
            char path[512];
            snprintf(path, sizeof path, "%s/%03d_%s_%s_%.3f.wav", dump_dir, dump_seq++, kind, label.c_str(), score);
            if (FILE *f = fopen(path, "wb")) {
                const uint32_t data = static_cast<uint32_t>(len) * 2, riff = 36 + data, sr = kRate, br = kRate * 2, fl = 16;
                const uint16_t pcm = 1, ch = 1, al = 2, bits = 16;
                fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fl, 4, 1, f);
                fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
                fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
                fwrite(win, 2, len, f);
                fclose(f);
            }
        };
        if (state_ == State::Standby) {
            nonkikws_policy_decide_wake(scores.data(), scores.size(), be_->semantic_ids(), {kWakeMinScore, 0.0f}, kWakeMaxRank, &r);
            fprintf(stderr, "[WAKE] 判定 %s 確率 %.3f（窓 %u ms・推論 %lld ms・話し終わりから %lld ms）\n",
                    r.decision != NONKIKWS_REJECTED ? "起動" : "×", r.semantic_score, static_cast<unsigned>(len * 1000 / kRate),
                    static_cast<long long>(infer_ms), static_cast<long long>((esp_timer_get_time() - closed_at) / 1000 + end_hold * 20));
            dump("wake", r.decision == NONKIKWS_REJECTED ? "no" : "yes", r.semantic_score);
            if (r.decision == NONKIKWS_REJECTED) continue;
            state_ = State::Listening;
            listen_deadline = now + kListenTimeoutUs;
            on_reply_("のんきちゃん", kCueStart);   // firmware と同じ「ピポ」を鳴らしてから聞く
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
            dump("cmd", heard.empty() ? "none" : heard, r.semantic_score);
            on_reply_(heard.empty() ? "？" : heard, kCueEnd);   // 聞き終えた「ポピ」
            on_reply_(heard.empty() ? "？" : heard, reply);
        }
    }
    if (pa) pa_simple_free(pa);
    pa_ = nullptr;
}

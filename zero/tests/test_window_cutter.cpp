// window_cutter.h のホストの試験。c++ -std=c++17 -I zero/src zero/tests/test_window_cutter.cpp -o /tmp/t && /tmp/t
// 引数に 16 kHz・モノラル・16 ビットの WAV を渡すと、待受として切った窓（始まり・長さ）を出す（録った音で切り方を調べる。音は出さない）
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "window_cutter.h"

using nk::WindowCutter;
using Mode = WindowCutter::Mode;
constexpr size_t N = WindowCutter::kChunk;

struct Sig {
    uint32_t seed = 1;
    int16_t noise(int amp) {   // 決まった並びの雑音（LCG）
        seed = seed * 1664525u + 1013904223u;
        return static_cast<int16_t>(static_cast<int>((seed >> 16) % (2 * amp + 1)) - amp);
    }
};

// ms ミリ秒の 20 ms を作る。voice = 声（300 Hz・振幅 6000）を足す。mark = 全部この値（自分の音の目印）
static std::vector<std::vector<int16_t>> chunks(Sig &g, int ms, bool voice, int mark = 0) {
    std::vector<std::vector<int16_t>> out;
    static int phase = 0;
    for (int c = 0; c < ms / 20; ++c) {
        std::vector<int16_t> v(N);
        for (size_t i = 0; i < N; ++i, ++phase) {
            if (mark) { v[i] = static_cast<int16_t>(mark); continue; }
            int s = g.noise(100);
            if (voice) s += static_cast<int>(6000 * std::sin(2 * M_PI * 300 * phase / 16000.0));
            v[i] = static_cast<int16_t>(s);
        }
        out.push_back(v);
    }
    return out;
}

// 窓が閉じたときの (閉じた 20 ms の番号, 長さ)。guard_ms: 先頭のその長さは自分の音（guard）
struct Closed { int at; size_t len; std::vector<int16_t> win; };
static std::vector<Closed> run(const std::vector<std::vector<int16_t>> &cs, Mode mode, int guard_from = -1, int guard_to = -1) {
    WindowCutter w;
    std::vector<Closed> out;
    for (int i = 0; i < static_cast<int>(cs.size()); ++i) {
        const bool guard = i >= guard_from && i < guard_to;
        if (w.feed(cs[i].data(), guard, mode)) out.push_back({i, w.length(), std::vector<int16_t>(w.window(), w.window() + w.length())});
    }
    return out;
}

static void append(std::vector<std::vector<int16_t>> &a, const std::vector<std::vector<int16_t>> &b) { a.insert(a.end(), b.begin(), b.end()); }

static int wav_mode(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    fseek(f, 44, SEEK_SET);   // shortcut: 標準の 44 B のヘッダだけを読み飛ばす。拡張チャンクのある WAV は ffmpeg などで直してから渡す
    std::vector<int16_t> pcm;
    int16_t b[4096];
    for (size_t k; (k = fread(b, 2, 4096, f)) > 0;) pcm.insert(pcm.end(), b, b + k);
    fclose(f);
    WindowCutter w;
    for (size_t i = 0; i + N <= pcm.size(); i += N)
        if (w.feed(&pcm[i], false, Mode::Standby))
            printf("窓: 閉じた %.2f s / 長さ %.2f s（始まり %.2f s）\n", (i + N) / 16000.0, w.length() / 16000.0, (i + N - w.length()) / 16000.0);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return wav_mode(argv[1]);
    Sig g;

    {   // 1. 静かな中の 0.8 s の声: 話し終わりの 0.2 s 後に閉じ、窓は 0.5 s 前から（0.5 + 0.8 + 0.2 ≒ 1.5 s）
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 800, true));
        append(cs, chunks(g, 1000, false));
        const auto r = run(cs, Mode::Standby);
        assert(r.size() == 1);
        assert(r[0].at == 75 + 40 + 9);                       // 声の 40 個の後、静けさ 10 個目で閉じる
        assert(r[0].len == WindowCutter::kPre + 50 * N);       // 前置き 0.5 s + 声 0.8 s + 静けさ 0.2 s
    }
    {   // 2. 3 s より長い声: 3 s で閉じる
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 4000, true));
        const auto r = run(cs, Mode::Standby);
        assert(!r.empty() && r[0].len == WindowCutter::kWindow);
    }
    {   // 3. 一瞬の音（0.1 s。0.2 s に足りない）は言葉と見ない: 静けさで閉じず、3 s まで待つ
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 100, true));
        append(cs, chunks(g, 3000, false));
        const auto r = run(cs, Mode::Standby);
        assert(r.size() == 1 && r[0].len == WindowCutter::kWindow);
    }
    {   // 4. 聞き取りは静けさ 0.5 s で閉じる（待受は 0.2 s）
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 800, true));
        append(cs, chunks(g, 1000, false));
        const auto r = run(cs, Mode::Command);
        assert(r.size() == 1 && r[0].at == 75 + 40 + 24);
    }
    // 自分の音（guard）: 目印 7777 の 20 ms を guard として渡し、その直後に声を出す
    {   // 5. 待受: guard の後 0.5 s の新しい音がたまるまで立ち上がりを判定しない。窓に自分の音が入らない
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 1000, false, 7777));              // 75..124 は自分の音
        append(cs, chunks(g, 100, false));                     // 0.1 s 後に
        append(cs, chunks(g, 800, true));                      // 声
        append(cs, chunks(g, 1000, false));
        const auto r = run(cs, Mode::Standby, 75, 125);
        assert(r.size() == 1);
        for (int16_t v : r[0].win) assert(v != 7777);
        assert(r[0].len <= (5 + 40 + 10) * N);                 // 窓は guard の後の新しい音だけ（0.1 + 0.8 + 0.2 s 以内）
    }
    {   // 6. 聞き取り: guard の直後の短い返事（0.3 s）も取りこぼさない。足りない前置きは無音で埋める（自分の音は入らない）
        auto cs = chunks(g, 1500, false);
        append(cs, chunks(g, 1000, false, 7777));
        append(cs, chunks(g, 300, true));                      // すぐ答えた
        append(cs, chunks(g, 1000, false));
        const auto r = run(cs, Mode::Command, 75, 125);
        assert(r.size() == 1);
        assert(r[0].len == WindowCutter::kPre + (15 + 25) * N);   // 長さは前置き込み。足りない頭は無音
        for (int16_t v : r[0].win) assert(v != 7777);
        for (size_t i = 0; i < WindowCutter::kPre - N; ++i) assert(r[0].win[i] == 0);   // 無音で埋めた前置き
    }
    {   // 7. 背景が大きくても、背景 + 12 dB を超えた声で立ち上がる（雑音だけでは立ち上がらない）
        Sig loud;
        std::vector<std::vector<int16_t>> cs;
        for (int c = 0; c < 200; ++c) {   // 振幅 1500 の雑音だけ 4 s
            std::vector<int16_t> v(N);
            for (auto &x : v) x = loud.noise(1500);
            cs.push_back(v);
        }
        assert(run(cs, Mode::Standby).empty());
    }
    std::puts("ok");
    return 0;
}

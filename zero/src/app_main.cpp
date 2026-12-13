// nonkiai-zero: Cardputer Zero の APPLaunch のアプリ。上に顔、その下にしゃべった文と入力欄。
// キーボードのローマ字をひらがなにし（firmware/main/romaji_kana.h）、Enter でしゃべる。BS で 1 字、` で全部消す。ESC でランチャーに戻る。
// 画面は APPLAUNCH_LINUX_FBDEV_DEVICE（無ければ /dev/fb0。320×170 RGB565）、キーは APPLAUNCH_LINUX_KEYBOARD_DEVICE
// （無ければ名前が tca8418 の evdev）。音は PulseAudio（PipeWire）。
// 試験用: --keys "konnnichiha\n"（起動後にその字を打ったことにする。\n は Enter、\e は ESC）
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H
#include <pulse/simple.h>

#include "esp_timer.h"
#include "listen.h"
#include "nk_tts.h"
#include "romaji_kana.h"

namespace {

volatile sig_atomic_t g_stop = 0;   // SIGTERM / SIGINT（ランチャーや timeout が止めた）: ループを抜けて、音量を戻してから終わる

constexpr int kSampleRate = 22050;
constexpr size_t kMaxUnits = 50;    // 入力欄のかなの単位の上限。句点の無い文は 1 回で合成し、その ids は NK_IDS_CAP（259）に入らなければならない（かな 1 字 ≒ 4〜5 ids）

uint16_t rgb(int r, int g, int b) { return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
const uint16_t kBlack = 0, kWhite = 0xFFFF, kCyan = rgb(0, 220, 255), kYellow = rgb(255, 220, 0), kGrey = rgb(90, 90, 90),
               kOrange = rgb(255, 150, 0);

// ---- 画面（裏の画像に描き、まとめて fb へ写す）----
struct Screen {
    int fd = -1, w = 0, h = 0, stride = 0;
    uint8_t *mem = nullptr;
    size_t len = 0;
    std::vector<uint16_t> buf;

    bool open(const char *path) {
        fd = ::open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) { perror(path); return false; }
        fb_var_screeninfo v{};
        fb_fix_screeninfo f{};
        if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 16) {
            fprintf(stderr, "%s: RGB565 の fb ではない\n", path);
            return false;
        }
        w = static_cast<int>(v.xres), h = static_cast<int>(v.yres), stride = static_cast<int>(f.line_length);
        len = f.smem_len;
        mem = static_cast<uint8_t *>(mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
        if (mem == MAP_FAILED) { perror("mmap fb"); return false; }
        buf.assign(static_cast<size_t>(w) * h, kBlack);
        return true;
    }
    void present() {
        for (int y = 0; y < h; ++y) memcpy(mem + static_cast<size_t>(y) * stride, &buf[static_cast<size_t>(y) * w], static_cast<size_t>(w) * 2);
    }
    void px(int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < w && y < h) buf[static_cast<size_t>(y) * w + x] = c; }
    void rect(int x, int y, int rw, int rh, uint16_t c) { for (int j = y; j < y + rh; ++j) for (int i = x; i < x + rw; ++i) px(i, j, c); }
    void circle(int cx, int cy, int r, uint16_t c) {
        for (int j = -r; j <= r; ++j) for (int i = -r; i <= r; ++i) if (i * i + j * j <= r * r) px(cx + i, cy + j, c);
    }
    void line(int x0, int y0, int x1, int y1, int th, uint16_t c) {   // 太さ th の線（点ごとに小さな四角を置く）
        const int n = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
        for (int k = 0; k <= n; ++k) {
            const int x = x0 + (n ? (x1 - x0) * k / n : 0), y = y0 + (n ? (y1 - y0) * k / n : 0);
            rect(x - th / 2, y - th / 2, th, th, c);
        }
    }
};

// ---- 日本語の字（FreeType + Noto Sans CJK）----
struct Font {
    FT_Library lib = nullptr;
    FT_Face face = nullptr;
    int px_size = 16;
    struct Glyph { int w, h, left, top, adv; std::vector<uint8_t> a; };
    std::map<uint32_t, Glyph> cache;

    bool open(const char *path, int size) {
        // .ttc の 0 番が Noto Sans CJK JP（fc-match "Noto Sans CJK JP" で確かめた）
        if (FT_Init_FreeType(&lib) || FT_New_Face(lib, path, 0, &face)) return false;
        px_size = size;
        FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(size));
        return true;
    }
    const Glyph &glyph(uint32_t cp) {
        auto it = cache.find(cp);
        if (it != cache.end()) return it->second;
        Glyph g{0, 0, 0, 0, px_size / 2, {}};
        if (FT_Load_Char(face, cp, FT_LOAD_RENDER) == 0) {
            const FT_GlyphSlot s = face->glyph;
            g = {static_cast<int>(s->bitmap.width), static_cast<int>(s->bitmap.rows), s->bitmap_left, s->bitmap_top,
                 static_cast<int>(s->advance.x >> 6), {}};
            for (int y = 0; y < g.h; ++y)
                g.a.insert(g.a.end(), s->bitmap.buffer + y * s->bitmap.pitch, s->bitmap.buffer + y * s->bitmap.pitch + g.w);
        }
        return cache.emplace(cp, std::move(g)).first->second;
    }
};

std::vector<uint32_t> utf8_cps(const std::string &s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t cp = n == 1 ? c : c & (0x3F >> (n - 1));
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | (static_cast<uint8_t>(s[i + k]) & 0x3F);
        out.push_back(cp);
        i += static_cast<size_t>(n);
    }
    return out;
}

int text_width(Font &f, const std::vector<uint32_t> &cps) {
    int w = 0;
    for (uint32_t cp : cps) w += f.glyph(cp).adv;
    return w;
}

// (x, base) から描き、右端 xmax を超えたら打ち切る。描いた後の x を返す
int draw_text(Screen &s, Font &f, int x, int base, int xmax, const std::vector<uint32_t> &cps, uint16_t color) {
    const int r = color >> 11, g = (color >> 5) & 0x3F, b = color & 0x1F;
    for (uint32_t cp : cps) {
        const Font::Glyph &gl = f.glyph(cp);
        if (x + gl.adv > xmax) break;
        for (int y = 0; y < gl.h; ++y)
            for (int i = 0; i < gl.w; ++i) {
                const int a = gl.a[static_cast<size_t>(y) * gl.w + i];
                if (a == 0) continue;
                const int px = x + gl.left + i, py = base - gl.top + y;
                if (px < 0 || py < 0 || px >= s.w || py >= s.h) continue;
                const uint16_t d = s.buf[static_cast<size_t>(py) * s.w + px];
                const int dr = d >> 11, dg = (d >> 5) & 0x3F, db = d & 0x1F;
                s.buf[static_cast<size_t>(py) * s.w + px] = static_cast<uint16_t>(
                    ((dr + (r - dr) * a / 255) << 11) | ((dg + (g - dg) * a / 255) << 5) | (db + (b - db) * a / 255));
            }
        x += gl.adv;
    }
    return x;
}

// 先頭から 1 字ずつ落として width に収める（頭に「…」）
std::vector<uint32_t> fit_tail(Font &f, std::vector<uint32_t> cps, int width) {
    if (text_width(f, cps) <= width) return cps;
    const uint32_t ell = 0x2026;
    while (!cps.empty() && text_width(f, cps) + f.glyph(ell).adv > width) cps.erase(cps.begin());
    cps.insert(cps.begin(), ell);
    return cps;
}

// ---- 声（合成と再生は別のスレッド。口の開きは、いま鳴っている音の大きさで決める）----
struct Voice {
    pa_simple *pa = nullptr;
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> queue;
    std::deque<std::pair<int64_t, float>> levels;   // (鳴る時刻 us, RMS)
    std::atomic<bool> abort{false}, quit{false}, busy{false}, failed{false};   // failed: 最後の文を合成できなかった（画面に出す）
    // 鳴らし終わりを待つ。pa_simple_drain は止められないので、渡した音が鳴り終わる時刻（今 + 再生の遅れ）まで 20 ms ずつ待ち、
    // 止める指示（abort）が来たら捨てる。捨てたら、捨てた音の口の動き（levels）も消す
    void finish_playback() {
        const int64_t end = esp_timer_get_time() + static_cast<int64_t>(pa_simple_get_latency(pa, nullptr));
        while (!abort && esp_timer_get_time() < end) usleep(20000);
        if (abort) {
            pa_simple_flush(pa, nullptr);
            std::lock_guard<std::mutex> l(mu);
            levels.clear();
        } else {
            pa_simple_drain(pa, nullptr);   // 残りはわずか（鳴り終わる時刻の後）
        }
    }

    bool start() {
        const pa_sample_spec ss = {PA_SAMPLE_S16LE, kSampleRate, 1};
        int err = 0;
        pa = pa_simple_new(nullptr, "nonkiai", PA_STREAM_PLAYBACK, nullptr, "voice", &ss, nullptr, nullptr, &err);
        if (!pa) { fprintf(stderr, "pa_simple_new: %d\n", err); return false; }
        th = std::thread([this] { run(); });
        return true;
    }
    void say(const std::string &text) {
        std::lock_guard<std::mutex> l(mu);
        queue.push_back(text);
        cv.notify_one();
    }
    void stop() {
        std::lock_guard<std::mutex> l(mu);   // 取り出しと同じ排他の中で立てる（取り出した直後に止めても、次の abort = false に消されない）
        abort = true;
        queue.clear();
    }
    void shutdown() {
        quit = true;
        stop();
        cv.notify_one();
        if (th.joinable()) th.join();
        if (pa) pa_simple_free(pa);
    }
    bool speaking() {
        std::lock_guard<std::mutex> l(mu);
        return busy || !queue.empty();
    }
    float level_now() {
        const int64_t now = esp_timer_get_time();
        std::lock_guard<std::mutex> l(mu);
        while (levels.size() > 1 && levels[1].first <= now) levels.pop_front();
        if (levels.empty() || levels.front().first > now || now - levels.front().first > 50000) return 0.0f;
        return levels.front().second;
    }
    static bool on_samples(const int16_t *in, size_t n, size_t, void *u) {
        auto *v = static_cast<Voice *>(u);
        // 声を 1.4 倍（+3 dB）にする。合成の山は 0.65 FS ほどなので、割れるのは山のごく一部（そこは切る）
        std::vector<int16_t> boosted(in, in + n);
        for (int16_t &x : boosted) x = static_cast<int16_t>(std::clamp(static_cast<int>(x * 1.4f), -32767, 32767));
        const int16_t *s = boosted.data();
        for (size_t off = 0; off < n && !v->abort; off += 512) {
            const size_t m = std::min<size_t>(512, n - off);
            double sum = 0;
            for (size_t i = 0; i < m; ++i) sum += static_cast<double>(s[off + i]) * s[off + i];
            if (pa_simple_write(v->pa, s + off, m * 2, nullptr) < 0) return false;
            const int64_t lat = static_cast<int64_t>(pa_simple_get_latency(v->pa, nullptr));
            const int64_t at = esp_timer_get_time() + lat - static_cast<int64_t>(m) * 1000000 / kSampleRate;
            std::lock_guard<std::mutex> l(v->mu);
            v->levels.emplace_back(at, static_cast<float>(std::sqrt(sum / m)));
        }
        return !v->abort;
    }
    // 歌（firmware の voice_player.cpp の do_sing と同じ順）:「歌を歌うね。」（間 0.8 s）「<曲名>。」「3、2、1。」のあと、句ごとに合成しながら歌う。
    // 合成（このスレッド）が句を足すたびに on_ready が呼ばれ、鳴らすスレッドが start_at の時刻から pcm[0..ready) を順に鳴らす
    struct SingPlay {
        std::mutex mu;
        std::condition_variable cv;
        const int16_t *pcm = nullptr;
        size_t total = 0, ready = 0;
        int64_t start_at = 0;
        bool done = false;
    };
    static inline std::atomic<bool> *s_abort_flag = nullptr;
    static bool sing_should_abort() { return s_abort_flag && s_abort_flag->load(); }
    static void sing_ready(void *ctx, const int16_t *pcm, size_t total, size_t ready, int64_t start_at_us) {
        auto *sp = static_cast<SingPlay *>(ctx);
        std::lock_guard<std::mutex> l(sp->mu);
        if (!sp->pcm) sp->start_at = start_at_us;
        sp->pcm = pcm, sp->total = total, sp->ready = ready;
        sp->cv.notify_one();
    }
    void speak_now(const char *text) { if (!abort) nk_tts_synthesize_text_stream(text, on_samples, this); }
    void sing(const std::string &score) {
        char title[64], line[96];
        speak_now("歌を歌うね。");
        const std::vector<int16_t> gap(kSampleRate * 8 / 10, 0);
        if (!abort) on_samples(gap.data(), gap.size(), gap.size(), this);
        if (nk_tts_sing_title(score.c_str(), title, sizeof title)) { snprintf(line, sizeof line, "%s。", title); speak_now(line); }
        speak_now("3、2、1。");
        SingPlay sp;
        std::thread player([&] {
            size_t played = 0;
            std::unique_lock<std::mutex> l(sp.mu);
            for (;;) {
                if (abort) return;
                if (sp.pcm && sp.ready > played && esp_timer_get_time() >= sp.start_at) {
                    const int16_t *p = sp.pcm + played;
                    const size_t n = std::min<size_t>(sp.ready - played, 4096), total = sp.total;
                    l.unlock();
                    const bool ok = on_samples(p, n, total, this);
                    l.lock();
                    if (!ok) { abort = true; return; }   // 鳴らせない（PulseAudio の失敗）: 残りの合成も止める
                    played += n;
                    continue;
                }
                if (sp.done) {
                    if (!sp.pcm || played >= sp.ready) return;
                    sp.start_at = 0;   // 合成が終わった（残りはすぐ鳴らす）
                    continue;
                }
                sp.cv.wait_for(l, std::chrono::milliseconds(10));   // 句が足されるか、鳴らし始める時刻を待つ
            }
        });
        int16_t *pcm = nullptr;
        size_t n = 0;
        nk_sing_report_t rep{};
        s_abort_flag = &abort;
        const esp_err_t r = abort ? ESP_FAIL : nk_tts_sing_render(score.c_str(), 5 /* firmware の kSongDefaultKey */, &pcm, &n,
                                                                    sing_should_abort, &rep, sing_ready, &sp);
        {
            std::lock_guard<std::mutex> l(sp.mu);
            if (r == ESP_OK) sp.pcm = pcm, sp.total = n, sp.ready = n;
            sp.done = true;
            sp.cv.notify_one();
        }
        player.join();
        fprintf(stderr, "[SING] %s 句 %d / 曲 %u ms / 合成 %u ms / 合成÷音の最大 %.3f %s\n", r == ESP_OK ? "完了" : "失敗",
                rep.phrases, (unsigned)rep.audio_ms, (unsigned)rep.synth_ms, rep.worst_x1000 / 1000.0, rep.error);
        free(pcm);
    }
    void run() {
        for (;;) {
            std::string text;
            {
                std::unique_lock<std::mutex> l(mu);
                cv.wait(l, [this] { return quit || !queue.empty(); });
                if (quit) return;
                text = queue.front();
                queue.pop_front();
                busy = true;   // 取り出すのと同じ排他の中で立てる（speaking() が隙間で偽にならない）
                abort = false;
            }
            if (text == kCueStart || text == kCueEnd) {   // 合図の 2 音（正弦波。頭と尻を 5 ms で絞って、ぷつっと鳴らないようにする）
                const bool start = text == kCueStart;
                std::vector<int16_t> pcm;
                for (const auto &[hz, ms] : {std::pair<int, int>{start ? 660 : 990, 100}, {start ? 990 : 660, 150}}) {
                    const int n = kSampleRate * ms / 1000, fade = kSampleRate / 200;
                    for (int i = 0; i < n; ++i) {
                        const float env = std::min({1.0f, i / static_cast<float>(fade), (n - i) / static_cast<float>(fade)});
                        pcm.push_back(static_cast<int16_t>(12000.0f * env * std::sin(2.0f * static_cast<float>(M_PI) * hz * i / kSampleRate)));
                    }
                }
                on_samples(pcm.data(), pcm.size(), pcm.size(), this);
                finish_playback();
                busy = false;
                continue;
            }
            if (text.rfind(kSingRequest, 0) == 0) {   // kSingRequest + 曲のテキスト
                sing(text.substr(strlen(kSingRequest)));
                finish_playback();
                busy = false;
                continue;
            }
            const esp_err_t r = nk_tts_synthesize_text_stream(text.c_str(), on_samples, this);
            finish_playback();
            if (r != ESP_OK && !abort) { fprintf(stderr, "合成に失敗: %s\n", esp_err_to_name(r)); failed = true; }
            busy = false;
        }
    }
};

// ---- キー（evdev）----
int open_keyboard() {
    if (const char *p = getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"); p && *p) {
        const int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    for (int i = 0; i < 32; ++i) {
        char path[32], name[128] = {0};
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name), name);
        if (strstr(name, "tca8418")) return fd;
        close(fd);
    }
    return -1;
}

// Linux のキーコード → 打った字（Shift つき）。字にならないキーは 0
char key_char(int code, bool shift) {
    static const char *const kRows[][2] = {
        {"1234567890-=", "!@#$%^&*()_+"},   // KEY_1(2) .. KEY_EQUAL(13)
        {"qwertyuiop[]", "QWERTYUIOP{}"},   // KEY_Q(16) .. KEY_RIGHTBRACE(27)
        {"asdfghjkl;'`", "ASDFGHJKL:\"~"},  // KEY_A(30) .. KEY_GRAVE(41)
        {"\\zxcvbnm,./", "|ZXCVBNM<>?"},    // KEY_BACKSLASH(43) .. KEY_SLASH(53)
    };
    static const int kStart[] = {KEY_1, KEY_Q, KEY_A, KEY_BACKSLASH};
    if (code == KEY_SPACE) return ' ';
    for (int r = 0; r < 4; ++r) {
        const int i = code - kStart[r];
        if (i >= 0 && i < static_cast<int>(strlen(kRows[r][0]))) return kRows[r][shift ? 1 : 0][i];
    }
    return 0;
}

// バッテリー（/sys/class/power_supply の type が Battery のもの。Cardputer Zero は bq27220-0）。読めなければ capacity < 0
struct Battery { int capacity = -1; bool charging = false; };
Battery read_battery() {
    Battery b;
    for (const char *dir : {"/sys/class/power_supply/bq27220-0", "/sys/class/power_supply/BAT0"}) {
        auto read = [&](const char *name) {
            char path[128], buf[32] = {0};
            snprintf(path, sizeof path, "%s/%s", dir, name);
            FILE *f = fopen(path, "r");
            if (!f) return std::string();
            if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
            fclose(f);
            return std::string(buf, strcspn(buf, "\n"));
        };
        const std::string cap = read("capacity");
        if (cap.empty()) continue;
        b.capacity = std::clamp(atoi(cap.c_str()), 0, 100);
        b.charging = read("status") == "Charging";
        break;
    }
    return b;
}

}  // namespace

int main(int argc, char **argv) {
    std::string test_keys;
    for (int i = 1; i < argc; ++i)
        if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) test_keys = argv[++i];
    for (size_t p; (p = test_keys.find("\\n")) != std::string::npos;) test_keys.replace(p, 2, "\n");
    for (size_t p; (p = test_keys.find("\\e")) != std::string::npos;) test_keys.replace(p, 2, "\x1b");

    struct sigaction sa{};
    sa.sa_handler = [](int) { g_stop = 1; };
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    Screen scr;
    const char *fb = getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    if (!scr.open(fb && *fb ? fb : "/dev/fb0")) return 1;
    Font font_l, font_s;
    const char *ttc = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc";
    if (!font_l.open(ttc, 20) || !font_s.open(ttc, 16)) { fprintf(stderr, "font %s\n", ttc); return 1; }
    const int kbd = open_keyboard();
    if (kbd < 0) fprintf(stderr, "キーボードが見つからない\n");

    // 起動中の表示
    scr.rect(0, 0, scr.w, scr.h, kBlack);
    draw_text(scr, font_s, 8, scr.h / 2, scr.w, utf8_cps("のんきちゃんを起こしています…"), kCyan);
    scr.present();
    if (nk_tts_init() != ESP_OK) {
        draw_text(scr, font_s, 8, scr.h / 2 + 24, scr.w, utf8_cps("声の準備に失敗しました（ESC で戻る）"), kOrange);
        scr.present();
    }
    // 出力（PipeWire）の音量を、起動しているあいだだけ 100 % にする（既定の 60 % では内蔵スピーカーの声が小さい）。終わるときに元に戻す
    // 元の音量はチャンネルごとの生の値（例 "39322 39322"）で持つ（左右が違う設定も、% への丸めもなく戻す）
    // 戻す先は、上げた時の出力の名前で決める（途中で既定の出力が替わっても、上げた出力を戻す）。名前は英数字と . _ - : だけを system に渡す
    std::string sink, saved_volume;
    if (FILE *p = popen("pactl get-default-sink 2>/dev/null", "r")) {
        char b[256] = {0};
        if (fgets(b, sizeof b, p)) sink.assign(b, strcspn(b, "\n"));
        pclose(p);
        if (sink.empty() || sink.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-:") != std::string::npos) sink.clear();
    }
    if (!sink.empty())
    if (FILE *p = popen(("pactl get-sink-volume " + sink + " 2>/dev/null | head -1 | grep -oE ': [0-9]+ /' | grep -oE '[0-9]+' | tr '\\n' ' '").c_str(), "r")) {
        char b[256] = {0};
        if (fgets(b, sizeof b, p)) saved_volume = b;
        pclose(p);
        while (!saved_volume.empty() && saved_volume.back() == ' ') saved_volume.pop_back();
        if (saved_volume.find_first_not_of("0123456789 ") != std::string::npos) saved_volume.clear();   // 数とすき間だけを system に渡す
    }
    if (!saved_volume.empty()) (void)!system(("pactl set-sink-volume " + sink + " 100% 2>/dev/null").c_str());
    Voice voice;
    const bool voice_ok = nk_tts_is_ready() && voice.start();

    nk::RomajiInput input;
    std::string said, status = voice_ok ? "" : "声が使えません";
    // 起動語で呼ばれたときの返事（聞き取りのスレッドから来る。画面の文は ui_mu で守る）
    std::mutex ui_mu;
    // 歌える曲（/usr/share/nonkiai/songs/*.txt。firmware/data/songs の日本語の 3 曲）
    std::vector<std::string> songs;
    {
        const char *d = getenv("NONKIAI_DATA");
        const std::string dir = std::string(d && *d ? d : "/usr/share/nonkiai") + "/songs/";
        for (const char *name : {"S01_jingle_bells_ja.txt", "S02_donguri_korokoro.txt", "S03_haru_yo_koi.txt"})
            if (FILE *f = fopen((dir + name).c_str(), "rb")) {
                std::string t;
                char b[4096];
                for (size_t k; (k = fread(b, 1, sizeof b, f)) > 0;) t.append(b, k);
                fclose(f);
                songs.push_back(t);
            }
    }
    std::mt19937 song_rng(static_cast<uint32_t>(esp_timer_get_time()));
    std::mutex song_mu;   // キー（このスレッド）と聞き取りのスレッドの両方から呼ばれる
    // 曲を選んで歌う。画面の文は「♪ 曲名」。interrupt: 話している途中のものを止めて歌う（キー）。偽なら待ち行列の後ろに足す（聞き取り: 先に「ポピ」を鳴らす）
    auto sing = [&](bool interrupt) -> std::string {
        std::lock_guard<std::mutex> l(song_mu);
        if (songs.empty()) { voice.say("ごめんね、歌える曲がないの"); return "歌える曲がない（songs/）"; }
        const std::string &score = songs[song_rng() % songs.size()];
        if (interrupt) voice.stop();
        voice.say(std::string(kSingRequest) + score);
        char title[64] = "";
        nk_tts_sing_title(score.c_str(), title, sizeof title);
        return std::string("♪ ") + title;
    };
    Listener listener;
    const bool listen_ok = voice_ok && listener.start([&] { return voice.speaking(); },
        [&](const std::string &heard, const std::string &reply) {
            if (reply.empty()) return;
            if (reply == kSingRequest) {
                const std::string shown = sing(false);
                std::lock_guard<std::mutex> l(ui_mu);
                said = shown;
                return;
            }
            voice.say(reply);
            if (reply == kCueStart || reply == kCueEnd) return;   // 合図の音は画面の文を変えない
            std::lock_guard<std::mutex> l(ui_mu);
            said = heard.empty() ? reply : "「" + heard + "」" + reply;
        });
    if (voice_ok && !listen_ok) status = "起動語は使えません（stt32w.bin）";
    bool shift = false, running = true;
    std::mt19937 rng(static_cast<uint32_t>(esp_timer_get_time()));
    int64_t next_blink = esp_timer_get_time() + 2000000, blink_until = 0;

    auto on_char = [&](char c) {
        status.clear();
        if (c == 0x1b) { running = false; return; }
        if (c == '\n') {
            input.flush();
            const std::string text = input.text();
            if (text.empty()) return;
            if (!voice_ok) { status = "声が使えません"; return; }
            if (text == "うたって" || text == "うたって。") {   // 「歌って」と打ったら歌う
                const std::string shown = sing(true);
                input.clear();
                std::lock_guard<std::mutex> l(ui_mu);
                said = shown;
                return;
            }
            voice.stop();   // 話している途中なら止めて、新しい文を話す
            voice.say(text);
            std::lock_guard<std::mutex> l(ui_mu);
            said = text;
            input.clear();
            return;
        }
        if (c == '\b') { input.backspace(); return; }
        if (c == '`' || c == '~') { input.clear(); return; }
        if (static_cast<unsigned char>(c) < 0x20) return;
        if (!input.feed_within(c, kMaxUnits, SIZE_MAX)) status = "これ以上は入りません";
    };
    for (char c : test_keys) on_char(c);

    const int face_h = 98;
    constexpr int64_t kEscHoldUs = 3000000;
    int64_t esc_since = 0;                 // ESC を押し始めた時刻（離していれば 0）
    Battery battery = read_battery();
    int64_t battery_at = esp_timer_get_time();
    while (running && !g_stop) {
        // キー
        if (kbd >= 0) {
            pollfd pfd{kbd, POLLIN, 0};
            if (poll(&pfd, 1, 33) > 0) {
                input_event ev[32];
                const ssize_t n = read(kbd, ev, sizeof ev);
                for (ssize_t i = 0; i < n / static_cast<ssize_t>(sizeof ev[0]); ++i) {
                    if (ev[i].type != EV_KEY) continue;
                    const int code = ev[i].code, val = ev[i].value;
                    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { shift = val != 0; continue; }
                    if (code == KEY_ESC) {
                        // 公式のアプリと同じく 3 s 押し続けるとランチャーに戻る（"Hold ESC 3s to return home"）。短く押したら話しているのを止めるだけ
                        if (val == 1) { esc_since = esp_timer_get_time(); voice.stop(); }
                        else if (val == 0) esc_since = 0;
                        continue;
                    }
                    if (val == 0) continue;                       // 離した
                    else if (code == KEY_ENTER) { if (val == 1) on_char('\n'); }
                    else if (code == KEY_BACKSPACE) on_char('\b');   // 押しっぱなしでも続けて消す
                    else if (val == 1) { const char c = key_char(code, shift); if (c) on_char(c); }
                }
            }
        } else {
            usleep(33000);
        }

        // 顔（firmware/main/main.cpp の draw_face と同じ形を、scale k で大きくする）
        const int64_t now = esp_timer_get_time();
        if (esc_since && now - esc_since >= kEscHoldUs) break;   // ESC の長押し: ランチャーに戻る
        if (now - battery_at >= 10000000) { battery = read_battery(); battery_at = now; }   // 10 s ごと
        if (now >= next_blink) { blink_until = now + 150000; next_blink = now + 2500000 + static_cast<int64_t>(rng() % 3500000); }
        const bool blinking = now < blink_until;
        const bool mouth_open = voice.level_now() > 1200.0f;
        const float k = 1.45f;
        auto K = [k](float v) { return static_cast<int>(std::lround(v * k)); };
        const int cx = scr.w / 2, cy = (face_h - K(49)) / 2 + K(14);
        scr.rect(0, 0, scr.w, scr.h, kBlack);
        if (blinking) {
            scr.line(cx - K(29), cy - K(6), cx - K(13), cy - K(6), 3, kWhite);
            scr.line(cx + K(13), cy - K(6), cx + K(29), cy - K(6), 3, kWhite);
        } else {
            scr.circle(cx - K(21), cy - K(7), K(7), kWhite);
            scr.circle(cx + K(21), cy - K(7), K(7), kWhite);
        }
        if (mouth_open) scr.rect(cx - K(11), cy + K(17), K(22), K(18), kWhite);
        else scr.line(cx - K(11), cy + K(23), cx + K(11), cy + K(23), 3, kWhite);

        // 左上: 戻り方（公式のアプリの "Hold ESC to exit" と同じ）
        draw_text(scr, font_s, 4, 16, scr.w, utf8_cps("ESC長押し:戻る"), kGrey);
        // バッテリー（右上）。充電中は「充電」、15 % 以下は橙
        if (battery.capacity >= 0) {
            const std::vector<uint32_t> bt = utf8_cps((battery.charging ? "充電 " : "") + std::to_string(battery.capacity) + "%");
            draw_text(scr, font_s, scr.w - 4 - text_width(font_s, bt), 16, scr.w, bt, battery.capacity <= 15 && !battery.charging ? kOrange : kGrey);
        }

        // しゃべった文（か、知らせ）と入力欄 2 行
        const int top = face_h;
        std::string said_now;
        { std::lock_guard<std::mutex> l(ui_mu); said_now = said; }
        const bool listening = listen_ok && listener.state() == Listener::State::Listening && !voice.speaking();
        if (voice.failed.exchange(false)) status = "うまく話せませんでした（文を短くしてね）";
        if (esc_since) {
            const int left = static_cast<int>((kEscHoldUs - (now - esc_since) + 999999) / 1000000);
            draw_text(scr, font_s, 4, top + 15, scr.w - 4, utf8_cps("ESC を押し続けると戻ります（あと " + std::to_string(left) + " 秒）"), kYellow);
        } else if (listening) draw_text(scr, font_s, 4, top + 15, scr.w - 4, utf8_cps("聞いてるよ…"), kYellow);
        else if (!status.empty()) draw_text(scr, font_s, 4, top + 15, scr.w - 4, fit_tail(font_s, utf8_cps(status), scr.w - 8), kOrange);
        else draw_text(scr, font_s, 4, top + 15, scr.w - 4,
                       fit_tail(font_s, utf8_cps(said_now.empty() ? "「のんきちゃん」か、打ってEnter" : said_now), scr.w - 8),
                       voice.busy ? kCyan : kGrey);
        scr.rect(0, top + 21, scr.w, 1, kGrey);
        // 入力欄: 末尾が見えるよう、2 行に入る分だけ（頭を落とす）
        const std::vector<uint32_t> pend = utf8_cps(input.pending + "_");
        const int line_w = scr.w - 8;
        std::vector<uint32_t> kana = fit_tail(font_l, utf8_cps(input.text()), 2 * line_w - text_width(font_l, pend) - font_l.px_size);
        std::vector<uint32_t> all = kana;
        all.insert(all.end(), pend.begin(), pend.end());
        size_t split = all.size();   // 1 行目に入る字数
        for (int w = 0, i = 0; i < static_cast<int>(all.size()); ++i) {
            w += font_l.glyph(all[i]).adv;
            if (w > line_w) { split = static_cast<size_t>(i); break; }
        }
        int x = 4, base = top + 44;
        for (size_t i = 0; i < all.size(); ++i) {
            if (i == split) { x = 4; base += 25; }
            x = draw_text(scr, font_l, x, base, scr.w, {all[i]}, i < kana.size() ? kWhite : kYellow);
        }
        scr.present();
    }
    // 先に音量を戻して画面を消す。PulseAudio の読み書き（pa_simple_read / write）は止める手段が無く、録音・再生の先が止まっていると
    // スレッドの終わりを待てないことがあるので、待つのは 3 s まで（過ぎたら SIGALRM の既定の動作でプロセスが終わり、ランチャーに戻る）
    if (!saved_volume.empty()) (void)!system(("pactl set-sink-volume " + sink + " " + saved_volume + " 2>/dev/null").c_str());
    scr.rect(0, 0, scr.w, scr.h, kBlack);
    scr.present();
    signal(SIGALRM, SIG_DFL);
    alarm(3);
    if (listen_ok) listener.stop();
    voice.shutdown();
    alarm(0);
    return 0;
}

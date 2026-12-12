// Cardputer のビルド（CONFIG_NK_BOARD_CARDPUTER）だけ: キーボードのローマ字入力をひらがなにして画面に出し、Enter でしゃべる。
// 後退（BS）で 1 字消す。左上の ` キー（Fn で ESC）で全部消す。main.cpp のループが nk_cardputer_input_poll() を 10 ms ごとに呼ぶ。
// キーボードは 74HC138 で行を選び（出力 GPIO 8/9/11 = A0〜A2）、7 本の入力（GPIO 13/15/3/4/5/6/7、押すと LOW）を読む。
// 配置と読み方は M5Cardputer ライブラリの Keyboard（初期モデル）と同じ。
#include "cardputer_input.h"

#include <M5Unified.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

#include "romaji_kana.h"
#include "serial_say_core.h"
#include "voice_config.h"
#include "voice_player.h"

namespace {

const char *const kTag = "nk-kbd";

constexpr gpio_num_t kAddrPins[3] = {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_11};
constexpr gpio_num_t kInPins[7] = {GPIO_NUM_13, GPIO_NUM_15, GPIO_NUM_3, GPIO_NUM_4, GPIO_NUM_5, GPIO_NUM_6, GPIO_NUM_7};

constexpr char kBs = 0x08, kTab = 0x09, kEnter = '\n', kFn = 0x01, kShift = 0x02, kCtrl = 0x03, kOpt = 0x04, kAlt = 0x05;
constexpr int kRows = 4, kCols = 14;
constexpr size_t kMaxUnits = 36;   // 入力欄のかなの単位の上限
// [行][列] = {普通, Shift}。キーボードの見た目どおり（上の行が 0）
constexpr char kKeys[kRows][kCols][2] = {
    {{'`', '~'}, {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'}, {'7', '&'}, {'8', '*'}, {'9', '('},
     {'0', ')'}, {'-', '_'}, {'=', '+'}, {kBs, kBs}},
    {{kTab, kTab}, {'q', 'Q'}, {'w', 'W'}, {'e', 'E'}, {'r', 'R'}, {'t', 'T'}, {'y', 'Y'}, {'u', 'U'}, {'i', 'I'}, {'o', 'O'},
     {'p', 'P'}, {'[', '{'}, {']', '}'}, {'\\', '|'}},
    {{kFn, kFn}, {kShift, kShift}, {'a', 'A'}, {'s', 'S'}, {'d', 'D'}, {'f', 'F'}, {'g', 'G'}, {'h', 'H'}, {'j', 'J'}, {'k', 'K'},
     {'l', 'L'}, {';', ':'}, {'\'', '"'}, {kEnter, kEnter}},
    {{kCtrl, kCtrl}, {kOpt, kOpt}, {kAlt, kAlt}, {'z', 'Z'}, {'x', 'X'}, {'c', 'C'}, {'v', 'V'}, {'b', 'B'}, {'n', 'N'}, {'m', 'M'},
     {',', '<'}, {'.', '>'}, {'/', '?'}, {' ', ' '}},
};

bool s_prev[kRows][kCols];
nk::RomajiInput s_input;
bool s_dirty = true;
const char *s_status = "";   // 断られた理由など（決まった文だけ。確保しない）。次のキーで消える
std::string s_said;     // 最後にしゃべらせた文
uint32_t s_failures_seen = 0;
int s_battery = -1;             // バッテリーの残量 %（読めなければ -1）
int64_t s_battery_at = -10000000;   // 最後に読んだ時刻（10 s ごとに読み直す）   // voice_player_synth_failures() の前の値（増えたら「話せなかった」を出す）

void scan(bool now[kRows][kCols])
{
    std::memset(now, 0, sizeof(bool) * kRows * kCols);
    for (int i = 0; i < 8; ++i) {
        for (int b = 0; b < 3; ++b) gpio_set_level(kAddrPins[b], (i >> b) & 1);
        esp_rom_delay_us(2);
        for (int j = 0; j < 7; ++j) {
            if (gpio_get_level(kInPins[j]) != 0) continue;
            const int x = i > 3 ? 2 * j : 2 * j + 1;
            const int y = 3 - (i > 3 ? i - 4 : i);
            now[y][x] = true;
        }
    }
}

// 先頭から UTF-8 の 1 字ずつ落として、width 以内にする（入りきらないときは頭に「…」を付け、末尾を見せる）
std::string fit_tail(const std::string &text, int width)
{
    auto &d = M5.Display;
    if (d.textWidth(text.c_str()) <= width) return text;
    std::string t = text;
    while (!t.empty() && d.textWidth(("…" + t).c_str()) > width) {
        size_t n = 1;
        while (n < t.size() && (static_cast<uint8_t>(t[n]) & 0xC0) == 0x80) ++n;
        t.erase(0, n);
    }
    return "…" + t;
}

// 顔の帯（nk::kCardputerFaceHeight）の下だけを描く: 1 行目にしゃべった内容（か、断られた理由）、その下 2 行が入力欄
void draw()
{
    auto &d = M5.Display;
    const int top = nk::kCardputerFaceHeight, w = d.width();
    const int line_h = 18;
    d.startWrite();
    d.fillRect(0, top, w, d.height() - top, TFT_BLACK);
    d.setFont(&fonts::efontJA_16);
    // 起動中の進捗の表示（main.cpp の nk_boot_progress）が中央そろえ・文字の大きさを変えたままにする。左上そろえ・等倍に戻さないと、
    // 1 行目がカーソルを中心に描かれて上の顔の帯に食い込む
    d.setTextDatum(top_left);
    d.setTextSize(1);
    d.setTextWrap(false, false);
    // 1 行目の右端: バッテリーの残量（M5Unified が GPIO10 の ADC から求める。充電中かどうかは分からない）。15 % 以下は橙
    int text_w = w;
    if (s_battery >= 0) {
        char bt[16];
        snprintf(bt, sizeof bt, "%d%%", s_battery);
        const int bw = d.textWidth(bt);
        d.setTextColor(s_battery <= 15 ? TFT_ORANGE : TFT_DARKGREY, TFT_BLACK);
        d.setCursor(w - bw, top + 1);
        d.print(bt);
        text_w = w - bw - 6;
    }
    d.setCursor(0, top + 1);
    if (s_status[0] != '\0') {
        d.setTextColor(TFT_ORANGE, TFT_BLACK);
        d.print(fit_tail(s_status, text_w).c_str());
    } else {
        d.setTextColor(TFT_CYAN, TFT_BLACK);
        d.print(fit_tail(s_said.empty() ? "ローマ字で打ってEnter" : s_said, text_w).c_str());   // 案内はバッテリーの分を除いた幅（約 190 px）に入る長さ
    }
    d.drawFastHLine(0, top + line_h, w, TFT_DARKGREY);
    // 入力欄は 2 行。折り返して入りきらない分は頭を落とす（2 行ぶんの幅から 1 字の余裕を引いた幅に収める）
    const std::string pending = s_input.pending + "_";
    const std::string kana = fit_tail(s_input.text(), 2 * w - d.textWidth("あ") - d.textWidth(pending.c_str()));
    d.setTextWrap(true, false);
    d.setCursor(0, top + line_h + 3);
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.print(kana.c_str());
    d.setTextColor(TFT_YELLOW, TFT_BLACK);
    d.print(pending.c_str());
    d.endWrite();
}

void speak()
{
    s_input.flush();
    const std::string text = s_input.text();
    if (text.empty()) return;
    const nk_say_result_t r = voice_player_say_diag(text.c_str(), false);
    ESP_LOGI(kTag, "[KBD] 「%s」: %s", text.c_str(), voice_player_say_result_text(r));
    if (r == NK_SAY_OK) {
        s_input.clear();
        s_said = text;
    } else {
        s_status = voice_player_say_result_text(r);
    }
}

void on_key(char c)
{
    s_status = "";
    if (c == kEnter) { speak(); return; }
    if (c == kBs) { s_input.backspace(); return; }
    if (c == '`' || c == '~') { s_input.clear(); return; }
    if (c < 0x20) return;   // Fn・Ctrl など
    // 1 回で話せる長さ（UTF-8 で 127 B）と、句読点なしで 1 回で合成できる長さ（かな 36 字ほど。nk_tts.c の NK_MAX_IDS）を超える字は受けない
    if (!s_input.feed_within(c, kMaxUnits, nk::kSayTextMax)) s_status = "これ以上は入りません";
}

}  // namespace

void nk_cardputer_input_init(void)
{
    gpio_config_t out{};
    out.mode = GPIO_MODE_OUTPUT;
    for (gpio_num_t p : kAddrPins) out.pin_bit_mask |= 1ULL << p;
    gpio_config(&out);
    gpio_config_t in{};
    in.mode = GPIO_MODE_INPUT;
    in.pull_up_en = GPIO_PULLUP_ENABLE;
    for (gpio_num_t p : kInPins) in.pin_bit_mask |= 1ULL << p;
    gpio_config(&in);
    // Cardputer の内蔵スピーカーは小さいので、声の音量を最大にする（保存はしない。起動のたびに最大）
    voice_player_set_volume(255);
    nk_voice_config_set_volume(255);
    s_dirty = true;
}

void nk_cardputer_input_poll(void)
{
    bool now[kRows][kCols];
    scan(now);
    const bool shift = now[2][1];
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            if (now[y][x] && !s_prev[y][x]) {
                // PSRAM が無いので、合成の間は内部 SRAM がほとんど残らない（Open JTalk の一時的な確保）。キーと描画の小さな確保が
                // 失敗しても落ちないよう std::bad_alloc を受けて、そのキーは捨てる（入力は打つ前のまま。feed_within は写しを作ってから変える）
                try {
                    on_key(kKeys[y][x][shift ? 1 : 0]);
                } catch (const std::bad_alloc &) {
                    s_status = "いまは打てません（話し終わるまで待ってね）";
                }
                s_dirty = true;
            }
        }
    }
    std::memcpy(s_prev, now, sizeof(s_prev));
    if (const int64_t t = esp_timer_get_time(); t - s_battery_at >= 10000000) {
        s_battery_at = t;
        const int level = M5.Power.getBatteryLevel();   // 0〜100。読めなければ負
        if (level != s_battery) { s_battery = level < 0 ? -1 : std::min(level, 100); s_dirty = true; }
    }
    if (const uint32_t f = voice_player_synth_failures(); f != s_failures_seen) {
        s_failures_seen = f;
        s_status = "うまく話せませんでした（文を短くしてね）";   // 受け付けた後に合成できなかった（数字などで長くなった）
        s_dirty = true;
    }
    if (s_dirty) {
        try {
            draw();
            s_dirty = false;
        } catch (const std::bad_alloc &) {
            M5.Display.endWrite();   // 描けなかった。次の周期（10 ms 後）に描き直す
        }
    }
}

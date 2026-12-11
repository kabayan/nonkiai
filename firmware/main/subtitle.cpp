// DLS-093: 字幕（subtitle.h）。
// 画面の下の帯に 32 px の字で 1 行だけ出す（折り返さない）。区間（文）の文字を 1 行に入る分ずつのページに分け、
// 区間の音が鳴り始めた時刻と長さから話している位置を推し量って、その位置のページを出す。
// 位置は字の重み（かな 1・漢字 2・句読点 2 の間）で配る。モーラの数に近い目安で、話す速さの揺れの分はずれる。
#include "subtitle.h"

// DLS-284: StackChan のビルドだけ（main/CMakeLists.txt が NK_BOARD_STACKCHAN のときだけ SRCS に入れる）。nonkiai-stackchan-dev（ab4668f）の subtitle.cpp を写した。
#if CONFIG_NK_BOARD_STACKCHAN

#include <algorithm>
#include <cstring>

#include <M5Unified.hpp>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include "esp_heap_caps.h"
#include "voice_config.h"
#include "nk_tts.h"
#include "subtitle_core.h"
#include "voice_player.h"

static const char *const kTag = "nk-sub";

namespace {

constexpr int kMaxSegments = 96;      // 区間の数（天気の返事は数文。歌は句の数 NK_SING_MAX_PHRASES = 96 まで）
constexpr int kBandHeight = 40;       // 画面の下の帯の高さ（32 px の字で 1 行）
constexpr int kSideMargin = 4;
constexpr size_t kLineBytes = nk::kSubtitleLineBytes;
constexpr size_t kTextBytes = 4096;   // 歌詞（句のかなを '\n' でつなぐ。NK_SING_TEXT_BYTES = 4096）が入る大きさ。発話は 384 B まで

const lgfx::U8g2font *s_font = nullptr;

struct Segment { int64_t start_us, dur_us; };

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
char *s_text = nullptr;               // kTextBytes。PSRAM（nk_subtitle_init で取る）
bool s_active = false;
bool s_split = false;
bool s_lyrics = false;                // DLS-095: 歌詞（区間 = 句。'\n' で区切る）
float s_lyric_t0[kMaxSegments], s_lyric_dur[kMaxSegments];
int s_lyric_count = 0;
Segment s_segments[kMaxSegments];
int s_segment_count = 0;
uint32_t s_version = 0;               // begin / split / end のたびに進める（描画の側が変化を知る）

// 歌詞の句の終わり（'\n' の手前）。次の句は、その後ろから
const char *lyric_end(const char *b)
{
    const char *e = std::strchr(b, '\n');
    return e ? e : b + std::strlen(b);
}

// 区間の切り方・ページの分け方は subtitle_core.h（ホストの試験と同じ実装。DLS-317）
const char *sentence_end(const char *b) { return nk::subtitle_sentence_end(b, nk_tts_lang_en()); }
using Pages = nk::SubtitlePages;
void paginate(const char *b, size_t len, int width, Pages &pages)
{
    nk::subtitle_paginate(b, len, width, nk_tts_lang_en(), pages, [](const char *line) { return M5.Display.textWidth(line); });
}

}  // namespace

bool nk_subtitle_init(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x44), "font");
    if (part == nullptr) {
        ESP_LOGI(kTag, "font 区画が無い。字幕を出さない");
        return false;
    }
    const void *ptr = nullptr;
    esp_partition_mmap_handle_t handle;
    const esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "font 区画を貼り付けられない（%s）。字幕を出さない", esp_err_to_name(err));
        return false;
    }
    const auto *data = static_cast<const uint8_t *>(ptr);
    // U8g2 の頭: 字の数（0 でも 0xFF でもない）。消したままのフラッシュ（0xFF）は使わない
    if (data[0] == 0xFF || data[0] == 0x00 || data[1] == 0xFF) {
        ESP_LOGW(kTag, "font 区画にフォントが書かれていない（頭 %02x %02x）。字幕を出さない", data[0], data[1]);
        esp_partition_munmap(handle);
        return false;
    }
    s_text = static_cast<char *>(heap_caps_calloc(1, kTextBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_text == nullptr) {
        ESP_LOGW(kTag, "字幕の文の領域を取れない。字幕を出さない");
        esp_partition_munmap(handle);
        return false;
    }
    s_font = new lgfx::U8g2font(data);
    ESP_LOGI(kTag, "font 区画 0x%06x（%u B）を字幕に使う", (unsigned)part->address, (unsigned)part->size);
    return true;
}

void nk_subtitle_begin(const char *text)
{
    if (s_font == nullptr || text == nullptr) return;
    portENTER_CRITICAL(&s_mux);
    std::strncpy(s_text, text, NK_VOICE_PLAYER_TEXT_MAX_BYTES);
    s_text[NK_VOICE_PLAYER_TEXT_MAX_BYTES] = 0;
    nk::subtitle_strip_voicecmd(s_text);   // DLS-332: `###FH` などの発話時コマンドを出さない
    s_active = true;
    s_split = false;
    s_lyrics = false;
    s_segment_count = 0;
    ++s_version;
    portEXIT_CRITICAL(&s_mux);
}

void nk_subtitle_split(void)
{
    if (s_font == nullptr) return;
    portENTER_CRITICAL(&s_mux);
    if (s_active) { s_split = true; ++s_version; }
    portEXIT_CRITICAL(&s_mux);
}

void nk_subtitle_segment(int64_t start_us, int64_t dur_us)
{
    if (s_font == nullptr) return;
    portENTER_CRITICAL(&s_mux);
    if (s_active && !s_lyrics && s_segment_count < kMaxSegments) s_segments[s_segment_count++] = {start_us, dur_us};
    portEXIT_CRITICAL(&s_mux);
}

void nk_subtitle_lyrics_begin(const char *texts, const float *t0_s, const float *dur_s, int n)
{
    if (s_font == nullptr || texts == nullptr) return;
    if (n > kMaxSegments) n = kMaxSegments;
    portENTER_CRITICAL(&s_mux);
    std::strncpy(s_text, texts, kTextBytes - 1);
    s_text[kTextBytes - 1] = 0;
    for (int i = 0; i < n; ++i) { s_lyric_t0[i] = t0_s[i]; s_lyric_dur[i] = dur_s[i]; }
    s_lyric_count = n;
    s_active = true;
    s_split = false;
    s_lyrics = true;
    s_segment_count = 0;   // 鳴り始めの時刻が来るまで区間は無い（何も出さない）
    ++s_version;
    portEXIT_CRITICAL(&s_mux);
}

void nk_subtitle_lyrics_start(int64_t start_us)
{
    if (s_font == nullptr) return;
    portENTER_CRITICAL(&s_mux);
    if (s_active && s_lyrics && s_segment_count == 0) {
        for (int i = 0; i < s_lyric_count; ++i)
            s_segments[i] = {start_us + static_cast<int64_t>(s_lyric_t0[i] * 1e6f), static_cast<int64_t>(s_lyric_dur[i] * 1e6f)};
        s_segment_count = s_lyric_count;
    }
    portEXIT_CRITICAL(&s_mux);
}

bool nk_subtitle_available(void) { return s_font != nullptr; }

void nk_subtitle_end(void)
{
    if (s_font == nullptr) return;
    portENTER_CRITICAL(&s_mux);
    if (s_active) { s_active = false; ++s_version; }
    portEXIT_CRITICAL(&s_mux);
}

void nk_subtitle_draw(bool force)
{
    if (s_font == nullptr) return;
    static uint32_t drawn_version = UINT32_MAX;
    static int drawn_segment = -2, drawn_page = -1;
    static uint32_t paged_version = UINT32_MAX;
    static int paged_segment = -2, paged_width = 0;
    static char *text = static_cast<char *>(heap_caps_calloc(1, kTextBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    static Pages pages;
    static const char *seg_begin = nullptr;
    static bool shown_any = false;   // 今、帯に字を出している（消すのは 1 回だけ）
    if (text == nullptr) return;

    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    const uint32_t version = s_version;
    const bool lyrics = s_lyrics;
    // DLS-095: 発話・歌の字幕を切っていれば、出していないのと同じに扱う（今出していれば消す）
    const bool active = s_active && (lyrics ? nk_voice_config_get_subtitle_song() : nk_voice_config_get_subtitle_speech()) != 0;
    const bool split = s_split;
    // 鳴り始めた区間のうち最後のもの。まだ鳴っていなければ区間 1 の頭を出しておく
    int segment = 0;
    Segment seg = {0, 0};
    bool started = false;
    for (int i = 0; i < s_segment_count; ++i) {
        if (s_segments[i].start_us <= now) { segment = i; seg = s_segments[i]; started = true; }
    }
    if (version != paged_version) std::memcpy(text, s_text, kTextBytes);
    portEXIT_CRITICAL(&s_mux);
    if (!split && !lyrics) segment = 0;

    const int w = M5.Display.width();
    const int h = M5.Display.height();
    // 出すものが無い: 話していない・切ってある・歌の音がまだ鳴っていない
    if (!active || (lyrics && !started)) {
        if (!force && !shown_any) return;
        shown_any = false;
        drawn_version = UINT32_MAX;
        drawn_segment = -2;
        M5.Display.fillRect(0, h - kBandHeight, w, kBandHeight, TFT_BLACK);
        ESP_LOGI(kTag, "[SUB] 消す t=%lld ms", (long long)(now / 1000));
        return;
    }

    M5.Display.setFont(s_font);
    M5.Display.setTextSize(1);
    if (version != paged_version || segment != paged_segment || w != paged_width) {
        const char *b = text;
        const char *e;
        if (lyrics) {
            for (int i = 0; i < segment && *b; ++i) { b = lyric_end(b); if (*b == '\n') ++b; }
            e = lyric_end(b);
        } else {
            if (split) for (int i = 0; i < segment && *b; ++i) b = sentence_end(b);
            e = split ? sentence_end(b) : b + std::strlen(b);
        }
        seg_begin = b;
        // 幅いっぱいに詰めると最後のページが 1〜2 字だけ残るので、ページの数を変えない一番狭い幅で切り直す（行の長さをそろえる）
        const size_t len = static_cast<size_t>(e - b);
        const int full = w - 2 * kSideMargin;
        paginate(b, len, full, pages);
        const int count = pages.count;
        int lo = full / 3, hi = full;
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            paginate(b, len, mid, pages);
            if (pages.count <= count && pages.start[pages.count] == len) hi = mid;
            else lo = mid + 1;
        }
        paginate(b, len, hi, pages);
        paged_version = version;
        paged_segment = segment;
        paged_width = w;
    }
    // 話している位置（重み）から出すページを決める
    int page = 0;
    if (started && seg.dur_us > 0 && pages.count > 0) {
        const int64_t elapsed = now - seg.start_us;
        const int64_t total = pages.weight[pages.count];
        const int64_t pos = elapsed >= seg.dur_us ? total : total * elapsed / seg.dur_us;
        while (page + 1 < pages.count && pages.weight[page + 1] <= pos) ++page;
    }
    if (!force && version == drawn_version && segment == drawn_segment && page == drawn_page) {
        M5.Display.setFont(&fonts::Font0);
        return;
    }
    drawn_version = version;
    drawn_segment = segment;
    drawn_page = page;
    shown_any = true;

    static char line[kLineBytes];
    size_t len = 0;
    if (pages.count > 0) {
        len = std::min<size_t>(pages.start[page + 1] - pages.start[page], sizeof line - 1);
        std::memcpy(line, seg_begin + pages.start[page], len);
        while (len > 0 && line[len - 1] == ' ') --len;   // DLS-317: 英語のページの末尾の空白（語の切れ目）は描かない（中央寄せがずれない）
    }
    line[len] = 0;
    M5.Display.startWrite();
    M5.Display.fillRect(0, h - kBandHeight, w, kBandHeight, TFT_BLACK);
    M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString(line, w / 2, h - kBandHeight / 2);
    M5.Display.endWrite();
    M5.Display.setFont(&fonts::Font0);
    // 替えた時刻を後から話した音と突き合わせられるように、描いたものを 1 行出す
    ESP_LOGI(kTag, "[SUB] %s %d ページ %d/%d「%s」t=%lld ms", lyrics ? "句" : "区間", segment + 1, page + 1, pages.count, line, (long long)(now / 1000));
}

#endif  // CONFIG_NK_BOARD_STACKCHAN

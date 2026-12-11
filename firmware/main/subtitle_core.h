#pragma once
// DLS-317: 字幕（subtitle.cpp）の区間の切り方とページの分け方。M5 にも ESP-IDF にも依存しない（ファームとホストの試験 tools/test_subtitle_core.py で
// 同じ実装を使う）。字の幅は呼び手が測る（ファームは M5.Display.textWidth、試験は固定幅）。
//
// 日本語の声: 区間は「。！？」の後ろで切る。ページは幅を超える前の後ろ半分に「、。！？，」があれば、その後ろで切る（無ければ幅いっぱいの字で切る）。
// 英語の声（nk_tts_lang_en）: 区間は「. ? !」の直後（次が空白・改行・終わり）で切る（nk_tts.c の sentence_end と同じ）。ページは単語の切れ目
// （空白）で切り、語の途中では切らない（1 語が幅を超えるときだけ、その語を字で切る）。ページの頭の空白は飛ばす（重み 0。区間の頭の空白も同じ）。
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace nk {

constexpr int kSubtitleMaxPages = 48;         // 1 区間のページの数（32 px で 1 行 9〜10 字、383 B の文で 13 ページほど）
constexpr size_t kSubtitleLineBytes = 512;    // 1 区間（発話の 1 文は 383 B まで、歌の 1 句は 128 モーラ × 3 B まで）の文字が入る大きさ

// nk_tts.c の sentence_end と同じ区切り
inline const char *subtitle_sentence_end(const char *b, bool en)
{
    if (en) {
        for (const char *p = b; *p; ++p)
            if ((*p == '.' || *p == '?' || *p == '!') && (p[1] == '\0' || p[1] == ' ' || p[1] == '\n')) return p + 1;
        return b + std::strlen(b);
    }
    for (const char *p = b; *p; ++p) {
        if (std::strncmp(p, "。", 3) == 0 || std::strncmp(p, "！", 3) == 0 || std::strncmp(p, "？", 3) == 0) return p + 3;
    }
    return b + std::strlen(b);
}

inline size_t subtitle_utf8_len(const char *p)
{
    size_t n = 1;
    while (p[n] && (static_cast<unsigned char>(p[n]) & 0xc0) == 0x80) ++n;
    return n;
}

inline uint32_t subtitle_utf8_code(const char *p, size_t n)
{
    const auto *u = reinterpret_cast<const unsigned char *>(p);
    if (n == 1) return u[0];
    if (n == 2) return ((u[0] & 0x1f) << 6) | (u[1] & 0x3f);
    if (n == 3) return ((u[0] & 0x0f) << 12) | ((u[1] & 0x3f) << 6) | (u[2] & 0x3f);
    return ((u[0] & 0x07) << 18) | ((u[1] & 0x3f) << 12) | ((u[2] & 0x3f) << 6) | (u[3] & 0x3f);
}

inline bool subtitle_is_break(uint32_t c) { return c == 0x3001 || c == 0x3002 || c == 0xff01 || c == 0xff1f || c == 0xff0c; }   // 、。！？，

// 字の重み（話す時間の目安）。漢字は 2 モーラ、句読点は間の分、小さい「ゃゅょぁぃぅぇぉ」は前の字と合わせて 1 モーラ。
// 英字は 1 字 1、英文の句読点（, . ? ! ; :）は間の分 2、空白は 0
inline int subtitle_char_weight(uint32_t c)
{
    if (c >= 0x4e00 && c <= 0x9fff) return 2;
    if (subtitle_is_break(c)) return 2;
    if (c == ',' || c == '.' || c == '?' || c == '!' || c == ';' || c == ':') return 2;
    if (c == 0x3083 || c == 0x3085 || c == 0x3087 || c == 0x30e3 || c == 0x30e5 || c == 0x30e7
        || c == 0x3041 || c == 0x3043 || c == 0x3045 || c == 0x3047 || c == 0x3049) return 0;
    if (c == ' ' || c == 0x3000) return 0;
    return 1;
}

struct SubtitlePages {
    int count = 0;
    uint16_t start[kSubtitleMaxPages + 1];    // 区間の頭からのバイト位置。start[count] = 区間の長さ（ページの頭の空白は飛ばした後の位置）
    uint16_t weight[kSubtitleMaxPages + 1];   // ページの頭までの重みの和。weight[count] = 区間の重みの和
};

// 区間の文字（b から len バイト）を 1 行に入る分ずつのページに分ける。width_of(NUL 終端の行) が幅を返す
template <typename WidthOf>
void subtitle_paginate(const char *b, size_t len, int width, bool en, SubtitlePages &pages, WidthOf width_of)
{
    static char line[kSubtitleLineBytes];
    pages.count = 0;
    size_t pos = 0;
    int w_total = 0;
    while (pos < len && pages.count < kSubtitleMaxPages) {
        if (en) { while (pos < len && b[pos] == ' ') ++pos; if (pos >= len) break; }   // ページの頭の空白（前のページの切れ目・区間の頭）
        pages.start[pages.count] = static_cast<uint16_t>(pos);
        pages.weight[pages.count] = static_cast<uint16_t>(w_total);
        ++pages.count;
        size_t n = 0, last_break = 0;
        int w_line = 0, w_at_break = 0;
        while (pos + n < len) {
            const size_t cb = subtitle_utf8_len(b + pos + n);
            if (n + cb >= sizeof line) break;
            std::memcpy(line, b + pos, n + cb);
            line[n + cb] = 0;
            if (n > 0 && width_of(line) > width) {
                if (en && b[pos + n] == ' ') break;   // 英語: 超えたのが空白なら、その手前（語の終わり）で切る
                if (en ? last_break > 0 : last_break * 2 >= n) { n = last_break; w_line = w_at_break; }
                break;
            }
            const uint32_t c = subtitle_utf8_code(b + pos + n, cb);
            if (en && c == ' ') { last_break = n; w_at_break = w_line; }   // 英語: 空白の手前で切る（空白は次のページの頭で飛ばす）
            w_line += subtitle_char_weight(c);
            n += cb;
            if (!en && subtitle_is_break(c)) { last_break = n; w_at_break = w_line; }
        }
        pos += n;
        w_total += w_line;
    }
    if (en) while (pos < len && b[pos] == ' ') ++pos;
    pages.start[pages.count] = static_cast<uint16_t>(pos);
    pages.weight[pages.count] = static_cast<uint16_t>(w_total);
}

// DLS-332: 発話時コマンド `###<話速><高さ>`（X = F/N/S、Y = H/N/L。nk_voicectl.h）を字幕の文から取り除く（直後の空白・タブも）。その場で書き換える。
// 字幕は話す文の写しなので、コマンドの字がそのまま出ないようにする。書式の誤った `###…` は残す（TTS はその区間を話さず、ログに出す）
inline void subtitle_strip_voicecmd(char *s)
{
    char *w = s;
    for (const char *r = s; *r;) {
        if (r[0] == '#' && r[1] == '#' && r[2] == '#' && r[3] && std::strchr("FNS", r[3]) && r[4] && std::strchr("HNL", r[4])) {
            r += 5;
            while (*r == ' ' || *r == '\t') ++r;
            continue;
        }
        *w++ = *r++;
    }
    *w = '\0';
}

}  // namespace nk

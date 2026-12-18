#pragma once
// USB シリアルの `say` の行の解釈と、発話ごとの 1 行ログの書式（DLS-159）。
// ESP-IDF にも FreeRTOS にも依存しない（ファームとホストの試験 tools/test_serial_say.cpp で同じ実装を使う）。
#include <cstddef>
#include <cstdio>
#include <cstring>
#include "nk_rate.h"   // 話す速さの範囲（DLS-223）。これも ESP-IDF に依存しない

namespace nk {

enum SayCmdKind { kSayEmpty, kSaySay, kSayHelp, kSayUnknown, kSayTooLong, kSayMode, kSayStatus, kSayInvalidMode,
                  kSayDsp, kSayInvalidDsp, kSayVol, kSayInvalidVol, kSayRate, kSayInvalidRate, kSayReplies, kSayInvalidReplies, kSayNvs,
                  kSayTalk, kSayTalkStart, kSayTalkStop, kSayTalkTone, kSayTalkLine, kSayInvalidTalk };
struct SayCmd {
    SayCmdKind kind = kSayEmpty;
    int mode = -1;
    int talk_value = 0;
    bool talk_quiet = false;
    // dsp（DLS-221）: dsp_set が偽なら今の設定を表示するだけ。真なら limiter / eq は 0 か 1、cut は 0〜10（-1 = 今の値のまま）
    bool dsp_set = false;
    int dsp_limiter = -1, dsp_eq = -1, dsp_cut = -1;
    // vol: vol_set が偽なら今の音量を表示するだけ。真なら vol_value（0〜255）にする。vol_save が真なら、替えたうえで NVS に保存する（`vol <n> save`。vol_set も真）
    bool vol_set = false;
    int vol_value = -1;
    bool vol_save = false;
    // rate（DLS-223）: rate_set が偽なら今の話す速さを表示するだけ。真なら rate_value（70〜150 の 5 刻み。100 = 1.0 倍）にする
    bool rate_set = false;
    int rate_value = -1;
    int reply_setting = -1;
    bool verbose = false;       // say -v <文>: ids の記号列と分かち書きも出す
    const char *text = nullptr; // line の中を指す（NUL 終端）
};

constexpr size_t kSayLineMax = 192;   // 受け付ける 1 行の長さ（改行を除く）。超えた行は捨てる
constexpr size_t kSayTextMax = 127;   // 文の UTF-8 の長さの上限（1 行 kSayLineMax に収まる値。voice_player の文の領域 NK_VOICE_PLAYER_TEXT_MAX_BYTES = 383 の内側。DLS-222 で領域を広げたがこの上限は変えない）

inline bool say_space(char c) { return c == ' ' || c == '\t'; }

// 行を解釈する。line は書き換える（末尾の CR / LF / 空白を落とす）。
//   say <文>        文を喋らせる
//   say -v <文>     喋らせ、ids の記号列と分かち書きも出す
//   dsp                          声のリミッタと 5 kHz の EQ の今の設定を出す（DLS-221）
//   dsp <リミッタ> <EQ> [削る量]   リミッタ・EQ を 0/1（off/on）で入切、EQ で削る量 0〜10 dB（省略で今のまま）。次の発話から効く
//   vol / vol <0〜255>           声の音量の今の値を出す / 替える（保存はしない。リミッタは 163 以上の音量で効く）
//   vol <0〜255> save            替えたうえで、音量だけを NVS に保存する（次の起動から、起動のあいさつもその音量で鳴る。nk_voice_config_save_volume。機種によらない）
//   rate / rate <70〜150>        声の話す速さの今の値を出す / 替える（×100 の倍率。5 刻み、100 = 1.0 倍。次の発話から効く。保存はしない。DLS-223）
//   nvs             NVS のエントリの使用量（使用・空き・全体）と、本体の曲の「歌わない」印・保存した歌の曲の数・大きさ・曲名を出す（DLS-258）
//   help / ?        使い方
inline SayCmd parse_say_line(char *line) {
    SayCmd cmd;
    size_t n = std::strlen(line);
    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n' || say_space(line[n - 1]))) line[--n] = '\0';
    const char *p = line;
    while (say_space(*p)) ++p;
    if (*p == '\0') { cmd.kind = kSayEmpty; return cmd; }
    if (std::strcmp(p, "help") == 0 || std::strcmp(p, "?") == 0) { cmd.kind = kSayHelp; return cmd; }
    if (std::strcmp(p, "status") == 0 || std::strcmp(p, "mode") == 0) { cmd.kind = kSayStatus; return cmd; }
    if (std::strncmp(p, "mode", 4) == 0 && say_space(p[4])) {
        p += 4; while (say_space(*p)) ++p;
        if (std::strcmp(p, "toy") == 0 || std::strcmp(p, "1") == 0) cmd.mode = 1;
        else if (std::strcmp(p, "plush") == 0 || std::strcmp(p, "0") == 0) cmd.mode = 0;
        cmd.kind = cmd.mode < 0 ? kSayInvalidMode : kSayMode; return cmd;
    }
    if (std::strncmp(p, "talk", 4) == 0 && (p[4] == '\0' || say_space(p[4]))) {
        p += 4;
        while (say_space(*p)) ++p;
        if (!*p) cmd.kind = kSayTalk;
        else if (std::strcmp(p, "start") == 0) cmd.kind = kSayTalkStart;
        else if (std::strcmp(p, "stop") == 0) cmd.kind = kSayTalkStop;
        else {
            cmd.kind = kSayInvalidTalk;
            const bool tone = std::strncmp(p, "tone", 4) == 0 && say_space(p[4]);
            const bool line_id = std::strncmp(p, "line", 4) == 0 && say_space(p[4]);
            if (!tone && !line_id) return cmd;
            p += 4;
            while (say_space(*p)) ++p;
            const bool negative = *p == '-';
            if (tone && (negative || *p == '+')) ++p;
            const char *digits = p;
            int value = 0;
            while (*p >= '0' && *p <= '9' && p - digits < 4) value = value * 10 + *p++ - '0';
            if (digits == p || (*p && !say_space(*p))) return cmd;
            while (say_space(*p)) ++p;
            if (tone && !*p && value <= 12) {
                cmd.kind = kSayTalkTone;
                cmd.talk_value = negative ? -value : value;
            } else if (line_id && (!*p || std::strcmp(p, "quiet") == 0)) {
                cmd.kind = kSayTalkLine;
                cmd.talk_value = value;
                cmd.talk_quiet = *p != '\0';
            }
        }
        return cmd;
    }
    if (std::strcmp(p, "nvs") == 0) { cmd.kind = kSayNvs; return cmd; }
    if (std::strncmp(p, "dsp", 3) == 0 && (p[3] == '\0' || say_space(p[3]))) {
        p += 3; while (say_space(*p)) ++p;
        if (*p == '\0') { cmd.kind = kSayDsp; return cmd; }
        int vals[3] = {-1, -1, -1};
        int n = 0;
        bool ok = true;
        while (*p != '\0' && ok) {
            if (n == 3) { ok = false; break; }
            const char *q = p;
            while (*q != '\0' && !say_space(*q)) ++q;
            const size_t len = static_cast<size_t>(q - p);
            int value = -1;
            if (n < 2) {   // リミッタ・EQ: 0 / 1 / off / on
                if ((len == 1 && *p == '0') || (len == 3 && std::strncmp(p, "off", 3) == 0)) value = 0;
                else if ((len == 1 && *p == '1') || (len == 2 && std::strncmp(p, "on", 2) == 0)) value = 1;
            } else if (len >= 1 && len <= 2) {   // 削る量: 0〜10
                value = 0;
                for (const char *d = p; d < q; ++d) { if (*d < '0' || *d > '9') { value = -1; break; } value = value * 10 + (*d - '0'); }
                if (value > 10) value = -1;
            }
            if (value < 0) ok = false; else vals[n++] = value;
            p = q; while (say_space(*p)) ++p;
        }
        if (!ok || n < 2) { cmd.kind = kSayInvalidDsp; return cmd; }
        cmd.kind = kSayDsp;
        cmd.dsp_set = true;
        cmd.dsp_limiter = vals[0]; cmd.dsp_eq = vals[1]; cmd.dsp_cut = n == 3 ? vals[2] : -1;
        return cmd;
    }
    if (std::strncmp(p, "vol", 3) == 0 && (p[3] == '\0' || say_space(p[3]))) {
        p += 3; while (say_space(*p)) ++p;
        if (*p == '\0') { cmd.kind = kSayVol; return cmd; }
        int value = 0;
        size_t digits = 0;
        const char *q = p;
        for (; *q >= '0' && *q <= '9'; ++q, ++digits) if (digits < 3) value = value * 10 + (*q - '0');   // 4 桁目からは足さない（あふれを防ぐ。4 桁以上は下で拒否）
        const bool spaced = say_space(*q);
        while (say_space(*q)) ++q;
        // 数のあとは何も無いか、空白で区切った `save`（小文字だけ。`save` のあとに続きがあれば拒否）
        const bool save = spaced && std::strcmp(q, "save") == 0;
        if (digits == 0 || digits > 3 || (*q != '\0' && !save) || value > 255) { cmd.kind = kSayInvalidVol; return cmd; }
        cmd.kind = kSayVol; cmd.vol_set = true; cmd.vol_value = value; cmd.vol_save = save;
        return cmd;
    }
    if (std::strncmp(p, "replies", 7) == 0 && (p[7] == '\0' || say_space(p[7]))) {
        p += 7;
        while (say_space(*p)) ++p;
        cmd.kind = kSayReplies;
        if (*p == '\0') return cmd;
        const char *end = p;
        while (*end && !say_space(*end)) ++end;
        const size_t length = end - p;
        while (say_space(*end)) ++end;
        constexpr const char *settings[] = {"auto", "standard", "kansai"};
        for (int i = 0; i < 3; ++i) {
            if (!*end && length == std::strlen(settings[i]) && std::strncmp(p, settings[i], length) == 0) {
                cmd.reply_setting = i;
                return cmd;
            }
        }
        cmd.kind = kSayInvalidReplies;
        return cmd;
    }
    if (std::strncmp(p, "rate", 4) == 0 && (p[4] == '\0' || say_space(p[4]))) {
        p += 4; while (say_space(*p)) ++p;
        if (*p == '\0') { cmd.kind = kSayRate; return cmd; }
        int value = 0;
        size_t digits = 0;
        const char *q = p;
        for (; *q >= '0' && *q <= '9'; ++q, ++digits) if (digits < 3) value = value * 10 + (*q - '0');   // 4 桁目からは足さない（あふれを防ぐ。4 桁以上は下で拒否）
        while (say_space(*q)) ++q;
        if (digits == 0 || digits > 3 || *q != '\0' || !nk_rate_x100_valid(value)) { cmd.kind = kSayInvalidRate; return cmd; }
        cmd.kind = kSayRate; cmd.rate_set = true; cmd.rate_value = value;
        return cmd;
    }
    if (std::strncmp(p, "say", 3) != 0 || !(p[3] == '\0' || say_space(p[3]))) { cmd.kind = kSayUnknown; return cmd; }
    p += 3;
    while (say_space(*p)) ++p;
    if (std::strncmp(p, "-v", 2) == 0 && (p[2] == '\0' || say_space(p[2]))) {
        cmd.verbose = true;
        p += 2;
        while (say_space(*p)) ++p;
    }
    if (*p == '\0') { cmd.kind = kSayHelp; return cmd; }
    if (std::strlen(p) > kSayTextMax) { cmd.kind = kSayTooLong; return cmd; }
    cmd.kind = kSaySay;
    cmd.text = p;
    return cmd;
}

// 1 発話ぶんの数字（nk_utt_stats_t と voice_player の計測から埋める）。時間は ms、音声長は s。
struct SayReport {
    const char *text = "";
    const char *route = "";          // かな / 辞書 / 拒否（nonki_g2p_classify の分類）
    const char *g2p_status = "OK";   // G2P の結果（OK 以外は理由）
    int ids = 0, segments = 0;
    double g2p_ms = 0, init_ms = 0, pull_ms = 0, audio_s = 0;
    int pulls = 0, full_pulls = 0, over_budget = 0;
    double full_med_ms = 0, full_mean_ms = 0, chunk_ms = 0;
    int underruns = 0;               // 再生が合成に追いついて、スピーカーのキューが空になった回数
    double start_ms = -1;            // 要求から最初の PCM をスピーカーへ渡すまで。渡していなければ負
    bool completed = false;          // 最後まで合成して再生キューに積めた
};

// 1 行のログ。定常 xRT は満チャンク pull が 1 回も無い短い発話では n/a（0.000 と出すと速く見える）。
// 出力先が小さければ切り詰める（snprintf の仕様どおり NUL 終端）。切り詰めは意図なのでその警告は外す。
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
inline int format_say_log(char *out, size_t cap, const SayReport &r) {
    char steady[192], start[24], whole[16];
    if (r.full_pulls > 0 && r.chunk_ms > 0)
        std::snprintf(steady, sizeof steady, "%.3f（満チャンク %d 回の中央値 %.2f ms / %.2f ms。平均なら %.3f）",
                      r.full_med_ms / r.chunk_ms, r.full_pulls, r.full_med_ms, r.chunk_ms, r.full_mean_ms / r.chunk_ms);
    else
        std::snprintf(steady, sizeof steady, "n/a（満チャンク pull が 0 回）");
    if (r.start_ms >= 0) std::snprintf(start, sizeof start, "%.0f ms", r.start_ms);
    else std::snprintf(start, sizeof start, "n/a");
    if (r.audio_s > 0) std::snprintf(whole, sizeof whole, "%.3f", (r.init_ms + r.pull_ms) / 1000.0 / r.audio_s);
    else std::snprintf(whole, sizeof whole, "n/a");
    return std::snprintf(out, cap,
        "[SAY] 「%s」 分類=%s G2P=%s ids=%d 区間=%d | G2P %.1f ms / 合成 %.1f ms（init %.1f + pull %.1f）/ 音声 %.3f s"
        " | 発話全体 xRT=%s（(init+pull)/音声） 定常 xRT=%s | アンダーラン=%d 予算超過 pull=%d/%d | 鳴らし始めまで=%s | %s",
        r.text, r.route, r.g2p_status, r.ids, r.segments, r.g2p_ms, r.init_ms + r.pull_ms, r.init_ms, r.pull_ms, r.audio_s,
        whole, steady, r.underruns, r.over_budget, r.pulls, start, r.completed ? "完了" : "中断または失敗");
}
#pragma GCC diagnostic pop

} // namespace nk

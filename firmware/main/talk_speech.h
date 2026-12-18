#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "phrase_table.h"
#include "trivia_table.h"

namespace nk::talk {
constexpr unsigned kMsPerCharacter = 200;
constexpr unsigned kSynthesisLeadMs = 250;
constexpr unsigned kTalkRateX100 = 80;
constexpr unsigned kMaxSpeechMs = 9900;

inline size_t dialogue_filler_index(uint32_t random) {
    constexpr size_t indices[] = {3, 2, 4};  // eetto, ettone, uunto
    return indices[random % 3];
}

inline bool allows_filler(const char *text) {
    for (;;) {
        if (*text && std::strchr(" \t\r\n", *text)) ++text;
        else if (std::strncmp(text, "　", 3) == 0) text += 3;
        else break;
    }
    if (!*text || std::strncmp(text, "###", 3) == 0 || nk_trivia_prefix_of(text)) return false;
    for (const char *prefix : {"えーっと", "えっと", "うーん", "ええと", "えー",
                               kFillerTextEn[2], kFillerTextEn[3], kFillerTextEn[4]})
        if (std::strncmp(text, prefix, std::strlen(prefix)) == 0) return false;
    return true;
}

inline uint32_t speech_ms(size_t bytes, unsigned rate_x100) {
    if (!bytes) return 0;
    const auto ms = uint64_t(bytes) * kMsPerCharacter * 100 / (3 * rate_x100) + kSynthesisLeadMs;
    return std::min<uint64_t>(kMaxSpeechMs, (ms + 99) / 100 * 100);
}

inline bool join_filler(char *out, size_t capacity, const char *filler, const char *text) {
    const size_t lead = std::strlen(filler);
    if (!lead || std::strchr(filler, '#') || std::strchr(text, '#')) return false;

    const char *separator = "、";
    if (std::strchr(",.!?;:", filler[lead - 1])) {
        separator = " ";
    } else if (lead >= 3) {
        for (const char *punctuation : {"、", "。", "！", "？", "…", "，", "．"})
            if (std::strcmp(filler + lead - 3, punctuation) == 0) {
                separator = "";
                break;
            }
    }
    const size_t gap = std::strlen(separator);
    const size_t body = std::strlen(text);
    const size_t bytes = lead + gap + body;
    if (bytes >= capacity || speech_ms(bytes, kTalkRateX100) == kMaxSpeechMs) return false;
    std::memcpy(out, filler, lead);
    std::memcpy(out + lead, separator, gap);
    std::memcpy(out + lead + gap, text, body + 1);
    return true;
}
}

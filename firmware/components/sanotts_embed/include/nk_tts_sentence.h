#pragma once
#include <stdbool.h>
#include <string.h>

// 文の終わり（。！？）の直後までを 1 区間として end を返す。無ければ末尾
static inline const char *nk_tts_sentence_end(const char *b, bool english) {
    if (english) {   // DLS-305: 英語は「. ? !」の直後（次が空白か終わり）で切る。続く空白は次の区間の頭に残す（G2P が読み飛ばす）
        for (const char *p = b; *p; ++p) {
            if ((*p == '.' || *p == '?' || *p == '!') && (p[1] == '\0' || p[1] == ' ' || p[1] == '\n')) return p + 1;
        }
        return b + strlen(b);
    }
    for (const char *p = b; *p; ++p) {
        if (strncmp(p, "。", 3) == 0 || strncmp(p, "！", 3) == 0 || strncmp(p, "？", 3) == 0) return p + 3;
    }
    return b + strlen(b);
}

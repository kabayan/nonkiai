#pragma once
#include "reply_edit.h"
#include "reply_lines_kansai.h"
// 端末が決まって話す文の組。返事のセットは起動時に決まる。
// 1 台は 1 言語（DLS-286）なので、組は起動の後に替わらない。後の行（聞き取りの返事・天気・時刻など、DLS-301）もここへ足す。
// 英語の文の語は、端末の英語の辞書（cmudict から作る）にある語だけにする。無い語は G2P で 1 語約 300 ms かかる（DLS-305#a2）。

#include <stddef.h>
#include "filler_table.h"

#ifdef __cplusplus
extern "C" bool nk_tts_lang_en(void);   // nk_tts.h と同じリンケージ
#else
bool nk_tts_lang_en(void);
#endif

// フィラー（相づち）。添字は filler_table.h の kFillerTable と同じ並び
inline constexpr const char *kFillerTextJa[] = {
    "そうだね", "なるほど", "えっとね", "えーっと", "うーんと", "うんうん", "いいね", "えへへ",
};
inline constexpr const char *kFillerTextEn[] = {
    "I see.", "Got it.", "Well,", "Um,", "Hmm,", "Uh huh.", "Nice!", "Heh heh.",
};
static_assert(sizeof(kFillerTextJa) / sizeof(kFillerTextJa[0]) == sizeof(kFillerTable) / sizeof(kFillerTable[0]),
              "日本語のフィラーの文は kFillerTable と同じ数");
static_assert(sizeof(kFillerTextEn) / sizeof(kFillerTextEn[0]) == sizeof(kFillerTable) / sizeof(kFillerTable[0]),
              "英語のフィラーの文は kFillerTable と同じ数");

static_assert(sizeof(kFillerTextKansai) == sizeof(kFillerTextJa));

static inline const char *nk_phrase_filler(size_t i) {
    const auto set = nk_voice_config_reply_set();
    return nk_reply::line(set, ReplyGroup::Filler, i, reply_text(set, kFillerTextJa, kFillerTextEn, kFillerTextKansai)[i]);
}

// DLS-318: 歌い出しの直前のカウント（起動時に 1 回合成して持つ）と、歌の前置き（曲名を言う）。英語の語は辞書にある語だけ
static inline const char *nk_phrase_sing_count(void) { return nk_tts_lang_en() ? "Three, two, one." : "3、2、1。"; }
// The intro may have to share the line buffer with a full title and "。".
inline constexpr size_t kSingTitleBytes = 64;
inline constexpr size_t kSingLeadLineBytes = 112;
inline constexpr size_t kSingIntroMax = kSingLeadLineBytes - kSingTitleBytes - (sizeof("。") - 1);

inline constexpr char kSingPlainJa[] = "歌うね。";
inline constexpr char kSingPlainEn[] = "Here's a song!";
inline constexpr char kSingIntroJa[] = "歌を歌うね。";
inline constexpr char kSingIntroEn[] = "Let's sing a song.";

static inline const char *nk_phrase_sing_plain(void) {
    const auto set = nk_voice_config_reply_set();
    return nk_reply::line(set, ReplyGroup::Song, 0, reply_text(set, kSingPlainJa, kSingPlainEn, kSingPlainKansai));
}
// DLS-339: 歌の前置きの頭（「歌を歌うね」→ 間 → 曲名）。起動時に 1 回合成して持つ（カウントと同じ）
static inline const char *nk_phrase_sing_intro(void) {
    const auto set = nk_voice_config_reply_set();
    return nk_reply::line(set, ReplyGroup::Song, 1, reply_text(set, kSingIntroJa, kSingIntroEn, kSingIntroKansai));
}

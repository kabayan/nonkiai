#pragma once

#include <stdint.h>

#ifdef __cplusplus
// Match the existing NVS lang values for Standard and English.
enum class ReplySet : uint8_t { Standard = 0, English = 1, Kansai = 2 };
ReplySet nk_voice_config_reply_set(void);

enum class ReplySetting : uint8_t { Auto = 0, Standard = 1, Kansai = 2 };

template <class T>
constexpr T reply_text(ReplySet set, T standard, T english, T kansai)
{
    return set == ReplySet::English ? english : set == ReplySet::Kansai ? kansai : standard;
}

constexpr ReplySet select_reply_set(bool english, ReplySetting setting, bool dictionary_kansai)
{
    if (english) return ReplySet::English;
    return setting == ReplySetting::Kansai || (setting == ReplySetting::Auto && dictionary_kansai)
        ? ReplySet::Kansai : ReplySet::Standard;
}
#endif

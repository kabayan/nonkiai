#pragma once

#include "reply_set.h"
#include <initializer_list>
#include <stddef.h>

// 永続 ID。組の追加は末尾だけ。既存の組・文の番号は並べ替えたり再利用したりしない。
enum class ReplyGroup : uint8_t {
    Greeting, Boot, Button, Sleep, Wake, SleepTalk, Nod, Tilt, Turn,
    Quiz, QuizComment, QuizResult, Filler, Song, ListenFixed, ListenOther,
    ListenYes, ListenNo, ListenEnergy, ListenPraise, ListenThanks, ListenMorning,
    ListenNight, ToyForward, ToyBack, ToyRight, ToyLeft, Volume, Time, Weather,
    StoryTitle, StoryBody, Count
};

namespace nk_reply {
constexpr size_t kEditMax = 95;
constexpr size_t kDisplayBytes = UINT8_MAX + 1;  // Legacy BLE limit, including NUL.
constexpr char kStoryPrefix[] = "###SN";
constexpr size_t kStoryPrefixBytes = sizeof(kStoryPrefix) - 1;
constexpr size_t kStoryBodyMax = 383 - kStoryPrefixBytes;
constexpr size_t kEditBufferBytes = kStoryBodyMax + 1;
constexpr unsigned kMaxSaved = 48;

#if defined(ESP_PLATFORM) || defined(NK_REPLY_EDIT_HOST)
// StoryBody overrides include the playback prefix. read() and save() use plain text.
const char *override_text(ReplySet set, ReplyGroup group, unsigned index);
int render(ReplySet set, ReplyGroup group, unsigned index, char *out, size_t size,
           std::initializer_list<const char *> values);
#else
inline const char *override_text(ReplySet, ReplyGroup, unsigned) { return nullptr; }
inline int render(ReplySet, ReplyGroup, unsigned, char *, size_t,
                  std::initializer_list<const char *>) { return -1; }
#endif

inline const char *line(ReplySet set, ReplyGroup group, unsigned index, const char *fallback)
{
    const char *edited = override_text(set, group, index);
    return edited ? edited : fallback;
}

enum Result : uint8_t { Ok, Address, Sequence, Invalid, TooLong, Full, Storage, Restart, Busy };

void init();
bool ready();
// Host-task only. Consume the returned text before the next read/save.
const char *read(ReplySet set, ReplyGroup group, unsigned index, uint8_t &flags);
Result save(ReplySet set, ReplyGroup group, unsigned index, const char *text, size_t length);
Result reset(ReplySet set);
unsigned count(ReplyGroup group);

// A start packet supersedes any incomplete transfer. Continuations must match all fields.
struct Transfer {
    uint8_t group = 0, index = 0;
    uint16_t total = 0, received = 0;
    char text[kEditBufferBytes];
    uint8_t read_frame[8 + kStoryBodyMax];
    void clear() { received = 0; }
    Result append(uint8_t g, uint8_t i, unsigned length, unsigned offset,
                  const uint8_t *bytes, size_t count, bool &complete);
};
Transfer *transfer();
}

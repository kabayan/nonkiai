#include "reply_edit.h"

#include <atomic>
#include <bitset>
#include <cstring>
#include <new>
#include "esp_heap_caps.h"
#include "nvs.h"
#include "nk_tts_sentence.h"
#include "interaction_messages.h"
#include "listen_messages.h"
#include "phrase_table.h"
#include "trivia_table.h"
#include "voice_reply_defaults.h"

namespace nk_reply {
namespace {
using G = ReplyGroup;

struct Marker { const char *label; uint8_t max; };
constexpr Marker name[] = {{"{名前}", NK_VOICE_NAME_MAX_BYTES}};
constexpr Marker score[] = {{"{点数}", 3}, {"{ひとこと}", 94}};
constexpr Marker volume[] = {{"{音量}", 3}};
constexpr Marker time_ja[] = {{"{時}", 24}, {"{分}", 27}};
constexpr Marker time_en[] = {{"{時}", 2}, {"{分}", 2}, {"{午前午後}", 16}};
// Longest int8_t reading, e.g. マイナスヒャクニジュウハチ.
constexpr uint8_t kTemperatureKanaMax = sizeof("マイナスヒャクニジュウハチ") - 1;
constexpr Marker today_ja[] = {{"{場所}", NK_WEATHER_PLACE_MAX_BYTES}, {"{天気}", 18}, {"{最高}", kTemperatureKanaMax}, {"{最低}", kTemperatureKanaMax}, {"{明日の案内}", 63}};
constexpr Marker both_ja[] = {{"{場所}", NK_WEATHER_PLACE_MAX_BYTES}, {"{天気}", 18}, {"{最高}", kTemperatureKanaMax}, {"{最低}", kTemperatureKanaMax},
                              {"{明日の天気}", 18}, {"{明日の最高}", kTemperatureKanaMax}, {"{明日の最低}", kTemperatureKanaMax}};
constexpr Marker today_en[] = {{"{場所}", NK_WEATHER_PLACE_MAX_BYTES + sizeof(" in ") - 1}, {"{天気}", 23}, {"{最高}", 12}, {"{最低}", 12}, {"{明日の案内}", 63}};
constexpr Marker both_en[] = {{"{場所}", NK_WEATHER_PLACE_MAX_BYTES + sizeof(" in ") - 1}, {"{天気}", 23}, {"{最高}", 12}, {"{最低}", 12},
                              {"{明日の天気}", 23}, {"{明日の最高}", 12}, {"{明日の最低}", 12}};

struct Markers { const Marker *items = nullptr; unsigned size = 0; };
template <size_t N> constexpr Markers marks(const Marker (&list)[N]) { return {list, N}; }

struct Group {
    unsigned count;
    const char *(*defaults)(ReplySet, unsigned);
    unsigned output_max = kEditMax;
    bool next_boot = false;
    Markers placeholders = {};
};

#define SCALAR(ja, en, ka) [](ReplySet set, unsigned) { return reply_text<const char *>(set, ja, en, ka); }
#define ARRAY(ja, en, ka, offset) [](ReplySet set, unsigned i) { return reply_text(set, ja, en, ka)[i + offset]; }
#define ROW(ja, en, ka, row, offset) [](ReplySet set, unsigned i) { return reply_text(set, ja, en, ka)[row][i + offset]; }
#define CONVERSATION(row) {10, ROW(kListenConversationReplies, kListenConversationRepliesEn, kListenConversationRepliesKansai, row, 0)}
#define GREETING(row) {10, ROW(kListenGreetingReplies, kListenGreetingRepliesEn, kListenGreetingRepliesKansai, row, 0)}
#define TOY(row) {kListenIrRequestCounts[row] - 1u, ROW(kListenIrRequestReplies, kListenIrRequestRepliesEn, kListenIrRequestRepliesKansai, row, 1)}

// Array slices omit the motion/IR configuration defaults. Keep IDs and slice offsets stable.
constexpr Group groups[] = {
    {kGreetingCount - 1, ARRAY(kGreetings, kGreetingsEn, kGreetingsKansai, 1), NK_VOICE_TEXT_MAX_LEN - 1, false, marks(name)},
    {1, SCALAR(kBootSpeechFormat, kBootSpeechFormatEn, kBootSpeechFormatKansai), NK_VOICE_BOOT_SPEECH_MAX_LEN - 1, false, marks(name)},
    {1, SCALAR(kButtonSpeechFormat, kButtonSpeechFormatEn, kButtonSpeechFormatKansai), NK_VOICE_BUTTON_SPEECH_MAX_LEN - 1, false, marks(name)},
    {kSleepMessageCount - 1, ARRAY(kSleepMessages, kSleepMessagesEn, kSleepMessagesKansai, 1)},
    {kWakeMessageCount - 1, ARRAY(kWakeMessages, kWakeMessagesEn, kWakeMessagesKansai, 1)},
    {kSleepTalkMessageCount, ARRAY(kSleepTalkMessages, kSleepTalkMessagesEn, kSleepTalkMessagesKansai, 0)},
    {9, ARRAY(kNodMessages, kNodMessagesEn, kNodMessagesKansai, 1)},
    {9, ARRAY(kTiltMessages, kTiltMessagesEn, kTiltMessagesKansai, 1)},
    {9, ARRAY(kTurnMessages, kTurnMessagesEn, kTurnMessagesKansai, 1)},
    {6, [](ReplySet set, unsigned i) {
        if (i < 3) return reply_text(set, kQuizQuestions, kQuizQuestionsEn, kQuizQuestionsKansai)[i];
        if (i == 3) return reply_text<const char *>(set, kQuizIntro, kQuizIntroEn, kQuizIntroKansai);
        if (i == 4) return reply_text<const char *>(set, kQuizRetry, kQuizRetryEn, kQuizRetryKansai);
        return reply_text<const char *>(set, kQuizGoodbye, kQuizGoodbyeEn, kQuizGoodbyeKansai);
    }},
    {24, [](ReplySet set, unsigned i) { return reply_text(set, kCompatibilityComments, kCompatibilityCommentsEn, kCompatibilityCommentsKansai)[i / 3][i % 3]; }, 94},
    {1, SCALAR(kQuizResultFormat, kQuizResultFormatEn, kQuizResultFormatKansai), 127, false, marks(score)},
    {8, ARRAY(kFillerTextJa, kFillerTextEn, kFillerTextKansai, 0), kEditMax, true},
    {2, [](ReplySet set, unsigned i) {
        return i ? reply_text<const char *>(set, kSingIntroJa, kSingIntroEn, kSingIntroKansai)
                 : reply_text<const char *>(set, kSingPlainJa, kSingPlainEn, kSingPlainKansai);
    }, kEditMax, true},
    {4, ARRAY(kListenFixedReplies, kListenFixedRepliesEn, kListenFixedRepliesKansai, 0)},
    {9, [](ReplySet set, unsigned i) {
        switch (i) {
        case 0: return reply_text<const char *>(set, kListenRetry, kListenRetryEn, kListenRetryKansai);
        case 1: return reply_text<const char *>(set, kListenUnknown, kListenUnknownEn, kListenUnknownKansai);
        case 2: return reply_text<const char *>(set, kListenNoSongJa, kListenNoSongEn, kListenNoSongKansai);
        case 3: return reply_text<const char *>(set, kListenStoryIntro, kListenStoryIntroEn, kListenStoryIntroKansai);
        case 4: return reply_text<const char *>(set, kListenTalkUnavailable, kListenTalkUnavailableEn, kListenTalkUnavailableKansai);
        default: return reply_text(set, kListenMiscReplies, kListenMiscRepliesEn, kListenMiscRepliesKansai)[i - 1];
        }
    }},
    CONVERSATION(0), CONVERSATION(1), CONVERSATION(2), CONVERSATION(3), CONVERSATION(4),
    GREETING(0), GREETING(1), TOY(0), TOY(1), TOY(2), TOY(3),
    {1, SCALAR(kListenVolumeFormat, kListenVolumeFormatEn, kListenVolumeFormatKansai), kListenReplyBytes - 1, false, marks(volume)},
    {2, [](ReplySet set, unsigned i) {
        return i ? reply_text<const char *>(set, kListenTimeUnknown, kListenTimeUnknownEn, kListenTimeUnknownKansai)
                 : reply_text<const char *>(set, kListenTimeFormat, kListenTimeFormatEn, kListenTimeFormatKansai);
    }, kListenReplyBytes - 1},
    {4, [](ReplySet set, unsigned i) {
        switch (i) {
        case 0: return reply_text<const char *>(set, kListenWeatherBothFormat, kListenWeatherBothFormatEn, kListenWeatherBothFormatKansai);
        case 1: return reply_text<const char *>(set, kListenWeatherTodayFormat, kListenWeatherTodayFormatEn, kListenWeatherTodayFormatKansai);
        case 2: return reply_text<const char *>(set, kListenWeatherUnknown, kListenWeatherUnknownEn, kListenWeatherUnknownKansai);
        default: return reply_text<const char *>(set, kListenTomorrowUnknown, kListenTomorrowUnknownEn, kListenTomorrowUnknownKansai);
        }
    }, kListenReplyBytes - 1},
    {kListenStoryCount, ARRAY(kListenStoryTitles, kListenStoryTitlesEn, kListenStoryTitlesKansai, 0)},
    {kListenStoryCount, [](ReplySet set, unsigned i) {
        return reply_text(set, kListenStories, kListenStoriesEn, kListenStoriesKansai)[i] + kStoryPrefixBytes;
    }, kStoryBodyMax},
};
#undef TOY
#undef GREETING
#undef CONVERSATION
#undef ROW
#undef ARRAY
#undef SCALAR

constexpr unsigned kGroups = sizeof(groups) / sizeof(*groups);
static_assert(kGroups == static_cast<unsigned>(G::Count));
struct Layout {
    unsigned offsets[kGroups] = {};
    unsigned deferred[kGroups] = {};
    unsigned lines = 0, boot_lines = 0;
    constexpr Layout() {
        for (unsigned i = 0; i < kGroups; ++i) {
            offsets[i] = lines;
            lines += groups[i].count;
            if (groups[i].next_boot) {
                deferred[i] = boot_lines;
                boot_lines += groups[i].count;
            }
        }
    }
};
constexpr Layout layout;
constexpr unsigned kSets = 3;
constexpr unsigned kVersions = 256;
// Only load/store these pointers. ESP-IDF can supply the PSRAM-safe atomic
// fallback on Xtensa when the StackChan configuration disables hardware atomics.
using Slot = std::atomic<const char *>;

// Keep up to 256 distinct versions. Pack strings so that short replies do not
// reserve long slots, and budget extra space for a full set of long NVS edits.
constexpr size_t kVersionBytes = kVersions * (kEditMax + 1)
                               + kMaxSaved * (kDisplayBytes - 1 - kEditMax)
                               + kSets * kListenStoryCount * (kListenReplyBytes - kDisplayBytes);

struct Cache {
    Slot saved[kSets][layout.lines]{};
    const char *boot[kSets][layout.boot_lines]{};
    char versions[kVersionBytes];
    size_t used_bytes = 0;
    unsigned used = 0, edits = 0;

    // Scratch space belongs to the NimBLE host task after publication.
    // init() can use it on the startup task while the cache is still private.
    char value[kEditBufferBytes];
    char standard[kEditBufferBytes];
    std::bitset<layout.lines> cleared;
    Transfer transfer{};
};
std::atomic<Cache *> cache{nullptr};

unsigned index_of(G group) { return static_cast<unsigned>(group); }
unsigned index_of(ReplySet set) { return static_cast<unsigned>(set); }
bool valid(ReplySet set, G group, unsigned line)
{
    return index_of(set) < kSets && index_of(group) < kGroups && line < groups[index_of(group)].count;
}

Markers markers(ReplySet set, G group, unsigned line)
{
    if (group == G::Time && line == 0) return set == ReplySet::English ? marks(time_en) : marks(time_ja);
    if (group == G::Weather && line == 0) return set == ReplySet::English ? marks(both_en) : marks(both_ja);
    if (group == G::Weather && line == 1) return set == ReplySet::English ? marks(today_en) : marks(today_ja);
    return groups[index_of(group)].placeholders;
}

struct Output {
    char *text;
    size_t size;
    size_t length = 0;
    void append(const char *source, size_t bytes) {
        if (size && length < size - 1) {
            const size_t fit = bytes < size - 1 - length ? bytes : size - 1 - length;
            memcpy(text + length, source, fit);
        }
        length += bytes;
    }
    int finish() {
        if (size) text[length < size ? length : size - 1] = '\0';
        return static_cast<int>(length);
    }
};

// Only the firmware's own printf formats are converted for display.
bool display_default(ReplySet set, G group, unsigned i, char (&out)[kEditBufferBytes])
{
    const char *format = groups[index_of(group)].defaults(set, i);
    const Markers allowed = markers(set, group, i);
    Output output{out, group == G::StoryBody ? sizeof(out) : kDisplayBytes};
    if (!allowed.size) {
        output.append(format, strlen(format));
        return output.finish() < static_cast<int>(output.size);
    }
    unsigned index = 0;
    while (*format) {
        if (*format != '%') { output.append(format++, 1); continue; }
        ++format;
        if (*format == '%') { output.append(format++, 1); continue; }
        while (*format >= '0' && *format <= '9') ++format;
        if (index >= allowed.size || (*format != 's' && *format != 'u')) return false;
        ++format;
        if (group == G::Time && set != ReplySet::English && index == 1 && strncmp(format, "%s", 2) == 0)
            format += 2;
        const char *label = allowed.items[index++].label;
        output.append(label, strlen(label));
    }
    return index == allowed.size && output.finish() < static_cast<int>(output.size);
}

// Strict UTF-8, excluding NUL, ASCII/C1 controls, and Unicode line separators.
bool clean_utf8(const char *text, size_t len)
{
    bool non_space = false;
    for (size_t i = 0; i < len;) {
        const unsigned start = static_cast<uint8_t>(text[i++]);
        if (start < 0x20 || start == 0x7f) return false;
        if (start < 0x80) {
            non_space |= start != ' ';
            continue;
        }
        unsigned code, remaining, minimum;
        if (start >= 0xc2 && start <= 0xdf) { code = start & 31; remaining = 1; minimum = 0x80; }
        else if (start >= 0xe0 && start <= 0xef) { code = start & 15; remaining = 2; minimum = 0x800; }
        else if (start >= 0xf0 && start <= 0xf4) { code = start & 7; remaining = 3; minimum = 0x10000; }
        else return false;
        if (remaining > len - i) return false;
        while (remaining--) {
            const unsigned tail = static_cast<uint8_t>(text[i++]);
            if ((tail & 0xc0) != 0x80) return false;
            code = (code << 6) | (tail & 63);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)
            || (code >= 0x80 && code <= 0x9f) || code == 0x2028 || code == 0x2029) return false;
        const bool space = code == 0xa0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200a)
                           || code == 0x202f || code == 0x205f || code == 0x3000 || code == 0xfeff;
        non_space |= !space;
    }
    return non_space;
}

Result expand(const char *text, Markers allowed, const char *const *values, Output &output, size_t &literal)
{
    unsigned used = 0;
    while (*text) {
        if (*text == '}') return Invalid;
        if (*text != '{') { output.append(text++, 1); ++literal; continue; }
        unsigned marker = 0;
        for (; marker < allowed.size; ++marker) {
            const char *label = allowed.items[marker].label;
            if (strncmp(text, label, strlen(label)) == 0) break;
        }
        if (marker == allowed.size || (used & (1u << marker))) return Invalid;
        used |= 1u << marker;
        text += strlen(allowed.items[marker].label);
        if (values) output.append(values[marker], strlen(values[marker]));
        else output.length += allowed.items[marker].max;
    }
    return Ok;
}

bool reserved(const char *text)
{
    return strstr(text, "###") || nk_trivia_prefix_of(text)
           || strcmp(text, "トリビア") == 0 || strcmp(text, "はんてん") == 0;
}

size_t input_limit(G group, unsigned line)
{
    if (group == G::StoryBody) return kStoryBodyMax;
    return group == G::Weather && line < 2 ? kDisplayBytes - 1 : kEditMax;
}

bool english_word_char(unsigned c)
{
    return ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '\'';
}

bool story_segments_fit(const char *text, bool english)
{
    // Host G2P: 6,028 runs; 0/5,476 rejected at <=200 ids, 0/464 missed overflows or G2P failures.
    // The 44-morpheme limit first failed at 57 Japanese characters in the corpus (tools/test_story_g2p.py).
    for (const char *start = text; *start;) {
        const char *end = nk_tts_sentence_end(start, english);
        unsigned budget = 10, characters = 0;  // Half-id units; includes 5 ids for framing.
        for (auto p = reinterpret_cast<const uint8_t *>(start); p < reinterpret_cast<const uint8_t *>(end);) {
            const unsigned c = *p++;
            if ((c & 0xc0) == 0x80) continue;
            if (!english && ++characters > 56) return false;
            if (english && english_word_char(c)) {
                const auto *word = p - 1;
                bool vowel = false;
                p = word;
                do {
                    const unsigned lower = *p++ | 32;
                    vowel |= lower == 'a' || lower == 'e' || lower == 'i' || lower == 'o' || lower == 'u' || lower == 'y';
                } while (english_word_char(*p));
                const unsigned length = p - word;
                budget += vowel ? 5 * length + 2 : 36 * length;
            } else {
                const unsigned code = c >= 0xe0 && c <= 0xef
                    ? ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63) : c;
                const bool digit = (code >= '0' && code <= '9') || (code >= U'０' && code <= U'９');
                const bool punctuation = code == '.' || code == '?' || code == '!' || code == ',';
                if (english) {
                    budget += c >= '0' && c <= '9' ? 24 : punctuation || c == ':' || c == ';' ? 2 : 0;
                } else if (punctuation || code == U'、' || code == U'。' || code == U'！' || code == U'？') {
                    budget += 2;
                } else {
                    budget += digit ? 20 : code >= 0x3040 && code <= 0x309f ? 10
                            : (code >= 0x3400 && code <= 0x9fff) || code == U'々' ? 14 : 8;
                }
            }
            if (budget > 2 * 259) return false;
        }
        start = end;
    }
    return true;
}

Result validate(ReplySet set, G group, unsigned line, const char *text, size_t len, const char *standard)
{
    if (len > input_limit(group, line)) return TooLong;
    if (!clean_utf8(text, len) || reserved(text)) return Invalid;
    const Markers allowed = markers(set, group, line);
    Output estimate{nullptr, 0};
    size_t literal = 0;
    const auto result = expand(text, allowed, nullptr, estimate, literal);
    if (result != Ok) return result;
    const unsigned max = group == G::Song && line == 1 ? kSingIntroMax : groups[index_of(group)].output_max;
    if (estimate.length > max || (group == G::StoryBody && !story_segments_fit(text, set == ReplySet::English))) return TooLong;
    if (group == G::Weather) {
        Output unused{nullptr, 0};
        size_t max_literal = 0;
        expand(standard, allowed, nullptr, unused, max_literal);
        if (literal > max_literal) return TooLong;
    }
    return Ok;
}

constexpr char kNamespace[] = "nk_reply_edits";
void key_for(char (&key)[7], unsigned set, unsigned group, unsigned line)
{
    const char hex[] = "0123456789abcdef";
    key[0] = 'r';
    key[1] = hex[set];
    key[2] = hex[group >> 4];
    key[3] = hex[group & 15];
    key[4] = hex[line >> 4];
    key[5] = hex[line & 15];
    key[6] = '\0';
}

class StorageHandle {
public:
    ~StorageHandle() { if (opened) nvs_close(handle); }
    esp_err_t open(nvs_open_mode_t mode) {
        const auto err = nvs_open(kNamespace, mode, &handle);
        opened = err == ESP_OK;
        return err;
    }
    nvs_handle_t handle{};
private:
    bool opened = false;
};

const char *keep(Cache &state, const char *text, G group)
{
    const size_t prefix = group == G::StoryBody ? kStoryPrefixBytes : 0;
    char *end = state.versions + state.used_bytes;
    for (const char *version = state.versions; version < end; version += strlen(version) + 1) {
        const bool story = strncmp(version, kStoryPrefix, kStoryPrefixBytes) == 0;
        if (story == (prefix != 0) && strcmp(version + prefix, text) == 0) return version;
    }
    const size_t bytes = prefix + strlen(text) + 1;
    if (state.used == kVersions || bytes > sizeof(state.versions) - state.used_bytes) return nullptr;
    if (prefix) memcpy(end, kStoryPrefix, prefix);
    memcpy(end + prefix, text, bytes - prefix);
    state.used_bytes += bytes;
    ++state.used;
    return end;
}

// The host task is the sole writer once the cache is published. Readers can
// retain any published pointer, so reuse identical strings and cap new versions.
void publish(Cache &state, unsigned set, unsigned group, unsigned line, const char *text)
{
    auto &slot = state.saved[set][layout.offsets[group] + line];
    const char *old = slot.load();
    slot.store(text);
    if (!old && text) ++state.edits;
    if (old && !text) --state.edits;
}
}  // namespace

void init()
{
    if (cache.load()) return;
    void *memory = heap_caps_malloc(sizeof(Cache), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) return;
    auto &state = *new (memory) Cache{};
    auto &text = state.value;
    auto &standard = state.standard;
    StorageHandle nvs;
    if (nvs.open(NVS_READONLY) == ESP_OK) {
        for (unsigned set = 0; set < kSets; ++set) {
            for (unsigned group = 0; group < kGroups; ++group) {
                for (unsigned line = 0; line < groups[group].count && state.edits < kMaxSaved; ++line) {
                    char key[7];
                    key_for(key, set, group, line);
                    size_t size = sizeof(text);
                    const auto s = static_cast<ReplySet>(set);
                    const auto g = static_cast<G>(group);
                    if (nvs_get_str(nvs.handle, key, text, &size) != ESP_OK || size < 2 || size > sizeof(text)
                        || text[size - 1] != '\0' || !display_default(s, g, line, standard)
                        || validate(s, g, line, text, size - 1, standard) != Ok || strcmp(text, standard) == 0) continue;
                    const char *value = keep(state, text, g);
                    publish(state, set, group, line, value);
                    if (groups[group].next_boot) state.boot[set][layout.deferred[group] + line] = value;
                }
            }
        }
    }
    cache.store(&state);
}

bool ready() { return cache.load() != nullptr; }
Transfer *transfer() { auto *state = cache.load(); return state ? &state->transfer : nullptr; }
unsigned count(G group) { return index_of(group) < kGroups ? groups[index_of(group)].count : 0; }

const char *override_text(ReplySet set, G group, unsigned index)
{
    const auto *state = cache.load();
    if (!state || !valid(set, group, index)) return nullptr;
    const unsigned s = index_of(set), g = index_of(group);
    if (groups[g].next_boot) return state->boot[s][layout.deferred[g] + index];
    return state->saved[s][layout.offsets[g] + index].load();
}

int render(ReplySet set, G group, unsigned index, char *out, size_t size,
           std::initializer_list<const char *> values)
{
    const char *text = override_text(set, group, index);
    if (!text) return -1;
    const Markers allowed = markers(set, group, index);
    if (values.size() != allowed.size) return -1;
    Output output{out, size};
    size_t literal = 0;
    if (expand(text, allowed, values.begin(), output, literal) != Ok) return -1;
    const int written = output.finish();
    if (written == 0 || (size && output.length < size && reserved(out))) return -1;
    return written;
}

const char *read(ReplySet set, G group, unsigned index, uint8_t &flags)
{
    auto *state = cache.load();
    if (!state || !valid(set, group, index)) return nullptr;
    const unsigned g = index_of(group);
    const char *edited = state->saved[index_of(set)][layout.offsets[g] + index].load();
    flags = (edited ? 1 : 0) | (groups[g].next_boot ? 2 : 0);
    if (edited) return edited + (group == G::StoryBody ? kStoryPrefixBytes : 0);
    return display_default(set, group, index, state->standard) ? state->standard : nullptr;
}

// All mutations after initialization run on the NimBLE host task.
Result save(ReplySet set, G group, unsigned index, const char *text, size_t length)
{
    auto *state = cache.load();
    if (!state) return Storage;
    if (!valid(set, group, index)) return Address;
    if (length >= kEditBufferBytes || (group != G::StoryBody && length >= kDisplayBytes)) return TooLong;
    if (length && !text) return Invalid;
    const unsigned s = index_of(set), g = index_of(group);
    const char *old = state->saved[s][layout.offsets[g] + index].load();
    auto &value = state->value;
    if (length) {
        auto &standard = state->standard;
        if (!display_default(set, group, index, standard)) return Invalid;
        if (length == strlen(standard) && memcmp(text, standard, length) == 0) length = 0;
        else {
            memcpy(value, text, length);
            value[length] = '\0';
            const Result check = validate(set, group, index, value, length, standard);
            if (check != Ok) return check;
            if (old && strcmp(old + (group == G::StoryBody ? kStoryPrefixBytes : 0), value) == 0) return Ok;
            if (!old && state->edits >= kMaxSaved) return Full;
        }
    }

    char key[7];
    key_for(key, s, g, index);
    StorageHandle readonly;
    const auto opened = readonly.open(NVS_READONLY);
    if (opened != ESP_OK && opened != ESP_ERR_NVS_NOT_FOUND) return Storage;
    if (!length) {
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Ok;
        size_t unused = 0;
        // A wrong-typed value still has a key and is erased below.
        if (nvs_get_str(readonly.handle, key, nullptr, &unused) == ESP_ERR_NVS_NOT_FOUND) return Ok;
        StorageHandle writable;
        if (writable.open(NVS_READWRITE) != ESP_OK) return Storage;
        const auto err = nvs_erase_key(writable.handle, key);
        if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return Storage;
        if (nvs_commit(writable.handle) != ESP_OK) return Storage;
        publish(*state, s, g, index, nullptr);
        return Ok;
    }

    // Strings use one header entry plus one entry per 32 bytes including NUL.
    // Budget the replacement and first-time namespace allocation before writing.
    nvs_stats_t stats{};
    constexpr size_t kEntryBytes = 32;
    const size_t text_entries = (length + 1 + kEntryBytes - 1) / kEntryBytes;
    const size_t entries = 1 + text_entries + (opened == ESP_ERR_NVS_NOT_FOUND ? 1 : 0);
    if (nvs_get_stats(nullptr, &stats) != ESP_OK || stats.available_entries < 64 + entries) return Storage;
    StorageHandle nvs;
    if (nvs.open(NVS_READWRITE) != ESP_OK) return Storage;
    const size_t before = state->used_bytes;
    const char *kept = keep(*state, value, group);
    if (!kept) return Restart;
    if (nvs_set_str(nvs.handle, key, value) != ESP_OK || nvs_commit(nvs.handle) != ESP_OK) {
        if (state->used_bytes != before) {
            // The appended version was never published to a reader.
            state->used_bytes = before;
            --state->used;
        }
        return Storage;
    }
    publish(*state, s, g, index, kept);
    return Ok;
}

Result reset(ReplySet set)
{
    auto *state = cache.load();
    if (!state) return Storage;
    if (index_of(set) >= kSets) return Address;

    StorageHandle readonly;
    const auto opened = readonly.open(NVS_READONLY);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return Ok;
    if (opened != ESP_OK) return Storage;
    StorageHandle writable;
    if (writable.open(NVS_READWRITE) != ESP_OK) return Storage;

    const unsigned s = index_of(set);
    auto &cleared = state->cleared;
    cleared.reset();
    Result result = Ok;
    for (unsigned g = 0; g < kGroups; ++g) {
        for (unsigned i = 0; i < groups[g].count; ++i) {
            char key[7];
            key_for(key, s, g, i);
            const auto err = nvs_erase_key(writable.handle, key);
            if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) cleared.set(layout.offsets[g] + i);
            else result = Storage;
        }
    }
    if (nvs_commit(writable.handle) != ESP_OK) return Storage;
    for (unsigned g = 0; g < kGroups; ++g)
        for (unsigned i = 0; i < groups[g].count; ++i)
            if (cleared[layout.offsets[g] + i]) publish(*state, s, g, i, nullptr);
    return result;
}

Result Transfer::append(uint8_t g, uint8_t i, unsigned length, unsigned offset,
                        const uint8_t *bytes, size_t size, bool &complete)
{
    complete = false;
    if (length > (g == static_cast<uint8_t>(G::StoryBody) ? kStoryBodyMax : kDisplayBytes - 1)) {
        clear();
        return TooLong;
    }
    if (!offset) {
        clear();
        group = g;
        index = i;
        total = length;
    }
    if (group != g || index != i || total != length || received != offset || offset > length
        || size > length - offset || (!size && length != 0)) {
        clear();
        return Sequence;
    }
    if (size) memcpy(text + offset, bytes, size);
    received += size;
    complete = received == length;
    if (complete) { text[length] = '\0'; clear(); }
    return Ok;
}
}  // namespace nk_reply

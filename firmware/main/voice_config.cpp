#include "voice_config.h"
#include "voice_reply_defaults.h"
#include "reply_edit.h"
// DLS-284: CONFIG_NK_BOARD_STACKCHAN（StackChan のビルドだけの字幕・首の入り切りの設定）。ホスト試験は sdkconfig.h を持たない（未定義 = 既定のビルドの枝）ので、あるときだけ読む
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif
#include "display_style.h"
#include "trivia_table.h"
#include "interaction_messages.h"
#include "listen_mode.h"
#include "mic_gain.h"
#include "talk_tone.h"
#include "ble_stream.h"
#include "servo_option.h"
#include "nk_event_core.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#if CONFIG_NK_BOARD_STACKCHAN
#include <utility>
#endif
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "cJSON.h"

extern "C" bool nk_tts_lang_en(void);

namespace {

constexpr char kTag[] = "nk-vcfg";
constexpr char kNvsNamespace[] = "nk_voice";
constexpr char kNvsKeyVolume[] = "vol";
constexpr char kNvsKeyName[] = "name";
constexpr char kNvsKeySwapNodTilt[] = "swap_nt";
constexpr char kNvsKeyDisplayStyle[] = "disp_style";
constexpr char kNvsKeyIrPin[] = "ir_pin";
#if CONFIG_NK_BOARD_STACKCHAN
// DLS-284（nonkiai-stackchan-dev DLS-084）: StackChan では同じスイッチ（CTRL 0x29 / STATUS 0xA0）を首の振りの入り切りに使う。SG90 の時代に保存された
// servo_en=0 を引き継がないように別のキーに置き、キーが無いときは有効（首を動かす）。15 文字以内
constexpr char kNvsKeyServoEnabled[] = "head_en";
#else
// DLS-250: サーボ（Grove GPIO2 の SG90）の有効（0 / 1）。キーが無い古い NVS は無効（既定）。15 文字以内
constexpr char kNvsKeyServoEnabled[] = "servo_en";
#endif
// DLS-254: 瞬きに合わせたサーボの動き（8°）の有効（0 / 1）。キーが無い古い NVS は有効（既定。今までの動き）。15 文字以内
constexpr char kNvsKeyServoBlink[] = "servo_blink";
#if CONFIG_NK_BOARD_STACKCHAN
constexpr char kNvsKeySubSpeech[] = "sub_speech";   // DLS-095（nonkiai-stackchan-dev）/ DLS-284: 字幕（発話）。キーが無い古い NVS は出す（既定）
constexpr char kNvsKeySubSong[] = "sub_song";       // DLS-095 / DLS-284: 字幕（歌の歌詞）。同上
constexpr char kNvsKeyMicGain[] = "mic_gain";       // DLS-331: 聞き取りのマイクの感度の段（StackChan）。キーが無い・範囲外は既定の段
#endif
constexpr char kNvsKeyTalkTone[] = "talk_tone";
static std::atomic<int8_t> s_talk_tone{0};
constexpr char kNvsKeyListenMode[] = "listen_mode"; // 旧 "ir_auto" は読まない（stt32 DLS-1082）
// DLS-221: 声のリミッタ・5 kHz の EQ の入切と、EQ で削る量（dB）。キーが無い古い NVS は既定（どちらも切）
constexpr char kNvsKeyDspLimiter[] = "dsp_lim";
constexpr char kNvsKeyDspEq[] = "dsp_eq";
constexpr char kNvsKeyDspEqCut[] = "dsp_eqcut";
// DLS-223: 声の話す速さ（倍率 × 100）。キーが無い古い NVS と、範囲外・刻み外の値は 100（1.0 倍 = 今までと同じ音）
constexpr char kNvsKeyRate[] = "rate_x100";
// DLS-310: 前回の起動の声の言語（0 = 日本語・1 = 英語）。キーが無い古い NVS は日本語（英語の声の前の版は日本語だけ）
constexpr char kNvsKeyLang[] = "lang";
constexpr char kNvsKeyReplies[] = "replies";
constexpr char kDefaultName[] = "のんきちゃん";
constexpr char kLegacyDefaultTap1[] = "タップいち";
// 書き換えられる動きの文の既定（s_configs と同じ並び）。tap1 は名前から組み立て直す（set_self_introduction）。
// トリビア・はんてんは命令の印なので、言語に依らず同じ（DLS-301 の 2-A。英語の端末で印のときに話す文は別の行で足す）
constexpr const char *kConfigDefaultsJa[] = {
    "私はのんきちゃん。遊んでね", "トリビア", "３秒じっとしてね", "ウンウン、私もそう思うよ。", "むにゃむにゃ、おやすみなさい", "はんてん",
    "あれれ、なにかあったかな？", "大変だったね。大丈夫だよ。", "", "リセットしたよ", "うまくできなかったよ。もう一度ためしてね",
    "おはよう。ああよくねた", "まえにすすんで！", "うしろにさがって！", "みぎにまわって！", "ひだりにまわって！",
};
constexpr const char *kConfigDefaultsEn[] = {
    "I'm Nonki. Let's play!", "トリビア", "Please hold still for three seconds.", "Uh huh, I think so too.", "Yawn, good night.", "はんてん",
    "Oh? Did something happen?", "That was hard. It's okay.", "", "All reset!", "That didn't work. Please try again.",
    "Good morning. I slept so well.", "Go forward!", "Go back!", "Turn right!", "Turn left!",
};
static_assert(sizeof(kConfigDefaultsJa) == sizeof(kConfigDefaultsEn));

static std::atomic<ReplySet> s_reply_set{ReplySet::Standard};
static std::atomic<bool> s_reply_ready{false};
static std::atomic<uint8_t> s_reply_setting{0};
// Serialize the NVS key across BLE, serial and full configuration saves.
class ReplySettingLock {
public:
    ReplySettingLock() { xSemaphoreTake(mutex(), portMAX_DELAY); }
    ~ReplySettingLock() { xSemaphoreGive(mutex()); }
    ReplySettingLock(const ReplySettingLock &) = delete;
    ReplySettingLock &operator=(const ReplySettingLock &) = delete;

private:
    static SemaphoreHandle_t mutex() {
        static StaticSemaphore_t storage;
        static const SemaphoreHandle_t handle = xSemaphoreCreateMutexStatic(&storage);
        return handle;
    }
};
static std::atomic<bool> s_dictionary_kansai{false};
struct LangTexts {
    const char *name;
    const char *const *greetings, *const *sleep, *const *wake, *const *sleep_talk, *const *nod, *const *tilt, *const *turn, *const *config;
    const char *boot, *button;
};
constexpr LangTexts kTextsJa = {kDefaultName, kGreetings, kSleepMessages, kWakeMessages, kSleepTalkMessages,
                                kNodMessages, kTiltMessages, kTurnMessages, kConfigDefaultsJa, kBootSpeechFormat, kButtonSpeechFormat};
constexpr LangTexts kTextsEn = {kDefaultNameEn, kGreetingsEn, kSleepMessagesEn, kWakeMessagesEn, kSleepTalkMessagesEn,
                                kNodMessagesEn, kTiltMessagesEn, kTurnMessagesEn, kConfigDefaultsEn, kBootSpeechFormatEn, kButtonSpeechFormatEn};
constexpr LangTexts kTextsKansai = {
    kDefaultName, kGreetingsKansai, kSleepMessagesKansai, kWakeMessagesKansai, kSleepTalkMessagesKansai,
    kNodMessagesKansai, kTiltMessagesKansai, kTurnMessagesKansai, kConfigDefaultsKansai,
    kBootSpeechFormatKansai, kButtonSpeechFormatKansai,
};
static const LangTexts &texts(ReplySet set = s_reply_set.load())
{
    return *reply_text(set, &kTextsJa, &kTextsEn, &kTextsKansai);
}
static_assert(sizeof(kGreetingsKansai) == sizeof(kGreetings));
static_assert(sizeof(kSleepMessagesKansai) == sizeof(kSleepMessages));
static_assert(sizeof(kWakeMessagesKansai) == sizeof(kWakeMessages));
static_assert(sizeof(kSleepTalkMessagesKansai) == sizeof(kSleepTalkMessages));
static_assert(sizeof(kConfigDefaultsKansai) == sizeof(kConfigDefaultsJa));
static_assert(sizeof(kBootSpeechFormatKansai) - 3 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BOOT_SPEECH_MAX_LEN);
static_assert(sizeof(kButtonSpeechFormatKansai) - 3 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BUTTON_SPEECH_MAX_LEN);
static_assert([] {
    for (const char *line : kConfigDefaultsKansai) {
        size_t len = 0;
        while (line[len]) ++len;
        if (len >= NK_VOICE_TEXT_MAX_LEN) return false;
    }
    return true;
}());

static size_t random_message_index(size_t count)
{
    const uint32_t limit = UINT32_MAX - (UINT32_MAX % count);
    uint32_t value;
    do { value = esp_random(); } while (value >= limit);
    return value % count;
}
constexpr uint8_t kDefaultVolume = 100;
static uint8_t s_volume = kDefaultVolume;
// DLS-221: 値は 3 つを 1 つの atomic に詰める（BLE / serial の書き手と、読み手が別のタスクでも、3 つの組が揃う）。
constexpr uint32_t pack_dsp(uint8_t limiter, uint8_t eq, uint8_t cut_db) {
    return static_cast<uint32_t>(limiter) | (static_cast<uint32_t>(eq) << 8) | (static_cast<uint32_t>(cut_db) << 16);
}
constexpr uint32_t kDspDefaultPacked = pack_dsp(0, 0, NK_VOICE_EQ_CUT_DEFAULT_DB);
static std::atomic<uint32_t> s_dsp{kDspDefaultPacked};
static bool s_swap_nod_tilt = true;
static std::atomic<uint8_t> s_ir_pin{0};
// DLS-250: サーボの有効（0 / 1）。ir_pin=1（外付け IR）と同じ GPIO2 を使うので、両方が立つことはない（set で拒み、読み込みで解く）。
// 書き手は BLE の CTRL（NimBLE の host task）と NVS の読み直し（起動時の main か、同じ host task）で、同時には来ない。
#if CONFIG_NK_BOARD_STACKCHAN
static std::atomic<uint8_t> s_servo_enabled{1};   // DLS-284: StackChan では首の入り切り。既定は有効（首を動かす）
#else
static std::atomic<uint8_t> s_servo_enabled{0};
#endif
// DLS-254: 瞬きに合わせて動く（0 / 1）。既定は 1（今までの動き）。サーボの有効・無効とは独立。書き手は s_servo_enabled と同じ
static std::atomic<uint8_t> s_servo_blink{1};
#if CONFIG_NK_BOARD_STACKCHAN
static std::atomic<uint8_t> s_mic_gain{NK_MIC_GAIN_DEFAULT};   // DLS-331: 聞き取りのマイクの感度の段（StackChan のビルドだけが使う）
static std::atomic<uint8_t> s_sub_speech{1};   // DLS-095 / DLS-284: 字幕（発話）。既定は出す
static std::atomic<uint8_t> s_sub_song{1};     // DLS-095 / DLS-284: 字幕（歌の歌詞）。既定は出す
#endif
static std::atomic<uint8_t> s_listen_mode{NK_LISTEN_MODE_PLUSH};
static char s_name[NK_VOICE_NAME_MAX_LEN] = "のんきちゃん";
// DLS-223: 声の話す速さ。範囲内で、最小値から刻みの倍数だけ離れた値（70, 75, ..., 150）だけを持つ。BLE・serial の書き手と読み手が別のタスク。
constexpr bool rate_x100_valid(uint8_t rate_x100) {
    return rate_x100 >= NK_VOICE_RATE_MIN_X100 && rate_x100 <= NK_VOICE_RATE_MAX_X100
        && (rate_x100 - NK_VOICE_RATE_MIN_X100) % NK_VOICE_RATE_STEP_X100 == 0;
}
static std::atomic<uint8_t> s_rate_x100{NK_VOICE_RATE_DEFAULT_X100};

static bool is_unicode_space(uint32_t cp)
{
    return (cp >= 0x09 && cp <= 0x0D) || cp == 0x20 || cp == 0x85
        || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A)
        || cp == 0x2028 || cp == 0x2029 || cp == 0x202F
        || cp == 0x205F || cp == 0x3000;
}

// 名前だけは送信・保存前に厳密に検証する。既存の自由な発声テキストの
// 受け付け方は変更しない。
static bool validate_name(const char *name, size_t *out_len)
{
    if (name == nullptr) return false;
    const size_t len = std::strlen(name);
    if (len == 0 || len > NK_VOICE_NAME_MAX_BYTES) return false;

    size_t i = 0;
    size_t chars = 0;
    bool only_space = true;
    while (i < len) {
        const uint8_t b0 = static_cast<uint8_t>(name[i]);
        uint32_t cp = 0;
        size_t width = 0;
        if (b0 <= 0x7F) {
            cp = b0;
            width = 1;
        } else if (b0 >= 0xC2 && b0 <= 0xDF) {
            cp = b0 & 0x1F;
            width = 2;
        } else if (b0 >= 0xE0 && b0 <= 0xEF) {
            cp = b0 & 0x0F;
            width = 3;
        } else if (b0 >= 0xF0 && b0 <= 0xF4) {
            cp = b0 & 0x07;
            width = 4;
        } else {
            return false;
        }
        if (i + width > len) return false;
        for (size_t j = 1; j < width; ++j) {
            const uint8_t bj = static_cast<uint8_t>(name[i + j]);
            if ((bj & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (bj & 0x3F);
        }
        // Reject overlong encodings, surrogate code points, and values outside
        // Unicode. Control characters would make the preview/log ambiguous.
        if ((width == 2 && cp < 0x80) || (width == 3 && cp < 0x800)
            || (width == 4 && cp < 0x10000) || cp > 0x10FFFF
            || (cp >= 0xD800 && cp <= 0xDFFF) || cp < 0x20 || cp == 0x7F
            || (cp >= 0x80 && cp <= 0x9F) || cp == 0x2028 || cp == 0x2029) {
            return false;
        }
        if (!is_unicode_space(cp)) only_space = false;
        if (++chars > NK_VOICE_NAME_MAX_CHARS) return false;
        i += width;
    }
    if (only_space) return false;
    if (out_len != nullptr) *out_len = len;
    return true;
}

// デフォルト設定テーブル
nk_action_voice_config_t s_configs[] = {
    {NK_MOTION_TAP1,           "tap1",           "私はのんきちゃん。遊んでね"},
    {NK_MOTION_TAP2,           "tap2",           "トリビア"},
    {NK_MOTION_TAP3,           "tap3",           "３秒じっとしてね"},
    {NK_MOTION_NOD,            "nod",            "ウンウン、私もそう思うよ。"},
    {NK_MOTION_ROCK,           "rock",           "むにゃむにゃ、おやすみなさい"},
    {NK_MOTION_SPIN180,        "spin180",        "はんてん"},
    {NK_MOTION_TILT_LR,        "tilt_lr",        "あれれ、なにかあったかな？"},
    {NK_MOTION_TURN_LR,        "turn_lr",        "大変だったね。大丈夫だよ。"},
    {NK_MOTION_CALIB_START,    "calib_start",    ""}, // 合図音ピピッがあるため既定は無声
    {NK_MOTION_CALIB_COMPLETE, "calib_complete", "リセットしたよ"},
    {NK_MOTION_CALIB_FAILED,   "calib_failed",   "うまくできなかったよ。もう一度ためしてね"},
    {NK_MOTION_WAKEUP,         "wakeup",         "おはよう。ああよくねた"},
    {NK_MOTION_NONE, "toy_forward", "まえにすすんで！"},
    {NK_MOTION_NONE, "toy_back", "うしろにさがって！"},
    {NK_MOTION_NONE, "toy_right", "みぎにまわって！"},
    {NK_MOTION_NONE, "toy_left", "ひだりにまわって！"},
};

constexpr size_t kConfigCount = sizeof(s_configs) / sizeof(s_configs[0]);
static_assert(sizeof(kConfigDefaultsJa) / sizeof(kConfigDefaultsJa[0]) == kConfigCount, "既定の文は s_configs と同じ数");

static bool set_self_introduction(const LangTexts &t = texts())
{
    char greeting[NK_VOICE_TEXT_MAX_LEN] = {0};
    const int written = std::snprintf(greeting, sizeof(greeting),
                                      t.greetings[0], s_name);
    if (written < 0 || static_cast<size_t>(written) >= sizeof(greeting)) {
        return false;
    }
    std::strncpy(s_configs[0].text, greeting, sizeof(s_configs[0].text) - 1);
    s_configs[0].text[sizeof(s_configs[0].text) - 1] = '\0';
    return true;
}

static bool build_greeting(const char *name, char *buffer, size_t size)
{
    if (!name || !buffer || size == 0) return false;
    const size_t index = random_message_index(kGreetingCount);
    // [0] also defines the tap1 default in the motion settings.
    int written = index == 0 ? -1
        : nk_reply::render(s_reply_set.load(), ReplyGroup::Greeting, index - 1, buffer, size, {name});
    if (written < 0) written = std::snprintf(buffer, size, texts().greetings[index], name);
    return written > 0 && static_cast<size_t>(written) < size;
}

// DLS-230 / DLS-238: 名前入りの発話（起動の発話・画面ボタンの試験の発話）の組み立ての共通の下請け。format は %s を 1 つだけ持つ
// 呼び手の定数（名前は引数なので、名前の中の % は書式として読まれない）。build_greeting と同じ流儀（snprintf の戻り値で、
// 書き込み失敗と切り詰めを失敗にする）。失敗したら空文字にして、切れた文（UTF-8 の途中で切れうる）が呼び手に残らないようにする。
static bool build_named_speech(const char *format, const char *name, char *buffer, size_t size)
{
    if (!buffer || size == 0) return false;
    buffer[0] = '\0';
    if (!name) return false;
    const int written = std::snprintf(buffer, size, format, name);
    if (written > 0 && static_cast<size_t>(written) < size) return true;
    buffer[0] = '\0';
    return false;
}

static bool build_named_reply(ReplyGroup group, const char *format, const char *name, char *buffer, size_t size)
{
    if (name && buffer && size) {
        const int written = nk_reply::render(s_reply_set.load(), group, 0, buffer, size, {name});
        if (written >= 0) {
            if (written > 0 && static_cast<size_t>(written) < size) return true;
            buffer[0] = '\0';
            return false;
        }
    }
    return build_named_speech(format, name, buffer, size);
}

// DLS-230: 起動の発話「わたしは、<名前>です。どうぞよろしくね！」
static bool build_boot_speech(const char *name, char *buffer, size_t size)
{
    return build_named_reply(ReplyGroup::Boot, texts().boot, name, buffer, size);
}

// DLS-238: 画面ボタンの試験の発話「こんにちは、<名前>だよ」
static bool build_button_speech(const char *name, char *buffer, size_t size)
{
    return build_named_reply(ReplyGroup::Button, texts().button, name, buffer, size);
}

} // namespace

size_t nk_voice_config_count(void) {
    return kConfigCount;
}

const nk_action_voice_config_t *nk_voice_config_get_at(size_t index) {
    if (index >= kConfigCount) return nullptr;
    return &s_configs[index];
}

bool nk_voice_config_build_greeting(char *buffer, size_t size)
{
    return build_greeting(s_name, buffer, size);
}

bool nk_voice_config_build_boot_speech(char *buffer, size_t size)
{
    return build_boot_speech(s_name, buffer, size);
}

bool nk_voice_config_build_button_speech(char *buffer, size_t size)
{
    return build_button_speech(s_name, buffer, size);
}

const char *nk_voice_config_get_listen_reply(uint8_t intent) {
    constexpr const char *keys[] = {"toy_forward", "toy_back", "toy_right", "toy_left"};
    if (intent >= 4) return nullptr;
    for (const auto &config : s_configs) {
        if (std::strcmp(config.key_name, keys[intent]) == 0) return config.text;
    }
    return nullptr;
}

const char *nk_voice_config_get_text(nk_motion_event_t event) {
    if (event == NK_MOTION_NONE) return nullptr;
    for (size_t i = 0; i < kConfigCount; ++i) {
        if (s_configs[i].event == event) {
            const char *configured = s_configs[i].text;
            static int previous[3] = {-1, -1, -1};
            if (event == NK_MOTION_NOD
                && (std::strcmp(configured, "うなずき") == 0
                    || std::strcmp(configured, texts().nod[0]) == 0)) {
                const auto index = nk_choose_message(10, previous[0], esp_random);
                const char *fallback = texts().nod[index];
                return index == 0 ? fallback : nk_reply::line(s_reply_set.load(), ReplyGroup::Nod, index - 1, fallback);
            }
            if (event == NK_MOTION_TILT_LR
                && (std::strcmp(configured, "かしげ") == 0
                    || std::strcmp(configured, texts().tilt[0]) == 0)) {
                const auto index = nk_choose_message(10, previous[1], esp_random);
                const char *fallback = texts().tilt[index];
                return index == 0 ? fallback : nk_reply::line(s_reply_set.load(), ReplyGroup::Tilt, index - 1, fallback);
            }
            if (event == NK_MOTION_TURN_LR
                && (std::strcmp(configured, "みまわし") == 0
                    || std::strcmp(configured, texts().turn[0]) == 0)) {
                const auto index = nk_choose_message(10, previous[2], esp_random);
                const char *fallback = texts().turn[index];
                return index == 0 ? fallback : nk_reply::line(s_reply_set.load(), ReplyGroup::Turn, index - 1, fallback);
            }
            if (event == NK_MOTION_ROCK
                && (std::strcmp(configured, "ねかしつけ") == 0
                    || std::strcmp(configured, texts().sleep[0]) == 0)) {
                const auto index = random_message_index(kSleepMessageCount);
                const char *fallback = texts().sleep[index];
                return index == 0 ? fallback : nk_reply::line(s_reply_set.load(), ReplyGroup::Sleep, index - 1, fallback);
            }
            if (event == NK_MOTION_WAKEUP
                && (std::strcmp(configured, "おきたよ") == 0
                    || std::strcmp(configured, texts().wake[0]) == 0)) {
                const auto index = random_message_index(kWakeMessageCount);
                const char *fallback = texts().wake[index];
                return index == 0 ? fallback : nk_reply::line(s_reply_set.load(), ReplyGroup::Wake, index - 1, fallback);
            }
            if (event == NK_MOTION_TAP2
                && (std::strcmp(s_configs[i].text, "トリビア") == 0
                    || std::strcmp(s_configs[i].text, "タップに") == 0)) {
                size_t index;
                while (!nk_trivia_index(esp_random(), &index)) {}
                // DLS-313: 英語の声の端末は英語の表（同じ番号は同じ事実）
                const char *const trivia = (nk_tts_lang_en() ? kTriviaTextsEn : kTriviaTexts)[index];
                ESP_LOGI(kTag, "[TRIVIA] id=%u text='%s'", (unsigned)(index + 1), trivia);
                return trivia;
            }
            // Only expand the standard introduction. Explicit custom text,
            // including silence, remains compatible with the detailed editor.
            // Extract its name so NAME_SET alone does not change playback;
            // NAME_SAVE commits the name to this introduction as before.
            // DLS-310: 形は今の言語の自己紹介（greetings[0]）の %s の前と後（日本語は「私は」と「。遊んでね」）
            const char *intro = texts().greetings[0];
            const char *mark = std::strstr(intro, "%s");
            const size_t prefix_len = static_cast<size_t>(mark - intro);
            const char *suffix = mark + 2;
            const size_t suffix_len = std::strlen(suffix);
            const char *text = s_configs[i].text;
            const size_t len = std::strlen(text);
            if (event == NK_MOTION_TAP1 && len > prefix_len + suffix_len
                && std::strncmp(text, intro, prefix_len) == 0
                && std::strcmp(text + len - suffix_len, suffix) == 0) {
                const size_t name_len = len - prefix_len - suffix_len;
                if (name_len <= NK_VOICE_NAME_MAX_BYTES) {
                    char name[NK_VOICE_NAME_MAX_LEN] = {};
                    std::memcpy(name, text + prefix_len, name_len);
                    if (validate_name(name, nullptr)) {
                        // Used synchronously by the IMU event producer; the
                        // voice player copies the text into its own queue.
                        static char greeting[NK_VOICE_TEXT_MAX_LEN];
                        if (build_greeting(name, greeting, sizeof(greeting))) {
                            return greeting;
                        }
                    }
                }
            }
            return s_configs[i].text;
        }
    }
    return "";
}

const char *nk_voice_config_get_sleep_talk(void) {
    const auto index = random_message_index(kSleepTalkMessageCount);
    return nk_reply::line(s_reply_set.load(), ReplyGroup::SleepTalk, index, texts().sleep_talk[index]);
}

esp_err_t nk_voice_config_set_text(nk_motion_event_t event, const char *text) {
    if (text == nullptr || event == NK_MOTION_NONE) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < kConfigCount; ++i) {
        if (s_configs[i].event == event) {
            std::strncpy(s_configs[i].text, text, sizeof(s_configs[i].text) - 1);
            s_configs[i].text[sizeof(s_configs[i].text) - 1] = '\0';
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t nk_voice_config_set_text_by_key(const char *key, const char *text) {
    if (key == nullptr || text == nullptr) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < kConfigCount; ++i) {
        if (std::strcmp(s_configs[i].key_name, key) == 0) {
            std::strncpy(s_configs[i].text, text, sizeof(s_configs[i].text) - 1);
            s_configs[i].text[sizeof(s_configs[i].text) - 1] = '\0';
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

// 書き換えられる文と名前を、今のセットの既定に戻す。
static void reset_texts_and_name(void) {
    const LangTexts &t = texts();
    for (size_t i = 0; i < kConfigCount; ++i) {
        std::strncpy(s_configs[i].text, t.config[i], sizeof(s_configs[i].text) - 1);
        s_configs[i].text[sizeof(s_configs[i].text) - 1] = '\0';
    }
    std::strncpy(s_name, t.name, sizeof(s_name) - 1);
    s_name[sizeof(s_name) - 1] = '\0';
}

static void reset_config_defaults(void) {
    reset_texts_and_name();
    s_swap_nod_tilt = true;
    s_listen_mode.store(NK_LISTEN_MODE_PLUSH);
    s_dsp.store(kDspDefaultPacked);
    s_rate_x100.store(NK_VOICE_RATE_DEFAULT_X100);
}

void nk_voice_config_reset_defaults(void) {
    reset_config_defaults();
    const ReplySettingLock lock;
    s_reply_setting.store(0);
}

esp_err_t nk_voice_config_save(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "nvs_open write failed: %s", esp_err_to_name(err));
        return err;
    }

    // Keep the first storage error. Returning only the final commit result used
    // to turn an earlier nvs_set_* failure into a false success notification.
    esp_err_t first_error = ESP_OK;
    for (size_t i = 0; i < kConfigCount; ++i) {
        err = nvs_set_str(handle, s_configs[i].key_name, s_configs[i].text);
        if (err != ESP_OK) {
            if (first_error == ESP_OK) first_error = err;
            ESP_LOGW(kTag, "nvs_set_str failed for %s: %s", s_configs[i].key_name, esp_err_to_name(err));
        }
    }

    err = nvs_set_str(handle, kNvsKeyName, s_name);
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_str failed for %s: %s", kNvsKeyName, esp_err_to_name(err));
    }

    err = nvs_set_u8(handle, kNvsKeyVolume, s_volume);
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyVolume, esp_err_to_name(err));
    }
    {
        const uint32_t dsp = s_dsp.load();
        const struct { const char *key; uint8_t value; } dsp_keys[] = {
            {kNvsKeyDspLimiter, static_cast<uint8_t>(dsp & 0xFF)},
            {kNvsKeyDspEq, static_cast<uint8_t>((dsp >> 8) & 0xFF)},
            {kNvsKeyDspEqCut, static_cast<uint8_t>((dsp >> 16) & 0xFF)},
        };
        for (const auto &item : dsp_keys) {
            err = nvs_set_u8(handle, item.key, item.value);
            if (err != ESP_OK) {
                if (first_error == ESP_OK) first_error = err;
                ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", item.key, esp_err_to_name(err));
            }
        }
    }
    err = nvs_set_u8(handle, kNvsKeySwapNodTilt, s_swap_nod_tilt ? 1 : 0);
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeySwapNodTilt, esp_err_to_name(err));
    }
    err = nvs_set_u8(handle, kNvsKeyListenMode, s_listen_mode.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyListenMode, esp_err_to_name(err));
    }
    // DLS-250: サーボの有効（全設定の保存に入る。音量だけの保存 nk_voice_config_save_volume には入れない）
    err = nvs_set_u8(handle, kNvsKeyServoEnabled, s_servo_enabled.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyServoEnabled, esp_err_to_name(err));
    }
    // DLS-254: 瞬きに合わせて動く（全設定の保存に入る。音量だけの保存 nk_voice_config_save_volume には入れない）
    err = nvs_set_u8(handle, kNvsKeyServoBlink, s_servo_blink.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyServoBlink, esp_err_to_name(err));
    }
#if CONFIG_NK_BOARD_STACKCHAN
    // DLS-095 / DLS-284: 字幕の入切（全設定の保存に入る）
    err = nvs_set_u8(handle, kNvsKeySubSpeech, s_sub_speech.load());
    if (err == ESP_OK) err = nvs_set_u8(handle, kNvsKeySubSong, s_sub_song.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for subtitle: %s", esp_err_to_name(err));
    }
    // DLS-331: マイクの感度（全設定の保存に入る）
    err = nvs_set_u8(handle, kNvsKeyMicGain, s_mic_gain.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyMicGain, esp_err_to_name(err));
    }
#endif
    // DLS-223: 声の話す速さ（全設定の保存に入る。音量だけの保存 nk_voice_config_save_volume には入れない）
    err = nvs_set_u8(handle, kNvsKeyRate, s_rate_x100.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyRate, esp_err_to_name(err));
    }
    err = nvs_set_u8(handle, kNvsKeyIrPin, s_ir_pin.load());
    if (err != ESP_OK) {
        if (first_error == ESP_OK) first_error = err;
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyIrPin, esp_err_to_name(err));
    }
    {
        const ReplySettingLock lock;
        if (first_error == ESP_OK)
            first_error = nvs_set_u8(handle, kNvsKeyReplies, s_reply_setting.load());
        if (first_error == ESP_OK) first_error = nvs_commit(handle);
    }
    nvs_close(handle);
    ESP_LOGI(kTag, "voice config saved to NVS (status=%s)", esp_err_to_name(first_error));
    return first_error;
}

esp_err_t nk_voice_config_save_volume(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "nvs_open write failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, kNvsKeyVolume, s_volume);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "nvs_set_u8 failed for %s: %s", kNvsKeyVolume, esp_err_to_name(err));
    } else {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    ESP_LOGI(kTag, "voice volume saved to NVS (status=%s)", esp_err_to_name(err));
    return err;
}

static void load_talk_tone(nvs_handle_t handle) {
    int8_t db = 0;
    if (nvs_get_i8(handle, kNvsKeyTalkTone, &db) != ESP_OK
        || db < nk_voice_config_talk_tone_min() || db > nk_voice_config_talk_tone_max()) db = 0;
    s_talk_tone.store(db);
}

static void reset_talk_tone_on_load() {
    s_talk_tone.store(0);
    nk_ble_notify_talk_tone();
}

static void load_reply_setting(nvs_handle_t handle, bool available)
{
    const ReplySettingLock lock;
    uint8_t setting = 0;
    if (!available || nvs_get_u8(handle, kNvsKeyReplies, &setting) != ESP_OK || setting > 2) setting = 0;
    s_reply_setting.store(setting);
}

static esp_err_t load_config(bool boot) {
    reset_config_defaults();

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READONLY, &handle);
    load_reply_setting(handle, err == ESP_OK);
    if (err != ESP_OK) {
        ESP_LOGI(kTag, "nvs_open read returned %s; using defaults", esp_err_to_name(err));
        // A first boot has no namespace yet. Defaults are a valid loaded state
        // for the UI, so do not report that expected condition as a failure.
        nk_ble_notify_ir_pin();
        nk_ble_notify_servo();
        nk_ble_notify_servo_blink();   // DLS-254: 0xA0 の次
#if CONFIG_NK_BOARD_STACKCHAN
        nk_ble_notify_subtitle();      // DLS-095 / DLS-284: 0xA1 の次
        nk_ble_notify_mic_gain();      // DLS-331: 0xA4 の次
#endif
        reset_talk_tone_on_load();
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
    }

    uint8_t loaded_set = 0;
    if (nvs_get_u8(handle, kNvsKeyLang, &loaded_set) != ESP_OK || loaded_set > 2) loaded_set = 0;
    const LangTexts &loaded_texts = boot ? texts(static_cast<ReplySet>(loaded_set)) : texts();
    bool tap1_present = false;
    for (size_t i = 0; i < kConfigCount; ++i) {
        char buf[NK_VOICE_TEXT_MAX_LEN] = {0};
        size_t required_size = sizeof(buf);
        err = nvs_get_str(handle, s_configs[i].key_name, buf, &required_size);
        if (err == ESP_OK) {
            if (i == 0) tap1_present = true;
            std::strncpy(s_configs[i].text, buf, sizeof(s_configs[i].text) - 1);
            s_configs[i].text[sizeof(s_configs[i].text) - 1] = '\0';
        } else {
            std::strcpy(s_configs[i].text, loaded_texts.config[i]);
        }
    }

    std::strcpy(s_name, loaded_texts.name);
    bool name_present = false;
    char name_buf[NK_VOICE_NAME_MAX_LEN] = {0};
    size_t name_size = sizeof(name_buf);
    err = nvs_get_str(handle, kNvsKeyName, name_buf, &name_size);
    if (err == ESP_OK) {
        size_t name_len = 0;
        if (validate_name(name_buf, &name_len)) {
            std::memcpy(s_name, name_buf, name_len + 1);
            name_present = true;
        } else {
            ESP_LOGW(kTag, "invalid name in NVS; using default");
        }
    }

    uint8_t loaded_vol = kDefaultVolume;
    if (nvs_get_u8(handle, kNvsKeyVolume, &loaded_vol) == ESP_OK) {
        s_volume = loaded_vol;
    }
    // DLS-221: キーが無い・範囲外の値は、その項目だけ既定（切・5 dB）に戻す（古い NVS はキーが無いので両方切）
    {
        uint8_t limiter = 0, eq = 0, cut = NK_VOICE_EQ_CUT_DEFAULT_DB;
        if (nvs_get_u8(handle, kNvsKeyDspLimiter, &limiter) != ESP_OK || limiter > 1) limiter = 0;
        if (nvs_get_u8(handle, kNvsKeyDspEq, &eq) != ESP_OK || eq > 1) eq = 0;
        if (nvs_get_u8(handle, kNvsKeyDspEqCut, &cut) != ESP_OK || cut > NK_VOICE_EQ_CUT_MAX_DB) cut = NK_VOICE_EQ_CUT_DEFAULT_DB;
        s_dsp.store(pack_dsp(limiter, eq, cut));
    }
    uint8_t loaded_swap = 1;
    if (nvs_get_u8(handle, kNvsKeySwapNodTilt, &loaded_swap) == ESP_OK) {
        s_swap_nod_tilt = loaded_swap != 0;
    }
    uint8_t loaded_mode = NK_LISTEN_MODE_PLUSH;
    if (nvs_get_u8(handle, kNvsKeyListenMode, &loaded_mode) != ESP_OK || !nk_listen_mode_valid(loaded_mode))
        loaded_mode = NK_LISTEN_MODE_PLUSH;
    s_listen_mode.store(loaded_mode);
    // DLS-250: サーボの有効。キーが無い（古い NVS）・読めないときは今の値（ir_pin と同じ）、0 / 1 でない値は無効。
    // ir_pin=1 との矛盾は ir_pin を読んだ後（下の nvs_close の後）で解く。
    uint8_t loaded_servo = s_servo_enabled.load();
    if (nvs_get_u8(handle, kNvsKeyServoEnabled, &loaded_servo) != ESP_OK)
        loaded_servo = s_servo_enabled.load();
    else if (loaded_servo > 1)
        loaded_servo = 0;
    // DLS-254: 瞬きに合わせて動く。キーが無い（古い NVS）・読めないときは今の値（既定は有効）、0 / 1 でない値は既定の有効。動きの状態へは、下の nk_servo_apply_config が付ける前に写す。
    uint8_t loaded_blink = s_servo_blink.load();
    if (nvs_get_u8(handle, kNvsKeyServoBlink, &loaded_blink) != ESP_OK)
        loaded_blink = s_servo_blink.load();
    else if (loaded_blink > 1)
        loaded_blink = 1;
    s_servo_blink.store(loaded_blink);
#if CONFIG_NK_BOARD_STACKCHAN
    // DLS-095 / DLS-284: 字幕の入切。キーが無い（古い NVS）・読めないときは今の値（既定は出す）、0 / 1 でない値は出す
    for (auto [key, flag] : {std::pair<const char *, std::atomic<uint8_t> *>{kNvsKeySubSpeech, &s_sub_speech},
                             std::pair<const char *, std::atomic<uint8_t> *>{kNvsKeySubSong, &s_sub_song}}) {
        uint8_t v = flag->load();
        if (nvs_get_u8(handle, key, &v) != ESP_OK) v = flag->load();
        else if (v > 1) v = 1;
        flag->store(v);
    }
    // DLS-331: マイクの感度。キーが無い（古い NVS）・読めない・範囲外の値は既定の段
    {
        uint8_t level = NK_MIC_GAIN_DEFAULT;
        if (nvs_get_u8(handle, kNvsKeyMicGain, &level) != ESP_OK || !nk_mic_gain_valid(level)) level = NK_MIC_GAIN_DEFAULT;
        s_mic_gain.store(level);
    }
#endif
    load_talk_tone(handle);
    // DLS-223: キーが無い（古い NVS）・範囲外・刻み外の値は 100（1.0 倍 = 今までと同じ音）に戻す
    {
        uint8_t rate = NK_VOICE_RATE_DEFAULT_X100;
        if (nvs_get_u8(handle, kNvsKeyRate, &rate) != ESP_OK || !rate_x100_valid(rate)) rate = NK_VOICE_RATE_DEFAULT_X100;
        s_rate_x100.store(rate);
    }
    uint8_t loaded_pin = s_ir_pin.load();
    if (nvs_get_u8(handle, kNvsKeyIrPin, &loaded_pin) != ESP_OK)
        loaded_pin = s_ir_pin.load();
    else if (loaded_pin > 1)
        loaded_pin = 0;
    s_ir_pin.store(loaded_pin);
    nvs_close(handle);
    // DLS-250: NVS に ir_pin=1（外付け IR）とサーボ有効が両方あったら（例: サーボを知らない旧い版が ir_pin だけ変えた）、サーボを無効扱いにする。
    // 外付け IR は利用者が選んだ機器につながっているので、そこへ PWM を出さない側へ倒す（IR の選択を黙って替えない）。
    // NVS はここでは書き換えない（次の保存で servo_en が 0 に揃う）。画面には通知で無効と届く。
    if (loaded_servo != 0 && s_ir_pin.load() == 1) {
        ESP_LOGW(kTag, "NVS に ir_pin=1（外付け IR）とサーボ有効が両方あるため、サーボを無効にする");
        loaded_servo = 0;
    }
    s_servo_enabled.store(loaded_servo);

    // Standard action label from older firmware enables the built-in catalog.
    // Empty or independently edited text remains an explicit customisation.
    if (std::strcmp(s_configs[1].text, "タップに") == 0) {
        std::strcpy(s_configs[1].text, "トリビア");
    }
    constexpr const char *legacy[] = {
        nullptr, nullptr, "タップさん", "うなずき", "ねかしつけ", nullptr, "かしげ", "みまわし",
        nullptr, "せいこう", "しっぱい", "おきたよ",
    };
    for (size_t i = 0; i < sizeof(legacy) / sizeof(legacy[0]); ++i) {
        if (legacy[i] && std::strcmp(s_configs[i].text, legacy[i]) == 0)
            std::strcpy(s_configs[i].text, loaded_texts.config[i]);
    }

    // Firmware before the name setting stored tap1's initial action label.
    // Migrate only that exact legacy value; a different text is an explicit
    // customisation and must remain untouched. The migration is in RAM and is
    // persisted by the next normal SAVE or NAME_SAVE operation.
    if (!tap1_present || (!name_present && std::strcmp(s_configs[0].text, kLegacyDefaultTap1) == 0)) {
        if (!set_self_introduction(loaded_texts)) {
            ESP_LOGE(kTag, "failed to build default self introduction");
        }
    }
    nk_ble_notify_ir_pin();
    // DLS-250: 読み直したサーボの設定にハードを合わせる（起動時はここで初期位置 65° の PWM を出し始める。無効なら何も触らない）。
    // 付けられなくても読み込みは成功にする（設定は有効のまま、サーボは止まったまま。ログと serial の status の servo_active で分かる。
    // 次に有効にする操作が付け直す）。
    const esp_err_t servo_err = nk_servo_apply_config();
    if (servo_err != ESP_OK) ESP_LOGW(kTag, "サーボを設定に合わせられなかった: %s", esp_err_to_name(servo_err));
    nk_ble_notify_servo();
    nk_ble_notify_servo_blink();   // DLS-254: 0xA0 の次（動きの状態へは、上の nk_servo_apply_config が写した）
#if CONFIG_NK_BOARD_STACKCHAN
    nk_ble_notify_subtitle();      // DLS-095 / DLS-284: 0xA1 の次
    nk_ble_notify_mic_gain();      // DLS-331: 0xA4 の次
#endif
    nk_ble_notify_talk_tone();
    ESP_LOGI(kTag, "voice config loaded from NVS");
    return ESP_OK;
}

ReplySet nk_voice_config_reply_set(void) { return s_reply_set.load(); }

bool nk_voice_config_replies_ready(void) { return s_reply_ready.load(); }

uint8_t nk_voice_config_get_reply_setting(void) { return s_reply_setting.load(); }

uint8_t nk_voice_config_get_next_reply_set(uint8_t setting) {
    return static_cast<uint8_t>(select_reply_set(nk_voice_config_reply_set() == ReplySet::English,
        static_cast<ReplySetting>(setting), s_dictionary_kansai.load()));
}

esp_err_t nk_voice_config_save_reply_setting(uint8_t setting) {
    if (setting > 2) return ESP_ERR_INVALID_ARG;
    const ReplySettingLock lock;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(handle, kNvsKeyReplies, setting);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
        if (err != ESP_OK) {
            // Keep the previous choice if a commit failed after nvs_set_u8.
            if (nvs_set_u8(handle, kNvsKeyReplies, s_reply_setting.load()) == ESP_OK) nvs_commit(handle);
        }
    }
    nvs_close(handle);
    if (err == ESP_OK) s_reply_setting.store(setting);
    return err;
}

// Write the set marker only after the texts, so a partially saved migration can be replayed.
void nk_voice_config_sync_replies(bool en, bool dictionary_kansai) {
    s_dictionary_kansai.store(dictionary_kansai);
    const auto setting = static_cast<ReplySetting>(s_reply_setting.load());
    const ReplySet set = select_reply_set(en, setting, dictionary_kansai);
    s_reply_set.store(set);
    s_reply_ready.store(true);
    ESP_LOGI(kTag, "[REPLIES] %s（%s）", reply_text(set, "標準語", "英語", "関西弁"),
             en ? "英語の声" : setting != ReplySetting::Auto ? "設定で固定"
                : dictionary_kansai ? "自動: 辞書の方言 kansai" : "自動: 有効な kansai 指定なし");
    const uint8_t now = static_cast<uint8_t>(set);
    uint8_t before = 0;
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_u8(handle, kNvsKeyLang, &before) != ESP_OK || before > 2) before = 0;
        nvs_close(handle);
    }
    if (before == now) return;
    const auto previous = static_cast<ReplySet>(before);
    if (previous == ReplySet::English || set == ReplySet::English) {
        reset_texts_and_name();
    } else {
        const LangTexts &old = texts(previous);
        const LangTexts &next = texts(set);
        char intro[NK_VOICE_TEXT_MAX_LEN];
        if (build_named_speech(old.greetings[0], s_name, intro, sizeof(intro))
            && std::strcmp(s_configs[0].text, intro) == 0) {
            set_self_introduction();
        }
        for (size_t i = 1; i < kConfigCount; ++i) {
            if (std::strcmp(s_configs[i].text, old.config[i]) == 0)
                std::strcpy(s_configs[i].text, next.config[i]);
        }
    }
    esp_err_t err = nk_voice_config_save();
    if (err == ESP_OK) {
        err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_u8(handle, kNvsKeyLang, now);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
    }
    if (err != ESP_OK) ESP_LOGW(kTag, "[LANG] 言語の既定を保存できなかった（次の起動でやり直す）: %s", esp_err_to_name(err));
}

esp_err_t nk_voice_config_load(void) { return load_config(false); }

esp_err_t nk_voice_config_init(void) {
    // 起動時にロードを試行。NVS に無ければデフォルト値を維持
    load_config(true);
    return ESP_OK;
}

bool nk_voice_config_get_swap_nod_tilt(void) { return s_swap_nod_tilt; }
void nk_voice_config_set_swap_nod_tilt(bool enabled) { s_swap_nod_tilt = enabled; }

// DLS-250: サーボ（Grove GPIO2 の SG90）。外付け IR（ir_pin=1）と同じ GPIO2 を使うので排他にする。
// 設定の判定はこの 2 か所だけ: ここ（有効にする要求は、ir_pin=1 のとき、または外付け IR が送信中・順番待ちのとき拒む）と
// nk_voice_config_set_ir_pin（外付けにする要求はサーボ有効のとき拒む）。呼び手（BLE の CTRL・NVS の読み直し）は、拒まれたら何も変えない。
// ここの判定は事前の断りで、決着は GPIO2 の持ち主の交換（direction_ir の nk_ir_grove_acquire_for_servo。付けるとき原子的）が付ける。
uint8_t nk_voice_config_get_servo_enabled(void) { return s_servo_enabled.load(); }
bool nk_voice_config_set_servo_enabled(uint8_t enabled)
{
    if (enabled > 1) return false;
    if (enabled == 1 && s_ir_pin.load() == 1) return false;
    // 送信先を内蔵へ替えた後でも、受け付けた外付けの送信は GPIO2 へ送り続ける。その送信から GPIO2 を奪わない（送信が済んでから）。
    if (enabled == 1 && nk_servo_enable_blocked()) return false;
    s_servo_enabled.store(enabled);
    return true;
}

bool nk_voice_config_change_servo_enabled(uint8_t enabled)
{
    const uint8_t previous = s_servo_enabled.load();
    if (!nk_voice_config_set_servo_enabled(enabled)) {
        // 排他（ir_pin=1、または外付け IR の送信中）で拒んだときも今の値を知らせ、画面が試した値のまま残らないようにする（範囲外は何も知らせない。ir_pin と同じ）。
        if (enabled == 1) nk_ble_notify_servo();
        return false;
    }
    // ハードを先に合わせ（付けられなければ何も保存しない。事前の断りの後に外付けの送信が始まっていたら、付けるところで取れずここへ来る）、
    // 続けて保存する。どちらかに失敗したら設定とハードを元に戻す。
    esp_err_t err = nk_servo_apply_config();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "servo apply failed: %s", esp_err_to_name(err));
    } else {
        err = nk_voice_config_save();
        if (err != ESP_OK) ESP_LOGW(kTag, "servo save failed: %s", esp_err_to_name(err));
    }
    if (err != ESP_OK) {
        s_servo_enabled.store(previous);
        nk_servo_apply_config();
    }
    nk_ble_notify_servo();
    return err == ESP_OK;
}

// DLS-254: 瞬きに合わせたサーボの動き（8°）。サーボの有効・無効とは独立: サーボが無効でも、外付け IR（ir_pin=1）でも変えられ、GPIO2 には何も出さない（排他の判定は無い。範囲だけ）。
uint8_t nk_voice_config_get_servo_blink(void) { return s_servo_blink.load(); }
bool nk_voice_config_set_servo_blink(uint8_t enabled)
{
    if (enabled > 1) return false;
    s_servo_blink.store(enabled);
    return true;
}

bool nk_voice_config_change_servo_blink(uint8_t enabled)
{
    const uint8_t previous = s_servo_blink.load();
    if (!nk_voice_config_set_servo_blink(enabled)) return false;   // 範囲外は何も変えず、何も知らせない（servo / ir_pin と同じ）
    // 動きの状態へ先に合わせ（即時に効く）、続けて保存する。保存に失敗したら設定と動きを元に戻す。
    nk_servo_apply_blink_config();
    const esp_err_t err = nk_voice_config_save();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "servo blink save failed: %s", esp_err_to_name(err));
        s_servo_blink.store(previous);
        nk_servo_apply_blink_config();
    }
    nk_ble_notify_servo_blink();   // 失敗したときも今の値（元の値）を知らせる
    return err == ESP_OK;
}

#if CONFIG_NK_BOARD_STACKCHAN
// DLS-095 / DLS-284: 字幕の入切（発話・歌）。字幕の側（subtitle.cpp）が描くたびに読む
uint8_t nk_voice_config_get_subtitle_speech(void) { return s_sub_speech.load(); }
uint8_t nk_voice_config_get_subtitle_song(void) { return s_sub_song.load(); }
bool nk_voice_config_set_subtitle(uint8_t speech, uint8_t song)
{
    if (speech > 1 || song > 1) return false;
    s_sub_speech.store(speech);
    s_sub_song.store(song);
    return true;
}

bool nk_voice_config_change_subtitle(uint8_t speech, uint8_t song)
{
    const uint8_t prev_speech = s_sub_speech.load(), prev_song = s_sub_song.load();
    if (!nk_voice_config_set_subtitle(speech, song)) return false;   // 範囲外は何も変えず、何も知らせない
    const esp_err_t err = nk_voice_config_save();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "subtitle save failed: %s", esp_err_to_name(err));
        s_sub_speech.store(prev_speech);
        s_sub_song.store(prev_song);
    }
    nk_ble_notify_subtitle();   // 失敗したときも今の値（元の値）を知らせる
    return err == ESP_OK;
}

// DLS-331: 聞き取りのマイクの感度の段。聞き取り（voice_listen.cpp）がマイクを開くたびに読む
uint8_t nk_voice_config_get_mic_gain(void) { return s_mic_gain.load(); }
bool nk_voice_config_change_mic_gain(uint8_t level)
{
    if (!nk_mic_gain_valid(level)) return false;   // 範囲外は何も変えず、何も知らせない
    const uint8_t prev = s_mic_gain.exchange(level);
    const esp_err_t err = nk_voice_config_save();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "mic gain save failed: %s", esp_err_to_name(err));
        s_mic_gain.store(prev);
    }
    nk_ble_notify_mic_gain();   // 失敗したときも今の値（元の値）を知らせる
    return err == ESP_OK;
}
#endif

uint8_t nk_voice_config_get_ir_pin(void) { return s_ir_pin.load(); }
bool nk_voice_config_set_ir_pin(uint8_t pin)
{
    if (pin > 1) return false;
    // DLS-250: 外付け（GPIO2）はサーボと同じピン。サーボが有効の間は選べない
    if (pin == 1 && s_servo_enabled.load() != 0) return false;
    s_ir_pin.store(pin);
    return true;
}

bool nk_voice_config_change_ir_pin(uint8_t pin)
{
    const uint8_t previous_pin = s_ir_pin.load();
    if (!nk_voice_config_set_ir_pin(pin)) {
        // DLS-250: サーボ有効の排他で拒んだときも今の値を知らせ、画面が試した値のまま残らないようにする（範囲外は何も知らせない）
        if (pin == 1) nk_ble_notify_ir_pin();
        return false;
    }
    const esp_err_t err = nk_voice_config_save();
    if (err != ESP_OK) {
        s_ir_pin.store(previous_pin);
        ESP_LOGW(kTag, "IR pin save failed: %s", esp_err_to_name(err));
    }
    nk_ble_notify_ir_pin();
    return err == ESP_OK;
}

uint8_t nk_voice_config_get_listen_mode(void) { return s_listen_mode.load(); }
bool nk_voice_config_set_listen_mode(uint8_t mode)
{
    if (!nk_listen_mode_valid(mode)) return false;
    s_listen_mode.store(mode);
    return true;
}

bool nk_voice_config_change_listen_mode(uint8_t mode)
{
    if (!nk_voice_config_set_listen_mode(mode)) return false;
    const esp_err_t err = nk_voice_config_save();
    if (err != ESP_OK) ESP_LOGW(kTag, "listen mode save failed: %s", esp_err_to_name(err));
    nk_ble_notify_listen_mode();
    nk::event_mode(mode);
    return true;
}

esp_err_t nk_voice_config_to_json(char *buffer, size_t max_len) {
    if (buffer == nullptr || max_len == 0) return ESP_ERR_INVALID_ARG;

    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;

    for (size_t i = 0; i < kConfigCount; ++i) {
        cJSON_AddStringToObject(root, s_configs[i].key_name, s_configs[i].text);
    }

    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (printed == nullptr) return ESP_FAIL;

    if (std::strlen(printed) >= max_len) {
        std::free(printed);
        return ESP_ERR_NO_MEM;
    }

    std::strncpy(buffer, printed, max_len - 1);
    buffer[max_len - 1] = '\0';
    std::free(printed);
    return ESP_OK;
}

esp_err_t nk_voice_config_from_json(const char *json_str) {
    if (json_str == nullptr) return ESP_ERR_INVALID_ARG;

    cJSON *root = cJSON_Parse(json_str);
    if (!root) return ESP_ERR_INVALID_ARG;

    for (size_t i = 0; i < kConfigCount; ++i) {
        cJSON *item = cJSON_GetObjectItem(root, s_configs[i].key_name);
        if (item && cJSON_IsString(item) && (item->valuestring != nullptr)) {
            std::strncpy(s_configs[i].text, item->valuestring, sizeof(s_configs[i].text) - 1);
            s_configs[i].text[sizeof(s_configs[i].text) - 1] = '\0';
        }
    }

    cJSON_Delete(root);
    return ESP_OK;
}

uint8_t nk_voice_config_get_volume(void) {
    return s_volume;
}

nk_voice_dsp_config_t nk_voice_config_get_dsp(void) {
    const uint32_t dsp = s_dsp.load();
    nk_voice_dsp_config_t config;
    config.limiter = static_cast<uint8_t>(dsp & 0xFF);
    config.eq = static_cast<uint8_t>((dsp >> 8) & 0xFF);
    config.eq_cut_db = static_cast<uint8_t>((dsp >> 16) & 0xFF);
    return config;
}

bool nk_voice_config_set_dsp(uint8_t limiter, uint8_t eq, uint8_t eq_cut_db) {
    if (limiter > 1 || eq > 1 || eq_cut_db > NK_VOICE_EQ_CUT_MAX_DB) return false;
    s_dsp.store(pack_dsp(limiter, eq, eq_cut_db));
    return true;
}

void nk_voice_config_set_volume(uint8_t volume) {
    s_volume = volume;
}

uint8_t nk_voice_config_get_rate_x100(void) {
    return s_rate_x100.load();
}

bool nk_voice_config_set_rate_x100(uint8_t rate_x100) {
    if (!rate_x100_valid(rate_x100)) return false;
    s_rate_x100.store(rate_x100);
    return true;
}

const char *nk_voice_config_get_name(void)
{
    return s_name;
}

esp_err_t nk_voice_config_set_name(const char *name)
{
    size_t name_len = 0;
    if (!validate_name(name, &name_len)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (name_len > NK_VOICE_NAME_MAX_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    std::memcpy(s_name, name, name_len);
    s_name[name_len] = '\0';
    return ESP_OK;
}

esp_err_t nk_voice_config_save_name(void)
{
    if (!validate_name(s_name, nullptr)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!set_self_introduction()) {
        return ESP_ERR_INVALID_SIZE;
    }
    return nk_voice_config_save();
}

// This key is independent of the full voice-settings save operation.
uint8_t nk_voice_config_get_display_style(void) {
    nvs_handle_t h;
    uint8_t style = 0;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READONLY, &h);
    if (err == ESP_OK) {
        err = nvs_get_u8(h, kNvsKeyDisplayStyle, &style);
        nvs_close(h);
    }
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
        ESP_LOGW(kTag, "disp_style read failed: %s", esp_err_to_name(err));
    return nk_display_style_valid(style);
}
void nk_voice_config_set_display_style(uint8_t style) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, kNvsKeyDisplayStyle, nk_display_style_valid(style));
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) ESP_LOGW(kTag, "disp_style write failed: %s", esp_err_to_name(err));
}

int8_t nk_voice_config_get_talk_tone(void) { return s_talk_tone.load(); }

int nk_voice_config_talk_tone_min(void) {
#if CONFIG_NK_BOARD_STACKCHAN
    return nk::talk::tone_min_db(true);
#else
    return nk::talk::tone_min_db(false);
#endif
}

int nk_voice_config_talk_tone_max(void) { return nk::talk::kToneMaxDb; }

bool nk_voice_config_change_talk_tone(int db) {
    if (db < nk_voice_config_talk_tone_min() || db > nk_voice_config_talk_tone_max()) return false;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_i8(handle, kNvsKeyTalkTone, db);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    // 保存に成功してから、次の台詞に使う値を公開する。
    if (err == ESP_OK) s_talk_tone.store(db);
    else ESP_LOGW(kTag, "番号の音量を保存できませんでした: %s", esp_err_to_name(err));
    nk_ble_notify_talk_tone();
    return err == ESP_OK;
}

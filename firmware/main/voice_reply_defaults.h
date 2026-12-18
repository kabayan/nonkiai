#pragma once

#include "voice_config.h"

inline constexpr const char *kGreetings[] = {
    "私は%s。遊んでね",
    "%sだよ。こんにちは",
    "%sだよ。よろしくね",
    "%sだよ。会えてうれしい",
    "%sだよ。一緒に遊ぼう",
    "%sだよ。今日もよろしく",
    "%sだよ。仲良くしてね",
    "%sだよ。呼んでくれた？",
    "%sだよ。元気だった？",
    "%sだよ。そばにいるよ",
};
inline constexpr size_t kGreetingCount = sizeof(kGreetings) / sizeof(kGreetings[0]);
static_assert(kGreetingCount == 10);
// DLS-230: 起動の発話。文の形は固定で、%s の名前だけが保存した名前に替わる。
inline constexpr char kBootSpeechFormat[] = "わたしは、%sです。どうぞよろしくね！";
// %s（2 B）が最長の名前（NK_VOICE_NAME_MAX_BYTES）に替わっても、終端込みで NK_VOICE_BOOT_SPEECH_MAX_LEN に収まる（81 B + 終端）
static_assert(sizeof(kBootSpeechFormat) - 1 - 2 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BOOT_SPEECH_MAX_LEN);
// DLS-238: 画面ボタン（BtnA）の試験の発話（短押し・長押しで同じ文）。文の形は固定で、%s の名前だけが保存した名前に替わる。
inline constexpr char kButtonSpeechFormat[] = "こんにちは、%sだよ";
// %s（2 B）が最長の名前（NK_VOICE_NAME_MAX_BYTES）に替わっても、終端込みで NK_VOICE_BUTTON_SPEECH_MAX_LEN に収まる（54 B + 終端）
static_assert(sizeof(kButtonSpeechFormat) - 1 - 2 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BUTTON_SPEECH_MAX_LEN);
inline constexpr const char *kSleepMessages[] = {
    "むにゃむにゃ、おやすみなさい",
    "ふわあ、ねむくなっちゃった",
    "そろそろねるね。おやすみ",
    "きょうもたのしかったね",
    "いいゆめがみられますように",
    "すやすや、ゆめのなかへ",
    "おふとんで、ぬくぬくしよう",
    "またあした、一緒に遊ぼう",
    "ちょっとひとやすみするね",
    "おやすみ。そばにいてね",
};
inline constexpr const char *kWakeMessages[] = {
    "おはよう。ああよくねた",
    "ふわあ、おめめがさめたよ",
    "おはよう。いいゆめみたよ",
    "すっきりしたよ。おはよう",
    "おはよう。また遊ぼうね",
    "むにゃ、おきるじかんかな",
    "おはよう。きょうもよろしく",
    "いっぱいねて、げんきだよ",
    "おきたよ。まっててくれた？",
    "おはよう。そばにいてくれたね",
};
inline constexpr const char *kSleepTalkMessages[] = {
    "むにゃむにゃ、もうたべられないよ",
    "すやすや、いいゆめみてるよ",
    "むにゃ、あともうちょっとだけ",
    "ふわふわのおくもを、とんでるよ",
    "むにゃむにゃ、そこにいるの？",
    "おほしさま、きらきらしてるね",
    "すぴー、すぴー、ねむたいな",
    "ゆめのなかでも、一緒だよ",
    "むにゃ、だいじょうぶだよ",
    "あしたもいっぱい、遊ぼうね",
};
inline constexpr size_t kSleepMessageCount = sizeof(kSleepMessages) / sizeof(kSleepMessages[0]);
inline constexpr size_t kWakeMessageCount = sizeof(kWakeMessages) / sizeof(kWakeMessages[0]);
inline constexpr size_t kSleepTalkMessageCount = sizeof(kSleepTalkMessages) / sizeof(kSleepTalkMessages[0]);
static_assert(kSleepMessageCount == 10 && kWakeMessageCount == 10 && kSleepTalkMessageCount == 10);

// DLS-310: 英語の声の端末の既定（DLS-301 の 1-B: 組は 1 つ。起動時に声の言語が前回と違えば、書き換えられる文と名前をその言語の既定に戻す）。
// 並びと数は日本語の表と同じ。語は端末の英語の辞書（cmudict）にある語だけ（DLS-305#a2）。名前の Nonki だけは辞書に無く G2P で読む
// （キャラクターの名前なので替えない。1 語 約 225 ms）。tools/test_english_phrases.py が語と長さを確かめる。
inline constexpr char kDefaultNameEn[] = "Nonki";
inline constexpr const char *kGreetingsEn[] = {
    "I'm %s. Let's play!",   // [0] は tap1 の既定の自己紹介の形（日本語の「私は%s。遊んでね」と同じ役）
    "It's %s. Hello!",
    "It's %s. Nice to meet you!",
    "It's %s. I'm happy to see you!",
    "It's %s. Let's play together!",
    "It's %s. Let's have fun today!",
    "It's %s. Let's be friends!",
    "It's %s. Did you call me?",
    "It's %s. How are you?",
    "It's %s. I'm right here!",
};
static_assert(sizeof(kGreetingsEn) / sizeof(kGreetingsEn[0]) == kGreetingCount);
inline constexpr char kBootSpeechFormatEn[] = "Hi, I'm %s. Nice to meet you!";
static_assert(sizeof(kBootSpeechFormatEn) - 1 - 2 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BOOT_SPEECH_MAX_LEN);
inline constexpr char kButtonSpeechFormatEn[] = "Hello, it's %s!";
static_assert(sizeof(kButtonSpeechFormatEn) - 1 - 2 + NK_VOICE_NAME_MAX_BYTES < NK_VOICE_BUTTON_SPEECH_MAX_LEN);
inline constexpr const char *kSleepMessagesEn[] = {
    "Yawn, good night.",
    "I'm getting sleepy.",
    "Time for bed. Good night.",
    "Today was so much fun.",
    "Sweet dreams.",
    "Off to dreamland.",
    "Let's get cozy under the blanket.",
    "Let's play again tomorrow.",
    "I'll take a little rest.",
    "Good night. Stay with me.",
};
inline constexpr const char *kWakeMessagesEn[] = {
    "Good morning. I slept so well.",
    "Yawn, I'm awake now.",
    "Good morning. I had a nice dream.",
    "I feel so fresh. Good morning.",
    "Good morning. Let's play again.",
    "Is it time to get up?",
    "Good morning. Let's have a good day.",
    "I slept a lot. I'm full of energy.",
    "I'm up. Were you waiting for me?",
    "Good morning. You stayed with me.",
};
inline constexpr const char *kSleepTalkMessagesEn[] = {
    "Hmm, I can't eat any more.",
    "I'm having a sweet dream.",
    "Just five more minutes.",
    "I'm flying on a fluffy cloud.",
    "Hmm, are you there?",
    "The stars are so sparkly.",
    "So sleepy, so sleepy.",
    "Even in my dreams, we're together.",
    "Hmm, it's okay.",
    "Let's play a lot tomorrow.",
};
static_assert(sizeof(kSleepMessagesEn) / sizeof(kSleepMessagesEn[0]) == kSleepMessageCount
              && sizeof(kWakeMessagesEn) / sizeof(kWakeMessagesEn[0]) == kWakeMessageCount
              && sizeof(kSleepTalkMessagesEn) / sizeof(kSleepTalkMessagesEn[0]) == kSleepTalkMessageCount);

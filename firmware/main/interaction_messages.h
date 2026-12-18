#pragma once
#include "reply_lines_kansai.h"
#include <stdint.h>
#include <stddef.h>

inline constexpr const char *kNodMessages[] = {
    "ウンウン、私もそう思うよ。",
    "そうだね、そのとおりだね。",
    "ウン、すごくよくわかるよ。",
    "私もおんなじ気持ちだよ。",
    "ウンウン、それはいいね。",
    "そうそう、私もさんせいだよ。",
    "たしかに、そのとおりだね。",
    "ウン、それでいいと思うよ。",
    "そうだよね、よくわかるよ。",
    "ウンウン、私もそうするよ。",
};
inline constexpr const char *kTiltMessages[] = {
    "あれれ、なにかあったかな？",
    "んー、なにか気になるのかな？",
    "おや、ちょっと考えごとかな？",
    "なんだか、いつもと違うかな？",
    "んー、なにか迷ってるのかな？",
    "あれ、なにか見つけたのかな？",
    "もしかして、お話があるのかな？",
    "なんだろう、気になることかな？",
    "おやおや、ちょっとひと休みかな？",
    "んー、なにか言いたそうかな？",
};
inline constexpr const char *kTurnMessages[] = {
    "大変だったね。大丈夫だよ。",
    "つらかったね。無理しないでね。",
    "よくがんばったね。ひと休みしよう。",
    "そんな日もあるよ。ゆっくりいこう。",
    "あせらなくていいよ。少しずつね。",
    "今はちょっと、お休みしてもいいよ。",
    "うまくいかない日もあるよね。",
    "元気が出ないときも、あっていいよ。",
    "泣きたいときは、泣いてもいいよ。",
    "がんばりすぎなくても、大丈夫だよ。",
};
// DLS-310: 英語の声の端末の組（並びと数は日本語と同じ。[0] は設定の既定の文で、これのときだけ 10 文から選ぶ）。
// 語は端末の英語の辞書（cmudict）にある語だけ（DLS-305#a2。tools/test_english_phrases.py が確かめる）
inline constexpr const char *kNodMessagesEn[] = {
    "Uh huh, I think so too.",
    "Yes, that's right.",
    "Yes, I know just what you mean.",
    "I feel the same way.",
    "Uh huh, that's nice.",
    "Yes, I agree.",
    "True, that's so right.",
    "Yes, I think that's fine.",
    "I know, I get it.",
    "Uh huh, I'd do that too.",
};
inline constexpr const char *kTiltMessagesEn[] = {
    "Oh? Did something happen?",
    "Hmm, is something on your mind?",
    "Oh, are you thinking about something?",
    "Is something different today?",
    "Hmm, are you not sure?",
    "Oh, did you find something?",
    "Do you want to tell me something?",
    "What is it? Is something bugging you?",
    "Oh my, taking a little break?",
    "Hmm, do you have something to say?",
};
inline constexpr const char *kTurnMessagesEn[] = {
    "That was hard. It's okay.",
    "That was tough. Take it easy.",
    "You did your best. Let's rest a bit.",
    "Some days are like that. Take it slow.",
    "No need to rush. One step at a time.",
    "It's okay to rest for now.",
    "Some days just don't go well.",
    "It's okay to feel down sometimes.",
    "If you want to cry, it's okay to cry.",
    "You don't have to try so hard. It's okay.",
};
static_assert(sizeof(kNodMessagesEn) == sizeof(kNodMessages) && sizeof(kTiltMessagesEn) == sizeof(kTiltMessages)
              && sizeof(kTurnMessagesEn) == sizeof(kTurnMessages), "英語の組は日本語と同じ数");
inline constexpr const char *kCompatibilityComments[8][3] = {
    {"これから仲良くなろうね。", "ちがうところも、おもしろいね。", "まだまだ、きみを知りたいな。"},
    {"仲良しへのだいいっぽだね。", "少しずつ仲良くなろうね。", "きみの好きなものも教えてね。"},
    {"ちょっぴり気が合うね。", "もっと一緒に遊びたいな。", "これからが楽しみだね。"},
    {"だんだん仲良くなれそう。", "きみのこと、気になっちゃう。", "もっと仲良くなれる予感。"},
    {"なかなかいい相性だね。", "きみといると楽しいな。", "仲良しになれそうだね。"},
    {"かなり気が合うね。", "いいお友だちになれそう。", "もっと一緒にいたいな。"},
    {"とっても仲良しだね。", "きみとなら毎日楽しそう。", "すてきなコンビになれそう。"},
    {"ぴったりの相性だね。", "最高の仲良しコンビだね。", "やったね。相性ばっちり。"},
};
inline constexpr unsigned kCompatibilityScores[] = {0, 15, 29, 43, 58, 72, 86, 100};
inline constexpr const char *kQuizQuestions[] = {
    "とんこつラーメンは好き？", "しいたけはきらい？", "のんきちゃんはかわいい？",
};
inline constexpr char kQuizIntro[] = "相性診断をするよ。はいは1回、いいえは2回タップで答えてね";
inline constexpr char kQuizRetry[] = "よくわからないからもう一回答えてね";

// DLS-311: 相性診断（はんてんで始まる遊び）の英語の組。並び・数・点数は日本語と同じ
inline constexpr const char *kCompatibilityCommentsEn[8][3] = {
    {"Let's become good friends.", "Being different is fun too.", "I want to know you better."},
    {"That's the first step to being friends.", "Let's get closer bit by bit.", "Tell me what you like too."},
    {"We get along a little.", "I want to play with you more.", "I can't wait to see what's next."},
    {"I think we'll get along.", "I can't stop thinking about you.", "I have a feeling we'll be close."},
    {"We're a pretty good match.", "It's fun to be with you.", "I think we can be good friends."},
    {"We really get along.", "We'll be great friends.", "I want to stay with you more."},
    {"We're such good friends.", "Every day with you would be fun.", "We'd make a great team."},
    {"We're a perfect match.", "We're the best team ever.", "Yay! We're a perfect match."},
};
static_assert(sizeof(kCompatibilityCommentsEn) == sizeof(kCompatibilityComments));
inline constexpr const char *kQuizQuestionsEn[] = {
    "Do you like noodle soup?", "Do you dislike mushrooms?", "Is Nonki cute?",
};
static_assert(sizeof(kQuizQuestionsEn) == sizeof(kQuizQuestions));
inline constexpr char kQuizIntroEn[] = "Let's see how well we get along. Tap once for yes, and twice for no.";
inline constexpr char kQuizRetryEn[] = "I didn't get that. Please answer again.";
inline constexpr char kQuizGoodbye[] = "また遊んでね";
inline constexpr char kQuizResultFormat[] = "相性は%uパーセント。%s";
inline constexpr char kQuizResultFormatEn[] = "We're %u%% compatible. %s";
inline constexpr char kQuizGoodbyeEn[] = "Let's play again.";

// Uniform rejection sampling, excluding only the previous item in this category.
inline size_t nk_choose_message(size_t count, int &previous, uint32_t (*random)()) {
    const size_t choices = count - (previous >= 0 ? 1 : 0);
    const uint32_t limit = UINT32_MAX - UINT32_MAX % choices;
    uint32_t value;
    do { value = random(); } while (value >= limit);
    size_t index = value % choices;
    if (previous >= 0 && index >= static_cast<size_t>(previous)) ++index;
    previous = static_cast<int>(index);
    return index;
}

static_assert(sizeof(kNodMessagesKansai) == sizeof(kNodMessages));
static_assert(sizeof(kTiltMessagesKansai) == sizeof(kTiltMessages));
static_assert(sizeof(kTurnMessagesKansai) == sizeof(kTurnMessages));
static_assert(sizeof(kCompatibilityCommentsKansai) == sizeof(kCompatibilityComments));
static_assert(sizeof(kQuizQuestionsKansai) == sizeof(kQuizQuestions));

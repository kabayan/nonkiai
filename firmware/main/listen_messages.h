#pragma once
#include "reply_edit.h"
#include "listen_reply_formats.h"
#include "reply_lines_kansai.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "device_weather.h"
#include "listen_intents.h"

inline constexpr int kListenVolumeStep = 20;
inline constexpr int kListenVolumeMin = 60;
inline constexpr int kListenVolumeMax = 200;

inline uint8_t nk_listen_step_volume(uint8_t current, bool up)
{
    const int stepped = static_cast<int>(current) + (up ? kListenVolumeStep : -kListenVolumeStep);
    return static_cast<uint8_t>(stepped < kListenVolumeMin ? kListenVolumeMin
                               : stepped > kListenVolumeMax ? kListenVolumeMax : stepped);
}

// 英語の文は数字のまま渡す（英語の前処理が数を読む、DLS-301）。
inline bool nk_listen_build_volume_reply(uint8_t volume, char *out, size_t size, ReplySet set = ReplySet::Standard)
{
    if (!out || size == 0) return false;
    char number[4];
    snprintf(number, sizeof(number), "%u", static_cast<unsigned>(volume));
    int written = nk_reply::render(set, ReplyGroup::Volume, 0, out, size, {number});
    if (written < 0)
        written = snprintf(out, size, reply_text(set, kListenVolumeFormat, kListenVolumeFormatEn, kListenVolumeFormatKansai), static_cast<unsigned>(volume));
    return written >= 0 && static_cast<size_t>(written) < size;
}

inline constexpr const char *kListenFixedReplies[] = {
    "前に進むよ", "うしろに下がるよ", "右を向くよ", "左を向くよ",
    "元気だよ", "ありがとう、うれしいな",
};
// DLS-179: 数字をかなにし、読点で辞書の誤分割を防ぐ。8 時・18 時は「は」を助詞（わ）と読むので片仮名。
inline constexpr const char *kListenHourKana[] = {
    "れいじ", "いちじ", "にじ", "さんじ", "よじ", "ごじ", "ろくじ", "しちじ",
    "ハチジ", "くじ", "じゅうじ", "じゅういちじ", "じゅうにじ", "じゅうさんじ",
    "じゅうよじ", "じゅうごじ", "じゅうろくじ", "じゅうしちじ", "ジュウハチジ",
    "じゅうくじ", "にじゅうじ", "にじゅういちじ", "にじゅうにじ", "にじゅうさんじ",
};
inline constexpr const char *kListenMinuteUnits[] = {
    "ちょうど", "いっぷん", "にふん", "さんぷん", "よんぷん", "ごふん",
    "ろっぷん", "ななふん", "はっぷん", "きゅうふん",
};
inline constexpr const char *kListenMinuteTens[] = {
    "", "じゅう", "にじゅう", "さんじゅう", "よんじゅう", "ごじゅう",
};
inline constexpr const char *kListenMinuteExactTens[] = {
    "ちょうど", "じゅっぷん", "にじゅっぷん", "さんじゅっぷん", "よんじゅっぷん", "ごじゅっぷん",
};
inline constexpr char kListenRetry[] = "もう一回、お話して";
inline constexpr char kListenUnknown[] = "わからないの";
// DLS-222: 天気・時刻が未設定のときの返事。他の意図の「わからないの」（kListenUnknown）は変えない。
inline constexpr char kListenWeatherUnknown[] = "天気はまだわからないの、ごめんね";
inline constexpr char kListenTimeUnknown[] = "時刻はまだわからないの、ごめんね";
inline constexpr char kListenTomorrowUnknown[] = "あしたの天気はまだわからないの、ごめんね";
// DLS-222: 返事の文を入れる領域の大きさ（NUL を含む）。いちばん長い天気の文（場所 48 B・気温が int8 の全域でも）が収まる大きさで、
// 声の合成に渡せる文（voice_player.h の NK_VOICE_PLAYER_TEXT_MAX_BYTES + 1）と画面へ知らせる文（wire_format.h の
// NK_SPEECH_TEXT_MAX_BYTES + 1）の上限に合わせる。超えないことは voice_listen.cpp の static_assert が確かめる。
inline constexpr size_t kListenReplyBytes = 384;

// DLS-311: 英語の声の端末の返事（並びと数は日本語の表と同じ）。起動語と命令の語は日本語のまま（DLS-301）。
// 語は端末の英語の辞書（cmudict）にある語だけ（DLS-305#a2。tools/test_english_phrases.py が確かめる）
inline constexpr const char *kListenFixedRepliesEn[] = {
    "Moving forward.", "Backing up.", "Turning right.", "Turning left.",
    "I'm doing great!", "Thank you, I'm so happy.",
};
static_assert(sizeof(kListenFixedRepliesEn) == sizeof(kListenFixedReplies));
inline constexpr char kListenRetryEn[] = "Can you say that again?";
inline constexpr char kListenUnknownEn[] = "I don't know.";
inline constexpr char kListenWeatherUnknownEn[] = "I don't know the weather yet. Sorry.";
inline constexpr char kListenTimeUnknownEn[] = "I don't know the time yet. Sorry.";
inline constexpr char kListenTomorrowUnknownEn[] = "I don't know tomorrow's weather yet. Sorry.";
inline const char *nk_listen_retry(ReplySet set) { return nk_reply::line(set, ReplyGroup::ListenOther, 0, reply_text(set, kListenRetry, kListenRetryEn, kListenRetryKansai)); }
// DLS-314: 「歌って」で、声の言語の曲が 1 曲も無いとき（ほかの言語の曲は歌わない）
inline constexpr char kListenNoSongJa[] = "日本語の歌は、まだ歌えないよ。";
inline constexpr char kListenNoSongEn[] = "Sorry, I don't know any English songs yet.";
inline const char *nk_listen_no_song(ReplySet set) { return nk_reply::line(set, ReplyGroup::ListenOther, 2, reply_text(set, kListenNoSongJa, kListenNoSongEn, kListenNoSongKansai)); }
// 物語（intent 20、ぬいぐるみの集合）の返事。本番の物語ができるまでのダミーで、昔話を短くしたもの（利用者の依頼 2026-12-11）。
// 日本語・英語とも同じ数を並べ、直前と違う 1 話を選ぶ（nk_listen_choose_story_index、DLS-335）。
// 返事の入れ物（kListenReplyBytes 384 B）に収め、声の合成の 1 区間（259 ids）を超えないよう「。」で区間に分ける（読みは tools/test_listen_pronunciation.py）。
inline constexpr unsigned kListenStoryCount = 3;
inline constexpr const char *kListenStories[kListenStoryCount] = {
    // 3 びきのこぶた
    "###SNむかしむかし、さんびきのこぶたが、おうちをたてました。"
    "わらのおうちと、木のおうちは、おおかみに、ふうっとふきとばされました。"
    "でも、レンガのおうちは、びくともしません。"
    "おおかみは、にげていきました。"
    "おしまい。",
    // うさぎとかめ
    "###SNむかしむかし、うさぎとかめが、かけっこをしました。"
    "うさぎは、とちゅうで、ひるねをしてしまいました。"
    "かめは、やすまずに、こつこつとあるきました。"
    "さきにゴールしたのは、かめでした。"
    "おしまい。",
    // きたかぜとたいよう
    "###SNきたかぜとたいようが、たびびとのコートをぬがせる、きょうそうをしました。"
    "きたかぜがつよくふくと、たびびとは、コートをしっかりおさえました。"
    "たいようがぽかぽかてらすと、たびびとは、コートをぬぎました。"
    "おしまい。",
};
inline constexpr const char *kListenStoriesEn[kListenStoryCount] = {
    "###SNOnce upon a time, three little pigs built their houses. The wolf blew down the straw house and the wooden house. "
    "But the brick house did not move at all. The wolf ran away, and the pigs lived happily together. The end.",
    "###SNOnce upon a time, a hare and a tortoise ran a race. The hare was so fast that he took a nap on the way. "
    "The tortoise kept walking, slowly and steadily. When the hare woke up, the tortoise had already won. The end.",
    "###SNThe north wind and the sun had a contest. Who could make a traveler take off his coat? "
    "The wind blew hard, but the traveler held his coat tightly. Then the sun shone warmly, and the traveler took off his coat. The end.",
};
// DLS-338: 物語の前置き。「お話を始めるね」→ 間 → 題名 → 本文（voice_player_tell_story）。題名は歌の前置きと同じ首の動きで話す。
inline constexpr char kListenStoryIntro[] = "お話を始めるね。";
inline constexpr char kListenStoryIntroEn[] = "Let's start a story.";
inline constexpr const char *kListenStoryTitles[kListenStoryCount] = {"さんびきのこぶた。", "うさぎとかめ。", "きたかぜとたいよう。"};
inline constexpr const char *kListenStoryTitlesKansai[] = {"さんびきのこぶた。", "うさぎとかめ。", "きたかぜとたいよー。"};
inline constexpr const char *kListenStoryTitlesEn[kListenStoryCount] = {
    "The Three Little Pigs.", "The Tortoise and the Hare.", "The North Wind and the Sun."};
struct nk_listen_story_parts_t { const char *intro, *title, *body; };
// index が範囲外なら false（parts は変えない）
inline bool nk_listen_story_parts(unsigned index, ReplySet set, nk_listen_story_parts_t *parts)
{
    if (index >= kListenStoryCount || !parts) return false;
    parts->intro = nk_reply::line(set, ReplyGroup::ListenOther, 3, reply_text(set, kListenStoryIntro, kListenStoryIntroEn, kListenStoryIntroKansai));
    parts->title = nk_reply::line(set, ReplyGroup::StoryTitle, index,
                                 reply_text(set, kListenStoryTitles, kListenStoryTitlesEn, kListenStoryTitlesKansai)[index]);
    parts->body = nk_reply::line(set, ReplyGroup::StoryBody, index,
                                reply_text(set, kListenStories, kListenStoriesEn, kListenStoriesKansai)[index]);
    return true;
}
inline constexpr bool nk_listen_stories_fit()
{
    static_assert(kListenReplyBytes == nk_reply::kStoryBodyMax + sizeof(nk_reply::kStoryPrefix));
    for (unsigned i = 0; i < kListenStoryCount; ++i) {
        size_t ja = 0, en = 0, kansai = 0;
        while (kListenStories[i][ja]) ++ja;
        while (kListenStoriesEn[i][en]) ++en;
        while (kListenStoriesKansai[i][kansai]) ++kansai;
        if (kansai + 1 > kListenReplyBytes || ja + 1 > kListenReplyBytes || en + 1 > kListenReplyBytes) return false;
    }
    return true;
}
static_assert(nk_listen_stories_fit(), "story fits the reply buffer");

inline constexpr const char *kListenGreetingReplies[2][10] = {
    {"おはよう！今日もよろしくね", "おはよう、よく眠れた？", "おはよう！いい朝だね",
     "おはよう、今日はなにして遊ぶ？", "おはよう！会えてうれしいな", "ふわあ、おはよう",
     "おはよう、今日もがんばろうね", "おはよう！元気いっぱいだよ",
     "おはよう、顔は洗ったかな？", "おはよう！今日もいっしょだね"},
    {"おやすみなさい、また明日ね", "おやすみ、いい夢見てね", "おやすみ、今日も楽しかったね",
     "ふわあ、私も眠くなってきたよ", "おやすみ、ぐっすり眠ってね",
     "おやすみなさい、あったかくしてね", "おやすみ、明日も遊ぼうね",
     "また明日ね、おやすみ", "おやすみ、そばにいるからね", "今日もありがとう、おやすみ"},
};

inline constexpr const char *kListenGreetingRepliesEn[2][10] = {
    {"Good morning! Let's have a good day.", "Good morning. Did you sleep well?", "Good morning! What a nice morning.",
     "Good morning. What shall we play today?", "Good morning! I'm so happy to see you.", "Yawn, good morning.",
     "Good morning. Let's do our best today.", "Good morning! I'm full of energy.",
     "Good morning. Did you wash your face?", "Good morning! We're together again today."},
    {"Good night. See you tomorrow.", "Good night. Sweet dreams.", "Good night. Today was fun.",
     "Yawn, I'm getting sleepy too.", "Good night. Sleep tight.",
     "Good night. Stay warm.", "Good night. Let's play tomorrow.",
     "See you tomorrow. Good night.", "Good night. I'm right here.", "Thank you for today. Good night."},
};
inline constexpr const char *kListenConversationRepliesEn[5][10] = {
    {"Okay, got it.", "Sure thing.", "Yes, let's do that.", "Okay, leave it to me.", "Got it, thank you.",
     "Uh huh, sure.", "Yes, I'm listening.", "Yes, that's nice.", "Right, let's do that.", "Got it. I'm happy."},
    {"I see, got it.", "Oh, that's too bad.", "Okay, maybe next time.", "It's okay, don't worry.", "Oh really? Got it.",
     "That's fine, never mind.", "I see. Take it easy.", "Okay, so that's not it.", "Got it, let's try something else.", "I see, I see. Okay."},
    {"I'm fine. How about you?", "I'm great, because I got to see you.", "I'm full of energy. What shall we play?",
     "Yes, I'm fine. Have you been well?", "I'm great today, all thanks to you.", "Seeing you made me feel great. Thank you.",
     "I'm fine. Thanks for asking. I'm happy.", "I'm a little sleepy, but your voice cheered me up.",
     "I'm fine. I want to play a lot with you.", "I'm great today. Thank you for being here."},
    {"Thank you. That makes me so happy.", "Heh heh, you're making me blush.", "Really? I'm so happy. I'll try even harder.",
     "Thank you. I'll do my best for you.", "Yay, you praised me. What a good day.", "Your praise makes me the happiest. Thank you.",
     "Heh heh, thank you. Say it one more time.", "I'm so glad you said that. I'll always remember it.",
     "Thank you. You're wonderful too.", "I'm so happy, I feel warm all over."},
    {"You're welcome!", "You're welcome. I'm happy.", "Thank you too.", "Heh heh, you're welcome.", "I'm glad I could help.",
     "You're welcome! Ask me anything again.", "I'm happy. Call me any time.", "Thank you too, as always.",
     "You're welcome. It made me smile.", "I'm so happy you said thank you."},
};
inline constexpr const char *kListenConversationReplies[5][10] = {
    {"うん、わかったよ", "はーい、了解", "うん、そうしよう", "オッケー、まかせてね", "わかった、ありがとう", "うんうん、いいよ", "はい、ちゃんときいてるよ", "うん、いいね", "そうだね、そうしよう", "わかったよ、うれしいな"},
    {"そっか、わかったよ", "そっか、ざんねん", "わかった、またこんどね", "うん、だいじょうぶだよ", "そうなんだ、わかったよ", "いいよ、気にしないでね", "そっか、むりしないでね", "うん、ちがうんだね", "わかった、ほかのにしよう", "そっかそっか、了解だよ"},
    {"元気だよ、きみはどうかな？", "とっても元気だよ、きみと会えたからね", "元気いっぱいだよ、なにして遊ぼうか？", "うん、元気だよ。きみも元気だったかな？", "げんきげんき、今日もばっちりだよ。きみのおかげだね", "きみに会えて、すっかり元気になったよ。ありがとう", "元気だよ、聞いてくれてありがとう。うれしいな", "ちょっとねむいけど、君の声で元気になったよ", "元気だよ、きみと一緒にいっぱい遊びたいな", "今日も元気だよ、そばにいてくれてありがとう"},
    {"ありがとう、そう言ってもらえてとってもうれしいな", "えへへ、そんなにほめられたらてれちゃうな", "ほんと？うれしいな。もっとがんばっちゃおう", "ありがとう、きみのためにもっとがんばるね", "わあい、ほめられちゃった。今日はいい日だな", "きみにほめられると、いちばんうれしいな。ありがとう", "えへへ、ありがとう。もう一回言ってほしいな", "そう言ってくれて、うれしいよ。ずっとおぼえておくね", "ありがとう、きみもとってもすてきだよ", "うれしくて、からだじゅうがぽかぽかするよ"},
    {"どういたしまして！", "どういたしまして、うれしいな", "こちらこそ、ありがとう", "えへへ、どういたしまして", "お役に立ててうれしいよ", "どういたしまして！またなんでも言ってね", "うれしいな、またいつでも呼んでね", "こちらこそ、いつもありがとう", "どういたしまして、にこにこしちゃった", "ありがとうって言ってもらえて、うれしいな"},
};

inline constexpr const char *kListenIrRequestReplies[4][5] = {
    {"まえにすすんで！", "まっすぐいってみて！", "まえへゴー！",
     "ねえ、まえにすすんでくれる？", "一緒にまえへいこう！"},
    {"うしろにさがって！", "ちょっとうしろへもどって", "バックして！",
     "うしろにさがってくれる？", "あぶない、さがって〜！"},
    {"みぎにまわって！", "みぎへくるっとまわって",
     "こんどはみぎにまわってね", "くるっとみぎだよ"},
    {"ひだりにまわって！", "ひだりへくるっとまわって",
     "こんどはひだりにまわってね", "くるっとひだりだよ"},
};
inline constexpr uint8_t kListenIrRequestCounts[4] = {5, 5, 4, 4};
// [0] はおもちゃの指示の設定の既定の文（voice_config.cpp の kConfigDefaultsEn）と同じ。設定がこれのときだけ表から選ぶ
inline constexpr const char *kListenIrRequestRepliesEn[4][5] = {
    {"Go forward!", "Go straight ahead!", "Forward, go!", "Hey, can you go forward?", "Let's go forward together!"},
    {"Go back!", "Back up a little.", "Back up!", "Can you go back?", "Look out, back up!"},
    {"Turn right!", "Spin to the right.", "Now turn right.", "Spin right!"},
    {"Turn left!", "Spin to the left.", "Now turn left.", "Spin left!"},
};
inline const char *nk_listen_ir_request(uint8_t direction, int index, ReplySet set)
{
    const char *fallback = reply_text(set, kListenIrRequestReplies, kListenIrRequestRepliesEn, kListenIrRequestRepliesKansai)[direction][index];
    return index == 0 ? fallback : nk_reply::line(set, static_cast<ReplyGroup>(
        static_cast<unsigned>(ReplyGroup::ToyForward) + direction), index - 1, fallback);
}

// The caller owns the previous index and supplies one uniform 32-bit draw.
// -1 means either invalid input or a rejected draw; draw again only for valid
// count/previous inputs. Rejection avoids modulo bias for non-power-of-two choices.
inline int nk_listen_choose_index(unsigned count, uint32_t random, int previous)
{
    if (count < 2) return -1;
    if (previous < -1 || previous >= static_cast<int>(count)) return -1;
    const unsigned available = count - (previous >= 0 ? 1 : 0);
    constexpr uint64_t kRandomRange = uint64_t{1} << 32;
    if (random >= kRandomRange - kRandomRange % available) return -1;
    int index = static_cast<int>(random % available);
    if (previous >= 0 && index >= previous) ++index;
    return index;
}

inline int nk_listen_choose_ir_request_index(uint8_t direction, uint32_t random, int previous)
{
    return direction < 4 ? nk_listen_choose_index(kListenIrRequestCounts[direction], random, previous) : -1;
}

inline int nk_listen_choose_story_index(uint32_t random, int previous)
{
    return nk_listen_choose_index(kListenStoryCount, random, previous);
}

inline int nk_listen_choose_greeting_index(uint8_t intent, uint32_t random, int previous)
{
    return intent == NK_LISTEN_MORNING || intent == NK_LISTEN_NIGHT
         ? nk_listen_choose_index(10, random, previous) : -1;
}

// Rows are yes, no, energy, praise, thank_you; unrelated intents have no row.
inline int nk_listen_conversation_row(uint8_t intent)
{
    switch (intent) {
    case NK_LISTEN_YES: return 0;
    case NK_LISTEN_NO: return 1;
    case NK_LISTEN_ENERGY: return 2;
    case NK_LISTEN_PRAISE: return 3;
    case NK_LISTEN_THANK_YOU: return 4;
    default: return -1;
    }
}

inline int nk_listen_choose_conversation_index(uint8_t intent, uint32_t random, int previous)
{
    return nk_listen_conversation_row(intent) >= 0
         ? nk_listen_choose_index(10, random, previous) : -1;
}

// DLS-222: 気温（整数 ℃）の読み。0=レイ、負は「マイナス」+ 絶対値（-3=マイナスサン）。
// 例: 4=ヨン・7=ナナ・9=キュウ・12=ジュウニ・20=ニジュウ・100=ヒャク・-128=マイナスヒャクニジュウハチ。int8_t の全域（|値| ≤ 128）を読める。
// 片仮名にする理由: 本番の声の前処理（sanoTTS の辞書）で「最高気温は○○度」を実測すると、平仮名では 256 値中 75 値を読み違える
// （「なな度」→ななたび、「はち」→わち（は を助詞と読む）、「最高気温はさんじゅう」→はさん）。片仮名では 256 値すべてが正しい
// （時刻の表が ハチジ を片仮名にするのと同じ事情、DLS-179）。返す長さは snprintf と同じ（NUL を含まない）。
inline int nk_listen_temperature_kana(int8_t value, char *out, size_t size)
{
    constexpr const char *kDigits[] = {"", "イチ", "ニ", "サン", "ヨン", "ゴ", "ロク", "ナナ", "ハチ", "キュウ"};
    if (value == 0) return snprintf(out, size, "レイ");
    const int magnitude = value < 0 ? -static_cast<int>(value) : static_cast<int>(value);  // 1..128
    const int tens = magnitude / 10 % 10;
    return snprintf(out, size, "%s%s%s%s%s", value < 0 ? "マイナス" : "", magnitude >= 100 ? "ヒャク" : "",
                    tens == 0 ? "" : tens == 1 ? "ジュウ" : kDigits[tens],
                    tens >= 2 ? "ジュウ" : "", kDigits[magnitude % 10]);
}

// DLS-222: 天気の返事。今日が分かれば今日（と明日）の天気・最高・最低気温を話す。今日が分からない（未受信・時刻未同期・
// 期限切れ・コードや場所が不正）ときは kListenWeatherUnknown。明日だけ分からない（0 時の後）ときは今日の文の後に kListenTomorrowUnknown。
// 今日と明日の間は「。」で区切る（「、」ではなく）。声の合成は 1 区間 259 ids（nk_tts.c の NK_IDS_CAP）までで、1 文につなぐと
// 東京の例（今日 雨 12/4・明日 雷雨 -3/0）でも 318 ids になり合成できず黙ってしまう。声の側は「。」で区間に分けるので、
// 今日（約 160 ids）と明日（約 160 ids）に分かれて話せる（tools/test_listen_pronunciation.py が区間ごとに確かめる）。
// DLS-226: 文頭は「今日の、<場所>の天気は」（読点で場所を聞き取りやすくする。もとは「きょうの<場所>の天気は」）。漢字の 今日 も本番の辞書で
// きょう（ky o o）と読まれる。読点（pau）と、場所の頭のアクセント記号の分だけ今日の区間の ids が +1〜+5 増える（明日が分かる形で測った最長は 247 → 252 ids、259 以内）。
// 戻り値は snprintf と同じ。weather は nullptr でもよい（未設定と同じ）。
// DLS-311: 英語の天気の文。気温は数字のまま（-3 は minus three）。場所は英字（A-Z a-z・空白・- '）だけのときに入れ、
// かな（日本語の端末向けに WebUI が送る読み）なら場所を言わない（英語の前処理はかなを読み飛ばす）。天気と気温、今日と明日を「.」で別の区間に分ける
inline bool nk_listen_place_is_english(const char *place)
{
    bool letter = false;
    for (const char *c = place; *c; ++c) {
        const bool alpha = (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z');
        if (!alpha && *c != ' ' && *c != '-' && *c != '\'') return false;
        letter |= alpha;
    }
    return letter;
}
inline const char *nk_listen_degrees(int8_t value) { return value == 1 || value == -1 ? "degree" : "degrees"; }
inline const char *nk_listen_tomorrow_unknown(ReplySet set)
{
    return nk_reply::line(set, ReplyGroup::Weather, 3,
        reply_text(set, kListenTomorrowUnknown, kListenTomorrowUnknownEn, kListenTomorrowUnknownKansai));
}

inline int nk_listen_format_weather_en(const nk_weather_forecast_t &forecast, bool tomorrow_known, char *out, size_t size)
{
    constexpr auto set = ReplySet::English;
    const nk_weather_t &today = forecast.today, &tomorrow = forecast.tomorrow;
    const bool place_known = nk_listen_place_is_english(forecast.place);
    char place[NK_WEATHER_PLACE_MAX_BYTES + sizeof(" in ")];
    snprintf(place, sizeof(place), "%s%s", place_known ? " in " : "", place_known ? forecast.place : "");
    char high[13], low[13];
    snprintf(high, sizeof(high), "%d %s", today.tmax, nk_listen_degrees(today.tmax));
    snprintf(low, sizeof(low), "%d %s", today.tmin, nk_listen_degrees(today.tmin));
    const char *weather = nk_weather_code_name_en(today.code);
    const auto builtin = [&](const char *format, auto... suffix) {
        const int written = snprintf(out, size, format, place, weather, high, low, suffix...);
        if (written < 0 || static_cast<size_t>(written) < size) return written;
        // Preserve the first snprintf's return value if the today portion alone was truncated.
        const int today_bytes = snprintf(nullptr, 0, kListenWeatherTodayFormatEn, place, weather, high, low, "") - 1;
        return today_bytes >= 0 && static_cast<size_t>(today_bytes) >= size ? today_bytes : written;
    };
    if (!tomorrow_known) {
        const char *notice = nk_listen_tomorrow_unknown(set);
        const int edited = nk_reply::render(set, ReplyGroup::Weather, 1, out, size, {place, weather, high, low, notice});
        return edited >= 0 ? edited : builtin(kListenWeatherTodayFormatEn, notice);
    }
    char next_high[13], next_low[13];
    snprintf(next_high, sizeof(next_high), "%d %s", tomorrow.tmax, nk_listen_degrees(tomorrow.tmax));
    snprintf(next_low, sizeof(next_low), "%d %s", tomorrow.tmin, nk_listen_degrees(tomorrow.tmin));
    const char *next_weather = nk_weather_code_name_en(tomorrow.code);
    const int edited = nk_reply::render(set, ReplyGroup::Weather, 0, out, size,
                                      {place, weather, high, low, next_weather, next_high, next_low});
    return edited >= 0 ? edited : builtin(kListenWeatherBothFormatEn, next_weather, next_high, next_low);
}
inline const char *nk_listen_weather_code_name(uint8_t code, ReplySet set)
{
    if (set == ReplySet::Kansai && (code == 96 || code == 99)) return "雷雨とひょー";
    return nk_weather_code_name(code);
}
inline int nk_listen_format_weather(const nk_weather_snapshot_t *weather, char *out, size_t size, ReplySet set = ReplySet::Standard)
{
    const auto usable = [](bool known, const nk_weather_t &day) {
        return known && nk_weather_code_name(day.code) != nullptr;
    };
    if (!weather || !usable(weather->today_known, weather->forecast.today)
        || weather->forecast.place[0] == '\0'
        || memchr(weather->forecast.place, '\0', sizeof(weather->forecast.place)) == nullptr)
        return snprintf(out, size, "%s", nk_reply::line(set, ReplyGroup::Weather, 2, reply_text(set, kListenWeatherUnknown, kListenWeatherUnknownEn, kListenWeatherUnknownKansai)));
    const nk_weather_forecast_t &forecast = weather->forecast;
    if (set == ReplySet::English) return nk_listen_format_weather_en(forecast, usable(weather->tomorrow_known, forecast.tomorrow), out, size);
    char today_max[48], today_min[48];
    nk_listen_temperature_kana(forecast.today.tmax, today_max, sizeof(today_max));
    nk_listen_temperature_kana(forecast.today.tmin, today_min, sizeof(today_min));
    const char *today_weather = nk_listen_weather_code_name(forecast.today.code, set);
    if (!usable(weather->tomorrow_known, forecast.tomorrow)) {
        const char *notice = nk_listen_tomorrow_unknown(set);
        const int edited = nk_reply::render(set, ReplyGroup::Weather, 1, out, size,
                                          {forecast.place, today_weather, today_max, today_min, notice});
        return edited >= 0 ? edited : snprintf(out, size, set == ReplySet::Kansai ? kListenWeatherTodayFormatKansai : kListenWeatherTodayFormat,
                                                forecast.place, today_weather, today_max, today_min, notice);
    }
    char tomorrow_max[48], tomorrow_min[48];
    nk_listen_temperature_kana(forecast.tomorrow.tmax, tomorrow_max, sizeof(tomorrow_max));
    nk_listen_temperature_kana(forecast.tomorrow.tmin, tomorrow_min, sizeof(tomorrow_min));
    const char *tomorrow_weather = nk_listen_weather_code_name(forecast.tomorrow.code, set);
    const int edited = nk_reply::render(set, ReplyGroup::Weather, 0, out, size,
                                      {forecast.place, today_weather, today_max, today_min, tomorrow_weather, tomorrow_max, tomorrow_min});
    return edited >= 0 ? edited : snprintf(out, size, set == ReplySet::Kansai ? kListenWeatherBothFormatKansai : kListenWeatherBothFormat,
                                           forecast.place, today_weather, today_max, today_min, tomorrow_weather, tomorrow_max, tomorrow_min);
}

// Pure reply formatting. Intent numbers are the stable product/BLE order.
// The caller supplies one clock/weather/name snapshot; no device calls here.
// DLS-222: weather is the snapshot from nk_weather_get_current (nullptr = nothing known).
inline bool nk_listen_build_reply(uint8_t intent, int64_t local_ms,
                                  const nk_weather_snapshot_t *weather, const char *greeting,
                                  char *out, size_t size, int greeting_index = 0, ReplySet set = ReplySet::Standard)
{
    if (!out || size == 0) return false;
    int written;
    if (intent <= 3) {
        const char *fallback = reply_text(set, kListenFixedReplies, kListenFixedRepliesEn, kListenFixedRepliesKansai)[intent];
        written = snprintf(out, size, "%s", nk_reply::line(set, ReplyGroup::ListenFixed, intent, fallback));
    } else if (intent == 4) {
        written = snprintf(out, size, "%s", greeting && *greeting ? greeting : nk_reply::line(set, ReplyGroup::ListenOther, 1, reply_text(set, kListenUnknown, kListenUnknownEn, kListenUnknownKansai)));
    } else if (intent == 5) {
        written = nk_listen_format_weather(weather, out, size, set);
    } else if (intent == 6 && local_ms >= 0 && set == ReplySet::English) {
        // DLS-311: 12 時間の h:mm と時間帯（英語の前処理が 3:05 を three oh five、3:00 を three o'clock と読む）
        const unsigned minutes = static_cast<unsigned>((local_ms / 60000) % 1440);
        const unsigned hour = minutes / 60;
        const char *period = hour >= 5 && hour < 12 ? "in the morning" : hour >= 12 && hour < 17 ? "in the afternoon"
                           : hour >= 17 && hour < 21 ? "in the evening" : "at night";
        const unsigned hour12 = hour % 12 == 0 ? 12u : hour % 12;
        char hrs[3], mins[3];
        snprintf(hrs, sizeof(hrs), "%u", hour12);
        snprintf(mins, sizeof(mins), "%02u", minutes % 60);
        written = nk_reply::render(set, ReplyGroup::Time, 0, out, size, {hrs, mins, period});
        if (written < 0) written = snprintf(out, size, kListenTimeFormatEn, hour12, minutes % 60, period);
    } else if (intent == 6 && local_ms >= 0) {
        const unsigned minutes = static_cast<unsigned>((local_ms / 60000) % 1440);
        const unsigned minute = minutes % 60;
        const char *prefix = minute % 10 ? kListenMinuteTens[minute / 10] : "";
        const char *suffix = minute % 10 ? kListenMinuteUnits[minute % 10]
                                         : kListenMinuteExactTens[minute / 10];
        char mins[28];
        snprintf(mins, sizeof(mins), "%s%s", prefix, suffix);
        const char *hour = kListenHourKana[minutes / 60];
        written = nk_reply::render(set, ReplyGroup::Time, 0, out, size, {hour, mins});
        if (written < 0)
            written = snprintf(out, size, set == ReplySet::Kansai ? kListenTimeFormatKansai : kListenTimeFormat, hour, prefix, suffix);
    } else if (intent == 6) {
        written = snprintf(out, size, "%s", nk_reply::line(set, ReplyGroup::Time, 1, reply_text(set, kListenTimeUnknown, kListenTimeUnknownEn, kListenTimeUnknownKansai)));
    } else if (nk_listen_conversation_row(intent) >= 0) {
        if (greeting_index < 0 || greeting_index >= 10) return false;
        const unsigned row = nk_listen_conversation_row(intent);
        const char *fallback = reply_text(set, kListenConversationReplies, kListenConversationRepliesEn, kListenConversationRepliesKansai)[row][greeting_index];
        const auto group = static_cast<ReplyGroup>(static_cast<unsigned>(ReplyGroup::ListenYes) + row);
        written = snprintf(out, size, "%s", nk_reply::line(set, group, greeting_index, fallback));
    } else if (intent == NK_LISTEN_MORNING || intent == NK_LISTEN_NIGHT) {
        if (greeting_index < 0 || greeting_index >= 10) return false;
        const unsigned row = intent - NK_LISTEN_MORNING;
        const char *fallback = reply_text(set, kListenGreetingReplies, kListenGreetingRepliesEn, kListenGreetingRepliesKansai)[row][greeting_index];
        const auto group = row == 0 ? ReplyGroup::ListenMorning : ReplyGroup::ListenNight;
        written = snprintf(out, size, "%s", nk_reply::line(set, group, greeting_index, fallback));
    } else if (intent == NK_LISTEN_STORY) {
        if (greeting_index < 0 || greeting_index >= static_cast<int>(kListenStoryCount)) return false;
        written = snprintf(out, size, "%s", (reply_text(set, kListenStories, kListenStoriesEn, kListenStoriesKansai))[greeting_index]);
    } else if (intent >= NK_LISTEN_YES && intent < NK_LISTEN_COUNT) {
        const unsigned index = intent - NK_LISTEN_YES;
        static_assert(sizeof(kListenMiscReplies) / sizeof(*kListenMiscReplies) == NK_LISTEN_COUNT - NK_LISTEN_YES);
        static_assert(sizeof(kListenMiscRepliesEn) == sizeof(kListenMiscReplies));
        static_assert(sizeof(kListenMiscRepliesKansai) == sizeof(kListenMiscReplies));
        const char *fallback = reply_text(set, kListenMiscReplies, kListenMiscRepliesEn, kListenMiscRepliesKansai)[index];
        const char *line = index >= 4 && index <= 7
            ? nk_reply::line(set, ReplyGroup::ListenOther, index + 1, fallback) : fallback;
        written = snprintf(out, size, "%s", line);
    } else {
        written = snprintf(out, size, "%s", nk_listen_retry(set));
    }
    return written >= 0 && static_cast<size_t>(written) < size;
}


// DLS-349: 会話の台本は日本語。
inline const char *nk_listen_talk_unavailable(ReplySet set) {
    return nk_reply::line(set, ReplyGroup::ListenOther, 4,
        reply_text(set, kListenTalkUnavailable, kListenTalkUnavailableEn, kListenTalkUnavailableKansai));
}

static_assert(sizeof(kListenFixedRepliesKansai) == sizeof(kListenFixedReplies));
static_assert(sizeof(kListenStoriesKansai) == sizeof(kListenStories));
static_assert(sizeof(kListenGreetingRepliesKansai) == sizeof(kListenGreetingReplies));
static_assert(sizeof(kListenConversationRepliesKansai) == sizeof(kListenConversationReplies));
static_assert(sizeof(kListenIrRequestRepliesKansai) == sizeof(kListenIrRequestReplies));
static_assert(sizeof(kListenStoryTitlesKansai) == sizeof(kListenStoryTitles));

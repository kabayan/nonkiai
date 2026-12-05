#pragma once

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

inline bool nk_listen_build_volume_reply(uint8_t volume, char *out, size_t size)
{
    if (!out || size == 0) return false;
    const int written = snprintf(out, size, "音量は%uです", static_cast<unsigned>(volume));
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
inline int nk_listen_format_weather(const nk_weather_snapshot_t *weather, char *out, size_t size)
{
    const auto usable = [](bool known, const nk_weather_t &day) {
        return known && nk_weather_code_name(day.code) != nullptr;
    };
    if (!weather || !usable(weather->today_known, weather->forecast.today)
        || weather->forecast.place[0] == '\0'
        || memchr(weather->forecast.place, '\0', sizeof(weather->forecast.place)) == nullptr)
        return snprintf(out, size, "%s", kListenWeatherUnknown);
    const nk_weather_forecast_t &forecast = weather->forecast;
    char today_max[48], today_min[48];
    nk_listen_temperature_kana(forecast.today.tmax, today_max, sizeof(today_max));
    nk_listen_temperature_kana(forecast.today.tmin, today_min, sizeof(today_min));
    if (!usable(weather->tomorrow_known, forecast.tomorrow))
        return snprintf(out, size, "今日の、%sの天気は%s、最高気温は%s度、最低気温は%s度の見込みです。%s",
                        forecast.place, nk_weather_code_name(forecast.today.code), today_max, today_min,
                        kListenTomorrowUnknown);
    char tomorrow_max[48], tomorrow_min[48];
    nk_listen_temperature_kana(forecast.tomorrow.tmax, tomorrow_max, sizeof(tomorrow_max));
    nk_listen_temperature_kana(forecast.tomorrow.tmin, tomorrow_min, sizeof(tomorrow_min));
    return snprintf(out, size,
                    "今日の、%sの天気は%s、最高気温は%s度、最低気温は%s度。あしたは%s、最高気温は%s度、最低気温は%s度の見込みです",
                    forecast.place, nk_weather_code_name(forecast.today.code), today_max, today_min,
                    nk_weather_code_name(forecast.tomorrow.code), tomorrow_max, tomorrow_min);
}

// Pure reply formatting. Intent numbers are the stable product/BLE order.
// The caller supplies one clock/weather/name snapshot; no device calls here.
// DLS-222: weather is the snapshot from nk_weather_get_current (nullptr = nothing known).
inline bool nk_listen_build_reply(uint8_t intent, int64_t local_ms,
                                  const nk_weather_snapshot_t *weather, const char *greeting,
                                  char *out, size_t size, int greeting_index = 0)
{
    if (!out || size == 0) return false;
    int written;
    if (intent <= 3) {
        written = snprintf(out, size, "%s", kListenFixedReplies[intent]);
    } else if (intent == 4) {
        written = snprintf(out, size, "%s", greeting && *greeting ? greeting : kListenUnknown);
    } else if (intent == 5) {
        written = nk_listen_format_weather(weather, out, size);
    } else if (intent == 6 && local_ms >= 0) {
        const unsigned minutes = static_cast<unsigned>((local_ms / 60000) % 1440);
        const unsigned minute = minutes % 60;
        const char *prefix = minute % 10 ? kListenMinuteTens[minute / 10] : "";
        const char *suffix = minute % 10 ? kListenMinuteUnits[minute % 10]
                                         : kListenMinuteExactTens[minute / 10];
        written = snprintf(out, size, "いまは、%s、%s%sだよ",
                           kListenHourKana[minutes / 60], prefix, suffix);
    } else if (intent == 6) {
        written = snprintf(out, size, "%s", kListenTimeUnknown);
    } else if (nk_listen_conversation_row(intent) >= 0) {
        if (greeting_index < 0 || greeting_index >= 10) return false;
        written = snprintf(out, size, "%s", kListenConversationReplies[nk_listen_conversation_row(intent)][greeting_index]);
    } else if (intent == NK_LISTEN_MORNING || intent == NK_LISTEN_NIGHT) {
        if (greeting_index < 0 || greeting_index >= 10) return false;
        written = snprintf(out, size, "%s", kListenGreetingReplies[intent - NK_LISTEN_MORNING][greeting_index]);
    } else if (intent >= NK_LISTEN_YES && intent < NK_LISTEN_COUNT) {
        constexpr const char *replies[] = {"うん、わかったよ", "そっか、わかったよ", "", "",
                                          "上だね", "下だね", "とまるよ", "はじめよう！", "", ""};
        static_assert(sizeof(replies) / sizeof(replies[0]) == NK_LISTEN_COUNT - NK_LISTEN_YES);
        written = snprintf(out, size, "%s", replies[intent - NK_LISTEN_YES]);
    } else {
        written = snprintf(out, size, "%s", kListenRetry);
    }
    return written >= 0 && static_cast<size_t>(written) < size;
}

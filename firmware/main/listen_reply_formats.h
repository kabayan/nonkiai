#pragma once

inline constexpr char kListenVolumeFormat[] = "音量は%uです";
inline constexpr char kListenVolumeFormatEn[] = "The volume is %u.";
inline constexpr char kListenTimeFormat[] = "いまは、%s、%s%sだよ";
inline constexpr char kListenTimeFormatEn[] = "It's %u:%02u %s.";
inline constexpr char kListenWeatherTodayFormat[] = "今日の、%sの天気は%s、最高気温は%s度、最低気温は%s度の見込みです。%s";
inline constexpr char kListenWeatherBothFormat[] = "今日の、%sの天気は%s、最高気温は%s度、最低気温は%s度。あしたは%s、最高気温は%s度、最低気温は%s度の見込みです";
// English format arguments use an optional " in " + place and a temperature with its unit.
inline constexpr char kListenWeatherTodayFormatEn[] = "Today's weather%s is %s. The high is %s, and the low is %s. %s";
inline constexpr char kListenWeatherBothFormatEn[] = "Today's weather%s is %s. The high is %s, and the low is %s. Tomorrow will be %s. The high is %s, and the low is %s.";
inline constexpr char kListenTalkUnavailable[] = "お話の台本が、まだ入っていないよ。";
inline constexpr char kListenTalkUnavailableEn[] = "The conversation script is in Japanese, so I need a Japanese voice to join.";
inline constexpr const char *kListenMiscReplies[] = {"うん、わかったよ", "そっか、わかったよ", "", "",
                                                   "上だね", "下だね", "とまるよ", "はじめよう！", "", "", ""};
inline constexpr const char *kListenMiscRepliesEn[] = {"Okay, got it.", "I see, got it.", "", "",
                                                     "Up it is.", "Down it is.", "Stopping.", "Let's start!", "", "", ""};

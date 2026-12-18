#pragma once

#include <stdint.h>
#include "listen_mode.h"
#include "nonkikws_intents.h"

// Product/BLE numbers: retain the original nine and append new intents.
enum NkListenIntent : uint8_t {
    NK_LISTEN_FORWARD = 0, NK_LISTEN_BACKWARD, NK_LISTEN_RIGHT, NK_LISTEN_LEFT,
    NK_LISTEN_NAME, NK_LISTEN_WEATHER, NK_LISTEN_TIME, NK_LISTEN_ENERGY, NK_LISTEN_PRAISE,
    NK_LISTEN_YES, NK_LISTEN_NO, NK_LISTEN_MORNING, NK_LISTEN_NIGHT,
    NK_LISTEN_UP, NK_LISTEN_DOWN, NK_LISTEN_STOP, NK_LISTEN_START,
    NK_LISTEN_SING,
    NK_LISTEN_THANK_YOU,
    NK_LISTEN_STORY,
    NK_LISTEN_COUNT,
    NK_LISTEN_NONE = 255,
};

// Product names follow the stable vocabulary in nonkikws_intents.h.
inline constexpr const char *kListenIntentNames[] = {
    "前進", "後退", "右", "左", "名前", "天気", "なんじ", "元気", "ほめる",
    "はい", "いいえ", "おはよう", "おやすみ", "上", "下", "停止", "開始", "歌って", "ありがとう", "物語"
};
inline const char *nk_listen_intent_name(unsigned intent) {
    return intent < NK_LISTEN_COUNT ? kListenIntentNames[intent] : "不明";
}

struct NkListenIntentMap { nonkikws_intent_t semantic; NkListenIntent intent; };
inline constexpr NkListenIntentMap kListenIntentMap[] = {
    {NONKIKWS_INTENT_IIE, NK_LISTEN_NO},
    {NONKIKWS_INTENT_OHAYOU, NK_LISTEN_MORNING},
    {NONKIKWS_INTENT_OYASUMI, NK_LISTEN_NIGHT},
    {NONKIKWS_INTENT_NANJI, NK_LISTEN_TIME},
    {NONKIKWS_INTENT_HAI, NK_LISTEN_YES},
    {NONKIKWS_INTENT_HOMERU, NK_LISTEN_PRAISE},
    {NONKIKWS_INTENT_UE, NK_LISTEN_UP},
    {NONKIKWS_INTENT_SHITA, NK_LISTEN_DOWN},
    {NONKIKWS_INTENT_TEISHI, NK_LISTEN_STOP},
    {NONKIKWS_INTENT_GENKI, NK_LISTEN_ENERGY},
    {NONKIKWS_INTENT_ZENSHIN, NK_LISTEN_FORWARD},
    {NONKIKWS_INTENT_MIGI, NK_LISTEN_RIGHT},
    {NONKIKWS_INTENT_NAMAE, NK_LISTEN_NAME},
    {NONKIKWS_INTENT_TENKI, NK_LISTEN_WEATHER},
    {NONKIKWS_INTENT_HIDARI, NK_LISTEN_LEFT},
    {NONKIKWS_INTENT_KOUTAI, NK_LISTEN_BACKWARD},
    {NONKIKWS_INTENT_KAISHI, NK_LISTEN_START},
    {NONKIKWS_INTENT_SING, NK_LISTEN_SING},
    {NONKIKWS_INTENT_THANK_YOU, NK_LISTEN_THANK_YOU},
    {NONKIKWS_INTENT_STORY, NK_LISTEN_STORY},
};

inline constexpr NkListenIntent nk_listen_intent_from_semantic(uint16_t semantic)
{
    for (const auto &entry : kListenIntentMap)
        if (entry.semantic == semantic) return entry.intent;
    return NK_LISTEN_NONE;
}

// 認識モード（listen_mode.h）ごとの意図の集合。起動語（NONKIKWS_INTENT_NONKICHAN）はどちらにも入れない
// （1 発話の結果として返事や IR の対象にしない）。
inline constexpr uint32_t nk_listen_intent_bit(nonkikws_intent_t semantic) { return uint32_t{1} << semantic; }
// nonkikws_listen_options_t.intent_mask（bit i = nonkikws_intent_t i）。
// おもちゃ: 前進・後退・右・左・開始・停止（nonkikws 側は全体の 1 位が集合内なら受け付ける）。
// ぬいぐるみ: いいえ・おはよう・おやすみ・なんじ・はい・ほめる・元気・名前・天気・上・下・歌って・ありがとう・物語（集合内の最大の確率が下の下限以上）。
inline constexpr uint32_t kListenToyMask =
    nk_listen_intent_bit(NONKIKWS_INTENT_ZENSHIN) | nk_listen_intent_bit(NONKIKWS_INTENT_KOUTAI)
    | nk_listen_intent_bit(NONKIKWS_INTENT_MIGI) | nk_listen_intent_bit(NONKIKWS_INTENT_HIDARI)
    | nk_listen_intent_bit(NONKIKWS_INTENT_KAISHI) | nk_listen_intent_bit(NONKIKWS_INTENT_TEISHI);
inline constexpr uint32_t kListenPlushMask =
    nk_listen_intent_bit(NONKIKWS_INTENT_IIE) | nk_listen_intent_bit(NONKIKWS_INTENT_OHAYOU)
    | nk_listen_intent_bit(NONKIKWS_INTENT_OYASUMI) | nk_listen_intent_bit(NONKIKWS_INTENT_NANJI)
    | nk_listen_intent_bit(NONKIKWS_INTENT_HAI) | nk_listen_intent_bit(NONKIKWS_INTENT_HOMERU)
    | nk_listen_intent_bit(NONKIKWS_INTENT_GENKI) | nk_listen_intent_bit(NONKIKWS_INTENT_NAMAE)
    | nk_listen_intent_bit(NONKIKWS_INTENT_TENKI)
    | nk_listen_intent_bit(NONKIKWS_INTENT_UE) | nk_listen_intent_bit(NONKIKWS_INTENT_SHITA)
    | nk_listen_intent_bit(NONKIKWS_INTENT_SING) | nk_listen_intent_bit(NONKIKWS_INTENT_THANK_YOU)
    | nk_listen_intent_bit(NONKIKWS_INTENT_STORY) | nk_listen_intent_bit(NONKIKWS_INTENT_KAISHI);
inline constexpr float kListenPlushMinScore = 0.1f;

inline constexpr uint32_t nk_listen_mode_mask(uint8_t mode)
{
    return mode == NK_LISTEN_MODE_TOY ? kListenToyMask : kListenPlushMask;
}

static_assert(NK_LISTEN_FORWARD == 0 && NK_LISTEN_BACKWARD == 1
              && NK_LISTEN_RIGHT == 2 && NK_LISTEN_LEFT == 3, "intent == IR direction");
static_assert(sizeof(kListenIntentMap) / sizeof(kListenIntentMap[0]) == NONKIKWS_INTENT_COUNT - 1);
static_assert(sizeof(kListenIntentNames) / sizeof(kListenIntentNames[0]) == NK_LISTEN_COUNT);
static_assert(nk_listen_intent_from_semantic(NONKIKWS_INTENT_NONKICHAN) == NK_LISTEN_NONE);
static_assert((kListenToyMask & kListenPlushMask) == nk_listen_intent_bit(NONKIKWS_INTENT_KAISHI)
              && (kListenToyMask | kListenPlushMask) ==
                 (((uint32_t{1} << NONKIKWS_INTENT_COUNT) - 1) & ~nk_listen_intent_bit(NONKIKWS_INTENT_NONKICHAN)),
              "mode sets cover the commands and share only KAISHI");

#pragma once

/*
 * Stable semantic IDs (DLS-240). Model outputs are the matching prefix of these IDs.
 * The legacy 17-output model ends at KAISHI, and the 18-output model adds NONKICHAN.
 * Later outputs are only appended (DLS-1123): 19 adds SING, 20 adds THANK_YOU, 21 adds STORY.
 */

typedef enum {
    NONKIKWS_INTENT_IIE = 0,      /* いいえ */
    NONKIKWS_INTENT_OHAYOU = 1,   /* おはよう */
    NONKIKWS_INTENT_OYASUMI = 2,  /* おやすみ */
    NONKIKWS_INTENT_NANJI = 3,    /* なんじ */
    NONKIKWS_INTENT_HAI = 4,      /* はい */
    NONKIKWS_INTENT_HOMERU = 5,   /* ほめる */
    NONKIKWS_INTENT_UE = 6,       /* 上 */
    NONKIKWS_INTENT_SHITA = 7,    /* 下 */
    NONKIKWS_INTENT_TEISHI = 8,   /* 停止 */
    NONKIKWS_INTENT_GENKI = 9,    /* 元気 */
    NONKIKWS_INTENT_ZENSHIN = 10, /* 前進 */
    NONKIKWS_INTENT_MIGI = 11,    /* 右 */
    NONKIKWS_INTENT_NAMAE = 12,   /* 名前 */
    NONKIKWS_INTENT_TENKI = 13,   /* 天気 */
    NONKIKWS_INTENT_HIDARI = 14,  /* 左 */
    NONKIKWS_INTENT_KOUTAI = 15,  /* 後退 */
    NONKIKWS_INTENT_KAISHI = 16,  /* 開始 */
    NONKIKWS_INTENT_NONKICHAN = 17, /* のんきちゃん (wake word, DLS-251 / DLS-1082) */
    NONKIKWS_INTENT_SING = 18,     /* 歌って */
    NONKIKWS_INTENT_THANK_YOU = 19, /* ありがとう (DLS-1125) */
    NONKIKWS_INTENT_STORY = 20,     /* 物語 (DLS-1133) */
    NONKIKWS_INTENT_COUNT = 21,
} nonkikws_intent_t;

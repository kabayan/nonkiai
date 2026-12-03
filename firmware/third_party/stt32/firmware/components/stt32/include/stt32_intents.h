#pragma once

/*
 * Stable semantic IDs (DLS-240). Model outputs are the matching prefix of these IDs.
 * The legacy 17-output model ends at KAISHI, and the 18-output model adds NONKICHAN.
 */

typedef enum {
    STT32_INTENT_IIE = 0,      /* いいえ */
    STT32_INTENT_OHAYOU = 1,   /* おはよう */
    STT32_INTENT_OYASUMI = 2,  /* おやすみ */
    STT32_INTENT_NANJI = 3,    /* なんじ */
    STT32_INTENT_HAI = 4,      /* はい */
    STT32_INTENT_HOMERU = 5,   /* ほめる */
    STT32_INTENT_UE = 6,       /* 上 */
    STT32_INTENT_SHITA = 7,    /* 下 */
    STT32_INTENT_TEISHI = 8,   /* 停止 */
    STT32_INTENT_GENKI = 9,    /* 元気 */
    STT32_INTENT_ZENSHIN = 10, /* 前進 */
    STT32_INTENT_MIGI = 11,    /* 右 */
    STT32_INTENT_NAMAE = 12,   /* 名前 */
    STT32_INTENT_TENKI = 13,   /* 天気 */
    STT32_INTENT_HIDARI = 14,  /* 左 */
    STT32_INTENT_KOUTAI = 15,  /* 後退 */
    STT32_INTENT_KAISHI = 16,  /* 開始 */
    STT32_INTENT_NONKICHAN = 17, /* のんきちゃん (wake word, DLS-251 / DLS-1082) */
    STT32_INTENT_SING = 18,     /* 歌って */
    STT32_INTENT_COUNT = 19,
} stt32_intent_t;

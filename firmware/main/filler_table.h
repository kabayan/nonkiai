#pragma once

#include <stddef.h>

typedef struct {
    const char *text;       // 照合用テキスト (UTF-8)
    const char *wav_path;   // フィラーの識別子（昔の WAV のパス。WAV も LittleFS も無い。今は起動時に合成した PCM を引き当てるキーだけに使う）
} nk_filler_entry_t;

static const nk_filler_entry_t kFillerTable[] = {
    {"そうだね", "/filler/soudane.wav"},
    {"なるほど", "/filler/naruhodo.wav"},
    {"えっとね", "/filler/ettone.wav"},
    {"えーっと", "/filler/eetto.wav"},
    {"うーんと", "/filler/uunto.wav"},
    {"うんうん", "/filler/unun.wav"},
    {"いいね", "/filler/iine.wav"},
    {"えへへ", "/filler/ehehe.wav"},
};

static const size_t kFillerTableCount = sizeof(kFillerTable) / sizeof(kFillerTable[0]);

// 完全一致または前方一致するフィラー WAV パスを検索 (見つからなければ NULL)
const char *nk_find_filler_wav(const char *text);

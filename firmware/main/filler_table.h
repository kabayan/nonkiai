#pragma once

#include <stddef.h>

typedef struct {
    const char *wav_path;   // フィラーの鍵（昔の WAV のパス。WAV も LittleFS も無い。今は起動時に合成した PCM を引き当てるキーだけに使う）
} nk_filler_entry_t;

// 文は言語ごとに phrase_table.h が持つ（DLS-307）。ここの並び（添字）は phrase_table.h の文の並びと同じ。
static const nk_filler_entry_t kFillerTable[] = {
    {"/filler/soudane.wav"},
    {"/filler/naruhodo.wav"},
    {"/filler/ettone.wav"},
    {"/filler/eetto.wav"},
    {"/filler/uunto.wav"},
    {"/filler/unun.wav"},
    {"/filler/iine.wav"},
    {"/filler/ehehe.wav"},
};

static const size_t kFillerTableCount = sizeof(kFillerTable) / sizeof(kFillerTable[0]);

// 完全一致または前方一致するフィラー WAV パスを検索 (見つからなければ NULL)
const char *nk_find_filler_wav(const char *text);

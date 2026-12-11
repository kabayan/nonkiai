#pragma once
// DLS-332: 声のモデル（model-int8.bin）の SHA-256 の先頭 8 桁 → モーラ F0 予測の sd。tools/gen_f0sd_table.py が書く（手で直さない）。
// 出所: nonkiTTS-dev の model-builder の run の work/moraf0/mora-f0.npz の _info.sd と、同じ run の export*/model-int8.bin の SHA-256。
// 発話時コマンド `###<話速><高さ>` の高さを半音から正規化値に換算する（nonki_pitch_shift(半音, sd)）。表に無い声は高さを変えない。
// ESP-IDF に依存しない（ホストの試験 tools/test_voice_command.py も同じ表を読む）。
#include <string.h>

typedef struct { const char *sha8; float sd; } nk_f0sd_row_t;

static const nk_f0sd_row_t k_nk_f0sd_table[] = {
    {"01a93f16", 0.2857440799493586f},   // voice-v5-tsukuyomi1pf-r256-20261206/export2
    {"0238bd92", 0.3622872154648351f},   // voice-v5-female2pf-20261129/export2
    {"069ce1d4", 0.2630571714976297f},   // voice-v5-tsukuyomi2pf-20261129/export2
    {"097c9845", 0.2630802073683148f},   // voice-v5-tsukuyomi2-20261119/export2
    {"09efac44", 0.3686862477814636f},   // voice-v5-female3rd-20261129/export2
    {"0f1a3079", 0.3542918667038133f},   // voice-v5-man5f2-20261118/export2
    {"15b1765f", 0.22866014698142786f},   // voice-v5-man2pf-20261128/export2
    {"173922dc", 0.3029690341464712f},   // voice-v5-female5xl-20261210/export2
    {"1977b117", 0.37047745471415755f},   // voice-v5-man4-20261202/export2
    {"2203401e", 0.3553724557141078f},   // voice-v5-femaile4pf-r256-20261206/export2
    {"26539a61", 0.29740564199193126f},   // en-student-20261203/smoke/export2
    {"2e7d7521", 0.22866381834226315f},   // voice-v5-man2rd-20261129/export2
    {"426d5b90", 0.33418676621486526f},   // voice-v5-man4-en-4248d4c0-20261208/export2
    {"440d1fc1", 0.36228192584623287f},   // voice-v5-female2s4-20261119/export2
    {"5032a9ad", 0.3337333514559587f},   // voice-v5-zundaon1pf-r256-20261206/export2
    {"58962613", 0.3723122680130493f},   // voice-v5-man6qx-20261204/export2
    {"5897ecd2", 0.22865534647848368f},   // voice-v5-man2s4-20261119/export2
    {"591b083b", 0.3337333514559587f},   // voice-v5-zundaon1pf-20261129/export2
    {"5cc594a5", 0.38587523622575437f},   // voice-v5-man4-en-20261208/export2
    {"62ef9983", 0.2857440799493586f},   // voice-v5-tsukuyomi1pf-20261129/export2
    {"657d7f77", 0.2914587226883344f},   // voice-v5-man5-en-20261210/export2
    {"659ff5f7", 0.2857398756535873f},   // voice-v5-tsukuyomi1-20261120/export2
    {"6e011b96", 0.3543035339317016f},   // voice-v5-man5pf-20261129/export2
    {"794beb71", 0.3029690341464712f},   // voice-v5-female5-20261202/export2
    {"79b60586", 0.22863619175460062f},   // voice-v5-man2pf-r256-20261206/export2
    {"7c7bdbd5", 0.2966170044276386f},   // en-student-20261203/work/export2
    {"7d1cde8c", 0.27249501374368784f},   // voice-v5-man1s4-20261119/export2
    {"83b73e0e", 0.43571488551856313f},   // voice-v5-man3pf-r256-20261206/export2
    {"8bba9b7f", 0.26000232362956904f},   // en-student-20261203/work3/export2-r256
    {"8f35e82c", 0.3069265849787108f},   // voice-v5-man3-en-20261208/export2
    {"9208e7e5", 0.22865534647848368f},   // voice-v5-man2-20261118/export2
    {"92b057f5", 0.24842198737350343f},   // voice-v5-female1-20261114/export2
    {"9b43e945", 0.3337259315121946f},   // voice-v5-zundaon1-20261120/export2
    {"9bae4f85", 0.3622872154648351f},   // voice-v5-female2pf-r256-20261206/export2
    {"9ec847da", 0.43571488551856313f},   // voice-v5-man3pf-20261129/export2
    {"a089b852", 0.3723122680130493f},   // voice-v5-man6qx-r384-20261206/export2
    {"a0a94e27", 0.3723122680130493f},   // voice-v5-man6qx-r256-20261206/export2
    {"a3313c8b", 0.3590781417897352f},   // voice-v5-female4-en-20261209/export2
    {"a745b6b7", 0.43574802982692756f},   // voice-v5-man3-20261116/export2
    {"a9d0db70", 0.17477945633963768f},   // voice-v5-man2-en-20261208/export2
    {"ab2f10d1", 0.2726464816937594f},   // voice-v5-man1b-20261114/export2
    {"b2291495", 0.22863619175460062f},   // voice-v5-man2pf-20261129/export2
    {"b52403a1", 0.27249501374368784f},   // voice-v5-man1-20261118/export2
    {"bb00f665", 0.3553724557141078f},   // voice-v5-femaile4pf-20261129/export2
    {"be145159", 0.3543035339317016f},   // voice-v5-man5pf-r256-20261206/export2
    {"bfa221a9", 0.3725875182837368f},   // voice-v5-man6-20261204/export2
    {"c3ccbfbe", 0.3542918667038133f},   // voice-v5-man5-20261117/export2
    {"cf751044", 0.22866014698142786f},   // voice-v5-man2pf-smoke-20261128/export2
    {"d360354c", 0.36228192584623287f},   // voice-v5-female2-20261118/export2
    {"d7d20f0e", 0.3686867355010489f},   // voice-v5-female3pf-20261129/export2
    {"e2dc3938", 0.3686867355010489f},   // voice-v5-female3pf-r256-20261206/export2
    {"e56a5cf6", 0.3687398892937973f},   // voice-v5-female3-20261116/export2
    {"ed0b0b45", 0.2630571714976297f},   // voice-v5-tsukuyomi2pf-r256-20261206/export2
    {"f232dd2f", 0.26000232362956904f},   // en-student-20261203/work3/export2
    {"fafdc78a", 0.28648113982973666f},   // voice-v5-female3-en-20261210/export2
    {"fb3565d5", 0.3622872154648351f},   // voice-v5-female2pf-r384-20261206/export2
    {"fbbab8c6", 0.35536948049865247f},   // voice-v5-femaile4-20261117/export2
};

// sha8（小文字 16 進 8 桁）の声の sd。無ければ 0（高さは変えない）
static inline float nk_f0sd_lookup(const char *sha8) {
    if (!sha8) return 0.0f;
    for (size_t i = 0; i < sizeof k_nk_f0sd_table / sizeof k_nk_f0sd_table[0]; ++i)
        if (strcmp(k_nk_f0sd_table[i].sha8, sha8) == 0) return k_nk_f0sd_table[i].sd;
    return 0.0f;
}

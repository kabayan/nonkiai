// 起動語の重み（stt32w の WKH3）についての、アプリの 3 つの目印（DLS-229、DLS-268、DLS-273）。いずれもアプリの `.rodata_custom_desc` に NUL 終端で置く。
// 置き方は NKFLAGS1（components/sanotts_embed/nk_tts.c の nk_app_model_flags）と同じ。
//
// 1. 量子化の表の版の目印（後方互換用）
//      "NKSTT32L" + 8 桁の 16 進（小文字、0x なし）。例: NKSTT32L2c6cac65
//    値は既定モデルの qlayout.h の NONKIKWS_WH_LAYOUT_ID / STT32_WH_LAYOUT_ID。旧書き込み画面との互換のため残す。
//
// 2. 読める重みの形式の目印
//      "NKSTT32" + "WKH3"。すなわち NKSTT32WKH3
//    このアプリの nonkikws_wakehubert が、見出しが 512 B の形式 WKH3 の重みを読める印。
//
// 3. 可変 intent 数（NC）対応の目印（DLS-273 / nonkiKWS-dev DLS-1132）
//      "NKSTT32V" + "<enc_ver>,<min_nc>,<max_nc>,<app_intents>"。例: NKSTT32V1,17,32,20
//    - enc_ver:     NONKIKWS_WH_ENCODER_LAYOUT_VERSION（エンコーダ構造版、現在は 1）
//    - min_nc:      NONKIKWS_WH_MIN_CLASSES（対応する最小出力数、17）
//    - max_nc:      NONKIKWS_WH_MAX_CLASSES（対応する最大出力数、32）
//    - app_intents: NONKIKWS_INTENT_COUNT（アプリが知っている intent の総数、20。画面でモデルとの差を表示する）
//    書き込み画面・中継サーバは、この目印があるアプリに対して WKH3 見出しの NC（min_nc..max_nc）から算出した
//    期待 layout_id と見出しの layout_id・blob 長が一致する重みを許可する（19・20・21 等を 1 本のアプリで差し替え可能）。
//    この目印が無い旧アプリでは、従来どおり 1 の NKSTT32L 完全一致のみ許可する。
//
// 誰も参照しないので、リンカの節の削除（--gc-sections）で落ちないよう、firmware/main/CMakeLists.txt が
// `-u nk_app_stt32_layout`・`-u nk_app_stt32_wake_format`・`-u nk_app_stt32_wake_var_nc` を渡す。
#ifndef NK_STT32_LAYOUT_ID_HEX
#error "NK_STT32_LAYOUT_ID_HEX is not defined: firmware/main/CMakeLists.txt reads STT32_WH_LAYOUT_ID from qlayout.h and passes it"
#endif
#if !defined(NK_STT32_VAR_NC_ENC) || !defined(NK_STT32_VAR_NC_MIN) || !defined(NK_STT32_VAR_NC_MAX) || !defined(NK_STT32_APP_INTENTS)
#error "NK_STT32_VAR_NC_ENC / MIN / MAX / NK_STT32_APP_INTENTS are not defined: firmware/main/CMakeLists.txt reads them from nonkikws headers"
#endif
#define NK_STT32_TEXT_(v) #v
#define NK_STT32_TEXT(v) NK_STT32_TEXT_(v)
__attribute__((section(".rodata_custom_desc"), used))
const char nk_app_stt32_layout[] = "NKSTT32L" NK_STT32_TEXT(NK_STT32_LAYOUT_ID_HEX);
_Static_assert(sizeof(nk_app_stt32_layout) == 8 + 8 + 1, "NKSTT32L + 8 hex digits + NUL");

// このアプリが読める起動語の重みの形式。今は WKH3 だけ。
#define NK_STT32_WAKE_FORMAT "WKH3"
__attribute__((section(".rodata_custom_desc"), used))
const char nk_app_stt32_wake_format[] = "NKSTT32" NK_STT32_WAKE_FORMAT;
_Static_assert(sizeof(nk_app_stt32_wake_format) == 7 + 4 + 1, "NKSTT32 + WKH3 + NUL");

// 可変 NC 対応の目印。値が不正なままビルドされないよう翻訳時に検査する。
_Static_assert(NK_STT32_VAR_NC_ENC == 1, "NKSTT32V encoder layout version must be 1");
_Static_assert(NK_STT32_VAR_NC_MIN >= 17 && NK_STT32_VAR_NC_MIN <= NK_STT32_VAR_NC_MAX && NK_STT32_VAR_NC_MAX <= 32,
               "NKSTT32V class range must be within 17..32");
_Static_assert(NK_STT32_APP_INTENTS >= 1 && NK_STT32_APP_INTENTS <= NK_STT32_VAR_NC_MAX,
               "NKSTT32V app intents must be within 1..max_nc");
__attribute__((section(".rodata_custom_desc"), used))
const char nk_app_stt32_wake_var_nc[] = "NKSTT32V"
    NK_STT32_TEXT(NK_STT32_VAR_NC_ENC) ","
    NK_STT32_TEXT(NK_STT32_VAR_NC_MIN) ","
    NK_STT32_TEXT(NK_STT32_VAR_NC_MAX) ","
    NK_STT32_TEXT(NK_STT32_APP_INTENTS);
_Static_assert(sizeof(nk_app_stt32_wake_var_nc) <= 32, "NKSTT32V marker too long");

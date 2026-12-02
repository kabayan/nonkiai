// 起動語の重み（stt32w の WKH2）の layout_id の目印（DLS-229）。アプリの `.rodata_custom_desc` に NUL 終端で置く。
// 置き方は NKFLAGS1（components/sanotts_embed/nk_tts.c の nk_app_model_flags）と同じ。
//
//   "NKSTT32L" + 8 桁の 16 進（小文字、0x なし）。例: NKSTT32L0f777cc1
//
// 値は stt32 の生成物 qlayout.h の STT32_WH_LAYOUT_ID（stt32_wakehubert が起動時に、stt32w の重みの見出しの layout_id と照らす値。
// アプリに焼いた量子化の表の版）。qlayout.h は static の配列を持つので、ここでは #include せず、firmware/main/CMakeLists.txt が
// firmware/cmake/stt32_layout_id.cmake で qlayout.h から読み、NK_STT32_LAYOUT_ID_HEX として渡す（読めなければ configure が止まる）。
//
// USB の書き込み画面（webui/model-flasher-serial.js の readAppLayout）は、書き込みの後に端末に載るアプリの先頭 4 KB からこの目印を読み、
// 書く起動語の重みの layout_id と同じときだけ起動語を書かせる（アプリと合わない重みは、端末が開かず聞き取りを始めない）。
// 目印が 4 KB に収まることは、tools/test_model_flasher_serial.cjs（ビルドしたアプリ）と tools/test_prebuilt_matches_layout.py が確かめる。
//
// 誰も参照しないので、リンカの節の削除（--gc-sections）で落ちないよう、firmware/main/CMakeLists.txt が `-u nk_app_stt32_layout` を渡す
// （sanotts_embed の nk_app_model_flags と同じ）。
#ifndef NK_STT32_LAYOUT_ID_HEX
#error "NK_STT32_LAYOUT_ID_HEX is not defined: firmware/main/CMakeLists.txt reads STT32_WH_LAYOUT_ID from qlayout.h and passes it"
#endif
#define NK_STT32_TEXT_(v) #v
#define NK_STT32_TEXT(v) NK_STT32_TEXT_(v)
__attribute__((section(".rodata_custom_desc"), used))
const char nk_app_stt32_layout[] = "NKSTT32L" NK_STT32_TEXT(NK_STT32_LAYOUT_ID_HEX);
_Static_assert(sizeof(nk_app_stt32_layout) == 8 + 8 + 1, "NKSTT32L + 8 hex digits + NUL");

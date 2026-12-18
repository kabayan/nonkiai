# sanoTTS-jp（端末の日本語音声合成）を nonkiact2 に取り込むつなぎ。
# nonkiTTS-dev（旧 sanoTTS-jp-2）の esp32/main の C ファイル（漢字経路・辞書・2 コア・PCM 変換）は SANOTTS_DIR から読む。
# SANOTTS_DIR は firmware/CMakeLists.txt が決める（既定: firmware/third_party/sanoTTS-jp の写し。-DSANOTTS_DIR= で上書き）。
# 写したコア: 2040e04080e854588cc494b6be4d8ecebb090129（2026-12-16、nonkiTTS-dev の DLS-642 / DLS-646 / DLS-657 の拍の高低、DLS-665 の見出しの予約）。写しの説明は firmware/third_party/sanoTTS-jp/README.md。
# コアのフラグ（NONKI_SPEC_ASYNC・NONKI_GRU_RECURRENT_SRAM・NONKI_HOUT_QX_SCRATCH）は、StackChan のビルドだけが、firmware/CMakeLists.txt から、この component とコア（nonkitts_core）に同じ値で渡す（DLS-283）。
# 旗が無いビルド（AtomS3R・EchoS3R の既定）は、nk_tts.c の借りるコードも nonki_dualcore.c のスペクトル側のタスクも入らず、今までと同じ。
if(NOT DEFINED SANOTTS_DIR)
    set(SANOTTS_DIR "${CMAKE_CURRENT_LIST_DIR}/../../third_party/sanoTTS-jp")
endif()
set(TTS_MAIN_DIR "${SANOTTS_DIR}/esp32/main")

idf_component_register(
    SRCS
        "nk_tts.c"
        "nk_sing.c"
        "nk_en_lyrics.c"
        "nk_en_front.c"
        "${SANOTTS_DIR}/csrc/en_front.c"
        "${TTS_MAIN_DIR}/nonki_kanji.c"
        "${TTS_MAIN_DIR}/nonki_dict.c"
        "nk_model_copy.c"
        "${TTS_MAIN_DIR}/nonki_dualcore.c"
        "${TTS_MAIN_DIR}/nonki_pcm.c"
    INCLUDE_DIRS "include" "${TTS_MAIN_DIR}"
    REQUIRES nonkitts_core esp_partition esp_mm esp_timer esp_psram heap mbedtls nvs_flash
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_KANJI=1 CHARSET_UTF_8)
# DLS-305: 英語の前処理（en_front.c）の G2P の作業領域を .bss に置かず、nk_en_front.c が PSRAM に取って渡す
target_compile_definitions(${COMPONENT_LIB} PRIVATE EN_FRONT_WORK_EXTERN=1)
if(NONKI_ENABLE_PIE OR NONKI_W8A8_NOPIE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_INT8_ACT=1)
endif()
if(NONKI_DUALCORE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_DUALCORE=1)
endif()
if(NONKI_PHRASE_RULE_SBV2)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_PHRASE_RULE_SBV2=1)
endif()
if(NONKI_TAIL_PAUSE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_TAIL_PAUSE=1)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKI_ARENA_BYTES=${NONKI_ARENA_BYTES})

# 参照されない目印もリンカの節の削除で落とさない（ESP-IDF のカスタムアプリ記述）。
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u nk_app_model_flags")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u nk_app_langs" "-u nk_app_pitch")   # DLS-309: 読める声の言語の目印

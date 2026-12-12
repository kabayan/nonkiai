# Cardputer Zero（Raspberry Pi CM0 / Debian arm64）向けの nonkiai。設計は DESIGN.md。
# 実機の上でビルドする: sudo apt install cmake libpulse-dev libfreetype-dev python3-pil
#   cmake -S zero -B build-zero -DCMAKE_BUILD_TYPE=Release && cmake --build build-zero -j4
cmake_minimum_required(VERSION 3.16)
project(nonkiai_zero C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(FW ${CMAKE_CURRENT_LIST_DIR}/../firmware)
set(SANO ${FW}/third_party/sanoTTS-jp)
set(CSRC ${SANO}/csrc)
set(EMBED ${FW}/components/sanotts_embed)

# ---- TTS コア（firmware と同じ写し。PIE〔ESP32-S3 専用〕と 2 コアの分担は使わない = W8A32 の移植可能 C）----
file(GLOB OJT ${CSRC}/openjtalk/*.c)
add_library(nonkitts_core STATIC
    ${CSRC}/nonkitts.c ${CSRC}/nonkitts_stream.c ${CSRC}/fft.c ${CSRC}/nonkitts_int8.c
    ${CSRC}/mora_f0.c ${CSRC}/pred_feats.c ${CSRC}/g2p.c ${CSRC}/line.c
    ${CSRC}/jdict.c ${CSRC}/accent.c ${CSRC}/njd_rules.c ${CSRC}/label_ids.c ${OJT})
target_include_directories(nonkitts_core PUBLIC ${CSRC} ${CSRC}/openjtalk)
# firmware/CMakeLists.txt の既定（NONKI_* の foreach）と同じ値。声の重み（幅 256 の v5 pf）と組
target_compile_definitions(nonkitts_core PUBLIC
    CHARSET_UTF_8 NONKI_KANJI=1 LABEL_IDS_EXTERNAL_SCRATCH=1 LABEL_IDS_MAX_TOKENS=256
    NONKI_DEC_HEAD=256 NONKI_S_V=1.04f NONKI_HEAD_EXT=1 NONKI_G_EXCITE=1 NONKI_MEM_HEAD_PF=8)
target_compile_options(nonkitts_core PRIVATE -O3 -w)

# ---- ESP-IDF の代わり（shim/）----
add_library(nk_shim STATIC shim/shim.c shim/sha256.c)   # SHA-256 も shim が持つ（外の mbedtls は版で API が違う）
target_include_directories(nk_shim PUBLIC shim)

# ---- つなぎ（firmware/components/sanotts_embed。nonki_dualcore.c は FreeRTOS なので入れない）----
add_library(sanotts_embed STATIC
    ${EMBED}/nk_tts.c ${EMBED}/nk_sing.c ${EMBED}/nk_en_lyrics.c ${EMBED}/nk_en_front.c ${CSRC}/en_front.c
    ${SANO}/esp32/main/nonki_kanji.c ${SANO}/esp32/main/nonki_dict.c ${EMBED}/nk_model_copy.c ${SANO}/esp32/main/nonki_pcm.c)
target_include_directories(sanotts_embed PUBLIC ${EMBED}/include ${SANO}/esp32/main)
target_compile_definitions(sanotts_embed PRIVATE NONKI_KANJI=1 CHARSET_UTF_8 EN_FRONT_WORK_EXTERN=1 NONKI_ARENA_BYTES=174080)
target_compile_options(sanotts_embed PRIVATE -O2 -w)
target_link_libraries(sanotts_embed PUBLIC nonkitts_core nk_shim m pthread)

# ---- コマンド: nonkiai-say "文" [-o out.wav]（-o が無ければ PulseAudio で鳴らす）----
find_library(PULSE_SIMPLE pulse-simple REQUIRED)
find_library(PULSE pulse REQUIRED)
add_executable(nonkiai-say src/say_main.c)
target_link_libraries(nonkiai-say PRIVATE sanotts_embed ${PULSE_SIMPLE} ${PULSE})

# ---- APPLaunch のアプリ: nonkiai-zero（画面・キー・声）----
find_package(Freetype REQUIRED)
add_executable(nonkiai-zero src/app_main.cpp)
target_include_directories(nonkiai-zero PRIVATE ${FW}/main)   # romaji_kana.h（Cardputer と同じローマ字の表）、listen_messages.h ほか（返事の文。ヘッダだけ）
target_link_libraries(nonkiai-zero PRIVATE sanotts_embed Freetype::Freetype ${PULSE_SIMPLE} ${PULSE})
target_compile_options(nonkiai-zero PRIVATE -O2 -Wall)

# ---- 起動語（nonkikws_wakehubert の推論と nonkikws_policy の判定。firmware と同じ写し）----
set(KWS ${FW}/third_party/stt32/firmware/components)
add_library(nonkikws_core STATIC
    ${KWS}/nonkikws_wakehubert/wakehubert.cpp ${KWS}/nonkikws_wakehubert/nonkikws_backend_wakehubert.cpp
    ${KWS}/nonkikws/nonkikws_policy.c)
target_include_directories(nonkikws_core PUBLIC ${KWS}/nonkikws ${KWS}/nonkikws/include ${KWS}/nonkikws_wakehubert/include
    PRIVATE ${KWS}/nonkikws_wakehubert ${FW}/data/stt32/sing)   # qlayout.h（stt32w.bin の重みと組）
target_compile_options(nonkikws_core PRIVATE -O3 -fno-fast-math -ffp-contract=off -w)   # 起動語の推論を速く（-O2 から）
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    target_compile_options(nonkikws_core PRIVATE -mcpu=cortex-a53)   # Cardputer Zero（CM0）。CI の x86 では付けない
endif()
target_link_libraries(nonkikws_core PUBLIC nk_shim m)
target_sources(nonkiai-zero PRIVATE src/listen.cpp)
target_link_libraries(nonkiai-zero PRIVATE nonkikws_core)

# ---- ホストの試験（音は出さない）: ctest --test-dir build-zero ----
# 試験は assert で確かめるので、Release（-DNDEBUG）でも消えないよう -UNDEBUG で組む
enable_testing()
add_executable(test_window_cutter tests/test_window_cutter.cpp)
target_compile_options(test_window_cutter PRIVATE -UNDEBUG)   # 聞き取りの窓の切り方（src/window_cutter.h）
target_include_directories(test_window_cutter PRIVATE src)
add_test(NAME window_cutter COMMAND test_window_cutter)
add_executable(test_romaji_kana ${FW}/main/test_romaji_kana.cpp)  # ローマ字 → かな（Cardputer と共用）
target_compile_options(test_romaji_kana PRIVATE -UNDEBUG)
target_include_directories(test_romaji_kana PRIVATE ${FW}/main)
add_test(NAME romaji_kana COMMAND test_romaji_kana)
add_executable(test_sha256 tests/test_sha256.c)                   # shim の SHA-256（FIPS 180-4 の例）
target_compile_options(test_sha256 PRIVATE -UNDEBUG)
target_link_libraries(test_sha256 PRIVATE nk_shim)
add_test(NAME sha256 COMMAND test_sha256)

# ---- 開発用: 録った窓を起動語のモデルにかけ直す（tools/kws_eval.cpp）。EQ なし / あり（firmware と同じマイクの補正。直接の FIR・区間だけ補正）----
foreach(_eq 0 1)
    set(_t kws_eval)
    if(_eq)
        set(_t kws_eval_eq)
    endif()
    add_executable(${_t} tools/kws_eval.cpp
        ${KWS}/nonkikws_wakehubert/wakehubert.cpp ${KWS}/nonkikws_wakehubert/nonkikws_backend_wakehubert.cpp)
    target_include_directories(${_t} PRIVATE ${KWS}/nonkikws ${KWS}/nonkikws/include ${KWS}/nonkikws_wakehubert/include
        ${KWS}/nonkikws_wakehubert ${FW}/data/stt32/sing)
    target_compile_options(${_t} PRIVATE -O3 -fno-fast-math -ffp-contract=off -w)
    if(_eq)
        target_compile_definitions(${_t} PRIVATE NONKIKWS_WH_EQ=1 NONKIKWS_WH_EQ_SEG=1 NONKIKWS_WH_EQ_IMPL=0)
    endif()
    target_link_libraries(${_t} PRIVATE nk_shim m)
endforeach()

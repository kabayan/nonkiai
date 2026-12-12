# Cardputer Zero（Raspberry Pi CM0 / Debian arm64）向けの nonkiai。設計は DESIGN.md。
# 実機の上でビルドする: sudo apt install cmake libpulse-dev libfreetype-dev libmbedtls-dev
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
find_library(MBEDCRYPTO mbedcrypto REQUIRED)
add_library(nk_shim STATIC shim/shim.c)
target_include_directories(nk_shim PUBLIC shim)

# ---- つなぎ（firmware/components/sanotts_embed。nonki_dualcore.c は FreeRTOS なので入れない）----
add_library(sanotts_embed STATIC
    ${EMBED}/nk_tts.c ${EMBED}/nk_sing.c ${EMBED}/nk_en_lyrics.c ${EMBED}/nk_en_front.c ${CSRC}/en_front.c
    ${SANO}/esp32/main/nonki_kanji.c ${SANO}/esp32/main/nonki_dict.c ${EMBED}/nk_model_copy.c ${SANO}/esp32/main/nonki_pcm.c)
target_include_directories(sanotts_embed PUBLIC ${EMBED}/include ${SANO}/esp32/main)
target_compile_definitions(sanotts_embed PRIVATE NONKI_KANJI=1 CHARSET_UTF_8 EN_FRONT_WORK_EXTERN=1 NONKI_ARENA_BYTES=174080)
target_compile_options(sanotts_embed PRIVATE -O2 -w)
target_link_libraries(sanotts_embed PUBLIC nonkitts_core nk_shim ${MBEDCRYPTO} m pthread)

# ---- コマンド: nonkiai-say "文" [-o out.wav]（-o が無ければ PulseAudio で鳴らす）----
find_library(PULSE_SIMPLE pulse-simple REQUIRED)
find_library(PULSE pulse REQUIRED)
add_executable(nonkiai-say src/say_main.c)
target_link_libraries(nonkiai-say PRIVATE sanotts_embed ${PULSE_SIMPLE} ${PULSE})

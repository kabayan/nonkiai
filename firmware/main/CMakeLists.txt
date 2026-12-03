idf_component_register(
    SRCS
        "main.cpp"
        "display_orb.cpp"
        "board.cpp"
        "imu_sampler.cpp"
        "audio_cue.cpp"
        "ble_stream.cpp"
        "model_writer.cpp"
        "serial_say.cpp"
        "device_clock.cpp"
        "device_weather.cpp"
        "direction_ir.cpp"
        "blink_schedule.cpp"
        "servo_option.cpp"
        "gesture_shadow.cpp"
        "gesture_shadow_window.cpp"
        "gesture_svm.cpp"
        "madgwick_ahrs.cpp"
        "../third_party/Fusion/FusionAhrs.c"
        "motion_detector.cpp"
        "motion_interaction.cpp"
        "voice_player.cpp"
        "voice_listen.cpp"
        "voice_config.cpp"
        "song_store.cpp"
        "app_stt32_layout.c"
    INCLUDE_DIRS "." "../third_party/Fusion"
    REQUIRES
        bt
        esp_timer
        esp_driver_rmt
        esp_driver_gpio
        sg90_servo
        nvs_flash
        m5stack__m5unified
        json
        sanotts_embed
        esp_partition
        esp_app_format
        esp_driver_usb_serial_jtag
        mbedtls
        stt32
    # DLS-258: 起動語の「歌って」で歌う、本体に入れる 3 曲（ID 0〜2 の順。NUL 終端のテキストとして埋め込み、song_store.cpp が
    # _binary_<ファイル名の英数字以外を _ に替えたもの>_start で読む。出どころは firmware/data/songs/README.md）。
    EMBED_TXTFILES
        "../data/songs/S01_jingle_bells_ja.txt"
        "../data/songs/S02_donguri_korokoro.txt"
        "../data/songs/S03_haru_yo_koi.txt"
)

# Match FusionMath inline normalization in the public wrapper header.
target_compile_definitions(${COMPONENT_LIB} PUBLIC FUSION_USE_NORMAL_SQRT)

# 起動語の重み（stt32w の WKH2）の layout_id の目印 NKSTT32L（app_stt32_layout.c。DLS-229）。値は stt32 の生成物 qlayout.h の STT32_WH_LAYOUT_ID
# （stt32_wakehubert が起動時に、stt32w の重みの見出しの layout_id と照らす値。同じ STT32_WAKEHUBERT_GENERATED_DIR の同じファイルを読む）。
# qlayout.h は static の配列を持つので main の翻訳単位に #include せず、ここで読んで渡す（stt32_wakehubert/CMakeLists.txt が STT32_WH_NC を読むのと同じ）。
# 読めなければ configure が FATAL_ERROR で止まる。qlayout.h が替わったら configure し直し、目印も替わる。
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/stt32_layout_id.cmake")
if(NOT DEFINED STT32_WAKEHUBERT_GENERATED_DIR)
    message(FATAL_ERROR "main: STT32_WAKEHUBERT_GENERATED_DIR is not defined (firmware/CMakeLists.txt sets it); "
                        "cannot read STT32_WH_LAYOUT_ID from qlayout.h for the NKSTT32L marker.")
endif()
nk_stt32_layout_id("${STT32_WAKEHUBERT_GENERATED_DIR}/qlayout.h" NK_STT32_LAYOUT_ID_HEX)
message(STATUS "stt32 layout_id (app marker NKSTT32L): ${NK_STT32_LAYOUT_ID_HEX}")
target_compile_definitions(${COMPONENT_LIB} PRIVATE NK_STT32_LAYOUT_ID_HEX=${NK_STT32_LAYOUT_ID_HEX})
# include() した stt32_layout_id.cmake は CMake が自分で configure の依存に入れる（ここにも書くと ninja が「multiple rules」で止まる）。
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${STT32_WAKEHUBERT_GENERATED_DIR}/qlayout.h")
# 参照されない目印もリンカの節の削除で落とさない（ESP-IDF のカスタムアプリ記述。sanotts_embed の nk_app_model_flags と同じ）。
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u nk_app_stt32_layout")

option(NONKI_LISTEN_DIAGNOSTICS "Enable developer-only listen/PCM diagnostic CTRL" OFF)
if(NONKI_LISTEN_DIAGNOSTICS)
    set_source_files_properties("ble_stream.cpp" PROPERTIES COMPILE_DEFINITIONS NONKI_LISTEN_DIAGNOSTICS=1)
endif()

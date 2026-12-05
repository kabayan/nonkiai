# stt32 の生成物 qlayout.h の STT32_WH_LAYOUT_ID（stt32_wakehubert が起動時に、stt32w の重みの見出しの layout_id と照らす値。
# アプリに焼いた量子化の表の版）を、8 桁の 16 進（小文字、0x なし）にして out_var に返す。アプリの目印 NKSTT32L の値（firmware/main/app_stt32_layout.c。DLS-229）。
# qlayout.h は static の配列を持つので main の翻訳単位に #include できず、ここで読む
# （stt32_wakehubert/CMakeLists.txt が STT32_WH_NC を読むのと同じ file(STRINGS ... REGEX)）。
# 読めなければ FATAL_ERROR: ファイルが無い / STT32_WH_LAYOUT_ID の行がちょうど 1 つでない（WKH2 の前の旧い qlayout.h には無い）/ 16 進が 8 桁（32 bit）に収まらない。
# 単体でも動く: cmake -DQLAYOUT=<qlayout.h> -P firmware/cmake/stt32_layout_id.cmake が値を 1 行だけ標準出力に出す（tools/test_stt32_layout_marker.py が試験する）。
function(nk_stt32_layout_id qlayout out_var)
    if(NOT EXISTS "${qlayout}")
        message(FATAL_ERROR "stt32 layout_id: ${qlayout} is missing. Run tools/regen_wakehubert_weights.py (see its --help).")
    endif()
    file(STRINGS "${qlayout}" _nk_lines REGEX "^#define (NONKIKWS|STT32)_WH_LAYOUT_ID 0[xX][0-9A-Fa-f]+[uU]?")
    list(LENGTH _nk_lines _nk_count)
    if(NOT _nk_count EQUAL 1)
        message(FATAL_ERROR "stt32 layout_id: ${qlayout} must have exactly one \"#define (NONKIKWS|STT32)_WH_LAYOUT_ID 0x...\" line (found ${_nk_count}). "
                            "An old qlayout.h (before WKH2) has none: regenerate it with tools/regen_wakehubert_weights.py.")
    endif()
    string(REGEX MATCH "0[xX]([0-9A-Fa-f]+)" _nk_match "${_nk_lines}")
    set(_nk_hex "${CMAKE_MATCH_1}")
    string(LENGTH "${_nk_hex}" _nk_len)
    if(_nk_len GREATER 8)
        message(FATAL_ERROR "stt32 layout_id: NONKIKWS_WH_LAYOUT_ID / STT32_WH_LAYOUT_ID 0x${_nk_hex} in ${qlayout} does not fit in 32 bits.")
    endif()
    while(_nk_len LESS 8)
        set(_nk_hex "0${_nk_hex}")
        math(EXPR _nk_len "${_nk_len} + 1")
    endwhile()
    string(TOLOWER "${_nk_hex}" _nk_hex)
    set(${out_var} "${_nk_hex}" PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE AND CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    if(NOT DEFINED QLAYOUT)
        message(FATAL_ERROR "usage: cmake -DQLAYOUT=<qlayout.h> -P stt32_layout_id.cmake")
    endif()
    nk_stt32_layout_id("${QLAYOUT}" _nk_id)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${_nk_id}")
endif()

# 機種の判定（StackChan のビルドか）を、project() の前から firmware/CMakeLists.txt で使えるようにする（DLS-281 / DLS-283）。
#
# 正本は Kconfig の NK_BOARD_STACKCHAN（main/Kconfig.projbuild。sdkconfig.defaults.stackchan が y にする）。ところが CONFIG_NK_BOARD_STACKCHAN が
# CMake の変数になるのは、project() が sdkconfig を作って読んだあと。コアのフラグ（NONKI_*）の既定値は project() の前に決める（コアの
# CMakeLists.txt が project() の中で読む）ので、機種でフラグを変えるには、project() の前に機種を知っている必要がある。
#
#   ・project() の前: nk_board_detect_stackchan(NK_BOARD_STACKCHAN <firmware のパス>) が、idf.py に渡された SDKCONFIG と SDKCONFIG_DEFAULTS のファイルを
#     文字として読んで、NK_BOARD_STACKCHAN（ON / OFF）を決める。優先順は IDF（kconfgen）と同じ:
#       - SDKCONFIG_DEFAULTS は、CMake の変数 > 環境変数 > <firmware>/sdkconfig.defaults。ファイルは並びの順に読み、あとのファイルの行が前を上書きする
#         （各ファイルの直後に <ファイル>.<IDF_TARGET> があればそれも読む）。
#       - 既にある SDKCONFIG のファイル（既定は <firmware>/sdkconfig）は、defaults より優先される（kconfgen は defaults を先に読み、あとから --config を読む）。
#       - 行は `CONFIG_NK_BOARD_STACKCHAN=y`（ON）と、`# CONFIG_NK_BOARD_STACKCHAN is not set` / `=n`（OFF）。1 つのファイルの中では最後の行が勝つ。
#     NK_BOARD_STACKCHAN_REQUESTED は、StackChan の上書き（sdkconfig.defaults.stackchan）が defaults に入っているか、上の結果が ON のとき ON。
#   ・project() の後: nk_board_check_after_project() が、IDF が決めた CONFIG_NK_BOARD_STACKCHAN（正本）と照らし、食い違えば configure を止める。
#     止まるのは、(a) StackChan のつもりで上書きを渡したのに、既存の SDKCONFIG の値や Kconfig の depends on（SPIRAM_MODE_QUAD && ESPTOOLPY_FLASHSIZE_16MB）の
#     せいで立たなかったとき（AtomS3R の目印のアプリが黙ってできるのを防ぐ）、(b) 上の文字の読み方が IDF とずれたとき。
#   ・project() の後は CONFIG_NK_BOARD_STACKCHAN をそのまま使ってよい（main/CMakeLists.txt の目印は、そうしている）。
#
# 使い方（firmware/CMakeLists.txt）:
#   include(cmake/nk_board.cmake)
#   nk_board_detect_stackchan(NK_BOARD_STACKCHAN "${CMAKE_CURRENT_LIST_DIR}")   # project() の前。NONKI_* の既定値より前に置く
#   if(NK_BOARD_STACKCHAN) ... endif()                                          # StackChan のときだけコアのフラグを足す、など
#   project(...)
#   nk_board_check_after_project()
# 試験は tools/test_stackchan_build.py（cmake -P で、ファイルの組み合わせごとの結果と、止まる場合を確かめる）。

# 1 つのファイルから NK_BOARD_STACKCHAN の最後の行を読む。行があれば <out> に ON / OFF、無ければ <out> は空。
function(_nk_board_scan_file file out)
    set(${out} "" PARENT_SCOPE)
    if(NOT EXISTS "${file}")
        return()
    endif()
    file(STRINGS "${file}" _lines REGEX "^(# )?CONFIG_NK_BOARD_STACKCHAN[= ]")
    set(_value "")
    foreach(_line IN LISTS _lines)
        if(_line MATCHES "^CONFIG_NK_BOARD_STACKCHAN=y")
            set(_value ON)
        else()
            set(_value OFF)
        endif()
    endforeach()
    set(${out} "${_value}" PARENT_SCOPE)
endfunction()

function(nk_board_detect_stackchan out_var project_dir)
    # SDKCONFIG（IDF の project.cmake の冒頭と同じ。相対パスは firmware/ から）
    if(SDKCONFIG)
        get_filename_component(_cfg "${SDKCONFIG}" ABSOLUTE BASE_DIR "${project_dir}")
    else()
        set(_cfg "${project_dir}/sdkconfig")
    endif()
    # SDKCONFIG_DEFAULTS（IDF の project() の中と同じ優先）
    set(_defaults "$ENV{SDKCONFIG_DEFAULTS}")
    if(NOT _defaults AND EXISTS "${project_dir}/sdkconfig.defaults")
        set(_defaults "${project_dir}/sdkconfig.defaults")
    endif()
    if(SDKCONFIG_DEFAULTS)
        set(_defaults "${SDKCONFIG_DEFAULTS}")
    endif()

    set(_value OFF)
    set(_overlay OFF)
    foreach(_d IN LISTS _defaults)
        get_filename_component(_d "${_d}" ABSOLUTE BASE_DIR "${project_dir}")
        get_filename_component(_name "${_d}" NAME)
        if(_name STREQUAL "sdkconfig.defaults.stackchan")
            set(_overlay ON)
        endif()
        foreach(_f "${_d}" "${_d}.${IDF_TARGET}")
            _nk_board_scan_file("${_f}" _found)
            if(NOT "${_found}" STREQUAL "")
                set(_value ${_found})
            endif()
        endforeach()
    endforeach()
    _nk_board_scan_file("${_cfg}" _found)   # 既にある SDKCONFIG が、defaults より優先される
    if(NOT "${_found}" STREQUAL "")
        set(_value ${_found})
    endif()

    set(${out_var} ${_value} PARENT_SCOPE)
    if(_value OR _overlay)
        set(NK_BOARD_STACKCHAN_REQUESTED ON PARENT_SCOPE)
    else()
        set(NK_BOARD_STACKCHAN_REQUESTED OFF PARENT_SCOPE)
    endif()
endfunction()

# project() の後に呼ぶ。NK_BOARD_STACKCHAN と NK_BOARD_STACKCHAN_REQUESTED は nk_board_detect_stackchan() が決めたもの。
function(nk_board_check_after_project)
    if(NK_BOARD_STACKCHAN_REQUESTED AND NOT CONFIG_NK_BOARD_STACKCHAN)
        message(FATAL_ERROR
            "  StackChan のビルドを求められた（sdkconfig.defaults.stackchan を渡した、または sdkconfig に CONFIG_NK_BOARD_STACKCHAN=y がある）のに、IDF が\n"
            "  CONFIG_NK_BOARD_STACKCHAN を立てなかった。このまま続けると、AtomS3R の目印（NKBOARD1atoms3r）のアプリができる。\n"
            "  よくある原因: (1) 既にある SDKCONFIG の値が、sdkconfig.defaults.stackchan より優先される（古い sdkconfig.stackchan や、AtomS3R の sdkconfig を指している）。\n"
            "    -D SDKCONFIG=sdkconfig.stackchan を付けているか確かめ、sdkconfig.stackchan を消して configure し直す。\n"
            "  (2) Kconfig の depends on（SPIRAM_MODE_QUAD && ESPTOOLPY_FLASHSIZE_16MB）が満たされていない（PSRAM が Octal、またはフラッシュが 16 MB でない）。\n"
            "  手順は sdkconfig.defaults.stackchan の先頭。")
    elseif(NOT NK_BOARD_STACKCHAN AND CONFIG_NK_BOARD_STACKCHAN)
        message(FATAL_ERROR
            "  CONFIG_NK_BOARD_STACKCHAN は立っているのに、project() の前に cmake/nk_board.cmake が読んだ結果は OFF だった（SDKCONFIG / SDKCONFIG_DEFAULTS の読み方が\n"
            "  IDF とずれている）。project() の前に決めた機種で NONKI_* のフラグを変えていると、食い違ったまま組まれるので止める。cmake/nk_board.cmake の優先順を確かめる。")
    endif()
endfunction()

cmake_minimum_required(VERSION 3.16)

# AtomS3R (ESP32-S3-PICO-1-N8R8) 固定。機種分岐は持たない。
set(IDF_TARGET "esp32s3" CACHE STRING "IDF target" FORCE)

# ---- sanoTTS-jp（端末の日本語音声合成）----
# sanoTTS-jp のソースの置き場所。既定はリポジトリ内の写し third_party/sanoTTS-jp（DLS-151。ビルドが読むファイルだけ）。
# 手元の nonkiTTS-dev（旧 sanoTTS-jp-2）を直接使うときは -DSANOTTS_DIR=<絶対パス> を渡す（改名後の版。旧い sanoTTS-jp-2 の SAAN_ / saan_ の版では読めない）。
# 写したコミット: 8085c1e1ffa00e4eb19e660b63e96efa8b42894f（nonkiTTS-dev。pf の声の予測器 = csrc/pred_feats.c を含む。その前は fed12f7741fb0c42a16f76a537cee292569a0fe5、さらにその前は sanoTTS-jp-2 の 799ebb3b952e3b1f52c55c2ee6f8d0a0b1d466f6。写し直しは tools/sync_sanotts.py）。
set(SANOTTS_DIR "${CMAKE_CURRENT_LIST_DIR}/third_party/sanoTTS-jp" CACHE PATH "sanoTTS-jp sources")
list(APPEND EXTRA_COMPONENT_DIRS "${SANOTTS_DIR}/esp32/components/nonkitts_core")

# stt32 af5feda: components are copied with tools/sync_stt32.py.
set(STT32_DIR "${CMAKE_CURRENT_LIST_DIR}/third_party/stt32/firmware/components")
list(APPEND EXTRA_COMPONENT_DIRS "${STT32_DIR}/stt32" "${STT32_DIR}/stt32_wakehubert")
set(STT32_WAKEHUBERT_EMBED_WEIGHTS OFF CACHE BOOL "Read stt32 weights from stt32w" FORCE)
# 起動語モデルの出力の数。既定は 19 出力（ON。DLS-256 の dormant「新モデルを既定にする」を採った。利用者が 2026-12-03 に決めた）で、起動語の「歌って」が出る。
# モデルの置き場は data/stt32/sing/（qlayout.h と weights_partition.bin の組。起動語は「のんきちゃん」だけ）。
# OFF にすると 18 出力（data/stt32/ の直下の組。前の既定。「歌って」は出ない）。data/stt32/wake/ の「ずんだもん」「つくよみちゃん」の重みは 18 出力なので、OFF のアプリとだけ組む
# （ON のアプリは出力の数が違う重みを起動時に断る。書き込み画面の一覧もこの 2 つを理由つきで選べなくする。tools/model_flasher_server.py の WAKE_LAYOUT）。
# 公開版（nonkiai）には、この 2 つの重み（data/stt32/wake/）を入れない（利用者が 2026-12-03 に決めた。DLS-260）。公開版の起動語は「のんきちゃん」だけ。
# ⚠️ option() は、既存の build ディレクトリのキャッシュに残った値を、この既定で上書きしない。前の既定（OFF）で作った build ディレクトリは OFF のままで、
# 下で configure のたびに警告する。19 出力にするには -D NK_STT32_SING=ON を付けるか、build ディレクトリを作り直す。
# 端末の stt32w の重みと出力の数がそろうようにアプリを書く（違うと、起動時に stt32 が重みを断り、聞き取りが始まらない）。
option(NK_STT32_SING "Use the 19-output stt32 model with the sing intent (default; OFF = the 18-output model without it)" ON)
set(STT32_WAKEHUBERT_GENERATED_DIR "${CMAKE_CURRENT_LIST_DIR}/data/stt32")
if(NK_STT32_SING)
    string(APPEND STT32_WAKEHUBERT_GENERATED_DIR "/sing")
else()
    message(WARNING
        "  NK_STT32_SING=OFF: 起動語モデルは 18 出力（data/stt32/ の直下）で作る。「歌って」は出ない。既定は ON（19 出力）。\n"
        "  前の既定（OFF）が build ディレクトリのキャッシュに残っているだけなら、-D NK_STT32_SING=ON を付けて configure し直す（または build ディレクトリを作り直す）。\n"
        "  アプリは、端末の stt32w の起動語モデルと同じ出力の数のものを書く。違うと、端末は起動時に重みを断り、聞き取りが始まらない。")
endif()
# IDF otherwise builds every local component, even without a REQUIRES edge.
list(APPEND EXCLUDE_COMPONENTS word23)
# voice-hts（HTS Engine の旧い声）。今は誰も REQUIRES していない（ディレクトリは残す）。REQUIRES されていなくても components/ に
# あるので IDF が全部ビルドし、Open JTalk の同名オブジェクト 10 個（njd 系 7 本と jpcommon 3 本）が sanoTTS（nonkitts_core。改名前は saanotts_core）の
# 写しより先にリンクされていた。端末の ids が sanoTTS-jp-2 の基準と違い（フュ・クァなどのモーラ表と「！」の規則が無い写し。
# 114 文のうち 68 文で ids が違い、v5 の fy も出なかった）、ホストの試験はこの食い違いを見ていなかった。
# 外した後は build/nonkiact2_sampler.map で、この 10 個が libnonkitts_core.a から入ることを確かめられる。
list(APPEND EXCLUDE_COMPONENTS voice-hts)

# sanoTTS-jp-2 を AtomS3R 向けに使う構成（sano-measure の計測ビルド build_sano6 と同じ組み合わせ）。
# -D で上書きできる。コアの各フラグの意味は nonkitts_core/CMakeLists.txt を見る。
# ⚠️ フラグの名前は NONKI_*（改名前の SAAN_*）。旧い名前の -D は黙って無視される（コアも nonkiact2 も読まない）ので、下で見つけたら警告する。
# ⚠️ 既定の声は v5 の pf（案 c の予測器が GRU の形。data/sanotts/v5/female2pf-v5-int8.bin。DLS-247。pf 前の female2-v5-int8.bin は同じコアで鳴るが、予測器は従来の形）。NONKI_PHRASE_RULE_SBV2=0 / NONKI_TAIL_PAUSE=0 / NONKI_S_V=1.04f は v5 の ids と
# 長さの作り方で、旧い声 v2-excite の組（PHRASE=1 / TAIL=1 / S_V=1.0f）とは違う（data/sanotts/v5/PORTING.md §2.1・§4）。
# v2-excite の重みは 2026-12-03 に消した（使えない）。この既定値を書き換えただけでは、既存の build/CMakeCache.txt に残った値が
# 優先される（if(NOT DEFINED)）ので、-D で明示して build し直すこと。
# 旧い build ディレクトリのキャッシュに旧既定（消した v2-excite の blob のパスと PHRASE=1 / TAIL=1 / S_V=1.0f）が残っていると、上の既定値より優先され、
# 消えたパスを指して止まる。旧既定そのものの組が残っているときは、新しい既定（v5）に移す（cmake/migrate_old_defaults.cmake）。NONKI_* の既定を決める前に呼ぶ。
# 声・辞書・声の記録を指す変数は、改名前は SANO_MODEL_BIN / SANO_DICT_BIN / SANO_MODEL_RECORD_BIN（DLS-243 で NK_* に改名）。改名より前の
# build ディレクトリのキャッシュ（や旧い名前の -D）に残る値は、新しい名前に引き継ぐ（nk_carry_over_legacy_sano_cache。引き継いだ回に WARNING を 1 回出す）。
# 引き継がないと、man2 を選んだ build ディレクトリや model を書かない指定（空）が、黙って既定の female2 に戻り、次の idf.py flash で声が変わる。
# 新しい名前（NK_*）が明示されていれば、そちらが勝つ。NK_MODEL_BIN を見る前（下の移行の前）に呼ぶ。
include("${CMAKE_CURRENT_LIST_DIR}/cmake/migrate_old_defaults.cmake")
nk_carry_over_legacy_sano_cache()
nk_migrate_old_voice_defaults("${CMAKE_CURRENT_LIST_DIR}")
nk_warn_legacy_saan_cache()
foreach(_kv
        "NONKI_KANJI=1" "NONKI_ENABLE_PIE=1" "NONKI_DUALCORE=1"
        "NONKI_ARENA_BYTES=174080" "NONKI_MEM_HEAD_PF=8" "NONKI_HEAD_EXT=1"
        "NONKI_DEC_HEAD=512" "NONKI_DEC_OC=1" "NONKI_DEC_DWOC=1" "NONKI_OC_QPAR=1"
        "NONKI_G_EXCITE=1" "NONKI_FFT_TAB_RAM=1" "NONKI_EXC_TAB_RAM=1" "NONKI_OJ_PSRAM=1"
        "NONKI_PHRASE_RULE_SBV2=0" "NONKI_TAIL_PAUSE=0" "NONKI_S_V=1.04f")
    string(REGEX MATCH "^[^=]+" _k "${_kv}")
    string(REGEX REPLACE "^[^=]+=" "" _v "${_kv}")
    if(NOT DEFINED ${_k})
        set(${_k} "${_v}" CACHE STRING "sanoTTS-jp: ${_k}")
    endif()
endforeach()
# DLS-231: 写したコア（nonkiTTS-dev 8085c1e）は SBV2 の句境界の規則（PHRASE_RULE_SBV2）を外した。1 を渡しても何も起きず、
# この規則を使う旧い声（v2-excite。PHRASE=1。重みは 2026-12-03 に消した）の組は学習時の ids の作り方にならないのに、
# 声とフラグの照合（語彙の行数とフラグの値だけを見る）は通ってしまう。実装の無い組を「合っている」として組まないよう、ここで止める。
if(NONKI_PHRASE_RULE_SBV2)
    message(FATAL_ERROR
        "NONKI_PHRASE_RULE_SBV2=${NONKI_PHRASE_RULE_SBV2} は使えない: 写したコア（third_party/sanoTTS-jp、nonkiTTS-dev 8085c1e）は\n"
        "  SBV2 の句境界の規則を実装していない。この規則を使う旧い声（v2-excite。PHRASE=1 / TAIL=1 / S_V=1.0f。重みはリポジトリから消した）は、この写しでは学習時の読みにならない。\n"
        "  v5 の声で組む: idf.py -DNK_MODEL_BIN=${CMAKE_CURRENT_LIST_DIR}/data/sanotts/v5/female2pf-v5-int8.bin "
        "-DNONKI_PHRASE_RULE_SBV2=0 -DNONKI_TAIL_PAUSE=0 -DNONKI_S_V=1.04f reconfigure")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(nonkiact2_sampler)

# model（重み blob）と dict（漢字辞書 blob）のパーティションの中身。idf.py flash が一緒に書く（data/sanotts/README.md）。
# 別の声を書くときは -DNK_MODEL_BIN=<絶対パス>、書かないときは -DNK_MODEL_BIN= のように空を渡す。
# 既定は女声の pf（DLS-247。それまでは pf 前の female2-v5-int8.bin）。既存の build ディレクトリは、前の configure の値がキャッシュに残って、この既定より優先される
# （声が変わらずに pf 前のまま書かれる）。pf にするには -DNK_MODEL_BIN=<絶対パス>/female2pf-v5-int8.bin を付けるか、build ディレクトリを作り直す。男声は man2pf-v5-int8.bin。
set(NK_MODEL_BIN "${CMAKE_CURRENT_LIST_DIR}/data/sanotts/v5/female2pf-v5-int8.bin" CACHE FILEPATH "model パーティションに書く重み blob")
# A normal variable is deliberate: infer again on every configure, never cache
# the female record when NK_MODEL_BIN changes. An explicit -D override wins.
# v5 (data/sanotts/v5/) has no neighbouring -record.bin on purpose: a record holds the
# voice values (k / vnoise) tuned for the old v2-excite voices (removed), which v5 does not use (PORTING.md §2.3).
# Never rename a v5 blob next to an old -record.bin; it would be picked up here.
if(NOT DEFINED NK_MODEL_RECORD_BIN)
    set(NK_MODEL_RECORD_BIN "")
    if(NK_MODEL_BIN MATCHES "-int8\\.bin$")
        string(REGEX REPLACE "-int8\\.bin$" "-record.bin" _record "${NK_MODEL_BIN}")
        if(EXISTS "${_record}")
            set(NK_MODEL_RECORD_BIN "${_record}")
        endif()
    endif()
endif()
# ---- 声の blob とフラグの組の照合 ----
# v5 と、旧い声（重みの語彙 57 行の系統。v2-excite は消した）は、ids の作り方・話す速さ・間の取り方のフラグ（NONKI_PHRASE_RULE_SBV2 / NONKI_TAIL_PAUSE / NONKI_S_V）が違い、
# 食い違っても止まらずに声だけが黙って変わる（data/sanotts/v5/PORTING.md §4）。NK_MODEL_BIN も NONKI_* もキャッシュ変数なので、
# 既存の build ディレクトリでは前の値が上の既定値より優先され、片方だけ変わった組ができやすい。そこで configure のたびに組を照らし、
# 食い違えば FATAL_ERROR で止める（直し方の -D を出す）。声を書かない（NK_MODEL_BIN が空）ときは照合しない。
# 声が v5 の系統（重みの語彙 58 行以上）なら PHRASE=0 / TAIL=0 / S_V=1.04f、57 行の系統（旧い声）なら 1 / 1 / 1.0f が要る組
# （規則は cmake/check_voice_flags.py。ファームの起動時の照合 nk_flags_check.h と同じ。PHRASE=1 の組は、この写しでは上で止める）。
# 意図して外すときは -DNK_VOICE_FLAG_CHECK=OFF。キャッシュに残って黙ったままにならないよう、外している間は configure のたびに警告する。
option(NK_VOICE_FLAG_CHECK "Check the voice blob against NONKI_PHRASE_RULE_SBV2 / NONKI_TAIL_PAUSE / NONKI_S_V at every configure" ON)
if(NK_MODEL_BIN AND EXISTS "${NK_MODEL_BIN}")
    if(NK_VOICE_FLAG_CHECK)
        idf_build_get_property(_nk_python PYTHON)
        foreach(_nk_flag NONKI_PHRASE_RULE_SBV2 NONKI_TAIL_PAUSE)
            if(${_nk_flag})
                set(_nk_value_${_nk_flag} 1)
            else()
                set(_nk_value_${_nk_flag} 0)
            endif()
        endforeach()
        execute_process(
            COMMAND "${_nk_python}" "${CMAKE_CURRENT_LIST_DIR}/cmake/check_voice_flags.py" "${NK_MODEL_BIN}"
                    "${_nk_value_NONKI_PHRASE_RULE_SBV2}" "${_nk_value_NONKI_TAIL_PAUSE}" "${NONKI_S_V}"
            RESULT_VARIABLE _nk_rc OUTPUT_VARIABLE _nk_out ERROR_VARIABLE _nk_err)
        if(_nk_rc EQUAL 0)
            string(STRIP "${_nk_out}" _nk_out)
            message(STATUS "${_nk_out}")
        else()
            # 先頭の字下げを残す（字下げの無い段落は message() がバイト数で折り返して読みにくくなる）。末尾の改行だけ除く。
            string(REGEX REPLACE "\n+$" "" _nk_err "${_nk_err}")
            message(FATAL_ERROR "${_nk_err}")
        endif()
        # 同じパスの blob が差し替わっても、次の build で configure し直して照らす。
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                     "${NK_MODEL_BIN}" "${CMAKE_CURRENT_LIST_DIR}/cmake/check_voice_flags.py")
    else()
        message(WARNING "NK_VOICE_FLAG_CHECK=OFF: 声の blob とフラグ（PHRASE / TAIL / S_V）の組を照合していない。"
                        "食い違うと止まらずに声だけが変わる。元に戻すには -DNK_VOICE_FLAG_CHECK=ON")
    endif()
endif()
set(NK_DICT_BIN "${CMAKE_CURRENT_LIST_DIR}/data/sanotts/k1_dict_4mb.bin" CACHE FILEPATH "dict パーティションに書く辞書 blob")
# NK_STT32_SING=OFF（18 出力）のときだけ使う。ON（既定）のときは、下で data/stt32/sing/ の組に置き換える（キャッシュに残った旧い値より優先する）。
set(STT32_WEIGHTS_BIN "${CMAKE_CURRENT_LIST_DIR}/data/stt32/weights_partition.bin" CACHE FILEPATH "stt32w partition image (NK_STT32_SING=OFF only)")

function(nonki_flash_data_image partition image)
    if(NOT EXISTS "${image}")
        message(FATAL_ERROR "${partition} image is missing: ${image}")
    endif()
    partition_table_get_partition_info(_size "--partition-name ${partition}" "size")
    if(partition STREQUAL "model")
        math(EXPR _size "${_size} - 4096")
    endif()
    # esptool_py_flash_to_partition only reads the offset, not the image size.
    # Check on every full build and flash, including changed model overrides.
    add_custom_target(nonki_check_${partition} ALL
        COMMAND ${CMAKE_COMMAND} "-DIMAGE=${image}" "-DPARTITION_SIZE=${_size}"
                -P "${CMAKE_CURRENT_LIST_DIR}/cmake/check_partition_image.cmake"
        VERBATIM)
    add_dependencies(flash nonki_check_${partition})
    esptool_py_flash_to_partition(flash "${partition}" "${image}")
endfunction()

foreach(_part model dict)
    string(TOUPPER "${_part}" _up)
    if(NK_${_up}_BIN)
        nonki_flash_data_image("${_part}" "${NK_${_up}_BIN}")
    else()
        message(WARNING "NK_${_up}_BIN が未指定。idf.py flash は ${_part} パーティションを書かない（書き込み済みの板だけで動く）")
    endif()
endforeach()
if(NK_STT32_SING)
    # Flash the image that matches the selected layout, including in an existing build tree.
    set(STT32_WEIGHTS_BIN "${STT32_WAKEHUBERT_GENERATED_DIR}/weights_partition.bin")
endif()
message(STATUS "stt32w image (NK_STT32_SING=${NK_STT32_SING}): ${STT32_WEIGHTS_BIN}")
nonki_flash_data_image(stt32w "${STT32_WEIGHTS_BIN}")

if(NK_MODEL_BIN AND NK_MODEL_RECORD_BIN AND EXISTS "${NK_MODEL_RECORD_BIN}")
    file(SIZE "${NK_MODEL_RECORD_BIN}" _record_size)
    if(NOT _record_size EQUAL 4096)
        message(FATAL_ERROR "Model record must be exactly 4096 bytes")
    endif()
    partition_table_get_partition_info(_model_offset "--partition-name model" "offset")
    partition_table_get_partition_info(_model_size "--partition-name model" "size")
    math(EXPR _record_offset "${_model_offset} + ${_model_size} - 4096" OUTPUT_FORMAT HEXADECIMAL)
    esptool_py_flash_target_image(flash model_record "${_record_offset}" "${NK_MODEL_RECORD_BIN}")
elseif(NK_MODEL_BIN)
    message(WARNING "Model record is absent; flash will not update voice parameters/name: ${NK_MODEL_RECORD_BIN}")
endif()

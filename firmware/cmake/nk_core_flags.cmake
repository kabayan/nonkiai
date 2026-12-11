# StackChan のビルドだけがコア（third_party/sanoTTS-jp）に渡す、名前付きのフラグ（DLS-283。コア側は nonkiTTS-dev の DLS-540）。
#
# なぜ要るか: StackChan（Quad PSRAM）は、AtomS3R と同じコアの経路のままだと合成が実時間に間に合わず、声が途切れる（長文で定常 xRT 1.28〜1.37、アンダーラン 72〜76）。
# nonkiai-stackchan-dev は、速さと PIE の直しをコアの写しに直接入れていた。nonkiTTS-dev の f624d1a（= aee3d70 + DLS-540）は、それを名前付きのフラグの下に入れ直し、
# どのフラグも定義しなければ aee3d70 と同じ動作にした。このリポジトリは、StackChan のビルドだけがフラグを渡す。AtomS3R・EchoS3R の既定のビルドには 1 つも渡さない
# （そのコンパイルのコマンドは、コアのファイルの中身以外は変わらない）。
#
# このファイルは、CMake で機械的に確かめられる所だけを持つ: フラグの一覧・コアがフラグを持つかの検査・NONKI_SPEC_ASYNC を入れられるかの判定。
# フラグを実際に渡す（target_compile_definitions）のは firmware/CMakeLists.txt の project() の後（IDF の component の target が要る）。
# 試験は tools/test_stackchan_build.py（cmake -P で、検査と判定を動かす）。

# コア（nonkitts_core）だけに渡す（PRIVATE）。名前と意味:
#   正しさの回避。64 KiB の D-cache の構成で PIE の積和が壊れた（根本原因は未特定。nonkiai-stackchan-dev DLS-054・055）。sdkconfig.defaults.stackchan が D-cache を 64 KiB にしてよい根拠
#     NONKI_PIE_DOT_BRANCH_LOOP  広幅 PIE 内積（と重み常駐の経路）の loopnez を分岐ループにする（ハードウェアループが落ちた）
#     NONKI_PIE_WS80_SPLIT       重み常駐の 80 レーンの経路で、ロード付き積和をロードと積和に分ける（ACCX がずれた）
#   速さ（PCM は従来の経路と同じ）
#     NONKI_AC_FRAME_SPLIT       フレーム側の音響ブロックの畳み込みを、出力チャネルで二コアに割る
#     NONKI_ISTFT_RING_SEGMENTS  iSTFT の重ね合わせリングを、剰余でなく連続区間ごとに走査する
#     NONKI_EXC_Y_BIN_MAJOR      励起の Y のリングへの書き込みを、周波数ビン優先で複数フレームまとめる（NONKI_SPEC_ASYNC の前提）
#     NONKI_HOUT_QX_SCRATCH      hout の量子化入力を、呼び出し側（nk_tts.c）が借りた内部 SRAM に置ける形にする（nk_tts.c にも同じ旗を渡す）
#     NONKI_HEAD_SKIP_UNUSED     出力が発話の外のチャンクの hdown + GELU を省く
set(NK_STACKCHAN_CORE_FLAGS
    NONKI_PIE_DOT_BRANCH_LOOP=1 NONKI_PIE_WS80_SPLIT=1
    NONKI_AC_FRAME_SPLIT=1 NONKI_ISTFT_RING_SEGMENTS=1 NONKI_EXC_Y_BIN_MAJOR=1 NONKI_HOUT_QX_SCRATCH=1
    NONKI_HEAD_SKIP_UNUSED=1)

# このほかに、次の 2 つをコアとつなぎ（sanotts_embed。nk_tts.c と nonki_dualcore.c）の**両方に同じ値で**渡す（片方だけだと、コアだけなら確保関数が渡されず従来のまま、つなぎだけならリンクで止まる）:
#   NONKI_GRU_RECURRENT_SRAM   予測器の GRU の再帰重みを、予測の間だけ内部 SRAM に借りる（常に渡す）
#   NONKI_SPEC_ASYNC           スペクトル側（励起の出力・Y の格納・iSTFT）をコア 1 の低優先度タスクで次のチャンクと重ねる（option NK_TTS_SPEC_ASYNC。前提は下の nk_stackchan_spec_async_blocker）
# NONKI_EXC_DIRECT（コアにはあるが、NONKI_SPEC_ASYNC の経路では使わない）は渡さない。

# コアが上のフラグの名前を全部知っているか。旧いコア（DLS-540 より前の SANOTTS_DIR）に渡すと、フラグは黙って無視され、GRU と SPEC_ASYNC はリンクで止まる。
# core_dir は SANOTTS_DIR。知らない名前の一覧（空 = 全部知っている）を out_var に返す。
function(nk_stackchan_core_missing_flags out_var core_dir)
    set(_names)
    foreach(_flag IN LISTS NK_STACKCHAN_CORE_FLAGS)
        string(REGEX REPLACE "=.*$" "" _name "${_flag}")
        list(APPEND _names "${_name}")
    endforeach()
    list(APPEND _names NONKI_GRU_RECURRENT_SRAM NONKI_SPEC_ASYNC)
    # 旗は、定義する側のファイルのどれかに名前が出る。ファイルが無い（SANOTTS_DIR が違う）ときも「知らない」になる
    set(_text "")
    foreach(_file csrc/nonkitts.c csrc/nonkitts_int8.c csrc/nonkitts_stream.c csrc/nonkitts_stream.h csrc/nonkitts_internal.h csrc/mora_f0.h esp32/main/nonki_dualcore.c)
        if(EXISTS "${core_dir}/${_file}")
            file(READ "${core_dir}/${_file}" _part)
            string(APPEND _text "${_part}")
        endif()
    endforeach()
    set(_missing)
    foreach(_name IN LISTS _names)
        string(FIND "${_text}" "${_name}" _pos)
        if(_pos LESS 0)
            list(APPEND _missing "${_name}")
        endif()
    endforeach()
    set(${out_var} "${_missing}" PARENT_SCOPE)
endfunction()

# NONKI_SPEC_ASYNC を入れられない理由（空 = 入れられる）を out_var に返す。前提（nonkiTTS-dev の nonkitts_stream.c が組むときに見る）:
#   ・NONKI_G_EXCITE=1（励起の経路。スペクトル側 = 励起の出力が重なる対象）
#   ・NONKI_MEM_HEAD_PF が 0 か 8（hout の出力 o1539 がチャンク全体を持つ = 1 群。ほかの値は nonkitts_stream.c が型の検査で止める）
#   ・NONKI_PROFILE が無い（段別の計時の計数器は実行者を 1 本しか分けない）
# NONKI_EXC_Y_BIN_MAJOR は、StackChan のフラグに常に入っている。値は、firmware/CMakeLists.txt の foreach(_kv ...) が決めた cache 変数。
function(nk_stackchan_spec_async_blocker out_var)
    set(_why "")
    if(NOT NONKI_G_EXCITE)
        set(_why "NONKI_G_EXCITE=${NONKI_G_EXCITE}（励起の経路 = 1 が要る）")
    elseif(NOT (NONKI_MEM_HEAD_PF STREQUAL "8" OR NONKI_MEM_HEAD_PF STREQUAL "0"))
        set(_why "NONKI_MEM_HEAD_PF=${NONKI_MEM_HEAD_PF}（0 か 8 が要る。hout の出力がチャンク全体を持つ形）")
    elseif(NONKI_PROFILE)
        set(_why "NONKI_PROFILE=${NONKI_PROFILE}（段別の計時と併用できない）")
    endif()
    set(${out_var} "${_why}" PARENT_SCOPE)
endfunction()

# 旧い build ディレクトリのキャッシュに残った旧既定（v2-excite）を、新しい既定（v5）に移す。
# v2-excite の重み（data/sanotts/{female2,man2}-v2-excite-*）は 2026-12-03 にリポジトリから消した（使えない）。旧既定のまま残ったキャッシュは、
# 消えたパスを指して configure が止まる（model image is missing）ので、新しい既定に移して止まらないようにする。
# firmware/CMakeLists.txt が、NONKI_* の既定を決める前（project() の前）に nk_migrate_old_voice_defaults() を呼ぶ。
# その前に nk_carry_over_legacy_sano_cache()（このファイルの末尾）が、改名前の SANO_MODEL_BIN などを NK_* に引き継ぐので、
# 下の判定は、改名より前の build ディレクトリでも NK_MODEL_BIN で動く。
#
# ⚠️ フラグの名前は NONKI_*（nonkiTTS-dev への改名前は SAAN_*）。改名より前に作った build ディレクトリのキャッシュに残る SAAN_* は、
# ここでは読み替えない（キャッシュは NONKI_* が無いので下の判定に入らず、NONKI_* の既定 = v5 の 0 / 0 / 1.04f が入る）。理由:
#   ・移す先の v5 がもう既定で、旧既定の v2-excite の組（PHRASE=1 / TAIL=1 / S_V=1.0f）は、写したコアが PHRASE_RULE_SBV2 を実装しなくなった
#     （csrc/label_ids.c から消えた）ので、同じ声にはならない。引き継ぐ価値のある組ではない。
#   ・旧既定の v2-excite の blob のパス（NK_MODEL_BIN）が残っていれば、重みを消したので、configure は model image is missing で止まる
#     （黙って声が変わることはない）。
#   ・旧い名前が残っていること自体は nk_warn_legacy_saan_cache() が configure のたびに警告する（-D で選んだ値が既定に戻るのを見逃さないため）。
#
# なぜ要るか: NK_MODEL_BIN も NONKI_PHRASE_RULE_SBV2 / NONKI_TAIL_PAUSE / NONKI_S_V もキャッシュ変数なので、既存の build ディレクトリでは
# 前の configure の値が CMakeLists.txt の既定値より優先される。旧既定（v2-excite の blob のパスと PHRASE=1 / TAIL=1 / S_V=1.0f）は
# 互いに合っているので、声とフラグの照合（check_voice_flags.py）には掛からず、重みを消した今は、消えたパスを指して止まる。
#
# 移す条件: キャッシュの NK_MODEL_BIN が旧既定のパス（<firmware>/data/sanotts/female2-v2-excite-int8.bin。比べるだけで、読まない）と完全に同じで、
# PHRASE=1 / TAIL=1 / S_V=1.0f も旧既定と完全に同じ（旧既定そのものの組だけ。一部でも違えば、利用者が選んだ組として触らない）。
# v2-excite の重みは消したので使い続ける道は無く、-D で明示した値でも、旧既定そのものの組なら移す。
#
# 移したあとは、キャッシュが v5 の組（<firmware>/data/sanotts/v5/female2pf-v5-int8.bin と 0 / 0 / 1.04f）になる（DLS-247 から pf の声。それまでは
# female2-v5-int8.bin）。v5 は区画表も変わる（対象機種の区画表は firmware/partitions.csv または firmware/partitions_stackchan.csv）ので、書き込みは全体
# （idf.py -p <PORT> flash）にすること。
# 復号器の頭の幅（NONKI_DEC_HEAD。DLS-278 から既定 256）には触らない: 旧い build ディレクトリのキャッシュには、その時の既定 512 が残っている
# （NONKI_* は全部キャッシュ変数）ので、移し先も幅 512 の pf（data/sanotts/v5/）のままにして、configure の幅の照合（check_voice_flags.py）が通る組にする。
# 幅 256 の既定（NK_MODEL_BIN = artifacts/tts-r256/ の female2pf）は、キャッシュの無い新しい build ディレクトリにだけ効く。
# 試験は tools/test_voice_defaults_migration.py。

function(nk_migrate_old_voice_defaults firmware_dir)
    set(v2_model "${firmware_dir}/data/sanotts/female2-v2-excite-int8.bin")
    set(v5_model "${firmware_dir}/data/sanotts/v5/female2pf-v5-int8.bin")

    # 旧既定の組が、そっくりキャッシュに残っているときだけ対象。新しい build ディレクトリ（キャッシュが無い）や、
    # 一部でも違う組（利用者が選んだ組）は触らない。
    foreach(name NK_MODEL_BIN NONKI_PHRASE_RULE_SBV2 NONKI_TAIL_PAUSE NONKI_S_V)
        if(NOT DEFINED CACHE{${name}})
            return()
        endif()
    endforeach()
    if(NOT "$CACHE{NK_MODEL_BIN}" STREQUAL "${v2_model}"
       OR NOT "$CACHE{NONKI_PHRASE_RULE_SBV2}" STREQUAL "1"
       OR NOT "$CACHE{NONKI_TAIL_PAUSE}" STREQUAL "1"
       OR NOT "$CACHE{NONKI_S_V}" STREQUAL "1.0f")
        return()
    endif()

    message(WARNING
        "  古い build ディレクトリのキャッシュに、旧い既定（v2-excite）が残っていた。v2-excite の重みはリポジトリから消した（使えない）ので、\n"
        "  このままでは、消えたパスを指して configure が止まる。そこで新しい既定（v5）に移した。\n"
        "    今まで: NK_MODEL_BIN=${v2_model}\n"
        "            NONKI_PHRASE_RULE_SBV2=1 / NONKI_TAIL_PAUSE=1 / NONKI_S_V=1.0f\n"
        "    これから: NK_MODEL_BIN=${v5_model}\n"
        "              NONKI_PHRASE_RULE_SBV2=0 / NONKI_TAIL_PAUSE=0 / NONKI_S_V=1.04f\n"
        "  v5 は区画表も変わる（対象機種の区画表は firmware/partitions.csv または firmware/partitions_stackchan.csv）ので、書き込みは全体にすること: idf.py -p <PORT> flash")

    set(NK_MODEL_BIN "${v5_model}" CACHE FILEPATH "model パーティションに書く重み blob" FORCE)
    set(NONKI_PHRASE_RULE_SBV2 "0" CACHE STRING "sanoTTS-jp: NONKI_PHRASE_RULE_SBV2" FORCE)
    set(NONKI_TAIL_PAUSE "0" CACHE STRING "sanoTTS-jp: NONKI_TAIL_PAUSE" FORCE)
    set(NONKI_S_V "1.04f" CACHE STRING "sanoTTS-jp: NONKI_S_V" FORCE)
endfunction()

# 改名（SAAN_* → NONKI_*）より前の build ディレクトリのキャッシュや、旧い名前の -D を見つけたら警告する。
# SAAN_* はコア（nonkitts_core）も nonkiact2 ももう読まない。黙って無視されると、-D で選んだ値（arena の大きさ・声のフラグなど）が
# 気づかないうちに既定へ戻るので、キャッシュに SAAN_* が残っている間は configure のたびに警告する
# （NK_VOICE_FLAG_CHECK=OFF の警告と同じ考え方）。キャッシュは書き換えない。試験は tools/test_voice_defaults_migration.py。
function(nk_warn_legacy_saan_cache)
    get_cmake_property(cache_vars CACHE_VARIABLES)
    list(FILTER cache_vars INCLUDE REGEX "^SAAN_")
    if(NOT cache_vars)
        return()
    endif()
    list(SORT cache_vars)
    string(REPLACE ";" " " names "${cache_vars}")
    message(WARNING
        "  build ディレクトリのキャッシュに、旧い名前の変数が残っている: ${names}\n"
        "  フラグの名前は SAAN_* から NONKI_* に変わった（nonkiTTS-dev への改名）。旧い名前はコアも nonkiact2 も読まないので、無視される"
        "（-D で選んだ値は既定に戻っている）。同じ設定にするには、SAAN_ を NONKI_ に読み替えて -D し直す。\n"
        "  警告を消すには、旧い名前をキャッシュから消す（cmake -U 'SAAN_*' -B <build ディレクトリ> -S <firmware ディレクトリ>）か、build ディレクトリを作り直す。")
endfunction()

# 改名（SANO_MODEL_BIN / SANO_DICT_BIN / SANO_MODEL_RECORD_BIN → NK_*。DLS-243）より前の build ディレクトリのキャッシュや、
# 旧い名前の -D に残る値を、新しい名前に引き継ぐ。firmware/CMakeLists.txt が、NK_MODEL_BIN を見る前（nk_migrate_old_voice_defaults() の前）に呼ぶ。
# 試験は tools/test_voice_defaults_migration.py。
#
# なぜ要るか: 3 つとも、既存の build ディレクトリではキャッシュの値が CMakeLists.txt の既定値より優先される。man2 を選んだ build ディレクトリ
# （-DSANO_MODEL_BIN=<man2>）や、model を書かない指定（-DSANO_MODEL_BIN= の空）を、新しい名前だけを見て読み飛ばすと、黙って既定の female2 に戻り、
# 次の idf.py flash で声が変わる（DLS-211 の、キャッシュで黙って声が変わる事故と同じ種類）。SANO_MODEL_RECORD_BIN は、-D で明示したとき
# （空 = 声の記録を書かない、を含む）だけキャッシュに残る（明示が無ければ CMakeLists.txt が configure のたびに推定する）。
#
#   ・新しい名前（NK_*）がキャッシュにも -D にも無く、旧い名前（SANO_*）がキャッシュにあれば（値が空でも）、値を新しい名前のキャッシュに写す。
#     型も旧い名前と同じ扱い（今回の configure で -D された旧い名前は、UNINITIALIZED のまま写す）。
#   ・新しい名前が明示されて（キャッシュに）あれば、新しい名前が勝つ。何も写さない。
#   ・写したら WARNING で知らせる。次の configure からは新しい名前がキャッシュにあるので、警告は写した回の 1 回だけ。
#   ・旧い名前のキャッシュは書き換えない（残るが、もう読まない。cmake -U 'SANO_*' で消せる）。
function(nk_carry_over_legacy_sano_cache)
    set(doc_MODEL_BIN "model パーティションに書く重み blob")
    set(doc_DICT_BIN "dict パーティションに書く辞書 blob")
    set(doc_MODEL_RECORD_BIN "model の末尾に書く声の記録（空 = 書かない）")
    set(old_names "")
    set(carried "")
    foreach(suffix MODEL_BIN DICT_BIN MODEL_RECORD_BIN)
        set(old "SANO_${suffix}")
        set(new "NK_${suffix}")
        if(NOT DEFINED CACHE{${old}} OR DEFINED CACHE{${new}})
            continue()
        endif()
        get_property(old_type CACHE ${old} PROPERTY TYPE)
        set(value "$CACHE{${old}}")
        set(${new} "${value}" CACHE FILEPATH "${doc_${suffix}}")
        if(old_type STREQUAL "UNINITIALIZED")
            set_property(CACHE ${new} PROPERTY TYPE UNINITIALIZED)
        endif()
        if(value STREQUAL "")
            set(shown "（空）")
        else()
            set(shown "${value}")
        endif()
        string(APPEND old_names " ${old}")
        string(APPEND carried "    ${new}=${shown}\n")
    endforeach()
    if(carried STREQUAL "")
        return()
    endif()
    message(WARNING
        "  build ディレクトリのキャッシュ（か -D）に、改名前の変数が残っていた:${old_names}\n"
        "  声の blob・辞書・声の記録を指す変数の名前は SANO_* から NK_* に変わった（DLS-243）。旧い名前はもう読まない。"
        "声が変わらないよう、今回は値を新しい名前のキャッシュに引き継いだ:\n"
        "${carried}"
        "  以後は新しい名前を使う（例: idf.py -DNK_MODEL_BIN=<絶対パス> build。空にすれば model を書かない）。"
        "新しい名前がキャッシュにあれば、旧い名前の値は使われない。この警告は引き継いだ回だけ出る。\n"
        "  旧い名前をキャッシュから消すには、cmake -U 'SANO_*' -B <build ディレクトリ> -S <firmware ディレクトリ>。")
endfunction()

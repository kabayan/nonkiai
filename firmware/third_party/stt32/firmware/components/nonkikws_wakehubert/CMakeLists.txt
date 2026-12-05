# 17-intent recognition core (DLS-242/243): wakehubert int8 + 10 classifiers.
# Weights: generated/weights_partition_wkh3.bin (WKH3 image: 512-byte header with the quantization shifts and intent names + blob; DLS-1106, DLS-1117, DLS-1119)
#   -DNONKIKWS_WAKEHUBERT_GENERATED_DIR=<dir>   location of the embedded image (default: ./generated)
#   -DNONKIKWS_WAKEHUBERT_EMBED_WEIGHTS=OFF     do not link the blob; the app must pass cfg->weights_partition
if(CMAKE_BUILD_EARLY_EXPANSION)
    idf_component_register(REQUIRES esp_partition heap log freertos esp_timer)
    return()
endif()

if(NOT DEFINED NONKIKWS_WAKEHUBERT_GENERATED_DIR)
    set(NONKIKWS_WAKEHUBERT_GENERATED_DIR "${CMAKE_CURRENT_LIST_DIR}/generated")
endif()
if(NOT DEFINED NONKIKWS_WAKEHUBERT_EMBED_WEIGHTS)
    set(NONKIKWS_WAKEHUBERT_EMBED_WEIGHTS ON)
endif()
set(srcs "wakehubert.cpp" "nonkikws_backend_wakehubert.cpp" "dot_s8_s3.S")
if(NONKIKWS_WAKEHUBERT_EMBED_WEIGHTS)
    set(WEIGHTS_IMAGE "${NONKIKWS_WAKEHUBERT_GENERATED_DIR}/weights_partition_wkh3.bin")
    if(NOT EXISTS "${WEIGHTS_IMAGE}")
        message(FATAL_ERROR "nonkikws_wakehubert: ${WEIGHTS_IMAGE} is missing (only WKH3 images are accepted; WKH2 is retired). Run tools/regen_wakehubert_weights.py, which writes weights_partition_wkh3.bin.")
    endif()
    configure_file(${CMAKE_CURRENT_LIST_DIR}/weights.S.in ${CMAKE_CURRENT_BINARY_DIR}/weights.S @ONLY)
    list(APPEND srcs "${CMAKE_CURRENT_BINARY_DIR}/weights.S")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WEIGHTS_IMAGE}")
    # weights.S only .incbin's the image, so the compiler does not know the dependency:
    # rebuild the object when weights_partition_wkh3.bin changes.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/weights.S" PROPERTIES OBJECT_DEPENDS "${WEIGHTS_IMAGE}")
endif()

# nonkikws_backend.h / nonkikws.h are in the nonkikws component; reached by path so the two components
# do not require each other.
# The FFT / int16-FIR corrections use esp-dsp (a managed component; only linked in when selected).
idf_component_register(SRCS ${srcs}
    INCLUDE_DIRS "include" "../nonkikws" "../nonkikws/include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES esp_partition heap log freertos esp_timer)
if(CONFIG_NONKIKWS_WAKEHUBERT_EQ_IMPL_FFT OR CONFIG_NONKIKWS_WAKEHUBERT_EQ_IMPL_S16)
    # not in REQUIRES (the early-expansion list is fixed): link the managed component by name
    idf_component_get_property(wh_dsp_lib espressif__esp-dsp COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${wh_dsp_lib})
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -fno-fast-math -ffp-contract=off -Wno-misleading-indentation)
if(NONKIKWS_WAKEHUBERT_EMBED_WEIGHTS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE NONKIKWS_WH_EMBED_WEIGHTS=1)
endif()

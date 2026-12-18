# DTMF-style number link (DLS-1148): 9 digits + check digit + '#' in 8800 samples at 16 kHz, encoder and a streaming
# receiver. No ESP-IDF dependency (plain C++ behind a C API), so the host g++ compiles it too (tests/unit/test_dtmf_link.cpp).
idf_component_register(
    SRCS "dtmf_link.cpp"
    INCLUDE_DIRS "include"
)

# nonkikws_talk (DLS-1166): the management of a chat between terminals that talk to each other with dtmf_link numbers.
#   talk_core.c       the core: script pack check, 9-digit number, choice of the line and of the next speaker, timing. No ESP-IDF dependency
#                     (tests/unit/test_nonkikws_talk.cpp and tools/talk_sim build it with the host gcc).
#   nonkikws_talk.c   the ESP-IDF glue: a task that feeds the core, nonkikws_listen_start / stop, nonkikws_quiet_ms, dtmf_encode.
# Compiled for every board (it has no hardware of its own); an app that does not call nonkikws_talk_start() does not link it.
idf_component_register(
    SRCS "talk_core.c" "nonkikws_talk.c"
    INCLUDE_DIRS "include"
    REQUIRES nonkikws
    PRIV_REQUIRES dtmf_link esp_timer esp_hw_support heap
)

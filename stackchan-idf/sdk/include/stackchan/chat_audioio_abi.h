#pragma once
#include <stdint.h>
#define SC_CHAT_OPENAI_EVENT 429u
enum sc_chat_action {
    SC_CHAT_IGNORE,
    SC_CHAT_CONFIGURE,
    SC_CHAT_READY,
    SC_CHAT_LISTEN,
    SC_CHAT_SPEAK,
    SC_CHAT_PCM,
    SC_CHAT_TEXT,
    SC_CHAT_TEXT_FINAL,
    SC_CHAT_CALL,
    SC_CHAT_FAILED
};
struct sc_chat_event {
    uint32_t kind, length;
};

#define SC_CHAT_OPENAI_ENCODE 430u
enum sc_chat_encode_kind { SC_CHAT_CONFIG, SC_CHAT_MIC, SC_CHAT_TOOL };
struct sc_chat_encode {
    uint32_t kind, first, second, sequence, written;
};

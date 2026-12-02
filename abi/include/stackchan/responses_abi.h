#pragma once
#include <stdint.h>

#define SC_TEXT_PREPARE 460u
#define SC_TEXT_RECEIVE 461u
#define SC_TEXT_FINISH 462u
#define SC_MODEL_ENCODE 474u
#define SC_MODEL_DECODE 475u
#define SC_CHAT_RECEIVE 476u
struct sc_chat_reply {
    uint32_t id_bytes, text_bytes;
    char id[128], text[12288];
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_MODEL_LITERAL,
    SC_MODEL_QUOTED,
    SC_MODEL_JSON,
    SC_MODEL_BASE64,
    SC_MODEL_FUNCTION_CALL,
    SC_MODEL_FUNCTION_OUTPUT,
    SC_MODEL_TOOL,
    SC_MODEL_JSON_SEQUENCE,
    SC_MODEL_UINT64,
    SC_MODEL_USER_TEXT,
    SC_MODEL_ASSISTANT_TEXT
};
struct sc_model_chunk { uint32_t kind, size; };
enum { SC_TEXT_HISTORY_BYTES = 49152, SC_TEXT_EVENT_BYTES = 32768, SC_TEXT_PACKET_BYTES = 102400 };
// Six consecutive UTF-8 fields follow the header: model, endpoint, instructions, input, history and terminal
// event. PREPARE returns a request body. FINISH returns updated history and answer, including history after a
// failed turn.
struct sc_text_parts {
    uint32_t sizes[6];
    int32_t status;
};

#pragma once
#include <stdint.h>

enum { SC_TEXT_PREPARE = 460, SC_TEXT_RECEIVE, SC_TEXT_FINISH };
enum { SC_TEXT_HISTORY_BYTES = 49152, SC_TEXT_EVENT_BYTES = 32768, SC_TEXT_PACKET_BYTES = 102400 };
// Six consecutive UTF-8 fields follow the header: model, endpoint, instructions, input, history and terminal
// event. PREPARE returns a request body. FINISH returns updated history and answer, including history after a
// failed turn.
struct sc_text_parts {
    uint32_t sizes[6];
    int32_t status;
};

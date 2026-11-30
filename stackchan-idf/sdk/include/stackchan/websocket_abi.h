#pragma once
#include <stdint.h>

#define SC_WS_OPEN 420u
#define SC_WS_SNAPSHOT 421u
#define SC_WS_CLOSE 422u
#define SC_WS_URL_LIMIT 256u
#define SC_WS_TEXT_LIMIT 1024u
struct sc_ws_snapshot {
    uint32_t connection, revision, connected, length;
    char text[SC_WS_TEXT_LIMIT];
};

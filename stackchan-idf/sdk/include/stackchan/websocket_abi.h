#pragma once
#include <stdint.h>

#define SC_WS_OPEN 420u
#define SC_WS_SNAPSHOT 421u
#define SC_WS_CLOSE 422u
#define SC_WS_OPEN_MESSAGES 423u
#define SC_WS_READ_MESSAGE 424u
#define SC_WS_SEND_TEXT 425u
#define SC_WS_URL_LIMIT 256u
#define SC_WS_TEXT_LIMIT 1024u
#define SC_WS_MESSAGE_LIMIT 32768u
struct sc_ws_message {
    uint32_t connection, revision, connected, length;
};
struct sc_ws_snapshot {
    uint32_t connection, revision, connected, length;
    char text[SC_WS_TEXT_LIMIT];
};

#define SC_WS_WORKER_OPEN 426u
#define SC_WS_WORKER_NEXT 427u
#define SC_WS_SEND_BINARY 428u
#define SC_WS_WORKER_HEADER_LIMIT 2048u
#ifdef __cplusplus
enum sc_ws_event_kind : uint8_t {
#else
enum sc_ws_event_kind {
#endif
    SC_WS_IDLE,
    SC_WS_CONNECTED,
    SC_WS_TEXT,
    SC_WS_BINARY,
    SC_WS_CLOSED,
    SC_WS_FAILED,
    SC_WS_PCM,
    SC_WS_AUDIO_METADATA
};
struct sc_ws_worker_open {
    uint32_t url_size, headers_size;
};
struct sc_ws_worker_event {
    uint32_t kind, length;
};

#define SC_WS_OPENAI_PCM 0x80000000u
#define SC_WS_DEEPGRAM_PCM 0x40000000u

#define SC_WS_GEMINI_PCM 0x10000000u
#define SC_WS_HUME_PCM 0x20000000u
#define SC_WS_ELEVEN_PCM 0x30000000u
#define SC_WS_XIAOZHI_V1 0x50000000u
#define SC_WS_XIAOZHI_HEADER_LIMIT 4608u
#define SC_WS_CODEC_MASK 0xf0000000u

#define SC_WS_CONNECTION_CALL 550u
#define SC_WS_CONNECTION_LIMIT 2u

/* Followed by the selected worker operation's original packet. OPEN takes
   id=0 and returns a new id in place on success. */
struct sc_ws_connection_call {
    uint32_t id, operation;
};

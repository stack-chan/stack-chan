#pragma once
#include <stdint.h>
enum {
    SC_PEER_ID = 190,
    SC_PEER_OPEN,
    SC_PEER_DISCOVER,
    SC_PEER_SEND,
    SC_PEER_BROADCAST,
    SC_PEER_NEXT,
    SC_PEER_CLOSE
};
enum {
    SC_PEER_RESULT_OK,
    SC_PEER_NOT_SUPPORTED,
    SC_PEER_INVALID,
    SC_PEER_UNAVAILABLE,
    SC_PEER_TOO_LARGE,
    SC_PEER_TIMEOUT,
    SC_PEER_CLOSED,
    SC_PEER_TRANSPORT
};
enum { SC_PEER_READY = 0x2000000 };
struct sc_peer_info {
    char id[13], name[33];
    uint8_t secure, reserved;
};
struct sc_peer_open {
    char service[65], name[33], key[65];
    uint8_t transport;
};
struct sc_peer_list {
    uint32_t timeout_ms, count;
    struct sc_peer_info peers[19];
};
struct sc_peer_message {
    struct sc_peer_info peer;
    char type[65], message_id[9], payload[2049];
    uint8_t attempts;
};

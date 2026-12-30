#pragma once
#include <stdint.h>

// Optional read of mean absolute PCM16 amplitude. Muted and inactive input reads zero.
#define SC_LIVE_INPUT_LEVEL 496u

#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_LIVE_STATUS = 450,
    SC_LIVE_OPEN = 451,
    SC_LIVE_MUTE = 452,
    SC_LIVE_CLOSE = 453,
    SC_LIVE_OPEN_SUBSCRIBED = 454,
    SC_LIVE_NEXT_EVENT = 455,
    SC_LIVE_CONFIGURED = 457,
    SC_LIVE_OPEN_ROUTED = 458,
    SC_LIVE_DELEGATE = 459,
    SC_LIVE_OPEN_PEER = 490,
    SC_LIVE_OFFER = 491,
    SC_LIVE_ANSWER = 492,
    SC_LIVE_RECEIVE = 493,
    SC_LIVE_SEND = 494,
    SC_LIVE_READY = 495,
    SC_LIVE_IDLE = 0,
    SC_LIVE_CONNECTING,
    SC_LIVE_CONNECTED,
    SC_LIVE_CLOSING,
    SC_LIVE_CONFIGURATION,
    SC_LIVE_FAILED,
};
struct sc_live_status {
    uint32_t state, reference_level, muted, pending_mute;
};
struct sc_live_options {
    char model[64], backend_model[64], voice[32], instructions[512];
    uint32_t volume_percent;
};
struct sc_live_field {
    char path[96], match_key[16], match_value[32], second_key[16], second_value[32], result_key[24];
};
struct sc_live_subscription {
    char triggers[2048];
    char types[4][48];
    struct sc_live_field fields[12];
};
struct sc_live_subscribed_options {
    struct sc_live_options session;
    struct sc_live_subscription subscription;
};
// Raw OpenAI channel like mode 1, but reserve audio only when consuming the SDP answer.
// Finish any local SFX before submitting SC_LIVE_ANSWER.
#define SC_LIVE_RAW_PRECONNECT 3u
struct sc_live_peer_options {
    struct sc_live_subscription subscription;
    uint32_t raw_channel;
};
struct sc_live_offer {
    char sdp[16385];
    uint32_t bytes;
};
struct sc_live_answer {
    char sdp[16385], session_id[257];
};
struct sc_live_message {
    char text[4097];
};
struct sc_live_route_options {
    struct sc_live_options session;
    uint32_t delegation, budget_ms, budget_bytes;
    char api_key[512];
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_DELEGATE_NONE = 0,
    SC_DELEGATE_HOSTED = 1,
    SC_DELEGATE_CLIENT = 2
};
struct sc_live_fragment {
    uint32_t serial;
    uint16_t offset, bytes;
    uint8_t assistant, reserved[3];
};
struct sc_live_delegation_input {
    uint32_t job, count, bytes;
    struct sc_live_fragment fragments[128];
    char text[8192 * 3];
};
struct sc_live_delegation_reply {
    uint32_t job, bytes;
    char text[4096 * 3];
};
struct sc_live_delegation_context {
    uint32_t format, job, bytes;
    char json[65536];
};
#define SC_LIVE_RESPONSES_INPUT 0u
#define SC_LIVE_CHAT_MESSAGES 1u
struct sc_live_event {
    uint16_t present, bytes;
    uint32_t reserved;
    struct sc_live_scalar {
        uint16_t kind, offset, length, utf16_units;
        uint32_t fingerprint, reserved;
        double number;
    } values[12];
    char text[3072];
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_LIVE_MISSING,
    SC_LIVE_NULL,
    SC_LIVE_BOOLEAN,
    SC_LIVE_NUMBER,
    SC_LIVE_STRING
};

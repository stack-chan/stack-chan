#pragma once
#include <stdint.h>
#define SC_CHAT_OPENAI_EVENT 429u
#ifdef __cplusplus
enum sc_chat_action : uint8_t {
#else
enum sc_chat_action {
#endif

    SC_CHAT_IGNORE,
    SC_CHAT_CONFIGURE,
    SC_CHAT_READY,
    SC_CHAT_LISTEN,
    SC_CHAT_SPEAK,
    SC_CHAT_PCM,
    SC_CHAT_TEXT,
    SC_CHAT_TEXT_FINAL,
    SC_CHAT_CALL,
    SC_CHAT_FAILED,
    SC_CHAT_CALL_LIST,
    SC_CHAT_BATCH,
    SC_CHAT_REPLY
};
struct sc_chat_event {
    uint32_t kind, length;
};

#define SC_CHAT_OPENAI_ENCODE 430u
#define SC_CHAT_NO_TOOLS 0x10000u
#define SC_CHAT_TOOL_FAILED 0x20000u
#ifdef __cplusplus
enum sc_chat_encode_kind : uint8_t {
#else
enum sc_chat_encode_kind {
#endif
    SC_CHAT_CONFIG,
    SC_CHAT_MIC,
    SC_CHAT_TOOL,
    SC_DEEPGRAM_CONFIG,
    SC_DEEPGRAM_MIC,
    SC_DEEPGRAM_EMOTION,
    SC_DEEPGRAM_TONE,
    SC_GEMINI_CONFIG,
    SC_GEMINI_MIC,
    SC_GEMINI_MIC_OLD,
    SC_GEMINI_TOOL,
    SC_HUME_CONFIG,
    SC_HUME_MIC,
    SC_HUME_TOOL,
    SC_ELEVEN_MIC,
    SC_ELEVEN_TOOL,
    SC_HUME_CREATE,
    SC_ELEVEN_CREATE
};
struct sc_chat_encode {
    uint32_t kind, first, second, sequence, written;
};

#define SC_CHAT_DEEPGRAM_PARSE 0x100u

#define SC_CHAT_GEMINI_PARSE 0x101u

#define SC_CHAT_HUME_PARSE 0x102u
#define SC_CHAT_ELEVEN_PARSE 0x103u

#define SC_CHAT_HUME_FIND 0x104u
#define SC_CHAT_ELEVEN_FIND 0x105u
#define SC_CHAT_HUME_ID 0x106u
#define SC_CHAT_ELEVEN_ID 0x107u

#define SC_CHAT_STRIPPED_AUDIO 0x10000u

#define SC_CHAT_PCM_LEVEL 435u
#define SC_CHAT_UI 434u
enum sc_chat_ui_state
#ifdef __cplusplus
    : uint8_t
#endif
{
    SC_CHAT_UI_FAILED,
    SC_CHAT_UI_DISCONNECTED,
    SC_CHAT_UI_DISCONNECTING,
    SC_CHAT_UI_CONNECTING,
    SC_CHAT_UI_CONNECTED,
    SC_CHAT_UI_SPEAKING,
    SC_CHAT_UI_LISTENING,
    SC_CHAT_UI_WAITING
};
struct sc_chat_ui {
    uint32_t state, input_level;
};

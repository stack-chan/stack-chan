import json


def websocket_settings(chat):
    if not isinstance(chat, dict):
        raise ValueError("websocket requires chat settings")
    defaults = {
        "openAIRealtime": ("openAI", "gpt-realtime-mini", "marin"),
        "googleGeminiLive": ("gemini", "gemini-2.5-flash-native-audio-preview-12-2025", "aoede"),
        "deepgramAgent": ("deepgram", "claude-3-5-haiku-latest", "aura-2-arcas-en"),
        "humeAIEVI": ("hume", "claude-haiku-4-5-20251001", ""),
        "elevenLabsAgent": ("elevenLabs", "claude-haiku-4-5", ""),
    }
    service = chat.get("specifier", chat.get("type"))
    if not isinstance(service, str) or service not in defaults:
        raise ValueError("unknown WebSocket chat service")
    name, model, voice = defaults[service]
    key = chat.get("apiKey")
    if not isinstance(key, str) or not key or any(not 33 <= ord(c) <= 126 for c in key):
        raise ValueError("websocket requires a printable API key")
    fields = {
        "key": key,
        "model": chat.get("modelID", model),
        "voice": chat.get("voiceID", voice),
        "provider": chat.get(
            "endpoint", chat.get("providerID", "anthropic" if name == "deepgram" else "ANTHROPIC")
        ),
        "id": chat.get("configID" if name == "hume" else "agentID", ""),
    }
    for field, value in fields.items():
        if (
            not isinstance(value, str)
            or len(value.encode()) > (1536 if field == "key" else 192)
            or any(ord(c) < 32 for c in value)
        ):
            raise ValueError(f"invalid WebSocket {field}")
    return (
        f"#define STACKCHAN_CHAT_SERVICE chat_audioio::Service::{name}\n"
        + "namespace chat_settings {\n"
        + "".join(
            f"inline constexpr char {field}[] = {json.dumps(value, ensure_ascii=False)};\n"
            for field, value in fields.items()
        )
        + "}\n"
    )

"""Build a voice path MOD from a voicePathCheck settings object."""

import argparse
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.parse import urlsplit

from websocket_settings import websocket_settings

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    settings = json.loads(args.config.read_text(encoding="utf8"))
    settings = settings.get("config", settings).get("voicePathCheck", settings)
    route = settings.get("route")
    origin = settings.get("origin", "").rstrip("/")
    url = urlsplit(origin)
    if route == "lan" and (
        url.scheme != "https"
        or not url.hostname
        or url.path
        or url.query
        or url.fragment
        or url.username is not None
        or url.password is not None
        or len(origin) > 360
        or any(ord(c) < 33 or ord(c) > 126 or c in '\\"' for c in origin)
    ):
        parser.error("expected an HTTPS origin")
    extra = ""
    if route == "lan":
        source = "mod.cpp"
        defines = {"STACKCHAN_PCM_ORIGIN": origin}
    elif route == "cascade":
        source = "direct.cpp"
        speech = settings.get("speech", {})
        llm = settings.get("llm", {})
        if not speech.get("apiKey") or not llm.get("apiKey") or not llm.get("model"):
            parser.error("cascade requires speech.apiKey, llm.apiKey and llm.model")
        if llm.get("kind") == "chat" and not llm.get("endpoint"):
            parser.error("Chat Completions requires llm.endpoint")
        defines = {
            "STACKCHAN_PATH_SPEECH_KEY": speech["apiKey"],
            "STACKCHAN_PATH_LLM_KEY": llm["apiKey"],
            "STACKCHAN_PATH_MODEL": llm["model"],
            "STACKCHAN_PATH_VOICE": speech.get("voice", "alloy"),
            "STACKCHAN_PATH_STT_URL": speech.get(
                "sttEndpoint", "https://api.openai.com/v1/audio/transcriptions"
            ),
            "STACKCHAN_PATH_TTS_URL": speech.get(
                "ttsEndpoint", "https://api.openai.com/v1/audio/speech"
            ),
            "STACKCHAN_PATH_MODEL_URL": llm.get("endpoint", "https://api.openai.com/v1/responses"),
        }
        for name, value in defines.items():
            if not isinstance(value, str) or not value or any(ord(c) < 32 for c in value):
                parser.error(f"invalid value for {name}")
            if name.endswith("_URL"):
                end = urlsplit(value)
                if (
                    end.scheme != "https"
                    or not end.hostname
                    or end.username
                    or end.password
                    or end.fragment
                ):
                    parser.error(
                        "provider endpoints must use HTTPS and contain no authority credentials"
                    )
        if llm.get("kind") == "chat":
            defines["STACKCHAN_PATH_CHAT"] = 1
    elif route == "webrtc":
        source = "webrtc.cpp"
        live = settings.get("live", {})
        delegation = settings.get("delegation", "none")
        if delegation not in ("none", "hosted", "client"):
            parser.error("unsupported WebRTC delegation")
        model = settings.get("llm", {}).get("model", "")
        if delegation == "hosted" and not model:
            parser.error("hosted delegation requires llm.model")
        defines = {
            "STACKCHAN_PATH_LIVE_KEY": live.get("apiKey", ""),
            "STACKCHAN_PATH_LIVE_MODEL": live.get("model", ""),
            "STACKCHAN_PATH_VOICE": live.get("voice", "marin"),
            "STACKCHAN_PATH_BACKEND": model if delegation == "hosted" else "",
            "STACKCHAN_PATH_DELEGATION": ("none", "hosted", "client").index(delegation),
        }
        for name, capacity in (
            ("STACKCHAN_PATH_LIVE_KEY", 512),
            ("STACKCHAN_PATH_LIVE_MODEL", 64),
            ("STACKCHAN_PATH_VOICE", 32),
            ("STACKCHAN_PATH_BACKEND", 64),
        ):
            value = defines[name]
            if (
                not isinstance(value, str)
                or (not value and name != "STACKCHAN_PATH_BACKEND")
                or len(value.encode()) >= capacity
                or any(ord(c) < 32 for c in value)
            ):
                parser.error(f"invalid WebRTC setting {name}")
        if delegation == "client":
            llm = settings.get("llm", {})
            key = llm.get("apiKey")
            if not isinstance(key, str) or not key or not isinstance(model, str) or not model:
                parser.error("client delegation requires llm.model and llm.apiKey")
            chat = llm.get("kind") == "chat"
            endpoint = llm.get("endpoint", "" if chat else "https://api.openai.com/v1/responses")
            url = urlsplit(endpoint)
            if (
                url.scheme != "https"
                or not url.hostname
                or url.username
                or url.password
                or url.fragment
            ):
                parser.error("invalid client delegation HTTPS endpoint")
            defines.update(
                STACKCHAN_PATH_MODEL=model,
                STACKCHAN_PATH_LLM_KEY=key,
                STACKCHAN_PATH_MODEL_URL=endpoint,
                STACKCHAN_PATH_CLIENT=1,
            )
            if chat:
                defines["STACKCHAN_PATH_CHAT"] = 1
    elif route == "websocket":
        source = "websocket/mod.cpp"
        try:
            extra = websocket_settings(settings.get("chat"))
        except ValueError as exc:
            parser.error(str(exc))
        defines = {}
    elif route == "xiaozhi":
        source = route + "/mod.cpp"
        config = settings.get("xiaozhi", {})
        if not isinstance(config, dict):
            parser.error("expected a route settings object")
        compact = json.dumps(config, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
        extra = (
            "namespace voice_path { inline constexpr char routeConfig[] = "
            + json.dumps(compact)
            + "; }\n"
        )
        defines = {}
    else:
        parser.error("expected route lan, cascade, webrtc, websocket or xiaozhi")
    limit = settings.get("maxMs", 90000)
    if type(limit) not in (int, float) or not math.isfinite(limit):
        limit = 90000
    volume = settings.get("volume", 0.25)
    if type(volume) not in (int, float) or not 0 <= volume <= 1:
        parser.error("volume must be a number between zero and one")
    with tempfile.TemporaryDirectory() as temp:
        unit = Path(temp) / "voice_path.cpp"
        unit.write_text(
            f"#define STACKCHAN_PATH_MAX_MS {int(max(1000, min(limit, 300000)))}\n"
            f"#define STACKCHAN_PATH_VOLUME {volume!r}\n"
            + "".join(f"#define {name} {json.dumps(value)}\n" for name, value in defines.items())
            + extra
            + f"#include {json.dumps((HERE / source).as_posix())}\n",
            encoding="utf8",
        )
        subprocess.run(
            [
                sys.executable,
                HERE.parents[2] / "ports/esp_idf/tools/mod.py",
                "build",
                unit,
                "-o",
                args.output,
            ],
            check=True,
        )


if __name__ == "__main__":
    main()

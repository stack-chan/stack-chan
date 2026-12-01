"""Build five WebSocket voice-path MODs and run their real wasm3 guests against a local host."""

import json
import subprocess
import sys
import tempfile
from pathlib import Path

services = ["openAIRealtime", "googleGeminiLive", "deepgramAgent", "humeAIEVI", "elevenLabsAgent"]
directory = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as temporary:
    scratch = Path(temporary)
    for service in services:
        chat = {"type": service, "apiKey": "test-local-only"}
        if service == "humeAIEVI":
            chat["configID"] = "local-id"
        if service == "elevenLabsAgent":
            chat["agentID"] = "local-id"
        config = scratch / "settings.json"
        config.write_text(json.dumps({"route": "websocket", "chat": chat}), encoding="utf8")
        package = scratch / f"{service}.scmod"
        subprocess.run(
            [sys.executable, directory.parent / "build.py", config, "-o", package], check=True
        )
        subprocess.run([sys.argv[1], "--voice-path", package, service], check=True, timeout=30)
        if "configID" in chat or "agentID" in chat:
            chat.pop("configID" if "configID" in chat else "agentID")
            config.write_text(json.dumps({"route": "websocket", "chat": chat}), encoding="utf8")
            subprocess.run(
                [sys.executable, directory.parent / "build.py", config, "-o", package], check=True
            )
            subprocess.run(
                [sys.argv[1], "--voice-path", package, service + ":managed"], check=True, timeout=30
            )

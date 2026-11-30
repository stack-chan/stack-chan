"""Run the C++ port's device-independent contracts with a native C++17 compiler."""

import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENTS = ROOT / "components"
FLAGS = ["-std=c++17", "-pthread", "-Wall", "-Wextra", "-Werror", "-fno-exceptions", "-fno-rtti"]
INCLUDES = [f"-I{path}" for path in sorted(COMPONENTS.glob("*/include"))]
VOICE = COMPONENTS / "voice/voice.cpp"
CASES = {
    "neck-targets": ["../core/motion/neck_trajectory.cpp", "../core/motion/tests/targets.cpp"],
    "sht3x": ["packages/unit_temperature/test.cpp"],
    "rfid-type2": ["packages/rfid/protocol_test.cpp"],
    "unitv2-gaze": ["-Isdk/include", "packages/face_tracker/tracking_test.cpp"],
    "camera-pixels": ["packages/camera_check/pixels_test.cpp"],
    "input-gestures": ["packages/input_check/gestures_test.cpp"],
    "scservo-calibration-example": [
        "-Wno-attributes",
        "-Wno-missing-field-initializers",
        "-Isdk/include",
        "packages/calibration/test.cpp",
        "packages/calibration/mod.cpp",
        "components/robot_io/servo_drivers.cpp",
        "../core/motion/neck_trajectory.cpp",
    ],
    "http-server-listeners": [
        "-Wno-attributes",
        "-Wno-missing-field-initializers",
        "-Isdk/include",
        "-Itests/http_server/ports",
        "tests/http_server/service.cpp",
        "main/stackchan_mod_server.cpp",
    ],
    "http-server-mailbox": ["tests/server_mailbox.cpp"],
    "websocket-messages": ["tests/websocket_messages.cpp"],
    "websocket-worker-fifo": ["tests/websocket_fifo.cpp"],
    "external-servos": [
        "components/robot_io/servo_packets.cpp",
        "components/robot_io/servo_drivers.cpp",
        "components/robot_io/tests/external.cpp",
        "../core/motion/neck_trajectory.cpp",
    ],
    "robot-geometry": ["components/robot_io/tests/conversions.cpp"],
    "base-servo-calibration": [
        "-Isdk/include",
        "-Icomponents/robot_io/tests/nvs_stub",
        "components/robot_io/base_servo_settings.cpp",
        "components/robot_io/base_servo_nvs.cpp",
        "components/robot_io/tests/calibration.cpp",
    ],
    "mod-lifecycle": ["components/mod_host/tests/lifecycle.cpp"],
    "render-during-mod": ["components/mod_host/tests/render_during_mod.cpp"],
    "pcm-streaming": ["components/voice/tests/playback.cpp"],
    "voice": [VOICE, "components/voice/tests/voice.cpp"],
    "minimal-voice": [VOICE, "mods/minimal_voice/workflow.cpp", "mods/minimal_voice/test.cpp"],
    "voice-echo": [VOICE, "mods/voice_echo/mod.cpp", "mods/voice_echo/test.cpp"],
}

with tempfile.TemporaryDirectory() as work:
    for name, sources in CASES.items():
        exe = Path(work) / (name + ".exe")
        print(f"Testing {name}", flush=True)
        compiler = shlex.split(os.environ.get("CXX", "g++"))
        subprocess.run([*compiler, *FLAGS, *INCLUDES, *sources, "-o", exe], cwd=ROOT, check=True)
        subprocess.run([exe], check=True, timeout=30)
subprocess.run([sys.executable, COMPONENTS / "expression/tests/verify.py"], check=True)
subprocess.run([sys.executable, COMPONENTS / "expression/tests/verify_balloon.py"], check=True)

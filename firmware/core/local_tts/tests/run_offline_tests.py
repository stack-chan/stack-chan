#!/usr/bin/env python3
"""Run offline worker/renderer/channel and SD catalog checks without model downloads."""
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CORE = HERE.parent
FIRMWARE = CORE.parent.parent
PORT = FIRMWARE / "ports/esp_idf"


def run(*command, cwd=CORE):
    subprocess.run(command, cwd=cwd, check=True)


def main():
    run(sys.executable, "-B", "-m", "unittest", "test_model_pack.py", cwd=CORE / "model_pack")
    run(sys.executable, "-B", "-m", "unittest", "test_playback_budget.py", cwd=HERE)
    with tempfile.TemporaryDirectory(prefix="stackchan-local-tts-tests-") as temporary:
        work = Path(temporary)
        private = work / "model-enabled-release"
        (private / "stackchan-local-tts-notices").mkdir(parents=True)
        archive = work / "must-not-exist.zip"
        guarded = subprocess.run(
            [sys.executable, str(PORT / "tools/firmware.py"), "package", "--build-dir", str(private),
             "--default-mod", str(work / "no-mod"), "-o", str(archive)], capture_output=True, text=True)
        assert guarded.returncode and "public release format cannot yet carry its full license notices" in guarded.stderr
        assert not archive.exists()
        source = work / "source"
        run("g++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-DSTACKCHAN_LOCAL_TTS_EXTERNAL_MODELS", "-I", str(CORE),
            "-I", str(PORT / "components/voice/include"),
            "local_tts_stream.cpp", "local_tts_models.cpp", "tests/local_tts_source_test.cpp",
            "-o", str(source))
        run(str(source))
        channels = work / "channels"
        run("g++", "-std=c++20", "-pthread", "-Wno-attributes",
            "-I", str(PORT / "components/mod_host/include"),
            "-I", str(PORT / "components/voice/include"),
            "-I", str(PORT / "components/expression/include"),
            "-I", str(PORT / "components/robot_io/include"),
            "-I", str(PORT / "components/speech/include"),
            "-I", str(FIRMWARE / "abi/include"), "-I", str(FIRMWARE / "core/include"),
            str(FIRMWARE / "runtime/audio_channels.cpp"), "tests/local_speech_channels_test.cpp",
            "-o", str(channels))
        run(str(channels))
        voice = PORT / "components/voice"
        playback = work / "playback"
        run("g++", "-std=c++17", "-pthread", "-Wall", "-Wextra", "-Werror",
            "-I", str(HERE / "platform_stubs"), "-I", str(voice / "include"),
            "-I", str(voice / "internal"), "-I", str(voice),
            "-I", str(FIRMWARE / "core/include"), "-I", str(FIRMWARE / "abi/include"),
            str(voice / "voice.cpp"), str(voice / "cores3_audio.cpp"), str(voice / "cores3_playback.cpp"),
            "tests/playback_prepare_test.cpp", "-o", str(playback))
        run(str(playback))
        sdk = work / "sdk-prepare"
        run("g++", "-std=c++20", "-Wno-attributes",
            "-I", str(FIRMWARE / "sdk/core/include"), "-I", str(FIRMWARE / "abi/include"),
            "-I", str(FIRMWARE / "core/include"), "tests/sdk_prepare_test.cpp", "-o", str(sdk))
        run(str(sdk))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Run offline worker/renderer/channel and SD catalog checks without model downloads."""
import argparse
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


def real_models(work, roots):
    # Explicit opt-in: build each verified native vendor library once, no download
    # and no embedded SDK. All integration cases share one private SD-pack fixture.
    sys.path.insert(0, str(CORE / "model_pack"))
    from model_pack import catalog, verify_sources, stage_pack
    models = catalog()
    roots = dict(zip(("kome", "mame"), roots))
    verify_sources(roots, models)
    stage_pack(roots, work / models["sd_directory"], models)
    includes = [f"-I{roots[name] / 'src'}" for name in roots]
    adapter = work / "adapter"
    run("g++", "-std=c++17", *includes, "local_tts.cpp", "tests/local_tts_test.cpp", "-o", str(adapter))
    run(str(adapter))
    libraries = []
    for name, root in roots.items():
        build = work / f"native-{name}"
        run("cmake", "-S", str(root), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release")
        run("cmake", "--build", str(build), "--target", f"{name}_tts", "--parallel", "1")
        libraries.append(str(build / f"lib{name}_tts.a"))
    # SDK and Host define distinct public voice types; keep them in separate
    # executables. Also exercise the embedded flash-accessor path used by XS,
    # sharing the same native model libraries and SDK contract fixture.
    for sdk, embedded in ((False, False), (True, False), (True, True)):
        integration = work / ("integration-embedded" if embedded else "integration-sdk" if sdk else "integration-host")
        storage_flags = [] if embedded else ["-DSTACKCHAN_LOCAL_TTS_EXTERNAL_MODELS"]
        port_flags = ["-DTEST_SDK", "-I", str(FIRMWARE / "sdk/core/include"),
                      "-I", str(FIRMWARE / "sdk/providers/include")] if sdk else [
                          "-I", str(PORT / "components/voice/include")]
        run("g++", "-std=c++20", "-pthread", "-Wno-attributes", *storage_flags,
            "-DSTACKCHAN_HAS_LOCAL_TTS", *includes, *port_flags,
            "-I", str(CORE), "-I", str(CORE / "stackchan_local_tts"), "-I", str(HERE / "sd_model_stubs"),
            "-I", str(FIRMWARE / "abi/include"), "-I", str(FIRMWARE / "core/include"),
            "local_tts.cpp", "local_tts_stream.cpp", "local_tts_models.cpp", "tests/local_tts_integration_test.cpp",
            str(PORT / "target/local_speech_host.cpp"), str(PORT / "target/local_tts_sd_models.cpp"),
            str(PORT / "target/stackchan_sd_card.cpp"),
            *([str(FIRMWARE / "core/conversation/turn.cpp")] if sdk else []),
            *libraries, "-lcrypto", "-lm", "-o", str(integration))
        run(str(integration), cwd=work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--with-models", nargs=2, type=Path, metavar=("KOME_ROOT", "MAME_ROOT"),
                        help="also verify actual pinned models, native SDK adapters and SD integrity")
    args = parser.parse_args()
    run(sys.executable, "-B", "-m", "unittest", "test_model_pack.py", cwd=CORE / "model_pack")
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
        if args.with_models:
            real_models(work, [path.resolve() for path in args.with_models])


if __name__ == "__main__":
    main()

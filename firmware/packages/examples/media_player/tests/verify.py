"""Exercise the C++ player with encoded stereo audio split across arbitrary reads."""
import argparse
import array
import math
from pathlib import Path
import subprocess
import tempfile

firmware = Path(__file__).resolve().parents[4]
root = firmware / "ports/esp_idf"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--compiler", default="g++")
parser.add_argument("--ffmpeg", default="ffmpeg")
args = parser.parse_args()
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    mp3, output, reference = (work / n for n in ("fixture.mp3", "player.pcm", "ffmpeg.pcm"))
    subprocess.run([args.ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                    "aevalsrc=0.18*sin(2*PI*337*t)|0.12*sin(2*PI*649*t):s=44100:d=1.8",
                    "-c:a", "libmp3lame", "-q:a", "4", "-write_xing", "0", str(mp3)], check=True)
    subprocess.run([args.ffmpeg, "-hide_banner", "-loglevel", "error", "-i", str(mp3),
                    "-af", "pan=mono|c0=0.5*c0+0.5*c1", "-f", "s16le", str(reference)], check=True)
    exe = work / "player"
    subprocess.run(
        [
            args.compiler,
            "-std=c++17",
            "-O2",
            "-pthread",
            "-I",
            root / ".dr_libs",
            "-I",
            firmware / "runtime",
            "-I",
            firmware / "abi/include",
            "-I",
            firmware / "core/include",
            "-I",
            firmware / "sdk/core/include",
            *(f"-I{path}" for path in sorted((root / "components").glob("*/include"))),
            firmware / "runtime/stackchan_mp3.cpp",
            firmware / "runtime/audio_channels.cpp",
            Path(__file__).with_name("channel_fixture.cpp"),
            Path(__file__).with_name("player.cpp"),
            "-o",
            exe,
        ],
        check=True,
    )
    subprocess.run([exe, mp3, output], check=True)
    expected, played = array.array("h"), array.array("h")
    expected.frombytes(reference.read_bytes())
    played.frombytes(output.read_bytes())
    assert len(expected) == len(played) and len(played) > 44100
    power = sum(v*v for v in expected)
    noise = sum((a-b)**2 for a,b in zip(expected, played))
    snr = 10 * math.log10(power / max(1, noise))
    assert snr > 45, snr
    print(f"decoded {len(played)} mono samples at 44100 Hz; SNR against FFmpeg {snr:.1f} dB")

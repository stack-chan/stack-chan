"""USB input fixture for CoreS3. Requires pyserial. Does not open a call."""

import argparse
import time
import wave
import zlib

import serial
from serial.tools.list_ports import comports


def exchange(port, line, expected):
    port.write(b"!" + line.encode("ascii") + b"\n")
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        reply = port.readline()
        if b"usbpcm: rejected" in reply:
            raise RuntimeError("Command rejected. Reboot to replace a sealed clip.")
        if ("usbpcm: " + expected).encode() in reply:
            return
    raise TimeoutError(expected)


def upload(port, path):
    with wave.open(path, "rb") as source:
        frames = source.getnframes()
        if (source.getframerate(), source.getnchannels(), source.getsampwidth()) != (16000, 1, 2):
            raise ValueError("Expected mono 16 kHz signed PCM16 WAV")
        if not 0 < frames <= 160000:
            raise ValueError("Expected 0 < duration <= 10 seconds")
        data = source.readframes(frames)
        if len(data) != frames * 2:
            raise ValueError("Truncated WAV")
    exchange(port, f"begin {len(data)}", f"armed={len(data)}")
    for offset in range(0, len(data), 512):
        chunk = data[offset : offset + 512]
        exchange(port, "+" + chunk.hex(), f"bytes={offset + len(chunk)}")
    exchange(port, f"seal {zlib.crc32(data):08x}", f"verified={len(data)}")
    print(f"Verified {len(data)} bytes, {frames / 16000:.3f} s. USB input only until reboot.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wav_or_play", help="WAV file to preload, or play to inject once")
    parser.add_argument("--port", required=True, help="USB serial device")
    parser.add_argument("--serial", required=True, help="Expected USB serial number")
    args = parser.parse_args()
    if not any(p.device == args.port and p.serial_number == args.serial for p in comports()):
        raise SystemExit("USB port and serial number do not match")
    port = serial.Serial(None, 115200, timeout=0.15, write_timeout=5)
    port.port = args.port
    port.dtr = port.rts = False
    with port:
        if args.wav_or_play == "play":
            exchange(port, "play", "playing=1")
            print("Queued")
        else:
            upload(port, args.wav_or_play)

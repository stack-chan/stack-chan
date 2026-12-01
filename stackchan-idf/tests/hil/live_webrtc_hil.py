"""Exercise the ordinary Live MOD on a CoreS3 with a LAN-only TLS/Opus peer."""

import argparse
import hashlib
import importlib.util
import io
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import time
import uuid
import wave
from array import array
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(root / "tools"), str(root / "tests/hil"), str(root / "tests/mimic_pair_hil")]


def exercise(port, decisions, wake_phrase):
    import serial
    from drawer_screen_cores3 import Console

    with serial.Serial(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = port
        uart.rts = uart.dtr = False
        uart.open()

        class Trace:
            def __getattr__(self, name):
                return getattr(uart, name)

            def readline(self):
                line = uart.readline()
                if re.search(
                    rb"Guru Meditation|stack overflow in task|abort\(\)|assert failed", line
                ):
                    deadline = time.monotonic() + 2
                    while time.monotonic() < deadline:
                        more = uart.readline()
                        if backtrace := re.search(
                            rb"Backtrace: ((?:0x[0-9a-fA-F]+:0x[0-9a-fA-F]+\s*)+)", more
                        ):
                            print(backtrace.group(0).decode("ascii").strip(), flush=True)
                            break
                match = re.search(
                    rb"live-session: (?:connected|offer|duplex unavailable|(?:(?:startup|ended) )?(?:[a-z_]+=-?\d+)(?: [a-z_]+=-?\d+)*)\b",
                    line,
                )
                if match:
                    print(match[0].decode("ascii"), flush=True)
                return line

        c = Console(Trace())

        def button(action):
            c.send("panel 0 0")
            p = c.wait(r"ui-panel: crc=\w+ pixels=\d+ edge=(\d+) page=(-?\d+) rows=(\d+)")
            if int(p[1]) != 160:
                c.send("tap 300 18")
                c.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
                time.sleep(0.3)
            order = (3, 1, 2)
            index = order.index(action)
            c.send(f"tap 220 {20 + index * 48}")
            expected = 0x10000 + action
            c.wait(rf"ui-touch: release x=220 y=\d+ event={expected}\b")

        if wake_phrase:
            import winsound

            button(3)
            listening = c.wait(r"wake-proof: listening chunk=(\d+)", 12)
            print(f"Local 16 kHz detector chunk={listening[1]}", flush=True)
            try:
                c.wait(r"live-session: (?:offer|connected)", 3)
            except TimeoutError:
                pass
            else:
                raise AssertionError("The conversation started before the wake phrase")
            for attempt in range(1, 6):
                winsound.PlaySound(str(wake_phrase), winsound.SND_FILENAME)
                try:
                    c.wait(r"wake-proof: detected", 4)
                    print(f"Acoustic wake detected on playback {attempt}", flush=True)
                    break
                except TimeoutError:
                    if attempt == 5:
                        raise AssertionError("WakeNet did not start a session") from None
        else:
            button(1)
        opened = c.wait(r"live-session: (connected|worker_unavailable=\d+|ended state=\d+)", 95)
        if opened[1] != "connected":
            raise AssertionError(f"Live session ended before opening: {opened[1]}")
        import winsound

        stream = io.BytesIO()
        with wave.open(stream, "wb") as wav:
            wav.setparams((1, 2, 16000, 0, "NONE", "not compressed"))
            pcm = array(
                "h", (int(4600 * math.sin(2 * math.pi * 421 * n / 16000)) for n in range(64000))
            )
            wav.writeframes(pcm.tobytes())
        with ThreadPoolExecutor(max_workers=1) as pool:
            stimulus = pool.submit(winsound.PlaySound, stream.getvalue(), winsound.SND_MEMORY)
            mouths = []
            emotions = set()
            until = time.monotonic() + 4.6
            while time.monotonic() < until:
                c.send("proof 0 0")
                sample = c.wait(r"ui-proof: .*?emotion=(\d+).*?mouth=([\d.]+)")
                emotions.add(int(sample[1]))
                mouths.append(float(sample[2]))
                time.sleep(0.25)
            stimulus.result()
        print(f"LCD mouth min={min(mouths):g} max={max(mouths):g}", flush=True)
        if min(mouths) != 0 or max(mouths) <= 0:
            raise AssertionError("The presented mouth did not follow the tone and silence")
        if decisions and 3 not in emotions:
            raise AssertionError("The correlated decision did not display the happy face")
        for value in (1, 0):
            button(2)
            c.wait(rf"live-session: mute={value}", 8)
        button(1)
        info = c.wait(
            r"live-session: capture=(\d+) output=(\d+) peak=(\d+) code=(-?\d+) http=(\d+)", 20
        )
        print(info[0], flush=True)
        if not (
            int(info[1]) > 50
            and int(info[2]) > 48000
            and int(info[3]) > 0
            and int(info[4]) == 0
            and int(info[5]) == 201
        ):
            raise AssertionError("Incomplete microphone, speaker or hangup")
        c.wait(r"live-session: ended state=0\b")
        if decisions:
            time.sleep(0.3)
            c.send("proof 0 0")
            c.wait(r"ui-proof: .*?emotion=0\b")
            print("LCD decision happy=3 restored=0", flush=True)


def checked_snapshot(folder, dev, a, preserve, firmware, mod):
    from transport import dpapi

    record = json.loads((folder / "record.json").read_text())
    if tuple(mod.boot_selection(a.port) or ()) != tuple(record["active"]):
        raise ValueError("The original MOD selection changed since the backup")
    parts = preserve.layout(dev, record, firmware)
    if parts != firmware.partitions(a.table.read_bytes()):
        raise ValueError("The fixture requires a different flash layout")
    for name in preserve.REGIONS:
        backup = dpapi((folder / (name + ".dpapi")).read_bytes(), False)
        region = parts[name]
        if (
            len(backup) != region.size
            or preserve.digest(backup) != record["regions"][name]
            or dev.checksum(region.offset, region.size) != hashlib.md5(backup).hexdigest()
        ):
            raise ValueError("The live device or backup changed since the last trial")
        if (
            name == record["active"][0]
            and mod.unpack(backup)[0] != mod.unpack(a.original_mod.read_bytes())[0]
        ):
            raise ValueError("The selected MOD does not match the requested restore package")
    return record


def run(a):
    import firmware
    import mod
    from transport import Rom

    settings = set(a.sdkconfig.read_text().splitlines())
    if not {
        'CONFIG_STACKCHAN_SERVO_DRIVER="none"',
        "CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y",
    }.issubset(settings):
        raise ValueError("Expected servo none and the touch console")
    endpoint = f"https://{a.bind}:8521/v1/live/sessions".encode()
    binary = a.host.read_bytes()
    if endpoint not in binary:
        raise ValueError("The host does not contain the expected local signaling endpoint")
    bundle = {"host.bin": binary, "trial.scmod": a.package.read_bytes()}
    module = importlib.util.spec_from_file_location(
        "preserve", root / "tests/mimic_pair_hil/run.py"
    )
    preserve = importlib.util.module_from_spec(module)
    module.loader.exec_module(preserve)
    folder = a.baseline or Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / (
        "live-" + uuid.uuid4().hex
    )
    folder.parent.mkdir(parents=True, exist_ok=True)
    peer_script = root / "components/live_peer/tests/peer_fixture.py"
    with tempfile.TemporaryFile(mode="w+", encoding="utf8") as log:
        peer = subprocess.Popen(
            [
                a.peer_python,
                "-u",
                peer_script,
                "--bind",
                a.bind,
                "--device",
                a.device,
                "--tls",
                a.tls,
            ],
            stdout=log,
            stderr=subprocess.DEVNULL,
        )
        try:
            time.sleep(2)
            if peer.poll() is not None:
                raise RuntimeError("The local peer could not start")
            with firmware.device_lock(a.port), Rom(a.port) as d:
                d.host_hint = a.original_host
                d.dictionary_hint = (
                    root.parent / "firmware/vendor/stackchan-voice/data/stackchan-ja.aqd"
                )
                try:
                    if a.baseline:
                        record = checked_snapshot(folder, d, a, preserve, firmware, mod)
                    else:
                        record = preserve.snapshot(
                            d, folder, a.table.read_bytes(), a.original_mod, firmware, mod
                        )
                except BaseException:
                    d.detach()
                    mod.boot_selection(a.port)
                    raise
                print("DPAPI backup", folder, flush=True)
                try:
                    preserve.install(d, record, bundle, "trial", firmware, mod)
                    d.detach()
                    if tuple(mod.boot_selection(a.port) or ()) != tuple(record["trial"]):
                        raise RuntimeError("The Live MOD did not start")
                    exercise(a.port, a.decisions, a.wake_phrase)
                finally:
                    preserve.restore(d, folder, firmware, mod)
        finally:
            peer.terminate()
            peer.wait(timeout=10)
            log.seek(0)
            lines = log.readlines()
            print(
                "ordered channel",
                any(line.startswith("ordered channel ready") for line in lines),
                flush=True,
            )
            print(
                "received microphone",
                any(line.startswith("microphone frame received") for line in lines),
                flush=True,
            )
            print(
                "TLS hello received",
                any(line.startswith("TLS client hello") for line in lines),
                flush=True,
            )
            print(
                "offer received",
                any(line.startswith("signaling offer") for line in lines),
                flush=True,
            )
        results = [json.loads(line) for line in lines if line.startswith("{")]
        (result,) = results
        print(json.dumps(result), flush=True)
        if not (
            result["channel"]
            and bool(result.get("decision_sent")) == a.decisions
            and result["closed_by_event"]
            and result["muted"] == result["unmuted"] == 1
            and result["input_marker_packets"] >= 5
        ):
            raise AssertionError(
                "Peer did not receive both control acknowledgments and voiced audio"
            )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--wake-phrase",
        type=Path,
        help="play a fixed offline-synthesized 'Hi, Stack Chan' WAV through the PC speaker",
    )
    p.add_argument(
        "--decisions",
        action="store_true",
        help="verify the optional decision expression and its reset",
    )
    p.add_argument(
        "--baseline",
        type=Path,
        help="Reuse a DPAPI backup after verifying the device, selected MOD and six flash regions",
    )
    for arg in (
        "host",
        "table",
        "package",
        "original-mod",
        "original-host",
        "sdkconfig",
        "peer-python",
        "tls",
    ):
        p.add_argument("--" + arg, type=Path, required=True)
    for arg in ("bind", "device", "port"):
        p.add_argument("--" + arg, required=True)
    run(p.parse_args())

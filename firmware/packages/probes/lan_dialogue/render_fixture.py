"""Create and compare a repeatable acoustic conversation stimulus for CoreS3 renderer measurements."""

import argparse
import hashlib
import json
import statistics
import sys
import time
import wave
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
RATE = 16000
PROMPT = "スタックちゃん、秋の公園を紹介して。"
REPLY = (
    "公園の入り口では、黄色いイチョウの葉が風に揺れているよ。"
    "池のそばのベンチで一休みすると、水面を泳ぐカモが見えるよ。"
    "帰りは赤いモミジの並木をゆっくり歩いて、一緒に落ち葉の色を比べよう。"
)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read_wave(path):
    with wave.open(str(path), "rb") as stream:
        if (
            stream.getframerate(),
            stream.getsampwidth(),
            stream.getnchannels(),
            stream.getcomptype(),
        ) != (RATE, 2, 1, "NONE"):
            raise ValueError(f"{path} must contain mono 16 kHz PCM16")
        return stream.readframes(stream.getnframes())


def prepare(args):
    from windows_provider import sentences, synthesize

    args.directory.mkdir(parents=True, exist_ok=True)
    manifest = {"prompt": PROMPT, "reply": REPLY}
    for name, text in (("prompt", PROMPT), ("reply", REPLY)):
        path = args.directory / (name + ".wav")
        if path.exists() or (args.directory / "fixture.json").exists():
            raise FileExistsError(f"fixture already exists at {args.directory}")
        pcm = b"".join(chunk for chunk, _ in synthesize(sentences(text)))
        with wave.open(str(path), "wb") as out:
            out.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
            out.writeframes(pcm)
        manifest[name + "_sha256"] = sha(pcm)
    (args.directory / "fixture.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf8"
    )
    print(json.dumps(manifest, ensure_ascii=False))


class Fixture:
    def __init__(self, path):
        self.manifest = json.loads((path / "fixture.json").read_text(encoding="utf8"))
        self.prompt = read_wave(path / "prompt.wav")
        self.reply = read_wave(path / "reply.wav")
        for name, pcm in (("prompt", self.prompt), ("reply", self.reply)):
            if not pcm or sha(pcm) != self.manifest[name + "_sha256"]:
                raise ValueError(f"{name} WAV differs from the prepared fixture")

    def recognize(self, capture):
        module_path = str(HERE.parent / "https_voice")
        if module_path not in sys.path:
            sys.path.insert(0, module_path)
        from input_alignment import compare

        metrics = compare(self.prompt, capture)
        anchors = metrics["anchors"]
        matched = sum(a["matched"] for a in anchors)
        if matched < 2 or matched * 3 < len(anchors):
            raise ValueError("microphone capture does not match the fixed speaker stimulus")
        return self.manifest["prompt"], {
            "matched_anchors": matched,
            "anchors": len(anchors),
            "capture_frames": len(capture) // 2,
        }

    def respond(self, messages):
        if not messages or [m.get("role") for m in messages] != ["user", "assistant"] * (
            len(messages) // 2
        ) + ["user"]:
            raise ValueError("fixture conversation history roles differ")
        for m in messages:
            expected = self.manifest["prompt" if m["role"] == "user" else "reply"]
            if m["content"] != expected:
                raise ValueError("fixture conversation text differs")
        return self.manifest["reply"], {"history_messages": len(messages) - 1}

    def waveforms(self, text):
        if text != self.manifest["reply"]:
            raise ValueError("unexpected synthesis text")
        # The regular HTTPS handler applies exactly its normal chunk boundaries and pacing.
        yield self.reply, 0


def report_rows(path):
    if not path.exists():
        return []
    lines = path.read_text(encoding="utf8").splitlines(keepends=True)
    return [json.loads(line) for line in lines if line.endswith("\n")]


def run(args):
    sys.path.insert(0, str(HERE.parents[2] / "ports/esp_idf/tools"))
    import firmware

    with firmware.device_lock(args.port):
        run_locked(args)


def run_locked(args):
    import winsound

    import serial
    from esptool.reset import HardReset
    from stimulus_window import playback_window, result_for

    fixture = Fixture(args.directory)
    events = args.evidence / "events.jsonl"
    records = report_rows(events)
    if any(
        r["kind"] in ("transcribed", "tts_done")
        or (r["kind"] == "dialogue_report" and r["report"]["ok"])
        for r in records
    ):
        raise ValueError("use a fresh evidence directory for each host")
    origin = args.host_image.read_bytes()
    package = args.mod.read_bytes()
    summary = {
        "label": args.label,
        "host_sha256": sha(origin),
        "mod_sha256": sha(package),
        "fixture": fixture.manifest,
        "turns": [],
    }
    sys.path.insert(0, str(HERE.parents[2] / "ports/esp_idf/tools"))
    import firmware
    import mod

    with firmware.Device(args.port) as device:
        table = firmware.partitions(device.read(firmware.TABLE, firmware.SECTOR))
        device.command("verify_flash", hex(table["factory"].offset), str(args.host_image))
        active = mod.boot_selection(args.port)
        if not active:
            raise ValueError("no active guest")
        expected_wasm, _ = mod.unpack(package)
        slot = table[active[0]]
        actual = mod.unpack(device.read(slot.offset, mod.HEADER.size + len(expected_wasm)))
        if actual != (expected_wasm, active[1]):
            raise ValueError("supplied MOD differs from the active flash slot")
        with serial.Serial(port=None, baudrate=115200, timeout=0.25) as port:
            port.port = args.port
            port.dtr = port.rts = False
            port.open()
            port.reset_input_buffer()

            def read_console():
                try:
                    return port.read(port.in_waiting or 1)
                except serial.SerialException:
                    port.close()
                    time.sleep(0.5)
                    try:
                        port.open()
                    except serial.SerialException:
                        pass
                    return b""

            def restart_capture():
                HardReset(port, uses_usb=True)()
                time.sleep(0.6)
                try:
                    port.reset_input_buffer()
                except serial.SerialException:
                    read_console()
                pending = b""
                until = time.monotonic() + 45
                while time.monotonic() < until:
                    pending = (pending + read_console())[-16384:]
                    if b"capture_primed" in pending:
                        break
                else:
                    raise TimeoutError("device microphone did not become ready")
                time.sleep(0.7)

            for index in range(args.turns):
                for number in range(1, args.attempts + 1):
                    restart_capture()
                    first_event = len(report_rows(events))
                    with playback_window(
                        args.evidence, fixture, args.recognition_timeout
                    ) as window:
                        winsound.PlaySound(
                            str(args.directory / "prompt.wav"), winsound.SND_FILENAME
                        )
                        until = time.monotonic() + args.timeout
                        while time.monotonic() < until:
                            records = report_rows(events)[first_event:]
                            recognized, result = result_for(records, window["attempt"])
                            if result:
                                row = measure(fixture, *result)
                                row.update(
                                    attempt=window["attempt"],
                                    playback_number=number,
                                    match_method=recognized["match_method"],
                                )
                                summary["turns"].append(row)
                                break
                            if not recognized and time.time() >= window["expires"] + 2:
                                break
                            time.sleep(0.1)
                        else:
                            raise TimeoutError("accepted microphone turn did not complete")
                    if result:
                        break
                    print(
                        f"Measurement {index + 1}, playback {number}: no matching microphone capture",
                        flush=True,
                    )
                else:
                    raise TimeoutError(
                        f"no matching microphone capture after {args.attempts} playbacks"
                    )
    args.output.write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf8")
    print(args.output)


def measure(fixture, sent, r):
    if (
        not r["ok"]
        or sent["text"] != fixture.manifest["reply"]
        or sent["pilot"]
        or sent.get("source_sha256") != fixture.manifest["reply_sha256"]
        or sent["emitted_crc32"] != zlib.crc32(fixture.reply)
        or sent["pcm_bytes"] != len(fixture.reply)
        or r["pcm_bytes"] != len(fixture.reply)
        or r["reply_frames"] < 2
        or r["reply_last_frame_us"] <= r["reply_first_frame_us"]
        or r["first_output_us"] <= r["last_voiced_us"]
    ):
        raise ValueError("device report did not cover the complete fixture reply")
    samples = len(fixture.reply) // 2  # The fixture is mono PCM16.
    if r["submitted_frames"] != samples:
        raise ValueError(f"submitted {r['submitted_frames']} of {samples} PCM frames")
    rate = r["output_rate"]
    if rate <= 0:
        raise ValueError("missing mixer output sample rate")
    whole, fraction = divmod(samples * rate, RATE)
    if not whole <= r["output_frames"] <= whole + bool(fraction):
        raise ValueError(
            f"mixer produced {r['output_frames']} frames at {rate} Hz "
            f"for {samples} input frames at {RATE} Hz"
        )
    first_draw = r["reply_first_frame_us"] - r["first_output_us"]
    if first_draw < 0:
        raise ValueError("reply frame timestamp precedes first audio output")
    return {
        "turn": r["turn"],
        "fps": (r["reply_frames"] - 1)
        * 1e6
        / (r["reply_last_frame_us"] - r["reply_first_frame_us"]),
        "max_frame_ms": r["reply_max_frame_gap_us"] / 1000,
        "first_frame_after_output_ms": first_draw / 1000,
        "latency_ms": (r["first_output_us"] - r["last_voiced_us"]) / 1000,
        "underruns": r["underruns"],
        "max_audio_gap_ms": r["longest_gap_us"] / 1000,
        "captured_samples": r["captured_frames"],
        "submitted_samples": r["submitted_frames"],
        "output_samples": r["output_frames"],
        "output_rate": r["output_rate"],
    }


def compare_runs(args):
    first, second = [json.loads(p.read_text(encoding="utf8")) for p in (args.first, args.second)]
    if (
        first["mod_sha256"] != second["mod_sha256"]
        or first["fixture"] != second["fixture"]
        or first["host_sha256"] == second["host_sha256"]
        or len(first["turns"]) != len(second["turns"])
        or not first["turns"]
    ):
        raise ValueError(
            "comparison requires distinct hosts and identical guest, fixture, and turn counts"
        )
    for result in (first, second):
        rows = result["turns"]
        print(
            result["label"],
            json.dumps(
                {
                    "turns": len(rows),
                    "median_fps": statistics.median(r["fps"] for r in rows),
                    "longest_frame_ms": max(r["max_frame_ms"] for r in rows),
                    "median_latency_ms": statistics.median(r["latency_ms"] for r in rows),
                    "underruns": sum(r["underruns"] for r in rows),
                }
            ),
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    actions = p.add_subparsers(required=True)
    setup = actions.add_parser("prepare")
    setup.add_argument("directory", type=Path)
    setup.set_defaults(run=prepare)
    trial = actions.add_parser("run")
    trial.add_argument("directory", type=Path)
    for name in ("evidence", "host-image", "mod", "output"):
        trial.add_argument("--" + name, type=Path, required=True)
    for name in ("port", "label"):
        trial.add_argument("--" + name, required=True)
    trial.add_argument("--attempts", type=int, default=4)
    trial.add_argument("--recognition-timeout", type=float, default=15)
    trial.add_argument("--turns", type=int, default=3)
    trial.add_argument("--timeout", type=float, default=90)
    trial.set_defaults(run=run)
    cmp = actions.add_parser("compare")
    cmp.add_argument("first", type=Path)
    cmp.add_argument("second", type=Path)
    cmp.set_defaults(run=compare_runs)
    args = p.parse_args()
    if hasattr(args, "turns") and (
        min(args.turns, args.attempts, args.recognition_timeout) <= 0
        or args.timeout <= args.recognition_timeout + 3
    ):
        p.error(
            "positive counts and a response timeout longer than the recognition window are required"
        )
    args.run(args)


if __name__ == "__main__":
    main()

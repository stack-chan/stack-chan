"""Exercise the public remote conversation API over the real USB Dock binary protocol."""

import argparse
import importlib.util
import json
import re
import struct
import sys
import time
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def exercise(port, captions=False):
    wire = load("dock_wire", ROOT.parents[1] / "packages/probes/usb_audio/verify.py")
    peer = wire.Peer(SimpleNamespace(port=port))
    try:
        peer.write(wire.frame(flags=1, data=struct.pack("<II", 4096, 0x63F)))
        assert struct.unpack("<II", peer.receive(0, 2)[3]) == (4096, 0xf7f)

        def request(operation):
            stream, seq, rate, data = peer.receive(6, 3, deadline=8)
            event = json.loads(data)
            assert stream and seq == rate == 0 and event["schema"] == "stackchan.event.v1"
            assert event["type"] == "conversation." + operation and event["source"] == "headTouch"
            assert event["gesture"] == ("forwardSwipe" if operation == "start" else "backwardSwipe")
            return event["requestId"]

        def result(key, success, state):
            event = dict(
                schema="stackchan.event.v1",
                type="conversation.result",
                requestId=key,
                success=success,
                state=state,
            )
            raw = json.dumps(event).encode()
            peer.write(wire.frame(6, 1, 19, 0, data=raw[:45]))
            peer.write(wire.frame(6, 2, 19, 1, data=raw[45:]))

        first = request("start")
        before = time.monotonic()
        task = b'{"schema":"stackchan.event.v1","type":"task.status","requestId":"task-1","state":"running"}'
        peer.write(wire.frame(6, 1, 21, 0, data=task[:32]))
        peer.write(wire.frame(6, 2, 21, 1, data=task[32:]))
        assert request("start") == first
        retry = time.monotonic() - before
        assert 1.5 < retry < 3.5, retry
        peer.write(wire.frame(6, 3, 21, 0, data=task.replace(b'"running"', b'"idle"')))
        time.sleep(0.1)
        if captions:
            peer.write(wire.frame(flags=32, stream=7, rate=16000))
            assert peer.receive(0, 33)[0] == 7
            peer.write(wire.frame(flags=37, stream=7, rate=16000, data=b"discard\nfirst line\nsecond line"))
            pcm = struct.pack("<320h", *(1000 if (i // 8) % 2 else -1000 for i in range(320)))
            for sequence in range(16):
                peer.write(wire.frame(2, 0, 7, sequence, 16000, pcm))
                assert peer.receive(0, 33)[0] == 7
                time.sleep(0.016)
            peer.write(wire.frame(flags=34, stream=7, rate=16000))
            assert peer.receive(0, 35)[0] == 7

        def approval(operation, key, **fields):
            data = json.dumps(
                dict(schema="stackchan.event.v1", type="approval." + operation, requestId=key, **fields)
            ).encode()
            peer.write(wire.frame(6, 3, 22, 0, data=data))

        def presented(key):
            event = json.loads(peer.receive(6, 3, deadline=4)[3])
            assert event == dict(schema="stackchan.event.v1", type="approval.presented", requestId=key), event

        fields = dict(kind="fileChange", title="確認", summary="要約本文", detail="詳細", truncated=False)
        approval("request", "screen-a", **fields)
        approval("request", "screen-b", **fields)
        presented("screen-a")
        approval("suspended", "screen-a")
        approval("request", "screen-a", **fields)
        presented("screen-a")
        approval("resolved", "screen-a")
        presented("screen-b")
        approval("resolved", "screen-b")
        result(first, True, "listening")
        stop = request("stop")
        assert stop != first
        result(first, True, "speaking")
        result(stop, True, "standby")
        # Returning from approval reveals the AppBar for four seconds over the status badge.
        time.sleep(4.25)
        for status in (1, 2, 3, 4, 5):
            peer.write(wire.frame(flags=48, data=bytes([status])))
            time.sleep(1.10 if status in (1, 4) else 0.12)
        second = request("start")
        assert second not in (first, stop)
        peer.write(wire.frame(flags=48, data=b"\0"))
        result(second, True, "speaking")
        final = request("stop")
        assert final not in (first, stop, second)
        assert request("stop") == final
        result(final, True, "standby")
        deadline = time.monotonic() + 8
        proof = None
        captured = bytearray()
        while time.monotonic() < deadline and not proof:
            peer.write(b"proof 0 0\n")
            time.sleep(0.25)
            captured.extend(peer.serial.read(peer.serial.in_waiting))
            proof = re.search(rb"usb-task: frame=(-?\d+) crcs=([a-f0-9,]+)", captured)
        assert proof, "No USB task LCD evidence after the dock released the console"
        assert proof.groups() == (b"-1", b"ffe7d4e1,e791df9f,20903da5,a8a109f9"), proof.groups()
        assert b"usb-approval: first-frame=ff4e1f52" in captured, captured[-1500:]
        expected = [
            b"9be64287,540f202e,0171897c,2b3c5fd5",
            b"eda6441c,00000000,00000000,00000000",
            b"4fb2edb6,00000000,00000000,00000000",
            b"20a943fd,428931e0,f19a24e5,9d420b9e",
            b"85949caf,00000000,00000000,00000000",
        ]
        for state, crcs in enumerate(expected, 1):
            assert f"usb-media: state={state} crcs=".encode() + crcs in captured, captured[-2500:]
        if captions:
            mouth = re.search(rb"usb-caption: visible=0 last=5e8f66d3 mouth=-1 steps=([0-9a-f]+)", captured)
            assert mouth and int(mouth.group(1), 16) & (1 << 5), captured[-2500:]
            print(f"{port}: {mouth.group().decode()}", flush=True)
        print(f"{port}: 11 media status frames matched the XS/Piu LCD regions", flush=True)
        print(f"{port}: {proof.group().decode()}", flush=True)
        print(
            f"{port}: EVENT, fragmented results, stale response, retry {retry:.3f}s, failure recovery and detached stop retry passed",
            flush=True,
        )
    finally:
        peer.close()


def main():
    sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests/mimic_pair_hil")]
    import firmware
    import mod
    from transport import Rom

    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("host", "fixture", "table", "backup", "original-mod"):
        parser.add_argument("--" + key, required=True, type=Path)
    parser.add_argument("--port", required=True)
    parser.add_argument("--captions", action="store_true")
    parser.add_argument("--original-slot", required=True)
    parser.add_argument("--original-generation", required=True, type=int)
    parser.add_argument("--original-host-hint", type=Path)
    args = parser.parse_args()
    preserve = load("dock_preserve", ROOT / "tests/mimic_pair_hil/run.py")
    bundle = {"host.bin": args.host.read_bytes(), "test.scmod": args.fixture.read_bytes()}
    with Rom(args.port) as dev:
        dev.host_hint = args.original_host_hint
        dev.dictionary_hint = ROOT.parents[1] / "vendor/stackchan-voice/data/stackchan-ja.aqd"
        snap = preserve.snapshot(
            dev, args.backup, args.table.read_bytes(), args.original_mod, firmware, mod
        )
        if tuple(snap["active"]) != (args.original_slot, args.original_generation):
            raise RuntimeError("Unexpected original MOD generation")
        try:
            preserve.install(dev, snap, bundle, "test", firmware, mod)
            dev.detach()
            assert tuple(mod.boot_selection(args.port) or ()) == tuple(snap["trial"])
            time.sleep(4)
            exercise(args.port, args.captions)
        finally:
            preserve.restore(dev, args.backup, firmware, mod)


if __name__ == "__main__":
    main()

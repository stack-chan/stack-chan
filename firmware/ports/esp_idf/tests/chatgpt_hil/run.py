"""Build and run the chatgpt guest against a LAN-only transcription and Responses peer."""

import argparse
import hashlib
import ipaddress
import json
import os
import queue
import re
import subprocess
import sys
import tempfile
import threading
import uuid
from pathlib import Path

root = Path(__file__).resolve().parents[2]


def ipv4(value):
    address = ipaddress.IPv4Address(value)
    if not any(
        address in ipaddress.ip_network(s)
        for s in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    ):
        raise argparse.ArgumentTypeError("Expected a LAN address")
    return str(address)


def packages(args):
    args.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as directory:
        stage = Path(directory)
        base = root.parents[1] / "packages/examples/chatgpt/mod.cpp"
        bootstrap = stage / "bootstrap.cpp"
        bootstrap.write_text(
            '#include "stackchan/preferences.hpp"\nnamespace { using namespace stackchan;\n'
            "Status start(StackchanContext&) { PreferenceBuffer<128> value; "
            f'return Preference::setText("tts", "host", "{args.bind}", value); }}\n'
            "constexpr Mod entry{nullptr,start}; }\nSTACKCHAN_MOD(entry)\n",
            encoding="utf8",
        )
        trial = stage / "trial.cpp"
        trial.write_text(
            f'#define STACKCHAN_CHATGPT_FIXTURE "http://{args.bind}:8518/v1/responses"\n'
            f'#include "{base.as_posix()}"\n',
            encoding="utf8",
        )
        for p in [bootstrap, trial]:
            cmd = [
                sys.executable,
                str(root / "tools/mod.py"),
                "build",
                str(p),
                "-o",
                str(args.out / (p.stem + ".scmod")),
            ]
            if args.compiler:
                cmd += ["--compiler", args.compiler]
            subprocess.run(cmd, check=True)
    metadata = {
        name: hashlib.sha256((args.out / (name + ".scmod")).read_bytes()).hexdigest()
        for name in ("bootstrap", "trial")
    }
    (args.out / "chatgpt-fixture.json").write_text(
        json.dumps({"address": args.bind, "packages": metadata}), encoding="utf8"
    )


class AudioReports:
    def __init__(self, port):
        import serial

        self.uart = serial.Serial(port=None, baudrate=115200, timeout=0.2)
        self.uart.dtr = self.uart.rts = False
        self.uart.port = port
        self.finished = threading.Event()
        self.reports = queue.Queue()
        self.pattern = re.compile(rb"submitted=(\d+) output=(\d+) peak=(\d+) underruns=(\d+)")

    def __enter__(self):
        self.uart.open()

        def read():
            while not self.finished.is_set():
                line = self.uart.readline()
                if m := self.pattern.search(line):
                    self.reports.put(tuple(map(int, m.groups())))

        self.worker = threading.Thread(target=read, daemon=True)
        self.worker.start()
        return self

    def wait(self, sentence):
        submitted, output, peak, underruns = self.reports.get(timeout=14)
        print(
            f"dictionary sentence={sentence} submitted={submitted} output={output} peak={peak} underruns={underruns}",
            flush=True,
        )
        # Reference sample counts from the native KoeSynth using the checked-in Japanese dictionary.
        expected = {"こんにちは": 16755, "元気": 9171, "はい": 7659, "どうぞ": 10707}
        if submitted != expected[sentence] or output != 2 * submitted or not peak or underruns:
            raise RuntimeError("Incomplete dictionary playback")

    def __exit__(self, *_):
        self.finished.set()
        self.worker.join(timeout=3)
        self.uart.close()


def run(args):
    from peer import Peer

    sys.path[:0] = [str(root / "tools"), str(root / "tests/mimic_pair_hil")]
    import importlib.util

    import firmware
    import mod
    from transport import Rom, dpapi

    spec = importlib.util.spec_from_file_location(
        "mimic_preserve", root / "tests/mimic_pair_hil/run.py"
    )
    preserve = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(preserve)
    cfg = set(args.sdkconfig.read_text(encoding="utf8").splitlines())
    if not {
        'CONFIG_STACKCHAN_SERVO_DRIVER="none"',
        "CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y",
    }.issubset(cfg):
        raise ValueError("Use a playback-trace build configured for servo none")
    manifest = json.loads((args.out / "chatgpt-fixture.json").read_text(encoding="utf8"))
    if manifest["address"] != args.bind:
        raise ValueError("Fixture targets a different host")
    bundle = {"host.bin": args.host.read_bytes()}
    for name in ("bootstrap", "trial"):
        blob = (args.out / (name + ".scmod")).read_bytes()
        if hashlib.sha256(blob).hexdigest() != manifest["packages"][name]:
            raise ValueError("Unexpected package")
        bundle[name + ".scmod"] = blob
    folder = Path(os.environ["LOCALAPPDATA"]) / "StackchanHIL" / ("chatgpt-" + uuid.uuid4().hex)
    folder.parent.mkdir(parents=True, exist_ok=True)
    with Peer(args.bind, args.device) as peer, firmware.device_lock(args.port), Rom(args.port) as d:
        d.host_hint = args.original_host
        d.dictionary_hint = root.parents[1] / "vendor/stackchan-voice/data/stackchan-ja.aqd"
        try:
            record = preserve.snapshot(
                d, folder, args.table.read_bytes(), args.original_mod, firmware, mod
            )
            if tuple(record["active"]) != (args.original_slot, args.original_generation):
                raise RuntimeError("Original guest was not selected")
        except BaseException:
            d.detach()
            mod.boot_selection(args.port)
            raise
        print("DPAPI backup", folder, flush=True)
        try:
            preserve.install(d, record, bundle, "bootstrap", firmware, mod)
            d.detach()
            if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                raise RuntimeError("Fixture endpoint preference was not set")
            slot, gen = record["trial"]
            parts = preserve.layout(d, record, firmware)
            d.write_many(
                [(parts[slot].offset, mod.package(mod.unpack(bundle["trial.scmod"])[0], gen))]
            )
            d.detach()
            if tuple(mod.boot_selection(args.port) or ()) != tuple(record["trial"]):
                raise RuntimeError("Chat guest did not start")
            with AudioReports(args.port) as audio:
                peer.exercise(audio.wait)
        finally:
            # The setup guest writes tts/host. Return its whole namespace and all other NVS bytes.
            part = preserve.layout(d, record, firmware)["nvs"]
            raw = dpapi((folder / "nvs.dpapi").read_bytes(), False)
            if len(raw) != part.size or preserve.digest(raw) != record["regions"]["nvs"]:
                raise RuntimeError("Invalid protected NVS backup")
            if d.checksum(part.offset, part.size) != hashlib.md5(raw).hexdigest():
                d.write_many([(part.offset, raw)])
            preserve.restore(d, folder, firmware, mod)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    commands = p.add_subparsers(dest="command", required=True)
    for name in ("packages", "run"):
        command = commands.add_parser(name)
        command.add_argument("--bind", type=ipv4, required=True)
        command.add_argument("--out", type=Path, required=True)
        if name == "packages":
            command.add_argument("--compiler")
            command.set_defaults(action=packages)
        else:
            command.add_argument("--port", required=True)
            command.add_argument("--device", type=ipv4, required=True)
            for param in ("host", "table", "original-mod", "sdkconfig"):
                command.add_argument("--" + param, type=Path, required=True)
            command.add_argument("--original-host", type=Path)
            command.add_argument("--original-slot", choices=("mod_a", "mod_b"), required=True)
            command.add_argument("--original-generation", type=int, required=True)
            command.set_defaults(action=run)
    args = p.parse_args()
    args.action(args)


if __name__ == "__main__":
    main()

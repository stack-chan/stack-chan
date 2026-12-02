"""Run or recover the isolated two-board mimic test. Backups remain local to this PC."""

import argparse
import hashlib
import json
import os
import re
import sys
import tempfile
import threading
import time
from contextlib import ExitStack
from pathlib import Path

from transport import Rom, dpapi

REGIONS = ("factory", "mod_a", "mod_b", "nvs", "phy_init", "voice_dict")
FILES = {"host.bin", "partition-table.bin", "main.scmod", "follow.scmod"}
READY = re.compile(r"(?:mod-boot: ready|mimic-hil: armed) slot=(mod_[ab]) generation=(\d+)")
GATE = re.compile(
    r"gate safe=(\d) pre=(-?\d+),(-?\d+) goal=(\d+),(\d+) limits=(\d+),(\d+),(\d+),(\d+)"
)
SAMPLE = re.compile(r"sample=(\d+) ok=(\d) raw=(-?\d+),(-?\d+)")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def checked_bundle(folder):
    manifest = json.loads((folder / "manifest.json").read_text())
    if set(manifest) != FILES:
        raise ValueError("Unexpected fixture manifest")
    data = {name: (folder / name).read_bytes() for name in FILES}
    if any(digest(blob) != manifest[name] for name, blob in data.items()):
        raise ValueError("Fixture manifest hash mismatch")
    return data


def identity(dev):
    return dev.identity()


def save(path, data):
    with path.open("xb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    path.chmod(0o600)


def snapshot(dev, folder, table_image, required_package, firmware, mod):
    folder.mkdir(mode=0o700)
    active = mod.boot_selection(dev.port)
    if not active:
        raise RuntimeError("The original board must boot a known MOD")
    chip = identity(dev)
    table = dev.read(firmware.TABLE, firmware.SECTOR)
    parts = firmware.partitions(table)
    if getattr(dev, "host_hint", None):
        dev.hints[parts["factory"].offset] = dev.host_hint.read_bytes()
    if getattr(dev, "dictionary_hint", None):
        dev.hints[parts["voice_dict"].offset] = dev.dictionary_hint.read_bytes()
    if parts != firmware.partitions(table_image):
        raise ValueError("The fixture partition layout does not match this device")
    record = {"chip": chip, "active": active, "table": digest(table), "regions": {}}
    generations = []
    for name in REGIONS:
        region = parts[name]
        blob = dev.read(region.offset, region.size)
        protected = folder / (name + ".dpapi")
        save(protected, dpapi(blob, True))
        if dpapi(protected.read_bytes(), False) != blob:
            raise OSError("Encrypted backup verification failed")
        record["regions"][name] = digest(blob)
        if name.startswith("mod_"):
            try:
                wasm, generation = mod.unpack(blob)
            except ValueError:
                wasm, generation = b"", 0
            generations.append(generation)
            if name == active[0] and (
                generation != active[1]
                or (
                    required_package is not None
                    and wasm != mod.unpack(required_package.read_bytes())[0]
                )
            ):
                raise ValueError("Original selected MOD or conversation payload does not match")
    index, generation = mod.update_slot(generations, active)
    record["trial"] = [("mod_a", "mod_b")[index], generation]
    save(folder / "record.json", json.dumps(record).encode())
    return record


def layout(dev, record, firmware):
    if identity(dev) != record["chip"]:
        raise ValueError("Backup belongs to a different chip")
    table = dev.read(firmware.TABLE, firmware.SECTOR)
    if digest(table) != record["table"]:
        raise ValueError("Partition table changed")
    return firmware.partitions(table)


def install(dev, record, bundle, role, firmware, mod):
    parts = layout(dev, record, firmware)
    slot, generation = record["trial"]
    data = mod.package(mod.unpack(bundle[role + ".scmod"])[0], generation)
    host = bundle["host.bin"]
    if host[:1] != b"\xe9" or len(host) > parts["factory"].size:
        raise ValueError("Invalid fixture host")
    dev.write_many([(parts["factory"].offset, host), (parts[slot].offset, data)])


def restore(dev, folder, firmware, mod, *, settings_changed=False):
    record = json.loads((folder / "record.json").read_text())
    parts = layout(dev, record, firmware)
    changes = []
    repaired = []
    for name in REGIONS:
        backup = dpapi((folder / (name + ".dpapi")).read_bytes(), False)
        p = parts[name]
        if hasattr(dev, "hints"):
            dev.hints[p.offset] = backup
        if len(backup) != p.size or digest(backup) != record["regions"][name]:
            raise ValueError("Damaged recovery backup")
        if dev.checksum(p.offset, p.size) != hashlib.md5(backup).hexdigest():
            changes.append((p.offset, backup))
            repaired.append(name)
    if changes:
        dev.write_many(changes)
    for name in REGIONS:
        p = parts[name]
        if digest(dev.read(p.offset, p.size)) != record["regions"][name]:
            raise RuntimeError(f"Restore failed for {name}")
    dev.detach()
    if tuple(mod.boot_selection(dev.port) or ()) != tuple(record["active"]):
        raise RuntimeError("Original boot selection was not restored")
    print(
        f"{dev.port} restored {','.join(repaired) or 'no regions'}, verified {len(REGIONS)} partition hashes and original ready"
    )
    protected = {"voice_dict", "phy_init"} if settings_changed else {"voice_dict", "phy_init", "nvs"}
    if unexpected := set(repaired) & protected:
        raise RuntimeError(
            f"Protected content changed during the trial and was restored: {sorted(unexpected)}"
        )


class Console:
    def __init__(self, port, evidence):
        self.port = port
        self.evidence = evidence
        self.lines = []
        self.changed = threading.Condition()
        self.stop = threading.Event()
        self.error = None

    def __enter__(self):
        self.worker = threading.Thread(target=self.listen, daemon=True)
        self.worker.start()
        return self

    def __exit__(self, *exc):
        self.stop.set()
        self.worker.join(timeout=4)
        if self.worker.is_alive():
            raise RuntimeError("Serial reader failed to close")
        patterns = (
            READY,
            GATE,
            SAMPLE,
            re.compile(r"(?:origin|resting)=-?\d+,-?\d+"),
            re.compile(r"align phase=\d step=\d+ from=\d+,\d+ target=\d+,\d+ actual=\d+,\d+"),
            re.compile(r"(?:sent|received)_txt=[0-9a-fA-F]{8}"),
            re.compile(r"released=\d result=\d"),
            re.compile(r"radio=(?:ap|station) storage=ram"),
            re.compile(r"torque id=\d+ on=\d result=\w+"),
            re.compile(r"read t=\d+,\d+,\d+ raw=\d+,\d+"),
            re.compile(r"goal t=\d+,\d+ rad=[-\d.]+,[-\d.]+ raw=\d+,\d+ ms=\d+ ok=\d"),
        )
        entries = [
            match[0]
            for line in self.lines
            for pattern in patterns
            if (match := pattern.search(line))
        ]
        save(self.evidence, json.dumps(entries).encode())

    def listen(self):
        import serial
        from esptool.reset import HardReset

        reset = False
        arm_after = 0.0
        tail = b""
        deadline = time.monotonic() + 65
        while not self.stop.is_set():
            try:
                with serial.Serial(port=None, baudrate=115200, timeout=0.15) as stream:
                    stream.port = self.port
                    stream.dtr = stream.rts = False
                    stream.open()
                    if not reset:
                        stream.reset_input_buffer()
                        HardReset(stream, uses_usb=True)()
                        reset = True
                    while not self.stop.is_set():
                        if time.monotonic() >= arm_after and not any(
                            "mimic-hil: armed" in line for line in self.lines
                        ):
                            stream.write(b"watch 319 239\n")
                            arm_after = time.monotonic() + 0.75
                        chunk = stream.read(stream.in_waiting or 1)
                        if not chunk:
                            continue
                        pieces = (tail + chunk).split(b"\n")
                        tail = pieces.pop()[-2048:]
                        for piece in pieces:
                            line = piece.decode(errors="ignore")
                            if any(
                                key in line
                                for key in (
                                    "mimic-hil:",
                                    "neck-hil:",
                                    "mod-boot:",
                                    "[trap]",
                                    "Guru Meditation",
                                    "abort()",
                                )
                            ):
                                with self.changed:
                                    self.lines.append(line)
                                    self.changed.notify_all()
                return
            except (serial.SerialException, OSError):
                if time.monotonic() > deadline:
                    with self.changed:
                        self.error = "Serial connection failed"
                        self.changed.notify_all()
                    return
                time.sleep(0.15)

    def wait(self, pattern, timeout=55):
        end = time.monotonic() + timeout
        rx = re.compile(pattern)
        with self.changed:
            while True:
                if self.error:
                    raise RuntimeError(self.error)
                if any(
                    re.search(
                        r"\[trap\]|Guru Meditation|abort\(\)|mod-boot: (?:reject|recovery)", line
                    )
                    for line in self.lines
                ):
                    raise RuntimeError("Fixture boot or guest failed")
                if any(rx.search(line) for line in self.lines):
                    return
                remaining = end - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(pattern)
                self.changed.wait(remaining)


def assess(source, sink):
    if any(
        re.search(r"\[trap\]|Guru Meditation|abort\(\)|mod-boot: (?:reject|recovery)", line)
        for stream in (source, sink)
        for line in stream
    ):
        raise RuntimeError("Guest failed during the measurement")
    sent = {}
    last_read = None
    for line in source:
        if match := re.search(r"neck-hil: read .* raw=(\d+),(\d+)", line):
            last_read = tuple(map(int, match.groups()))
        elif (match := re.search(r"sent_txt=(\w{8})", line)) and last_read is not None:
            sent[match[1]] = last_read
    received = [m[1] for line in sink if (m := re.search(r"received_txt=(\w{8})", line))]
    if not received or received[0] not in sent:
        raise RuntimeError("Receiver did not use the measured source TXT")
    if any(re.search(r"neck-hil: (?:torque id=\d+ on=1|goal )", line) for line in source):
        raise RuntimeError("The sender issued a movement command")
    for axis in (1, 2):
        if not any(f"torque id={axis} on=0 result=ack" in line for line in source):
            raise RuntimeError("Missing sender torque-off ACK")
    gates = [tuple(map(int, m.groups())) for line in sink if (m := GATE.search(line))]
    samples = [tuple(map(int, m.groups())) for line in sink if (m := SAMPLE.search(line))]
    if len(gates) != 1:
        raise RuntimeError("Missing sender encoder read or receiver gate")
    safe, y, p, gy, gp, yl, yh, pl, ph = gates[0]
    if not safe:
        raise RuntimeError(
            f"Receiver stopped before the original 100 ms command: measured {(y, p)}, target {(gy, gp)}, limits {(yl, yh, pl, ph)}"
        )
    if not (
        yl <= y <= yh
        and pl <= p <= ph
        and yl <= gy <= yh
        and pl <= gp <= ph
        and abs(gy - y) <= 12
        and abs(gp - p) <= 12
    ):
        raise RuntimeError("Goal exceeds the receiver's measured starting envelope")
    if [i for i, _, _, _ in samples] != list(range(10)):
        raise RuntimeError("Missing encoder samples")
    for _, ok, yy, pp in samples:
        if not (
            ok and yl <= yy <= yh and pl <= pp <= ph and abs(yy - y) <= 14 and abs(pp - p) <= 14
        ):
            raise RuntimeError("Measured limit exceeded")
    if not any("released=1 result=1" in line for line in sink):
        raise RuntimeError("Missing end-of-trial torque/power release")
    last = samples[-1][2:]
    if max(abs(last[0] - gy), abs(last[1] - gp)) > 3:
        raise RuntimeError("Measured endpoint did not settle within 3 raw steps")

    def pair(name):
        matches = [m for line in sink if (m := re.search(rf"{name}=(-?\d+),(-?\d+)", line))]
        if len(matches) != 1:
            raise RuntimeError(f"Missing unique {name} reading")
        return tuple(map(int, matches[0].groups()))

    origin, resting = pair("origin"), pair("resting")
    stages = [
        tuple(map(int, m.groups()))
        for line in sink
        if (
            m := re.search(
                r"align phase=(\d) step=(\d+) from=(\d+),(\d+) target=(\d+),(\d+) actual=(\d+),(\d+)",
                line,
            )
        )
    ]

    def apart(a, b):
        return max(abs(a[0] - b[0]), abs(a[1] - b[1]))

    for phase, start, end in ((0, origin, (y, p)), (1, last, resting)):
        position = start
        for index, step in enumerate(s for s in stages if s[0] == phase):
            _, number, a, b, c, d, e, f = step
            if (
                number != index
                or position != (a, b)
                or apart(position, (c, d)) > 12
                or apart((c, d), (e, f)) > 3
                or any(
                    not (yl <= yy <= yh and pl <= pp <= ph) for yy, pp in ((a, b), (c, d), (e, f))
                )
            ):
                raise RuntimeError("Invalid measured alignment step")
            position = (e, f)
        if position != end:
            raise RuntimeError("Missing alignment encoder endpoint")
    if apart(resting, origin) > 3:
        raise RuntimeError("Receiver did not return to its original position")
    return {
        "txt_crc": received[0],
        "sender_raw": sent[received[0]],
        "receiver_limits": [yl, yh, pl, ph],
        "receiver_pre": [y, p],
        "origin": origin,
        "resting": resting,
        "alignment": stages,
        "target": [gy, gp],
        "samples": [s[2:] for s in samples],
        "measured_displacement": [last[0] - y, last[1] - p],
    }


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("action", choices=("run", "restore", "prepare-receiver", "prepare-sender"))
    cli.add_argument("--tools", type=Path, required=True, help="firmware/ports/esp_idf/tools")
    cli.add_argument("--sender", required=True)
    cli.add_argument("--receiver", required=True)
    cli.add_argument("--backup", type=Path, required=True)
    cli.add_argument("--bundle", type=Path)
    cli.add_argument("--conversation", type=Path)
    cli.add_argument("--sender-host-hint", type=Path)
    cli.add_argument("--receiver-host-hint", type=Path)
    cli.add_argument("--dictionary-hint", type=Path)
    a = cli.parse_args()
    checkout = a.tools.resolve().parents[3]
    if a.backup.resolve() == checkout or checkout in a.backup.resolve().parents:
        cli.error("Keep per-device NVS backups outside the checkout")
    if a.sender.casefold() == a.receiver.casefold():
        cli.error("Use distinct serial ports")
    if a.action == "run" and (not a.bundle or not a.conversation):
        cli.error("Run requires --bundle and --conversation")
    sys.path.insert(0, str(a.tools.resolve()))
    import firmware
    import mod

    boards = (a.sender, a.receiver)
    if a.action.startswith("prepare-"):
        role = a.action.removeprefix("prepare-")
        port = a.sender if role == "sender" else a.receiver
        if role == "sender" and not a.conversation:
            cli.error("Sender requires --conversation")
        bundle = checked_bundle(a.bundle)
        a.backup.mkdir(mode=0o700, parents=True, exist_ok=True)
        with firmware.device_lock(port), Rom(port) as dev:
            dev.host_hint = a.sender_host_hint if role == "sender" else a.receiver_host_hint
            dev.dictionary_hint = a.dictionary_hint
            try:
                record = snapshot(
                    dev,
                    a.backup / role,
                    bundle["partition-table.bin"],
                    a.conversation if role == "sender" else None,
                    firmware,
                    mod,
                )
            finally:
                dev.detach()
                ready = mod.boot_selection(port)
            if list(ready or ()) != list(record["active"]):
                raise RuntimeError("Original firmware did not resume")
            print(f"{role} verified and resumed")
        return
    with ExitStack() as hold:
        for port in sorted(boards):
            hold.enter_context(firmware.device_lock(port))
        devices = [hold.enter_context(Rom(port)) for port in boards]
        for dev, hint in zip(devices, (a.sender_host_hint, a.receiver_host_hint), strict=True):
            dev.host_hint = hint
            dev.dictionary_hint = a.dictionary_hint
        folders = [a.backup / name for name in ("sender", "receiver")]
        if a.action == "restore":
            recover(devices, folders, firmware, mod)
            return
        bundle = checked_bundle(a.bundle)
        if not (a.backup / "receiver/record.json").exists():
            a.backup.mkdir(mode=0o700, parents=True, exist_ok=False)
        touched = []
        trial_folder = Path(tempfile.mkdtemp(prefix="trial-", dir=a.backup))
        try:
            records = []
            for i, (dev, folder) in enumerate(zip(devices, folders, strict=True)):
                if (folder / "record.json").is_file():
                    record = json.loads((folder / "record.json").read_text())
                    if tuple(record["active"]) != mod.boot_selection(dev.port):
                        raise RuntimeError("Receiver selection changed since preflight")
                    parts = layout(dev, record, firmware)
                    for name in REGIONS:
                        blob = dpapi((folder / (name + ".dpapi")).read_bytes(), False)
                        if (
                            i == 0
                            and name == record["active"][0]
                            and mod.unpack(blob)[0] != mod.unpack(a.conversation.read_bytes())[0]
                        ):
                            raise ValueError("Original conversation payload does not match")
                        p = parts[name]
                        if (
                            digest(blob) != record["regions"][name]
                            or dev.checksum(p.offset, p.size) != hashlib.md5(blob).hexdigest()
                        ):
                            raise RuntimeError("Receiver contents changed since preflight")
                    records.append(record)
                    continue
                records.append(
                    snapshot(
                        dev,
                        folder,
                        bundle["partition-table.bin"],
                        a.conversation if i == 0 else None,
                        firmware,
                        mod,
                    )
                )
            if records[0]["chip"] == records[1]["chip"]:
                raise ValueError("Expected two distinct boards")
            for dev, record, role in zip(devices, records, ("main", "follow"), strict=True):
                touched.append(dev)
                install(dev, record, bundle, role, firmware, mod)
                dev.detach()
            with Console(a.sender, trial_folder / "sender-evidence.json") as sender:
                sender.wait(
                    rf"mimic-hil: armed slot={records[0]['trial'][0]} generation={records[0]['trial'][1]}\b"
                )
                sender.wait("radio=ap storage=ram")
                sender.wait("neck-hil: read .* raw=")
                sender.wait("mimic-hil: sent_txt=")
                with Console(a.receiver, trial_folder / "receiver-evidence.json") as receiver:
                    receiver.wait(
                        rf"mimic-hil: armed slot={records[1]['trial'][0]} generation={records[1]['trial'][1]}\b"
                    )
                    receiver.wait("radio=station storage=ram")
                    receiver.wait(r"mimic-hil: released=\d result=\d", 80)
                result = assess(sender.lines, receiver.lines)
            save(trial_folder / "measurements.json", json.dumps(result, indent=2).encode())
            print(json.dumps(result))
        finally:
            if touched:
                recover(devices, folders, firmware, mod)
            else:
                for dev in devices:
                    dev.detach()
                    mod.boot_selection(dev.port)


def recover(devices, folders, firmware, mod):
    errors = []
    for dev, folder in reversed(list(zip(devices, folders, strict=True))):
        try:
            restore(dev, folder, firmware, mod)
        except Exception as err:
            errors.append(f"{dev.port}: {type(err).__name__}: {err}")
    if errors:
        raise RuntimeError("; ".join(errors))


if __name__ == "__main__":
    main()

"""Exercise the physical CoreS3 factory setup, host update and two-slot recovery."""

import argparse
import hashlib
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import firmware
import mod


def wifi_settings(data):
    """Recover only the Wi-Fi string entries selected by stackchan_mod_network.cpp."""
    pages = [data[i : i + 4096] for i in range(0, len(data), 4096)]
    # NVS v2 uses two bits per entry; 10 marks a live record.
    pages = sorted(
        (p for p in pages if p[:4] in (b"\xfe\xff\xff\xff", b"\xfc\xff\xff\xff")),
        key=lambda p: int.from_bytes(p[4:8], "little"),
    )
    namespaces, values = {}, {}
    for page in pages:
        i = 0
        while i < 126:
            entry = page[64 + i * 32 : 96 + i * 32]
            active = (page[32 + i // 4] >> (2 * (i % 4))) & 3 == 2
            if not active:
                i += 1
                continue
            ns, kind, span = entry[:3]
            if not span or i + span > 126:
                raise ValueError("invalid NVS span")
            key = entry[8:24].split(b"\0", 1)[0]
            if ns == 0 and kind == 1:
                namespaces[entry[24]] = key
            elif kind == 0x21:
                n = int.from_bytes(entry[24:26], "little")
                if n > 32 * (span - 1):
                    raise ValueError("invalid NVS string length")
                start = 64 + (i + 1) * 32
                values[ns, key] = page[start : start + n]
            i += span
    allowed = {
        (b"stackchan_cfg", b"wifi_ssid"),
        (b"stackchan_cfg", b"wifi_pass"),
        (b"wifi", b"ssid"),
        (b"wifi", b"password"),
    }
    wifi = {
        (namespaces.get(ns), key): value
        for (ns, key), value in values.items()
        if (namespaces.get(ns), key) in allowed
    }
    if not any(key.endswith(b"ssid") and value.rstrip(b"\0") for (_, key), value in wifi.items()):
        raise ValueError("existing Wi-Fi SSID could not be verified")
    return wifi


def check_boot(device, expected, rejections=(), reasons=None):
    rejected = []
    recovery = {}
    actual = mod.boot_selection(device.port, rejected=rejected, recovery=recovery)
    if reasons is not None and recovery != reasons:
        raise RuntimeError(f"slot diagnostics expected {reasons}, got {recovery}")
    if actual != expected or list(rejections) != rejected:
        raise RuntimeError(
            f"boot expected {expected}, rejected {rejections}; got {actual}, rejected {rejected}"
        )
    print(f"Verified boot {actual}, rejected {rejected}, recovery {recovery}", flush=True)


def flash_bytes(device, part):
    return device.read(part.offset, part.size)


def broken_payload(wasm, generation):
    wire = bytearray(mod.package(wasm, generation))
    wire[-1] ^= 1
    return bytes(wire)


def run(args):
    images, table = firmware.load_release(args.release)
    update, update_table = (
        firmware.load_release(args.update_release) if args.update_release else (images, table)
    )
    if update_table != table:
        raise ValueError("initial and update releases use different partition layouts")
    user, _ = mod.unpack(args.user_mod.read_bytes())
    failure, _ = mod.unpack(args.fail_mod.read_bytes())
    crc_probe, _ = mod.unpack(args.crc_mod.read_bytes())
    incompatible, _ = mod.unpack(args.abi_mod.read_bytes())
    conversation, _ = mod.unpack(args.conversation.read_bytes())
    default, _ = mod.unpack(images["default-behavior.scmod"])
    if (
        len(
            {
                hashlib.sha256(wasm).digest()
                for wasm in (default, user, failure, crc_probe, incompatible, conversation)
            }
        )
        != 6
    ):
        raise ValueError(
            "pass distinct default, user, context-failure, CRC, ABI and conversation MODs"
        )
    with firmware.device_lock(args.port), firmware.Device(args.port) as device:
        if firmware.partitions(device.read(firmware.TABLE, firmware.SECTOR)) != table:
            raise ValueError("test board does not have the release partition layout")
        nvs, dictionary = table["nvs"], table["voice_dict"]
        wifi = wifi_settings(flash_bytes(device, nvs))
        initial_dict = flash_bytes(device, dictionary)
        if not initial_dict.startswith(images["stackchan-ja.aqd"]):
            raise ValueError("release dictionary differs from the board")
        expected_dict = hashlib.sha256(initial_dict).digest()
        slots = [table[s] for s in ("mod_a", "mod_b")]
        backup = Path(tempfile.mkdtemp(prefix="stackchan-mod-backup-", dir=args.backup_dir))
        for p in slots:
            (backup / (p.name + ".bin")).write_bytes(flash_bytes(device, p))
        print(f"Saved the two original MOD slots to {backup}", flush=True)
        try:
            # Invalidate only the MOD headers to simulate an unprovisioned device.
            device.write_many([(p.offset, b"\xff" * firmware.SECTOR) for p in slots])
            firmware.flash_release(device, images, table, True)
            check_boot(device, ("mod_a", 1))
            if getattr(args, "check_default_ui", False):
                ui_test = Path(__file__).with_name("default_behavior_cores3.py")
                default_ui = subprocess.run(
                    [sys.executable, ui_test, "--port", args.port], timeout=180
                )
            got = mod.unpack(flash_bytes(device, slots[0]))
            if got != (default, 1):
                raise RuntimeError("factory MOD differs from release")
            active = mod.install_on_device(device, user)
            check_boot(device, active)
            if mod.unpack(flash_bytes(device, table[active[0]])) != (user, active[1]):
                raise RuntimeError("user package readback mismatch")
            before = [flash_bytes(device, p) for p in slots]
            firmware.flash_release(device, update, table, False)
            check_boot(device, active)
            if before != [flash_bytes(device, p) for p in slots]:
                raise RuntimeError("host update modified a MOD slot")

            rejected = mod.install_on_device(device, failure)
            check_boot(device, active, [rejected])
            original = flash_bytes(device, table[active[0]])
            replaced = mod.install_on_device(device, user)
            if replaced[0] != rejected[0] or flash_bytes(device, table[active[0]]) != original:
                raise RuntimeError("install after fallback replaced the healthy slot")
            check_boot(device, replaced)
            good = table[replaced[0]]
            inactive = next(p for p in slots if p.name != good.name)
            verified_good = flash_bytes(device, good)
            generation = replaced[1] + 1
            device.write(inactive.offset, broken_payload(crc_probe, generation))
            check_boot(device, replaced)
            if flash_bytes(device, good) != verified_good:
                raise RuntimeError("CRC fallback modified the healthy slot")
            print(f"Verified CRC rejection {inactive.name} generation {generation}")
            device.write(inactive.offset, mod.package(incompatible, generation + 1))
            check_boot(device, replaced)
            if flash_bytes(device, good) != verified_good:
                raise RuntimeError("ABI fallback modified the healthy slot")
            print(f"Verified ABI rejection {inactive.name} generation {generation + 1}")
            device.write(good.offset, broken_payload(crc_probe, generation + 2))
            check_boot(
                device,
                None,
                reasons={good.name: "payload checksum", inactive.name: "unsupported MOD ABI"},
            )
        finally:
            try:
                restored = mod.install_on_device(device, conversation)
                check_boot(device, restored)
                if mod.unpack(flash_bytes(device, table[restored[0]])) != (
                    conversation,
                    restored[1],
                ):
                    raise RuntimeError("conversation package differs after restoration")
            except Exception:
                device.write_many(
                    [(p.offset, (backup / (p.name + ".bin")).read_bytes()) for p in slots]
                )
                raise
            if wifi_settings(flash_bytes(device, nvs)) != wifi:
                raise RuntimeError("Wi-Fi settings changed")
            if hashlib.sha256(flash_bytes(device, dictionary)).digest() != expected_dict:
                raise RuntimeError("voice dictionary partition changed")
        print("Verified conversation MOD, Wi-Fi credentials and dictionary after recovery.")
        if getattr(args, "check_default_ui", False):
            default_ui.check_returncode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--release", type=Path, required=True)
    parser.add_argument(
        "--update-release", type=Path, help="optional second host release using the same layout"
    )
    parser.add_argument("--user-mod", type=Path, required=True)
    parser.add_argument("--fail-mod", type=Path, required=True)
    parser.add_argument("--crc-mod", type=Path, required=True)
    parser.add_argument("--abi-mod", type=Path, required=True)
    parser.add_argument("--conversation", type=Path, required=True)
    parser.add_argument("--backup-dir", type=Path, default=None)
    parser.add_argument(
        "--check-default-ui",
        action="store_true",
        help="check the startup splash and face selection on a diagnostic host",
    )
    run(parser.parse_args())


if __name__ == "__main__":
    main()

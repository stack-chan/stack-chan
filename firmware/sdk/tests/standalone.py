"""Rebuild C++17 and C++20 MODs outside the checkout using only the exported SDK."""

import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile

FIRMWARE = Path(__file__).resolve().parents[2]


def main():
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        dist = Path(sys.argv[1])
        package = dist / "mod-sdk.zip"
        tool = FIRMWARE / "ports/esp_idf/tools/mod.py"
        with ZipFile(package) as sdk:
            sdk.extractall(work)
        local = work / "ports/esp_idf/tools/mod.py"
        for cli, unavailable in [(local, "export-sdk"), (local.with_name("firmware.py"), "package")]:
            help_text = subprocess.check_output([sys.executable, cli, "--help"], text=True)
            assert unavailable not in help_text
        compare_builds(work, (tool, local), work / "packages/default_behavior/mod.cpp")
        sample = work / "packages/examples/hello_balloon/mod.cpp"
        for source in sorted((FIRMWARE / "packages/examples").glob("*/mod.cpp")):
            entry = work / source.relative_to(FIRMWARE)
            options = [] if entry == sample else ["--std", "c++20"]
            compare_builds(work, (tool, local), entry, *options)
        sys.path.insert(0, str(local.parent))
        import firmware
        import mod

        images, table = firmware.load_release(dist / "cores3-host.zip")
        flash = bytearray(b"\xff" * (16 << 20))

        class Board:
            port = "mock"

            def read(self, offset, length):
                return bytes(flash[offset : offset + length])

            def write(self, offset, data):
                flash[offset : offset + len(data)] = data

            def write_many(self, regions):
                for region in regions:
                    self.write(*region)

            def slots(self):
                return [table["mod_a"], table["mod_b"]]

        device = Board()
        firmware.flash_release(device, images, table, True)
        dictionary = table["voice_dict"].offset
        before = flash.copy()
        device.write(dictionary + 8192, b"\xff" * (len(images["stackchan-ja.aqd"]) - 8192))
        firmware.flash_release(device, images, table, True)
        assert flash == before
        device.write(dictionary, b"other")
        try:
            firmware.flash_release(device, images, table, True)
        except ValueError:
            assert device.read(dictionary, 5) == b"other"
        else:
            raise AssertionError("setup accepted an unrelated dictionary")
        flash[:] = before
        wasm, _ = mod.unpack((work / "guest.scmod").read_bytes())
        with patch.object(mod, "boot_selection", return_value=("mod_b", 2)):
            installed = mod.install_on_device(device, wasm)
        assert installed == ("mod_b", 2)
        assert [mod.inspect_slot(device.read, slot.offset) for slot in device.slots()] == [1, 2]
        assert mod.update_slot([1, 2], ("mod_a", 1)) == (1, 3)
        device.write(table["nvs"].offset, b"saved")
        before = flash.copy()
        device.write(table["factory"].offset, b"old")
        firmware.flash_release(device, images, table, False)
        assert flash == before

        source = work / "guest.cpp"
        source.write_text(
            '#include "stackchan/mod_abi.h"\n'
            "static_assert(SC_HTTP_AUTH_ELEVENLABS == 0x200u);\n"
            "static_assert(SC_HTTP_AUTH_HUME == 0x400u);\n"
            '#include "stackchan/cascaded_conversation.hpp"\n'
            "sc_turn_state turn{};\n"
            "stackchan::Status launch() {\n"
            "    return sc_turn_apply(&turn, 0, SC_TURN_SUBMIT) ? stackchan::Status::ok({})"
            " : stackchan::Status::err(SC_BUSY);\n}\n"
            "constexpr stackchan::Mod mod{launch};\nSTACKCHAN_MOD(mod)\n"
        )
        compare_builds(work, (tool, local), source)
        scene = work / "scene.cpp"
        scene.write_text(
            '#include "stackchan/scene.hpp"\n'
            "using namespace stackchan;\n"
            "Status launch() {\n"
            "    SceneBuilder<SC_RES_HANDS> scene({500});\n"
            '    return scene.addHand(0, "open").andThen([&] { return scene.build(); })\n'
            "        .andThen([](const SceneDesc& desc) {\n"
            "            return desc.native().event_count == 1 ? Status::ok({}) : Status::err(SC_IO);\n"
            "        });\n"
            "}\n"
            "constexpr Mod mod{launch};\nSTACKCHAN_MOD(mod)\n"
        )
        compare_builds(work, (tool, local), scene, "--std", "c++20")


def compare_builds(work, builders, source, *options):
    outputs = []
    for builder in builders:
        target = work / "guest.scmod"
        subprocess.run(
            [sys.executable, builder, "build", source, *options, "-o", target], check=True
        )
        outputs.append(target.read_bytes())
    assert outputs[0] == outputs[1]


if __name__ == "__main__":
    main()

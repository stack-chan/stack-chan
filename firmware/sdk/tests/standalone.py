"""Rebuild a cascade MOD outside the checkout using only the exported SDK and sample sources."""

import subprocess
import sys
import tempfile
from pathlib import Path
from zipfile import ZipFile

FIRMWARE = Path(__file__).resolve().parents[2]


def main():
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        package = work / "sdk.zip"
        tool = FIRMWARE / "ports/esp_idf/tools/mod.py"
        subprocess.run([sys.executable, tool, "export-sdk", "-o", package], check=True)
        with ZipFile(package) as sdk:
            sdk.extractall(work)
        local = work / "ports/esp_idf/tools/mod.py"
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
        outputs = []
        for builder in (tool, local):
            target = work / "guest.scmod"
            subprocess.run([sys.executable, builder, "build", source, "-o", target], check=True)
            outputs.append(target.read_bytes())
        assert outputs[0] == outputs[1]


if __name__ == "__main__":
    main()

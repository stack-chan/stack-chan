"""Apply a test-only SD provisioning overlay to a disposable source checkout."""

import argparse
import struct
import zlib
from pathlib import Path
from shutil import copyfile


def payload(target, package, mode):
    data = package.read_bytes()
    if len(data) < 20:
        raise ValueError("Incomplete package")
    magic, size, crc, generation, header_crc = struct.unpack_from("<4s4I", data)
    if (magic, size, crc, generation, header_crc) != (
        b"SCM1",
        len(data) - 20,
        zlib.crc32(data[20:]),
        0,
        zlib.crc32(data[:16]),
    ):
        raise ValueError("Expected a valid generation-zero package")
    (target / "payload.inc").write_text(
        f'#define STACKCHAN_SD_SEED {int(mode == "seed")}\n#define STACKCHAN_SD_COMMAND "{mode}"\n'
        "static constexpr unsigned char payload[]={\n"
        + "\n".join(",".join(map(str, data[i : i + 20])) + "," for i in range(0, len(data), 20))
        + "\n};\n"
    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("checkout", type=Path)
    p.add_argument("package", type=Path)
    p.add_argument("mode", choices=("seed", "cleanup"))
    a = p.parse_args()
    root = a.checkout.resolve()
    here = Path(__file__).resolve().parent
    target = root / "firmware/ports/esp_idf/tests/sd_card/portcheck"
    target.mkdir(exist_ok=True, parents=True)
    if target != here:
        for f in ("fixture.inc", "console.hpp"):
            copyfile(here / f, target / f)
    payload(target, a.package, a.mode)
    sd = root / "firmware/ports/esp_idf/target/stackchan_sd_card.cpp"
    include = '#include "../tests/sd_card/portcheck/fixture.inc"'
    if include not in sd.read_text():
        sd.write_text(sd.read_text() + "\n#include <algorithm>\n" + include + "\n")
    host = root / "firmware/ports/esp_idf/main/stackchan_mod.cpp"
    src = host.read_text()
    hook = '#include "../tests/sd_card/portcheck/console.hpp"'
    if hook not in src:
        for old, new in (
            ('#include "touch_console.hpp"', '#include "touch_console.hpp"\n' + hook),
            (
                "    TouchConsoleParser parser;",
                "    stackchan::sd_card::trial::Line sdTrial;\n    TouchConsoleParser parser;",
            ),
            (
                "        for (int i = 0; i < n; ++i)",
                "        for (int i=0; i<n; ++i) sdTrial.feed(bytes[i], modReady.load());\n        for (int i = 0; i < n; ++i)",
            ),
        ):
            if src.count(old) != 1:
                raise ValueError(f"Could not uniquely locate {old!r}")
            src = src.replace(old, new)
        host.write_text(src)


if __name__ == "__main__":
    main()

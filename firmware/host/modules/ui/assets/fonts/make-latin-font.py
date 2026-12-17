"""Build the StackchanLatin font subset used by the pt-BR UI.

Requires fonttools (pip install fonttools). Run from this directory:

    python make-latin-font.py NotoSans-Regular-full.ttf
"""

from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "NotoSans-Regular-full.ttf"

CHARACTERS = "".join(
    [chr(code) for code in range(32, 127)]
    + list("áàâãäéèêëíìîïóòôõöúùûüçñÁÀÂÃÄÉÈÊËÍÌÎÏÓÒÔÕÖÚÙÛÜÇÑ°ºª·×÷–—‘’“”…€£")
)
# Keep the first occurrence of each character so the manifest file is stable.
CHARACTERS = "".join(dict.fromkeys(CHARACTERS))

CHAR_FILE = HERE / "StackchanLatin-chars.txt"
OUTPUT = HERE / "StackchanLatin-Regular.ttf"

CHAR_FILE.write_text(CHARACTERS, encoding="utf-8", newline="\n")

unicodes = "U+0020-007E,U+00A0-00FF,U+0100-017F,U+2013-2014,U+2018-201D,U+2026,U+20AC"
subprocess.run(
    [
        sys.executable,
        "-m",
        "fontTools.subset",
        str(SOURCE),
        f"--unicodes={unicodes}",
        f"--output-file={OUTPUT}",
    ],
    check=True,
)

print(f"wrote {OUTPUT.name} ({OUTPUT.stat().st_size} bytes) and {CHAR_FILE.name} ({len(CHARACTERS)} glyphs)")

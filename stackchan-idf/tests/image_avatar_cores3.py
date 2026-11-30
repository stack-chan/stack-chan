"""Verify the ImageAvatarLite slime pack from the installed C++ MOD."""
from avds_cores3 import ROOT, verify_device
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import zlib

if __name__ == "__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port")
    args=cli.parse_args()
    source=ROOT/"components/expression"
    with tempfile.TemporaryDirectory() as tmp:
        exe=Path(tmp)/("image.exe" if os.name=="nt" else "image")
        subprocess.run(["g++","-std=c++17","-O2","-I",source/"include",source/"image_avatar.cpp",source/"tests/image_avatar.cpp","-o",exe],check=True)
        raw=subprocess.check_output([exe])
    size=320*196*2
    crcs=[zlib.crc32(raw[i:i+size]) for i in range(0,len(raw),size)]
    # Independent Pillow composition of the original six PNG layers, cropped below the AppBar.
    assert crcs == [0x9d22866d,0xbefcaf16,0xc7ff58b4]
    print("ImageAvatarLite reference",*(f"{n:08x}" for n in crcs),flush=True)
    if args.port:
        verify_device(args.port,[*crcs,crcs[0]],crcs)

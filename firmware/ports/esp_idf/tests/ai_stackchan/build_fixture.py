"""Build a speech test MOD with a LAN origin and a fixed fixture credential."""

import argparse
import ipaddress
import subprocess
import sys
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--bind", required=True, type=ipaddress.IPv4Address)
parser.add_argument("--http-port", type=int, default=18752)
parser.add_argument("-o", "--output", required=True, type=Path)
parser.add_argument("--example", choices=("ai_stackchan", "minimal_voice"), default="ai_stackchan")
args = parser.parse_args()
macro = (
    "STACKCHAN_AI_PTT_FIXTURE_ORIGIN"
    if args.example == "ai_stackchan"
    else "STACKCHAN_MINIMAL_FIXTURE_ORIGIN"
)
if (
    not any(
        args.bind in ipaddress.ip_network(network)
        for network in ("10.0.0.0/8", "192.168.0.0/16", "172.16.0.0/12", "127.0.0.0/8")
    )
    or not 0 < args.http_port < 65536
):
    parser.error("Specify the fixture's private IPv4 address and TCP port")
root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    source = Path(directory) / "fixture.cpp"
    source.write_text(
        f'#define {macro} "https://{args.bind}:{args.http_port}"\n'
        f'#include "{(root.parents[1] / "packages/examples" / args.example / "mod.cpp").as_posix()}"\n',
        encoding="utf-8",
    )
    subprocess.run(
        [sys.executable, root / "tools/mod.py", "build", source, "-o", args.output],
        check=True,
    )

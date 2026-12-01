"""Run the Hub scenario and wasm3 loader over a local, synchronous ABI channel."""

import os
import socket
import subprocess
import sys
from pathlib import Path


def main():
    runner, node, package = sys.argv[1:]
    scenario = Path(__file__).with_name("test.mjs")
    guest, host = socket.socketpair()
    with guest, host:
        with subprocess.Popen([runner, package], stdin=guest, stdout=guest) as loader:
            guest.close()
            try:
                fixture = subprocess.run(
                    [node, scenario, package],
                    env={**os.environ, "STACKCHAN_TEST_WASM3_FD": str(host.fileno())},
                    pass_fds=(host.fileno(),),
                    check=False,
                )
            finally:
                host.close()
            return fixture.returncode or loader.wait()


if __name__ == "__main__":
    sys.exit(main())

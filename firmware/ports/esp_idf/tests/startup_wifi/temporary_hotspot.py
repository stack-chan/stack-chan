"""Keep a Windows per-session 2.4 GHz WPA2 hotspot open during a CoreS3 trial."""

import secrets
import subprocess
import time
from contextlib import contextmanager
from ipaddress import IPv4Address
from pathlib import Path


def hotspot_ipv4():
    command = (
        "Get-NetAdapter -IncludeHidden | Where-Object { $_.Status -eq 'Up' -and "
        "$_.InterfaceDescription -like 'Microsoft Wi-Fi Direct Virtual Adapter*' } | "
        "ForEach-Object { Get-NetIPAddress -InterfaceIndex $_.ifIndex -AddressFamily IPv4 } | "
        "Where-Object { $_.AddressState -eq 'Preferred' } | Select-Object -ExpandProperty IPAddress"
    )
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        result = subprocess.check_output(["powershell.exe", "-NoProfile", "-Command", command])
        addresses = {IPv4Address(ip.decode()) for ip in result.split()}
        addresses = {ip for ip in addresses if not ip.is_link_local}
        if len(addresses) == 1:
            return str(addresses.pop())
        time.sleep(0.5)
    raise RuntimeError("The Windows Wi-Fi Direct adapter has no unique hotspot IPv4 address")


@contextmanager
def temporary_hotspot():
    name = b"Stackchan-" + secrets.token_hex(4).encode()
    key = secrets.token_hex(16).encode()
    frame = bytearray((2, len(name), len(key))) + name + key
    script = Path(__file__).with_suffix(".ps1")
    with subprocess.Popen(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-File", script],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        creationflags=subprocess.CREATE_NO_WINDOW,
    ) as worker:
        try:
            worker.stdin.write(name + b"\n" + key + b"\n")
            worker.stdin.flush()
            if worker.stdout.readline().strip() != b"ready":
                raise RuntimeError("Windows could not start the temporary hotspot")
            yield frame
        finally:
            frame[:] = bytes(len(frame))
            worker.stdin.close()
            if worker.wait() != 0:
                raise RuntimeError("Check the reported Windows hotspot error")

"""Run the production DNS-SD socket and wire codec against an independent RFC 6762 UDP peer on PC loopback."""

import socket
import struct
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT.parents[2] / "host/runtime"
GROUP = ("224.0.0.251", 5353)


def name(text):
    return b"".join(bytes([len(s)]) + s.encode("ascii") for s in text.split(".")) + b"\0"


def udp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", 5353))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton("127.0.0.1"))
    s.setsockopt(
        socket.IPPROTO_IP,
        socket.IP_ADD_MEMBERSHIP,
        socket.inet_aton(GROUP[0]) + socket.inet_aton("127.0.0.1"),
    )
    s.settimeout(0.15)
    return s


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp, udp() as s:
        exe = Path(tmp) / "fixture"
        subprocess.run(
            [
                "g++",
                "-std=c++20",
                "-O2",
                "-pthread",
                "-I",
                RUNTIME,
                "-I",
                RUNTIME.parents[1] / "abi/include",
                RUNTIME / "dnssd/service.cpp",
                "-I",
                RUNTIME.parent / "targets/esp_idf",
                RUNTIME.parent / "targets/esp_idf/mdns_socket.cpp",
                ROOT / "tests/socket_fixture.cpp",
                "-o",
                exe,
            ],
            check=True,
        )
        ptr = name("_http._tcp.local")
        instance = name("stackchan._http._tcp.local")
        txt = b"\x07yaw=0.5\x09pitch=-.2"
        query = struct.pack("!6H", 0, 0, 1, 0, 0, 0) + ptr + struct.pack("!2H", 12, 1)
        with subprocess.Popen([exe, "conflict"], stdout=subprocess.PIPE, text=True) as proc:
            assert proc.stdout.readline().strip() == "ready"
            record = (
                name("stackchan.local")
                + struct.pack("!2HIH", 1, 1, 120, 4)
                + socket.inet_aton("127.0.0.2")
            )
            s.sendto(struct.pack("!6H", 0, 0x8400, 0, 1, 0, 0) + record, GROUP)
            assert proc.wait(timeout=3) == 0
        with subprocess.Popen([exe, "publish"], stdout=subprocess.PIPE, text=True) as proc:
            assert proc.stdout.readline().strip() == "ready"
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                s.sendto(query, GROUP)
                try:
                    packet, _ = s.recvfrom(1460)
                except socket.timeout:
                    continue
                if packet[2] & 128 and txt in packet and instance in packet and ptr in packet:
                    break
            else:
                raise AssertionError("No real UDP PTR/SRV/TXT/A response")
            assert proc.wait(timeout=3) == 0
        with subprocess.Popen([exe, "follow"], stdout=subprocess.PIPE, text=True) as proc:
            assert proc.stdout.readline().strip() == "ready"
            while True:
                packet, _ = s.recvfrom(1460)
                if packet == query:
                    break
            # The second RR compresses its full owner name to the SRV owner at byte 12.
            target = struct.pack("!3H", 0, 0, 80) + name("other.local")
            response = (
                struct.pack("!6H", 0, 0x8400, 0, 2, 0, 0)
                + instance
                + struct.pack("!HHIH", 33, 0x8001, 120, len(target))
                + target
            )
            response += b"\xc0\x0c" + struct.pack("!HHIH", 16, 0x8001, 120, len(txt)) + txt
            s.sendto(response, GROUP)
            assert proc.wait(timeout=3) == 0
        print(
            "Real PC multicast: PTR query, SRV/TXT/A advertisement and compressed peer update passed."
        )

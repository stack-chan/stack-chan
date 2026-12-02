"""Exercise a retry over real Wi-Fi and a temporary offline start on the same CoreS3."""

import argparse
import ipaddress
import os
import re
import socket
import struct
import sys
import threading
import time
from contextlib import contextmanager
from pathlib import Path

import serial
from esptool.reset import HardReset

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "hil"))
from drawer_screen_cores3 import Console


class TracePort(serial.Serial):
    def readline(self, *args, **kwargs):
        line = super().readline(*args, **kwargs)
        status = re.search(
            rb"boot-wifi-proof: state=\d+ attempt=\d+ injected=\d+ link=\d+ clock=\d+", line
        )
        if status:
            print(status[0].decode("ascii"), flush=True)
        return line


@contextmanager
def clock_peer(bind, device, matches):
    finished = threading.Event()
    count = [0]
    ignored = [0]
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind((str(bind), 19123))
        sock.settimeout(0.25)

        def serve():
            while not finished.is_set():
                try:
                    request, address = sock.recvfrom(512)
                except TimeoutError:
                    continue
                if (
                    ipaddress.IPv4Address(address[0]) not in device
                    or len(request) < 48
                    or request[0] & 7 != 3
                ):
                    continue
                if not matches(address[0]):
                    ignored[0] += 1
                    continue
                stamp = time.time_ns()
                sec, ns = divmod(stamp, 10**9)
                stamp = struct.pack("!II", (sec + 2208988800) & 0xFFFFFFFF, (ns << 32) // 10**9)
                response = bytearray(48)
                response[:4] = bytes([(request[0] & 0x38) | 4, 2, 6, 0xEC])
                response[12:16] = b"LOCL"
                response[16:24] = response[32:40] = response[40:48] = stamp
                response[24:32] = request[40:48]
                sock.sendto(response, address)
                count[0] += 1

        worker = threading.Thread(target=serve)
        worker.start()
        try:
            yield count
        finally:
            finished.set()
            worker.join()
            print(f"Clock peer replies={count[0]} other_stations={ignored[0]}", flush=True)


def check(console, retry, prepare_profile, check_saved):
    console.port.reset_input_buffer()
    HardReset(console.port, uses_usb=True)()
    console.wait(r"mod-boot: ready slot=", 45)
    for attempt in range(1, 4):
        console.wait(rf"boot-wifi-proof: state=0 attempt={attempt} injected={attempt}\b", 20)
    console.wait(r"boot-wifi-proof: state=1 attempt=3 injected=3\b", 10)
    console.pixel(14, 206, 0x2125)
    console.pixel(170, 206, 0x2125)
    _, absent_screen = console.stable(lambda _: True, 2000)
    if check_saved and not retry:
        console.send("tap 82 206")
        for attempt in range(1, 4):
            console.wait(rf"boot-wifi-proof: state=0 attempt={attempt} injected=3\b", 45)
        console.wait(r"boot-wifi-proof: state=1 attempt=3 injected=3 link=0\b", 45)
        console.pixel(170, 206, 0x2125)
        console.stable(lambda crc: crc == absent_screen, 2000)
        print("Stored profile exhausted three real attempts", flush=True)
    if retry and prepare_profile:
        profile = prepare_profile()
        try:
            console.port.write(profile)
            console.wait(r"boot-wifi-proof: volatile profile accepted")
        finally:
            profile[:] = bytes(len(profile))
    x = 82 if retry else 238
    console.send(f"tap {x} 206")
    if retry:
        console.wait(r"boot-wifi-proof: state=0 attempt=1 injected=3\b", 10)
        result = console.wait(
            r"boot-wifi-proof: state=([12]) attempt=\d+ injected=3 link=(\d) clock=(\d)", 90
        )
        if result[1] == "1":
            console.pixel(170, 206, 0x2125)
            console.stable(lambda crc: crc == absent_screen, 2000)
            raise RuntimeError("The CoreS3 reported that the supplied access point was absent")
        if result[2] != "1" or result[3] != "1":
            raise AssertionError("Startup preceded association and clock synchronization")
    else:
        console.wait(r"boot-wifi-proof: state=3 attempt=0 injected=3 link=0\b", 10)
    console.wait(r"ui-lcd: presented screen=0 bar=1 drawer=0", 12)
    console.send("tap 300 22")
    console.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
    print("Retry reached the face over Wi-Fi" if retry else "Offline reached the face", flush=True)


def check_lan(console, bind, device, prepare):
    def matches(address):
        if device.num_addresses == 1:
            return True
        from windows_wlan import peer_matches

        return peer_matches(address, bind, os.environ["STACKCHAN_HIL_DEVICE_MAC"])

    with clock_peer(bind, device, matches) as requests:
        check(console, True, prepare, False)
        if not requests[0]:
            raise AssertionError("No clock exchange with the trial CoreS3")
        print(f"Local clock requests from the CoreS3: {requests[0]}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--bind", type=ipaddress.IPv4Address)
    parser.add_argument("--device", type=ipaddress.IPv4Network)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--windows-profile", action="store_true")
    source.add_argument("--hotspot", action="store_true")
    parser.add_argument("--check-saved-absent", action="store_true")
    args = parser.parse_args()
    private = tuple(
        ipaddress.ip_network(n) for n in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    )
    if not args.hotspot and (
        not args.bind
        or not args.device
        or not any(args.bind in net and args.device.subnet_of(net) for net in private)
    ):
        parser.error("both endpoints must use private LAN addresses")
    if (args.hotspot or (args.device and args.device.num_addresses > 1)) and not os.environ.get(
        "STACKCHAN_HIL_DEVICE_MAC"
    ):
        parser.error("a DHCP range requires the device identity from the trial runner")
    with TracePort(port=None, baudrate=115200, timeout=0.15) as uart:
        uart.port = args.port
        uart.rts = uart.dtr = False
        uart.open()
        console = Console(uart)
        check(console, False, None, args.check_saved_absent)
        if args.hotspot:
            from temporary_hotspot import hotspot_ipv4, temporary_hotspot

            with temporary_hotspot() as frame:
                gateway = ipaddress.IPv4Address(hotspot_ipv4())
                frame[0] = 3
                check_lan(
                    console,
                    gateway,
                    ipaddress.IPv4Network((gateway, 24), strict=False),
                    lambda: frame,
                )
            return
        from windows_wlan import current_profile

        check_lan(
            console, args.bind, args.device, current_profile if args.windows_profile else None
        )


if __name__ == "__main__":
    main()

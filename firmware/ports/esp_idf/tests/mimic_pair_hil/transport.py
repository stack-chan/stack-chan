import contextlib
import ctypes
import hashlib
import io
import os
import struct
import time
from ctypes import wintypes


class Blob(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("pointer", ctypes.POINTER(ctypes.c_ubyte))]


def dpapi(data, protect):
    if os.name != "nt":
        raise RuntimeError("The hardware runner requires Windows current-user DPAPI")
    raw = ctypes.create_string_buffer(bytes(data))
    source = Blob(len(data), ctypes.cast(raw, ctypes.POINTER(ctypes.c_ubyte)))
    target = Blob()
    api = ctypes.WinDLL("crypt32", use_last_error=True)
    operation = api.CryptProtectData if protect else api.CryptUnprotectData
    if not operation(ctypes.byref(source), None, None, None, None, 1, ctypes.byref(target)):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        return ctypes.string_at(target.pointer, target.size)
    finally:
        ctypes.windll.kernel32.LocalFree(target.pointer)


class Rom:
    def __init__(self, port):
        self.port = port
        self.stub = None
        self.chip = None
        self.hints = {}

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.detach()

    def detach(self):
        if self.stub:
            self.stub._port.close()
            self.stub = None

    def connect(self):
        import esptool
        from serial.tools import list_ports

        if self.stub:
            return self.stub
        deadline = time.monotonic() + 25
        while not any(p.device.casefold() == self.port.casefold() for p in list_ports.comports()):
            if time.monotonic() >= deadline:
                raise OSError("USB serial port did not re-enumerate")
            time.sleep(0.25)
        with contextlib.redirect_stdout(io.StringIO()):
            rom = esptool.detect_chip(self.port, baud=115200)
            try:
                stub = rom.run_stub()
                if stub.CHIP_NAME != "ESP32-S3":
                    raise ValueError("Unexpected chip")
                chip = bytes(stub.read_mac()).hex()
                if self.chip is not None and self.chip != chip:
                    raise ValueError("Device identity changed after USB re-enumeration")
                self.chip = chip
                self.stub = stub
            except BaseException:
                rom._port.close()
                raise
        return self.stub

    def transfer(self, operation):
        import esptool
        import serial

        for attempt in range(5):
            try:
                return operation(self.connect())
            except (OSError, serial.SerialException, esptool.FatalError):
                self.detach()
                if attempt == 4:
                    raise
                time.sleep(0.65 * (attempt + 1))

    def identity(self):
        return self.transfer(lambda stub: bytes(stub.read_mac()).hex())

    def checksum(self, offset, size):
        return self.transfer(lambda stub: str(stub.flash_md5sum(offset, size)).lower())

    def read(self, offset, size):
        if size < 64 * 1024:
            return self.read_wire(offset, size)
        data = bytearray()
        hint = self.hints.get(offset, b"")
        for start in range(0, size, 64 * 1024):
            length = min(64 * 1024, size - start)
            check = self.checksum(offset + start, length)
            prefix = hint[start : start + length]
            for candidate in (
                prefix,
                prefix.ljust(length, b"\xff"),
                prefix.ljust(length, b"\0"),
                bytes(length),
                bytes([255]) * length,
            ):
                if len(candidate) == length and hashlib.md5(candidate).hexdigest() == check:
                    data.extend(candidate)
                    break
            else:
                data.extend(self.read_wire(offset + start, length))
        if hashlib.md5(data).hexdigest() != self.checksum(offset, size):
            raise OSError("Restored flash blocks do not match on-device checksum")
        return bytes(data)

    def read_wire(self, offset, size):
        data = bytearray()
        while len(data) < size:
            length = min(8 * 1024, size - len(data))
            pos = offset + len(data)

            def block(stub, pos=pos, length=length):
                frame = 1024
                stub.check_command(
                    "read flash",
                    stub.ESP_CMDS["READ_FLASH"],
                    struct.pack("<IIII", pos, length, frame, 1),
                )
                data = bytearray()
                while len(data) < length:
                    stub._port.timeout = 5
                    part = stub.read()
                    if len(part) != min(frame, length - len(data)):
                        raise OSError("Unexpected USB flash frame length")
                    data.extend(part)
                    stub.write(struct.pack("<I", len(data)))
                if stub.read() != hashlib.md5(data).digest():
                    raise OSError("USB flash stream checksum mismatch")
                return data

            data.extend(self.transfer(block))
        if hashlib.md5(data).hexdigest() != self.checksum(offset, size):
            raise OSError("Flash read did not match on-device checksum")
        return bytes(data)

    def write_many(self, regions):
        import esptool

        for addr, data in regions:

            def write(stub, addr=addr, data=data):
                with contextlib.redirect_stdout(io.StringIO()):
                    esptool.write_flash(stub, [(addr, data)])
                if str(stub.flash_md5sum(addr, len(data))).lower() != hashlib.md5(data).hexdigest():
                    raise OSError("Flash write checksum mismatch")

            self.transfer(write)

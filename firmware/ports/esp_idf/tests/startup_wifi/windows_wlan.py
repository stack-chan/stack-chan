"""Read the connected personal WLAN into a short-lived USB fixture frame."""

import ctypes as c
import socket
import sys
import xml.etree.ElementTree as ET
from ctypes import wintypes as w


class Interface(c.Structure):
    _fields_ = [("guid", c.c_byte * 16), ("description", w.WCHAR * 256), ("state", w.DWORD)]


def peer_matches(address, bind, expected):
    def packed(ip):
        return int.from_bytes(socket.inet_aton(str(ip)), sys.byteorder)

    mac = (c.c_ubyte * 8)()
    length = w.ULONG(len(mac))
    status = c.WinDLL("iphlpapi").SendARP(packed(address), packed(bind), mac, c.byref(length))
    return not status and bytes(mac[: length.value]).hex() == expected


def current_profile():
    wlan = c.WinDLL("wlanapi")
    handle = w.HANDLE()
    version = w.DWORD()
    interfaces = c.c_void_p()
    attributes = c.c_void_p()
    xml = c.c_void_p()

    def check(status):
        if status:
            raise OSError(status, "Windows WLAN fixture access failed")

    check(wlan.WlanOpenHandle(2, None, c.byref(version), c.byref(handle)))
    try:
        check(wlan.WlanEnumInterfaces(handle, None, c.byref(interfaces)))
        count = w.DWORD.from_address(interfaces.value).value
        devices = (Interface * count).from_address(interfaces.value + 8)
        dev = next((item for item in devices if item.state == 1), None)
        if dev is None:
            raise ValueError("Windows has no connected WLAN")
        size = w.DWORD()
        check(
            wlan.WlanQueryInterface(
                handle, c.byref(dev), 7, None, c.byref(size), c.byref(attributes), None
            )
        )
        profile = w.LPCWSTR(attributes.value + 8)
        flags, access = w.DWORD(4), w.DWORD()
        check(
            wlan.WlanGetProfile(
                handle, c.byref(dev), profile, None, c.byref(xml), c.byref(flags), c.byref(access)
            )
        )
        doc = ET.fromstring(c.wstring_at(xml.value))
        ssid = bytes.fromhex(doc.findtext(".//{*}SSID/{*}hex", default=""))
        secret = doc.find(".//{*}sharedKey")
        if secret is None or secret.findtext("{*}protected") != "false":
            raise ValueError("A readable Windows personal WLAN profile is required")
        key = secret.findtext("{*}keyMaterial", default="").encode()
        if not 1 <= len(ssid) <= 32 or not 8 <= len(key) <= 64 or b"\0" in ssid + key:
            raise ValueError("Unsupported personal WLAN profile")
        return bytearray(b"\x02" + bytes([len(ssid), len(key)]) + ssid + key)
    finally:
        for ptr in (xml, attributes, interfaces):
            if ptr:
                wlan.WlanFreeMemory(ptr)
        wlan.WlanCloseHandle(handle, None)

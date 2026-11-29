"""Read the Find Hub GATT contract from one explicitly selected lab accessory."""

import argparse
import asyncio


async def inspect(address):
    from bleak import BleakClient, BleakScanner

    device = await BleakScanner.find_device_by_address(address, timeout=15)
    if device is None:
        raise ValueError("The selected accessory was not seen during the scan")

    expected = {
        "1234": {"write", "notify"},
        "1235": {"write", "notify"},
        "1236": {"write"},
        "1238": {"read", "write", "notify"},
    }
    async with BleakClient(device) as client:
        service = client.services.get_service("0000fe2c-0000-1000-8000-00805f9b34fb")
        if service is None:
            raise ValueError("Fast Pair service missing")
        for suffix, required in expected.items():
            uuid = f"fe2c{suffix}-8366-4814-8eb0-01de32100bea"
            characteristic = service.get_characteristic(uuid)
            if characteristic is None or not required.issubset(characteristic.properties):
                raise ValueError(f"Missing characteristic or properties for {uuid}")
        actions = service.get_characteristic("fe2c1238-8366-4814-8eb0-01de32100bea")
        challenges = [bytes(await client.read_gatt_char(actions)) for _ in range(2)]
        if any(len(value) != 9 or value[0] != 1 for value in challenges):
            raise ValueError("Invalid Beacon Actions challenge")
        if challenges[0] == challenges[1]:
            raise ValueError("Two reads returned the same challenge")
        service = client.services.get_service("15190001-12f4-c226-88ed-2ac5579f2a85")
        control = service and service.get_characteristic("8e0c0001-1d68-fb92-bf61-48377421680e")
        if control is None or not {"write", "indicate"}.issubset(control.properties):
            raise ValueError("Missing DULT Non-Owner control point or properties")
    print("Verified Fast Pair and DULT characteristics and two fresh challenges")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("address", help="Current BLE address of the controlled CoreS3")
    asyncio.run(inspect(parser.parse_args().address))

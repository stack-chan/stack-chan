# Firmware OTA (host Wi‑Fi update)

CoreS3 and M5StackChan CoreS3 builds split the former `factory` app region into
`ota_0` / `ota_1` plus `otadata`, while keeping the `xs` MOD partition and
`storage` at the same high flash offsets.

## First flash (USB / WebSerial)

The first install that enables OTA **must** rewrite the partition table. Flash
the usual three images from a release bundle or `npm run deploy`:

| Image | ESP32-S3 offset |
| --- | ---: |
| `bootloader.bin` | `0x0` |
| `partition-table.bin` | `0x8000` |
| `xs_esp32.bin` | `0x10000` (`ota_0`) |

After that, later host updates can use Wi‑Fi OTA and leave NVS / `xs` / `storage`
untouched.

## Enable the OTA listener

The device listens only when a non-empty key is configured:

- Preference: `update.key` (optional `update.port`, default `8070`)
- Or host config: `update.key` / `update.port` in `mc/config`

Without a key the listener stays off.

## Upload

From a machine on the same network:

```console
curl -T path/to/xs_esp32.bin "http://IP_DO_ROBO:8070/ota?key=SUA_CHAVE"
```

`PUT` or `POST` with body = the host app image (`xs_esp32.bin`). A matching
`X-OTA-Key` header is also accepted. On success the device reboots into the new
slot after about 1.5 s.

## Notes

- Payload must fit one OTA slot (~7.75 MiB on 16 MiB CoreS3 after carving `xs` /
  `storage` / `otadata`).
- MOD updates still use the `xs` partition tools (`npm run mod` / WebSerial MOD
  installer); they are not this endpoint.
- Classic M5Stack / Core2 bundle targets keep a single `factory` partition.

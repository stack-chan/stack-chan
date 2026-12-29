# CoreS3 Host startup

Use [the SDK startup hook](../../../../sdk/README.md) for a MOD that needs Wi-Fi setup and recovery before its own UI. The Host runs the same settings widgets as the default MOD. The MOD receives the offline choice through `startupOffline()` and owns its screens after `onContextCreated`.

```mermaid
stateDiagram-v2
    [*] --> Select
    Select --> Launch: valid candidate
    Launch --> BLE: screen held at boot
    BLE --> Splash: Back with host startup
    BLE --> Context: Back with custom startup
    Launch --> Context: custom startup
    Launch --> Splash: useHostStartup
    Splash --> Settings: Settings
    Settings --> Splash: Back
    Splash --> SD: Mods
    SD --> Splash: Back at boot
    Splash --> Network: 3 seconds
    Network --> Settings: connection or clock failure
    Network --> Network: Retry
    Network --> Context: online or offline
    Context --> Guest: success
    Launch --> Select: rejected
    Context --> Select: rejected
    Select --> Failure: no working MOD with a valid slot header
    Select --> USB: no valid header
    Guest --> Failure: event failed
    Failure --> RecoverySD: Power or Mods
    RecoverySD --> Failure: Back
    Failure --> Select: restart
    Guest --> Manager: Power with host startup or clean exit
    Manager --> Select: Back
```

An ordinary launch preserves the default MOD and other custom launch hooks. Holding the display during boot opens [BLE setup](../setup/setting-preferences-web.md) for five minutes. Leave setup with Back. An unavailable receiver shows an error.

A MOD that opts in reserves the physical power key. The Host closes the guest before opening the SD manager and retains the active slot and generation until Back. A successful install reboots. Back starts a fresh guest and reuses the network choice only for the same slot and generation. The guest must release audio and connections on close. A failed launch or context callback still tries the other slot. With no valid header, use USB recovery.

## Acceptance checks

From `firmware/ports/esp_idf` run the [CoreS3 workflow](../../../../../.github/workflows/cores3-idf.yml) host launcher fixture. The test drives the SDK callbacks, widget events and boot retry clock with synthetic services.

| Audit | CoreS3 steps | Expected result |
| --- | --- | --- |
| 1 | Boot a MOD using the hook. Open Settings, scan Wi-Fi, select a secured network, then return. Open volume, language and timezone. | The keyboard masks input. Back returns to the splash. Only one splash precedes the guest. |
| 2 | With a test network, exercise missing AP and unavailable SNTP. Try Settings, Retry and Offline. | The failure reason changes. Offline reaches the guest without automatic registration. |
| 3 | Open Mods from the splash. Return, start the guest, press Power and return again. Exercise invalid candidates in a disposable fixture. | SD errors allow Back. A failed candidate falls back. Failure allows recovery and restart. Old taps are discarded. |
| 4 | Hold the screen on reset. Open Web Bluetooth and check for STK. Leave with Back. | Advertising stops. A custom launcher retains its own screen. |
| 5, 17 | Show a complete synthetic URL with a query. Scan it on a phone, then replace it with an oversized payload. | Every byte matches. Failure clears the old QR and shows an error. |

Use test credentials and a disposable SD card for writes. A serial presentation trace does not verify LCD readability, radio reception or phone decoding.

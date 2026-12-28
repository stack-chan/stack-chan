# Device Settings and Web Preferences over BLE

[日本語](./setting-preferences-web_ja.md)

The CoreS3 C++ host implements the BLE preference service used by the [Stack-chan Web Preferences tool](https://stack-chan.github.io/stack-chan/web/preference/), **but the default MOD (`default_behavior`) does not start BLE reception automatically**. Choose the method below that matches what you need to configure.

## Overview of configuration methods

| Method | Works with `default_behavior` out of the box? | Available settings |
| --- | --- | --- |
| On-device touch Settings screen | Yes | Wi-Fi, Volume, Timezone, Language (`ja`, `en`, `zh-CN`) |
| Web Preferences over BLE (`STK`) | Only when a MOD explicitly calls `stackchan::preferenceBle::open()` | 19 NVS keys (Wi-Fi, UI, Driver, TTS, AI, MCP, Timezone) |
| Kconfig (`idf.py menuconfig`) | Yes (build-time) | Fallback Wi-Fi, SNTP server, servo driver selection (`CONFIG_STACKCHAN_SERVO_DRIVER`) |
| MOD API (`stackchan::Preference`) | Custom MODs | Arbitrary NVS domains and keys |

> [!IMPORTANT]
> Unlike the Moddable port, holding button C or touching the screen during boot does **not** launch a BLE preference mode. To open on-device settings, tap **Settings** during the 3-second startup splash screen.

## Method 1: On-device Settings screen (recommended with `default_behavior`)

Use the CoreS3 touch screen for everyday initial setup before installing another MOD:

1. Power on or reset CoreS3 with `default_behavior` installed.
2. While the `Stack-chan[・＿・]` splash screen is displayed (3 seconds), tap **Settings** (bottom right).
3. Select the item to configure:
   - **Wi-Fi**: Tap **Scan**, choose a network, and enter its password on the on-screen keyboard. When not connected, the secondary button is labeled **Offline** and opens the confirmation screen to clear saved Wi-Fi credentials and boot offline (**Clear and Start**). When already connected (online), that same button changes to **Start** and boots normally without clearing Wi-Fi credentials.
   - **Volume**: Drag the slider and release to save.
   - **Timezone**: Scroll and select your city/timezone.
   - **Language**: Choose `日本語` (`ja`), `English` (`en`), or `简体中文` (`zh-CN`).
4. Tap the back button to return to the splash screen and continue booting.

### Verify on-device settings

- After returning from Settings, verify the UI language and status bar clock reflect your selection.
- Reboot CoreS3 and confirm it reconnects to the saved Wi-Fi network (or boots offline without prompting if you cleared Wi-Fi).

## Method 2: Web Preferences over BLE (requires a BLE-enabled MOD)

The C++ host provides the Nordic UART Service (`6e400001-b5a3-f393-e0a9-e50e24dcca9e`, RX `6e400002-...`, TX `6e400003-...`) advertising the device name **`STK`**, matching the protocol used by `https://stack-chan.github.io/stack-chan/web/preference/`.

### Prerequisites

- A browser supporting the Web Bluetooth API (such as Chrome or Edge on desktop or Android)
- A CoreS3 C++ host built with NimBLE enabled (enabled by default via [`sdkconfig.beacon.defaults`](../../sdkconfig.beacon.defaults))
- A MOD that explicitly opens and polls [`stackchan::preferenceBle`](../../../../sdk/core/include/stackchan/preference_ble.hpp):
  - Call `stackchan::preferenceBle::open()` to start advertising **`STK`** and open a **5-minute (300 s)** write window.
  - Call `stackchan::preferenceBle::poll()` periodically to process incoming JSON payloads and inspect `sc_pref_ble_status` (`connected` and change flags `SC_PREF_LANGUAGE_CHANGED`, `SC_PREF_VOLUME_CHANGED`, `SC_PREF_TIMEZONE_CHANGED`).
  - Call `stackchan::preferenceBle::close()` when finished.

### Steps

1. Enter the BLE preference state in your MOD so it calls `stackchan::preferenceBle::open()`.
2. Open `https://stack-chan.github.io/stack-chan/web/preference/` in Chrome or Edge.
3. Click **Connect with BLE** and select **`STK`** in the browser picker.
4. Edit the desired fields and click **Save** within 5 minutes of opening the BLE session.
5. Wait for the browser status indicator to confirm the preferences were updated.

### Verify BLE updates

- Check that the browser displays a success status without disconnection errors.
- On the device, verify that `preferenceBle::poll()` reports `connected != 0` during the session and raises change flags when `ui.language`, `tts.volume`, or `time.timezone` is modified, or read back saved keys with [`stackchan::Preference::get`](../../../../sdk/core/include/stackchan/preferences.hpp).

## Key compatibility and restrictions

The C++ BLE preference receiver ([`preference_receiver.hpp`](../../../../runtime/preference_receiver.hpp) and [`stackchan_preference_ble.cpp`](../../target/stackchan_preference_ble.cpp)) enforces the following behavior:

### Supported keys (19 keys)

| Group | Keys accepted by the C++ host | Notes |
| --- | --- | --- |
| Wi-Fi | `wifi.ssid`, `wifi.password` | Saved to NVS (`stackchan_cfg` and `wifi`). Secret readback withheld over unauthenticated BLE. |
| UI | `ui.type`, `ui.language` | `ui.language` triggers `SC_PREF_LANGUAGE_CHANGED`. |
| Driver | `driver.type`, `driver.baudrate`, `driver.offsetPan`, `driver.offsetTilt` | `driver.type` is read-only unless `CONFIG_STACKCHAN_SERVO_DRIVER="preferences"`. `driver.baudrate` has no dedicated input in the current Web UI. |
| TTS | `tts.type`, `tts.host`, `tts.port`, `tts.token`, `tts.volume`, `tts.voice`, `tts.speed` | `tts.volume` triggers `SC_PREF_VOLUME_CHANGED`. `tts.speed` has no dedicated input in the current Web UI. |
| AI / MCP | `ai.token`, `ai.context`, `mcp.token` | Tokens are write-only over unauthenticated BLE. |
| Time | `time.timezone` | Triggers `SC_PREF_TIMEZONE_CHANGED`. Not exposed in the current Web UI form. |

### Unsupported keys and security constraints

- **Muse keys ignored**: `ai.geminiToken` and `muse_sdk.sdk_token` from the Web Preferences UI are not supported by the C++ host and are ignored.
- **Secret values are not read back**: `wifi.password`, `ai.token`, `mcp.token`, and `tts.token` are only notified if the BLE connection is both encrypted and authenticated. Over standard unauthenticated Web Bluetooth connections, saved secrets appear blank; leave them empty unless you intend to overwrite them.
- **`driver.type` is locked by default**: Unless the host is compiled with `CONFIG_STACKCHAN_SERVO_DRIVER="preferences"`, the host reports `driver.type` with `"readOnly": true` and ignores writes to it. See [Building and flashing](./flashing-firmware.md#servo-driver-selection-config_stackchan_servo_driver) for servo driver selection.
- **Session limits**: The BLE write window closes automatically 5 minutes (`300000 ms`) after `open()`, incoming JSON payloads are capped at 4096 bytes, and incomplete fragmented writes time out after 3 seconds.

## Next steps

- [Building and flashing host and MODs](./flashing-firmware.md)
- [MOD implementation guide](../mod/implementation-guide.md)
- [MOD SDK and ABI reference](../mod/api.md)
- [Standalone C++ MOD SDK guide](../../../../sdk/README.md)

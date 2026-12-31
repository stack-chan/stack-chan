# C++ Host for CoreS3 (Experimental)

[日本語](./README_ja.md)

This port handles the CoreS3 LCD, touch input, audio, and connectivity in C++ on ESP-IDF 6.1, rendering the face and hands with ShapoGFX. The existing [Moddable port](../moddable/README.md) distribution channel is unchanged. You can download `stack-chan-cores3-cpp` from the GitHub Actions workflow **CoreS3 C++ host**.

## Documentation

- [Documentation index](./docs/README.md) ([日本語](./docs/README_ja.md))
- [Environment setup](./docs/setup/getting-started.md) ([日本語](./docs/setup/getting-started_ja.md))
- [Building and flashing](./docs/setup/flashing-firmware.md) ([日本語](./docs/setup/flashing-firmware_ja.md))
- [Web firmware installer compatibility](./docs/setup/flashing-firmware-web.md) ([日本語](./docs/setup/flashing-firmware-web_ja.md))
- [Configuring preferences and Web Preferences](./docs/setup/setting-preferences-web.md) ([日本語](./docs/setup/setting-preferences-web_ja.md))
- [C++ MOD implementation guide](./docs/mod/implementation-guide.md) ([日本語](./docs/mod/implementation-guide_ja.md)) — building custom `.cpp` MODs, CoreS3 inputs (LCD tap, face buttons, power button, head touch), and recipes
- [C++ MOD API reference](./docs/mod/api.md) ([日本語](./docs/mod/api_ja.md)) — `stackchan::Mod` callbacks, `StackchanContext`, touch/input routing, and ABI v1 limits
- [Standalone C++ MOD SDK package guide](../../sdk/README.md) — prebuilt `mod-sdk.zip` setup and bundled sample list

## Distribution artifacts

Extract the outer archive and run `sha256sum --check SHA256SUMS`. Extract `mod-sdk.zip` and place `cores3-host.zip` from the same build into the extracted directory. Follow the [SDK instructions](../../sdk/README.md) to run initial device setup, update the host firmware, and try bundled sample MODs. To write and build your own `.cpp` MOD from any file path (`python3 ports/esp_idf/tools/mod.py build path/to/my_mod.cpp -o my_mod.scmod`), start with the [C++ MOD implementation guide](./docs/mod/implementation-guide.md) and [C++ MOD API reference](./docs/mod/api.md).

## Build and verification

Prepare a Linux environment with ESP-IDF 6.1, Git, Node.js 22, and a C++20-capable `g++`, then run the following from the repository root:

```sh
cd firmware/ports/esp_idf
python prepare.py
idf.py build
python tests/host_components.py build
python tests/avatar3d.py
```

The first run fetches pinned revisions of third-party dependencies and applies the wasm3 patch. LovyanHAL uses an unmodified upstream revision. The last two commands verify component link boundaries and run PC-side rendering and input tests without physical hardware.

The build output is `build/stack-chan-host.bin`. It uses a dedicated [partition layout](./partitions.csv) and offline voice dictionary, and cannot be used as an update binary for the Moddable port.

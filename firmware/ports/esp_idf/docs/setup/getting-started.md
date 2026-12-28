# Environment Setup

[日本語](./getting-started_ja.md)

The CoreS3 C++ port splits development into two independent toolchains: building the **ESP-IDF host firmware** and building **WebAssembly C++ MODs** (`.scmod`). You only need the tools for the track you plan to work on.

## Supported hardware and scope

- **Supported board**: M5Stack CoreS3 / M5StackChan CoreS3 (`IDF_TARGET=esp32s3` is enforced by [`CMakeLists.txt`](../../CMakeLists.txt)).
- **Unsupported boards**: M5Stack Basic and M5Stack Core2 are not supported by this port. Use the [Moddable port](../../../moddable/README.md) for those boards.
- **Connection**: A data-capable USB Type-C cable connected to CoreS3's built-in USB Serial/JTAG port.

## Choose your setup track

| Goal | Required tools | ESP-IDF required? |
| --- | --- | --- |
| Build `.scmod` MOD packages only | Python 3.10+, wasm32-capable `clang++`, matching `wasm-ld` (`clang` + `lld` on Ubuntu) | No |
| Flash prebuilt host / install MODs | Python with `esptool` and `pyserial` (such as the ESP-IDF 6.1 Python environment) | Python env only |
| Build CoreS3 C++ host from source | Linux, ESP-IDF 6.1 (`>=6.1.0,<6.2.0`), Git, Node.js 22, C++20-capable `g++` | Yes |
| Package release bundle (`cores3-host.zip` + `mod-sdk.zip`) | Host build tools + `clang` and `lld` | Yes |

## Track 1: MOD development without building the host

If you only want to write and test C++ MODs against a prebuilt host:

1. Download the `stack-chan-cores3-cpp` artifact from the GitHub Actions workflow **CoreS3 C++ host** (or use a local clone of this repository).
2. Verify the downloaded archive checksums and extract `mod-sdk.zip`:

   ```sh
   sha256sum --check SHA256SUMS
   unzip mod-sdk.zip -d stack-chan-sdk
   cp cores3-host.zip stack-chan-sdk/
   ```

3. Install Python 3.10+ and matching `clang` / `lld` packages that support `--target=wasm32`:

   ```sh
   # Ubuntu / Debian
   sudo apt-get update
   sudo apt-get install -y clang lld python3
   ```

   [`tools/mod.py`](../../tools/mod.py) invokes `clang++` by default, or automatically uses the bundled `clang++` if `em++` is on `PATH`. You can override either tool with `--compiler` and `--linker`.

4. To flash `cores3-host.zip` or `.scmod` files to a CoreS3, prepare a Python environment that has `esptool` and `pyserial` installed (for example, by activating ESP-IDF 6.1).

See the [standalone SDK guide](../../../../sdk/README.md) for the list of bundled examples.

## Track 2: Host firmware build environment

Host builds are verified on Linux (Ubuntu 24.04) with ESP-IDF 6.1 (`espressif/idf:v6.1`). Native Windows and macOS host builds are not covered by CI.

### Option A: Official ESP-IDF 6.1 container (recommended for Linux)

The CI workflow runs inside `espressif/idf:v6.1` with Node.js 22 added:

```sh
docker run --rm -it \
  -v "$PWD":/workspace -w /workspace \
  espressif/idf:v6.1 bash
```

Inside the container, install Node.js 22 (required by the default `stackchan_wakenet` component to package WakeNet assets unless `-DSTACKCHAN_ENABLE_WAKENET=OFF` is passed) and `clang` / `lld` if you also plan to build MODs or release bundles.

> [!NOTE]
> USB device passthrough into Docker containers is unreliable on Windows (WSL) and macOS. On those hosts, build the artifacts in the container and flash them from the host OS with [`tools/firmware.py`](../../tools/firmware.py) and [`tools/mod.py`](../../tools/mod.py).

### Option B: Local Linux installation

1. Install ESP-IDF 6.1 (`>=6.1.0,<6.2.0` as required by [`main/idf_component.yml`](../../main/idf_component.yml)) and load its shell environment:

   ```sh
   source "$IDF_PATH/export.sh"
   ```

2. Ensure the following host tools are available on `PATH`:
   - `git`
   - `node` v22 (runs `components/stackchan_wakenet/package-model.mjs` during CMake build)
   - `g++` with C++20 support (used by [`tests/avatar3d.py`](../../tests/avatar3d.py))
   - `clang++` and `wasm-ld` (needed to compile `default_behavior` and other C++ MODs)

### Fetch pinned dependencies

Run [`prepare.py`](../../prepare.py) from `firmware/ports/esp_idf` before the first configure:

```sh
cd firmware/ports/esp_idf
python prepare.py
```

`prepare.py` fetches exact pinned commits into subdirectories of `firmware/ports/esp_idf` and applies required patches:

- `.webrtc` (`esp-webrtc-solution`, sparse checkout of `components/esp_peer`)
- `.shapo-gfx` (`shapo-gfx`, pinned by [`shapo-gfx.rev`](../../shapo-gfx.rev); override with `STACKCHAN_SHAPOGFX_SOURCE`)
- `LovyanHAL` (patched with `components/board/cores3-shared-buses.patch` and `components/board/cores3-spi-settle.patch`)
- `.wasm3` (`wasm3`, patched with `components/mod_loader/wasm3-dispatch.patch`)
- `.dr_libs` (`dr_libs`)
- `.expected` (`TartanLlama/expected`)

### Updating dependencies after pulling changes

Whenever `prepare.py`, `shapo-gfx.rev`, or board/wasm3 patches change in the repository, re-run `python prepare.py` inside `firmware/ports/esp_idf`. The script fetches any new pinned revisions and skips patches that are already applied verbatim. If a previously applied patch conflicts with an updated revision or patch file and `prepare.py` fails, preserve any local changes you need and re-run `python prepare.py` in a fresh, clean working tree (or after moving the affected dependency directory aside so it is recreated cleanly).

## Verify the environment

### 1. Check tool versions

```sh
idf.py --version
node -v
g++ --version
clang++ --version
wasm-ld --version
```

Confirm that ESP-IDF reports `6.1.x`, Node.js reports `v22.x`, and `clang++` / `wasm-ld` share the same major version.

### 2. Verify a MOD build (no ESP-IDF or hardware required)

From `firmware/` (or the extracted `mod-sdk.zip` directory):

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/hello_balloon/mod.cpp -o /tmp/hello.scmod
```

Success produces `/tmp/hello.scmod` without errors. To verify a C++20 MOD using `SceneBuilder`, pass `--std c++20`:

```sh
python3 ports/esp_idf/tools/mod.py build packages/examples/ai_conversation/mod.cpp --std c++20 -o /tmp/ai.scmod
```

### 3. Verify the host build and PC checks (no hardware required)

From `firmware/ports/esp_idf` with ESP-IDF 6.1 loaded:

```sh
python prepare.py
idf.py build
python tests/host_components.py build
python tests/avatar3d.py
```

Expected results:

- `idf.py build` produces `build/stack-chan-host.bin`.
- `python tests/host_components.py build` exits `0` and prints:
  `CoreS3 uses LovyanHAL and local board, speech and servo components`
- `python tests/avatar3d.py` compiles and runs the RGB565 band renderer and input tests on the host PC and exits `0`.

## Next steps

- [Build and flash host and MODs](./flashing-firmware.md)
- [Web firmware installer compatibility and CLI alternative](./flashing-firmware-web.md)
- [Device settings and Web Preferences over BLE](./setting-preferences-web.md)
- [CoreS3 C++ Port Documentation index](../README.md)

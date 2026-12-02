# Stack-chan firmware

This directory holds the shared firmware layers and the target port entrypoints.

## Directory layout

| Path | Role |
| --- | --- |
| [`abi/`](./abi/) | Versioned C ABI headers shared between hosts and `.scmod` guest modules. |
| [`core/`](./core/) | Portable C and C++ logic for conversation turns, neck trajectory, and AVDS expression rendering. |
| [`drivers/`](./drivers/) | Shared hardware drivers. |
| [`packages/`](./packages/) | C++ guest MOD sources for the ESP-IDF port. |
| [`runtime/`](./runtime/) | Host runtime services for installed MODs and local peers. |
| [`sdk/`](./sdk/) | C++ SDK headers for guest MODs. |
| [`vendor/`](./vendor/) | Vendored snapshots and wire contracts (`stackchan-voice`, `stack-chan-dock`). |
| [`ports/moddable/`](./ports/moddable/README.md) | Moddable SDK host, TypeScript and JavaScript modules, MOD examples, and npm scripts. |
| [`ports/esp_idf/`](./ports/esp_idf/README.md) | ESP-IDF C++ host, wasm3 MOD loader, native tests, and hardware tools. |

See [the shared-core architecture](./ports/esp_idf/architecture.md) for the cross-port layering model.

## Running commands

The `firmware/` root has no `package.json` or wrapper scripts. Run build and test commands from the port entrypoint you are working on.

- For Moddable host, MODs, and JS/TS tests, run npm scripts inside `firmware/ports/moddable/`.
- For ESP-IDF host, C++ MODs, and Python quality checks, run `idf.py` and Python tools inside `firmware/ports/esp_idf/`.

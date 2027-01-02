# Meaningless TV: scoped child Wasm PoC

The installed C++ MOD owns the catalog, HTTP request, deadline, byte length and expected SHA-256. Each downloaded raw Wasm artifact has the existing exports stackchan_abi_version and stackchan_event; no child-specific loader or naked native code. The host adds a generic, opt-in child module capability. Neither the host nor child knows television channels.

The parent grants its current MainScreen session and a rectangle/glyph canvas or 3D permission. A child gets an independent Wasm VM, 128 KiB linear-memory limit, 8 KiB interpreter stack, 750,000 weighted gas units/event, at most 64 KiB immutable Wasm (small scalar MVP profile: bounded types/functions/locals/globals/data and 1–2 memory pages; no tables, start function or custom sections; child packaging removes LLVM 18's unused fixed empty table), one successful canvas submission per event. The parent can opt into SC_CHILD_SCENE3D as well; only the granted SC_MAIN_CANVAS or SC_MAIN_SCENE3D may reach the child dispatch. The supplied virtual session must be 1; native host rewrites it to the exact parent-owned screen session after successful event execution. Reject other operations, nested children, borrowed sprites, invalid geometry, transparent expensive draws and excess area. A failed or forbidden event never commits its staged frame. Existing installed MOD limits and imports are unchanged. Main screen replacement and parent close release child runtime. No child close callback is needed because the child owns no external handles. The copied canvas frame belongs to the parent, which can clear or replace it. Wasm3 parser/compiler metadata is not included in the linear-memory cap; scalar profile admission bounds common count/size risks, but this PoC does not claim a complete native-parser sandbox for arbitrary unaudited binaries.

Parent controls 20fps timer and 5s channel dwell, tap to zap, and skips failure. Catalog is generated from actual binaries; production parent accepts only built-in fixed HTTPS URLs and SHA-256, no redirect or arbitrary URL. A loopback HTTP fixture is a separate compile-time configuration. Parent uses the current host HTTP ABI (synchronous operations); deadline is checked before/after every operation, but cannot interrupt a blocked native HTTP call. Physical startup, display/render latency and native networking require separate evaluation. PC budget numbers are not ESP32 guarantees.

Acceptance: run actual Wasm3 loader and native shared MiniCanvas draw with the same child images and parent control path. Test invalid module, wrong/supplied hash, forbidden import (network/camera/servo/children), out-of-bounds memory, gas exhaustion, a second render in one event, stale screen session, close and ordinary MOD regression. Report cold acquisition vs prepared switch, frame percentiles and rendered frames. No real hardware, remote deployment or purchased services.

## Reproduce (PC only)

From the repository root, using an already prepared compatible Stack-chan SDK/Wasm3/ShapoGFX checkout and wasm32 Clang:

```sh
bash firmware/packages/examples/meaningless_tv/test.sh /tmp/meaningless-tv-fixture /path/to/prepared-stackchan /path/to/clang++
```

The fixture starts its HTTP server on loopback only (127.0.0.1:18765); it does not contact a production service, flash hardware, or use paid APIs. It constructs both parent and child using the actual loader, receives the actual raw child artifacts by HTTP, and presents frames using the actual DrawerModel/mini-canvas and shared drawDrawer renderer. Full ESP-IDF InstalledMod build and physical-device behavior remain unverified. The native fixture replaces the actual Host HTTP bridge with a bounded local curl fetch to isolate the protocol and drawing path. The ordinary installed guest loader retains its original 512KiB/16KiB stack/2M limits.

To create a player for a separately approved HTTPS distribution, rebuild with a trusted origin; host changes must also be built and installed before this MOD is usable. A fixed catalog of paths, lengths and SHA-256 values is compiled into the parent. The generated JSON, raw Wasm and .scmod are in the output directory. Serve only the artifact Wasm files at the corresponding paths; the player will not follow redirects or accept a different digest. Do not install the fixture player as production firmware (it deliberately uses the PC-only loopback URL). No remote deployment is performed by this example.

```sh
python3 firmware/packages/examples/meaningless_tv/build.py --compiler /path/to/clang++ --out /tmp/tv-dist --origin https://your-approved-origin.example
```

The child profile is intentionally a small scalar graphics subset, not a general-purpose hostile-code security boundary. Default builds now render true opaque 3D geometry through MainScene3D and the host's ShapoGFX. Use --legacy-2d to build the original 2D scenes. See the [3D drawing API](../../../ports/esp_idf/docs/mod/scene3d_ja.md). Frame pacing uses parent timers at 50ms. Actual network timeout and LCD pacing must be verified on the target.

The 3D renderer reserves three 320×196 RGB565 image slots and a 128 KiB ShapoGFX arena only when a 3D screen first presents. Pixel slots remain immutable while the render task holds them, and the native renderer has a single non-blocking writer. The arena and pixels are not replicated in the guest. No full ESP32 host link or physical performance claim is made by the PC test.

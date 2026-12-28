# Rendering architecture and performance verification (C++ host)

The CoreS3 C++ host does not use Moddable Piu. Instead, it renders 320×240 RGB565 frames directly from a dedicated FreeRTOS task using an internal-RAM band buffer, LovyanHAL SPI strip pipelining, and pinned ShapoGFX 2D/3D primitives. This document summarizes the performance constraints of that pipeline and how to verify rendering speed and correctness on both PC and hardware.

## Pipeline architecture and memory budgets

The render loop runs in `renderTask` ([stackchan_mod.cpp](../../main/stackchan_mod.cpp)) on a **40 ms cadence (25 fps target)** using `xTaskDelayUntil`, with a 10,240-byte stack at priority 2 (pinned to Core 1 by default, or Core 0 when `CONFIG_STACKCHAN_LIVE_PEER=y` so CPU-bound rendering stays off the WebRTC/Opus core).

| Stage | Implementation | Budget / optimization |
| --- | --- | --- |
| Band buffer | `pixels` in [stackchan_mod.cpp](../../main/stackchan_mod.cpp) | Static `320 × 30` `uint16_t` (19,200 bytes) in internal RAM; renders 8 horizontal strips per frame without requiring a full-frame internal buffer |
| Dirty-area culling | `BandUpdate` in [band_update.hpp](../../main/band_update.hpp) | Scans rows in 8-pixel chunks (`uint32_t[4]`), unions prior and current non-background bounds, skips unchanged bands, and falls back to full-band transfer only above 90% coverage or on background/width/force change |
| Drawer split transfer | `DrawerModel::snapshot()` in [drawer_model.cpp](../../components/expression/drawer_model.cpp) | Returns `DrawerUpdate::panelFirst`, `faceOnly`, or `full`; when the Drawer is open (`x >= 160`), the right panel flushes once and subsequent face ticks redraw/transfer only the left 160 columns |
| LCD SPI transfer | `lcd::Frame` in [cores3_lcd.cpp](../../main/cores3_lcd.cpp) | LovyanHAL `StripSession` (`10` rows × `3`-deep pipeline), byte-swapping RGB565 on commit while holding `board::spiBus()` |
| ShapoGFX 2D/3D | [shapo-ui.cmake](../../shapo-ui.cmake) / [avatar3d.cpp](../../main/avatar3d.cpp) | Pinned ShapoGFX (`RGB565=1`) with unused 2D features compiled out (`LVGL_FONT=0`, `TRANSFORM=0`, `ANTIALIAS=0`, `RIG=0`, `TEXT_EFFECT=0`). `Frame` (`320×240` + `InkRow` spans) lives in PSRAM; the 460,800-byte 3D rotation `Layers` arena is allocated lazily in PSRAM only when rotated and released on unrotated revision changes; hand tiles are cached across matching poses |
| Static assets | `components/expression/*.bin` | Embedded in `.rodata` (`sprites.bin`, `face_masks.bin`, `drawer_font.bin`, `settings_font.bin`, `balloon.bin`, `task_indicator.bin`) |

## Performance guidelines for host and MOD code

- **Avoid per-frame allocations**: Reuse static buffers (`pixels`, `DrawerSnapshot`, `BalloonLayout`) in `renderTask`. Optional PSRAM allocations (`avatar3d::Frame`, `Layers`, USB caption layout) must tolerate allocation failure and degrade cleanly (for example, `avatar3d` falls back to the classic 2D face if PSRAM is exhausted or 3D triangle/span buffers overflow).
- **Use host timelines for smooth UI motion**: Drive widget coordinate transitions through `ctx.ui.createTimeline()` and `TimelineHandle::bindX()` / `bindY()` ([timeline.hpp](../../../../sdk/core/include/stackchan/timeline.hpp), backed by [animation_timelines.hpp](../../components/expression/include/stackchan/animation_timelines.hpp)) so `renderTask` interpolates positions directly instead of rebuilding widget trees from WASM every tick.
- **Avoid redundant text or palette invalidations**: `DrawerModel::setWidgetLabel()` skips incrementing `widgetRevision` when the label string is unchanged. Keeping the default monochrome face palette (`0xffff` on `0x0000`) enables fast per-row ink clearing in `avatar3d` instead of full-frame recoloring.
- **Cooperate with SPI and live audio**: Never hold `board::spiBus()` or `board::i2cBus()` across blocking waits. Under `CONFIG_STACKCHAN_LIVE_PEER=y`, `renderTask` already yields (bounded to 150 ms) when queued live capture reaches 80 ms so Opus encoding is not starved.

## PC-side verification (`tests/avatar3d.py`)

No device is required to verify band compositing, dirty-rect parity, Drawer split transfers, and ShapoGFX rendering. From `firmware/ports/esp_idf` on Linux with `g++` (C++20):

```sh
cd firmware/ports/esp_idf
python prepare.py
python tests/avatar3d.py
```

[avatar3d.py](../../tests/avatar3d.py) compiles and executes [avatar3d.cpp](../../tests/avatar3d.cpp) against the actual `main/avatar3d.cpp`, `main/band_update.hpp`, `components/expression/*.cpp`, embedded `.bin` assets, and pinned ShapoGFX sources. It checks:

- `splitDrawerTransfer`: left-half face updates preserve right-half Drawer pixels and omit unchanged bands.
- 28 pixel-exact front-face comparisons against classic `drawFace`, plus rotate, pinch, double-tap reset, and PSRAM storage accounting (`Front storage` vs. rotated `Scene storage`).
- 1,200 frames of Drawer auto-play verifying incremental `BandUpdate` transfers match full-frame rendering byte-for-byte, printing `LCD pixels <sent> versus <baseline> band pixels`.
- Reaction rigs (`clap`, `thinking`, `rock-paper-scissors`, 14 props, 5 effects), tracked hand tile caching, `VisualTrack` interpolation, inverted palette rendering, and classic fallback.

To run the PC micro-benchmark (5 trials × 60 frames across classic, 3D face, Think, Clap, Guitar, DJ, and DJ+Drawer) and optionally dump raw RGB565 scene frames, pass an output path and a third argument:

```sh
python tests/avatar3d.py /tmp/avatar3d-scenes.rgb565 bench
```

Also verify after `idf.py build` that LovyanHAL and local components (not legacy M5GFX/M5Unified) are linked:

```sh
python tests/host_components.py build
```

## On-device measurement

### MOD frame-window API (available in standard builds)

Any MOD can measure actual presented frames over an interval using [mod.hpp](../../../../sdk/core/include/stackchan/mod.hpp) without special Kconfig flags:

- `ctx.ui.beginFrameWindow()` / `ctx.ui.endFrameWindow()` returns `sc_frame_window` (`frames`, `elapsed_us`, `first_us`, `last_us`, `max_gap_us`).
- `ctx.ui.renderedFrames()` returns the cumulative presented frame counter.

### Serial profiler (`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`)

Build with `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y` ([Kconfig.projbuild](../../main/Kconfig.projbuild)) and send one-line commands over USB Serial/JTAG ([touch_console.hpp](../../main/touch_console.hpp)):

- **`bench <mode> 0`** (`1`=classic, `2`=3D face, `3`=rotating 3D face, `4`=Think, `5`=Guitar, `0`=stop): Logs `avbench` every 2 seconds with frame count `n`, `draw` µs, total `lcd` µs, `slow` frames (> 40,000 µs), `idle` counter, free internal `ram`, free `ps` (PSRAM), and render task `stack` high-water mark.
- **`scrl <mode> 0`** (`1`=normal incremental scroll, `2`=forced full redraw, `0`=stop): Logs `ui-scroll` with `read_us`, `apply_us`, `render_us`, `lcd_us`, `full`, and `scroll` per update.
- **`edge <mode> <y>`** (`0`/`1`=track Drawer edge color at row `y`, `2`=stop): Logs `ui-edge` timing for Drawer slide animations.
- **Audio playback summary (`ui-audio`)**: Logged automatically when an audio playback lease finishes in [cores3_audio.cpp](../../components/voice/cores3_audio.cpp), reporting `gain`, `volume`, `submitted`, `output`, `underruns`, `discarded`, and `baseline`.

### Playback-render concurrency (`CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y`)

Enable `CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER=y` (and `CONFIG_STACKCHAN_TRACE_ALL_PLAYBACK_RENDER=y` to cover non-HTTP audio transports too) to log `voice-render` overlap metrics (`frames`, `span_us`, `max_gap_us`, `breath_changes`, `blink_frames`, `mouth_changes`, `hand_frames`) when playback ends. Audio underrun counts are reported separately via `ui-audio` under `CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`, not in `voice-render`.

## Limitations

- The Moddable JavaScript/Node structural tests (`npm run test:unit`, `npm run test:moddable`) do not apply to the C++ host. Guard rendering changes with `tests/avatar3d.py`, `tests/host_components.py`, and on-device `avbench`/`ui-scroll` checks instead.

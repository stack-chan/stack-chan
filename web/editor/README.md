# Stack-chan Block Editor

Device installation accepts Moddable 9.5.x, 10.0.x, 10.1.x and 10.5.x hosts within each host's XS archive range. The bundled SDK 10.5 compiler produces XS 17.9 archives, which require a supported SDK 10 host; a 9.5.x host accepts only XS 17.7–17.8 archives. Update older firmware before installing a newly built MOD. The [SDK 9.5 migration guide](../../docs/migrations/moddable-9.5.md) documents the earlier migration; see [XS version compatibility](#xs-version-compatibility) for current SDK 10 requirements.

Blockly-based MOD editor for Stack-chan. Everything runs client-side:

1. **Compose** — assemble Stack-chan behaviors (face, speech, motion, LED, buttons, timers) from blocks. The workspace generates a `mod.js` that exports `onContextCreated(robot)`.
2. **Build** — compile the MOD in the browser with the Moddable tools (`mcrun` → `xsc` → `xsa`) built to WebAssembly (`vendor/tools.js` + `vendor/tools.wasm`). The output is an XS archive (`mc.xsa`) containing xsb bytecode.
3. **Install** — into the [WASM simulator](../simulator/) (saved to IndexedDB, loaded at simulator launch), or onto a real device over WebSerial by flashing the archive into the device's `xs` flash partition with esptool-js. See [Installing to a real device](#installing-to-a-real-device).

The 「おしゃべり」 block calls `robot.audio.say(...)`. M5StackChan CoreS3
firmware and the WASM simulator both select the bundled offline
`stackchan-voice` engine, so the generated MOD uses the same synthesizer in the
browser and on the device.

The 「テンポ … で…を歌う」 block takes one score list. Each list item is a
`[pitch, beats, lyric]` triple; a rest is `['R', beats, '']`. The generated
helper validates the triples, converts the global BPM and beat counts to exact
milliseconds, romanizes each one-kana-mora lyric, and calls
`robot.audio.sing(...)` with raw `koe` notation. Singing is offered for the
M5StackChan CoreS3 and WASM simulator profiles, which both run the same bundled
engine.

## Compose blocks through WebMCP

On the Blockly editor page, call `stackchan_blockly_describe_blocks` with `{}` to list the block types for the current device profile. Pass a type, for example `{"type":"stackchan_on_button"}`, to discover its editable fields, dropdown values and connection names.

Copy the returned `revision` into `expectedRevision` on the write. If the project, toolbox or workspace changes before the request arrives, read the catalog again and check your intended edit. Repeating a successful request with its old revision cannot add a duplicate stack.

Pass up to 100 new blocks to `stackchan_blockly_append_blocks` together. The catalog includes the fixed block entries for the current target. Variable and procedure flyouts are available through the ordinary Blockly UI. Give each block an ID for use within the request. A named input points to a value or statement block, and `next` points to the following statement. For example, this adds a button B handler that shows a custom message.

```json
{
  "expectedRevision": "<revision returned by describe_blocks>",
  "blocks": [
    {"id":"button","type":"stackchan_on_button","fields":{"BUTTON":"b"},"inputs":{"DO":"show"}},
    {"id":"show","type":"stackchan_show_balloon","inputs":{"TEXT":"message"}},
    {"id":"message","type":"text","fields":{"TEXT":"Tea is ready!"}}
  ]
}
```

The editor validates the batch before adding it to the current workspace. Existing stacks stay in place. You can inspect the generated source and undo the addition in Blockly. From `web/`, run `node editor/block-edit-browser-check.mjs` with Chrome installed to verify discovery, editing and persistence in a temporary browser profile.

### Edit blocks already on the canvas

Call `stackchan_blockly_read_workspace` with `{}` to read the current revision, the IDs of the top-level stacks and a flat list of blocks. Follow a block's `inputs` map to its children and `next` to the following statement. Use the returned workspace IDs for edits, including after reloading a project. The short names used in an append request are local to that request.

Send the revision and an ordered list of operations to `stackchan_blockly_edit_blocks`. For example, given a button handler whose `DO` input holds an emotion block followed by a balloon, this request changes the balloon text and moves it ahead of the emotion. Substitute the IDs from the read response.

```json
{
  "expectedRevision": "<revision>",
  "operations": [
    {"op":"set_field","id":"<text-id>","field":"TEXT","value":"Time for a break"},
    {"op":"disconnect","id":"<balloon-id>"},
    {"op":"disconnect","id":"<emotion-id>"},
    {"op":"connect","id":"<balloon-id>","parentId":"<button-id>","input":"DO"},
    {"op":"connect","id":"<emotion-id>","parentId":"<balloon-id>"}
  ]
}
```

A disconnect detaches a block and its descendants from their parent. A connect with an input name attaches the block at that input. Omitting the input attaches it as the next statement. After a stale revision error, read the workspace again before choosing which IDs to edit. Undo reverses the batch in one step.

## Files

| File                                       | Role                                                                 |
| ------------------------------------------ | -------------------------------------------------------------------- |
| `index.html` / `editor.mjs` / `editor.css` | Editor page, wiring, and styles                                      |
| `blocks.mjs`                               | Block definitions, JavaScript generators, toolbox, `mod.js` assembly |
| `mod-builder.mjs`                          | Client-side build pipeline driving the WASM Moddable tools           |
| `project-storage.mjs`                      | IndexedDB persistence and legacy localStorage migration              |
| `esptool-installer.mjs`                    | WebSerial device install via esptool-js (flashes the `xs` partition) |
| `vendor/tools.js`, `vendor/tools.wasm`     | Moddable SDK tools compiled with Emscripten                          |
| `vendor/esptool-js-0.5.7.bundle.mjs`       | Pinned local WebSerial flasher bundle (Apache-2.0)                   |
| `*.test.mjs`                               | Node unit tests (`npm test` in `web/`)                               |

## Rebuilding `vendor/tools.wasm`

The tools binary embeds a Moddable SDK version (currently **10.5.0**, XS 17.9) and is generated with **Emscripten 5.0.1**. Rebuild it whenever either toolchain is updated:

```sh
cd firmware/ports/moddable
source "$HOME/.local/share/xs-dev-export.sh"
source "/path/to/emsdk-5.0.1/emsdk_env.sh"
npm run build:editor-tools
```

Notes:

- `firmware/ports/moddable/scripts/build-editor-tools.sh` owns the Emscripten flags and copies both generated files into `web/editor/vendor/`.
- The script rejects Moddable SDK or Emscripten versions that differ from the versions above.
- CI runs the same command and fails when regeneration changes either tracked vendor file.
- `ENVIRONMENT=web,node` keeps the module loadable from both the browser and the Node test runner.
- `mod-builder.mjs` writes `/moddable/tools/VERSION` into the virtual filesystem before running `mcrun`; when the binary disagrees it detects the mismatch warning and retries with the binary's version, so a version bump usually needs no code change.

## XS version compatibility

An XS archive only loads when its XS version is compatible with the engine that runs it (`fxMapArchive` checks `XS_MOD_COMPATIBLE ≤ archive ≤ engine`). Practically:

- **Simulator** — `web/simulator/mc.wasm` must be built from the same (or newer) SDK as `vendor/tools.wasm`. Rebuild with `npm run build:wasm` in `firmware/`.
- **Device** — installation checks the detected host SDK version and its XS major/minor range. A 9.5.x host accepts 17.7–17.8; a 10.0.x, 10.1.x or 10.5.x host accepts 17.7–17.9. Patch revisions are accepted within those ranges. An archive outside the detected host's range is rejected.

The build status line in the editor shows the XS version of the produced archive (e.g. `XS 17.9.2`). Archive acceptance does not establish that a MOD using new SDK 10 modules will run on an older host. The current host adopts SDK 10 System and must be built with SDK 10; SDK 10 Files and RoundRect features likewise require an SDK 10 host; retained 9.5 archive acceptance is not a new validation of that host on SDK 9.5.

## Simulator install requirements

The simulator needs an `mc.js` that exports `_malloc` / `_free` and `HEAPU8` so the MOD archive can be copied into WASM memory and handed to `fxMainLaunch` (see `web/simulator/bridge.mjs`). The stock Moddable wasm makefile does not export these, so `firmware/ports/moddable/scripts/build-wasm.sh` overrides `LINK_OPTIONS` at build time. If the simulator says “this WASM build has no MOD install hook yet”, rebuild it with `npm run build:wasm`.

## Installing to a real device

The **実機に書き込み (WebSerial)** button installs the MOD entirely from the browser by
flashing the archive into the device's `xs` flash partition with
[esptool-js](https://github.com/espressif/esptool-js) — the same proven WebSerial path
the [Flash page](../flash/) uses (esp-web-tools wraps esptool-js). A MOD is exactly the
bytes of `mc.xsa` written to the `xs` partition (type `0x40`, subtype `1`); the firmware
maps and runs it on the next boot. `esptool-installer.mjs` does it:

1. Enter the ROM bootloader (esptool-js resets into it; on native USB-serial-JTAG parts
   this does not re-enumerate USB, so the WebSerial port stays valid).
2. Read the partition table from the fixed `0x8000` offset and locate the `xs` partition.
   The offset differs per board (flash size / layout), so it is **not** hardcoded.
3. Write the archive to that offset (`flashSize/Mode/Freq: keep`, no full erase).
4. Reboot into the MOD over CDC control signals — no physical RESET button. esptool-js's
   own `after('hard_reset')` only pulses RTS and can leave DTR asserted, which on a native
   USB-serial-JTAG part maps to IO0 (boot select) and reboots back into the download ROM;
   `resetToRunApp()` drives IO0 high (DTR false) while pulsing EN (RTS), both set in one
   `setSignals` call, so the chip boots the app.

Why flash the partition instead of the xsbug debug channel: it is reliable and
board-agnostic, needs no debug build and no on-device trigger, and sidesteps the fragile
xsbug handshake on native USB-serial-JTAG parts (CoreS3).

Requirements:

- A browser with WebSerial (Chrome / Edge).
- The flashed Stack-chan firmware must be **9.5.x, 10.0.x, 10.1.x or 10.5.x**, and the archive must fit its
  detected host's range: **17.7–17.8 for SDK 9.5**, **17.7–17.9 for SDK 10**.
  The bundled SDK 10 compiler produces 17.9 archives, so update a 9.5 host before installing them.
  See [XS version compatibility](#xs-version-compatibility). No debug build needed.
- The `-p wasm` archive runs on the ESP32 device because `fxMapArchive` gates only on the
  XS version, skips the signature, and remaps symbols by name at install time — so the
  build platform need not match the device. Version acceptance does not replace physical
  validation of the current firmware and MOD on the target board.

esptool-js 0.5.7 is checked into `vendor/` with its Apache-2.0 license and loaded locally.
Its self-contained browser bundle inlines pako and the per-chip flasher stubs.
`check:editor-artifacts` verifies the SHA-384 digest against the reviewed npm artifact.

## Tests

```sh
cd web
npm test
```

`mod-builder.test.mjs` includes a real end-to-end compile through the WASM tools (no
network needed). `esptool-installer.test.mjs` covers partition-table parsing, `xs`
partition lookup across board layouts, and the install/flash sequence with a stubbed
loader.

## Project and learning guides

- The versioned authoring format and safety contract are defined in `docs/specs/visual-programming.md`.
- The Japanese 5-, 15-, and 30-minute walkthrough is in `TUTORIAL_ja.md`.
- Evaluation events can be exported from the chart button in the editor header.

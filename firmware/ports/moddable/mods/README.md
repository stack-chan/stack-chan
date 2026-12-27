# MODs and examples

[日本語](./README_ja.md)

A **MOD** is a user application that runs on the Stack-chan host firmware.

## Try a MOD

Find published MODs in the [MOD Gallery](https://stack-chan.github.io/stack-chan/web/mod-gallery/).
Search by name or capability, then run a MOD in the simulator or on a device.
You can change block-based MODs in the block editor.

When choosing a MOD, review the capabilities and supported targets shown on its card.
If the MOD uses an external service or network access, inspect the linked source code before installing it.
At installation time, the Gallery automatically checks the target chip, XS version, and firmware compatibility.

[![MOD Gallery](../../../../docs/images/web-tools/mod-gallery-en.png)](https://stack-chan.github.io/stack-chan/web/mod-gallery/)

The [`examples`](./examples/) directory contains source code for learning APIs, testing, and local development.
Some examples are also published in the Gallery.
The Gallery and `examples` do not yet contain the same set of MODs, but they will be aligned over time.

## Create a MOD

### Create one in a browser

The [block editor](https://stack-chan.github.io/stack-chan/web/editor/) lets you assemble behavior with Blockly and build a MOD in the browser.
You can test the result in the [simulator](https://stack-chan.github.io/stack-chan/web/simulator/) and install it on a compatible device.
Follow the [block editor tutorial](https://stack-chan.github.io/stack-chan/web/editor/tutorial.html) to create a first project.

[![Block editor](../../../../docs/images/web-tools/block-editor-en.png)](https://stack-chan.github.io/stack-chan/web/editor/)

### Create one from source

A MOD can be implemented as a JavaScript or TypeScript module.
TypeScript MODs use the public Stack-chan capability types and Moddable module specifiers.

The [MOD CLI guide (Japanese)](../tools/mod-cli/GUIDE.ja.md) uses [TypeScript examples 00-hello through 08-camera](../tools/mod-cli/examples/) to show how to build a MOD and use the public APIs.

To install a MOD from a local environment, specify its manifest from the `firmware` directory:

```console
npm run mod -- mods/examples/media_player/manifest.json
```

See [Build and flash programs](../docs/setup/flashing-firmware.md) for setup, target-specific commands, and installation details.

### Open a screen from the drawer

1. Register a drawer button with `context.ui.drawer.addDrawerButton()`. In the callback, call `context.ui.closeDrawer()` before opening your screen.
2. Open your screen with `context.ui.setMain(content, { onClose })`. Connect the function it returns to your Back button.
3. Cancel the screen's timers and subscriptions in `onClose`. A queued screen replacement can call `onClose` before `setMain()` returns. If you keep the returned function as a marker that the screen is open, save it only if `onClose` has not run. A drawer button registered through the `defineMod()` setup context is removed when the MOD closes.

Use the host font `k8x12-12` for Japanese labels.

## MOD runtime model

The host reads [hooks](../host/app/app-behavior.ts) from the named exports of the `mod` module.
For each hook that the MOD defines, the host runs the MOD's hook in place of the default hook.
If the MOD omits a hook or exports it as `undefined`, the host uses the default hook when one exists.
If there is no `mod` module or the host fails to import it, the host runs the default behavior.

A MOD must be built for the target device and the XS version used by its host.
For the WASM host, load an `.xsb` or archive built with a target that supports TypeScript, such as `lin`.

Add localized UI text as described in [Firmware localization](../docs/mod/localization.md) through `context.i18n`.
To add a Piu UI while retaining the face screen and host AppBar, use the experimental [mini-app framework (Japanese)](../docs/mod/mini-apps_ja.md).

[00-hello](../tools/mod-cli/examples/00-hello/mod.ts) shows a speech balloon from the `defineMod()` setup hook.

The [host behavior tests](../host/app/__tests__/app-behavior.test.ts), run by `npm run test:unit`, also check that an `onContextCreated`-only MOD keeps the default `onLaunch` and that the host falls back when the MOD is absent or fails to import.

## Representative source examples

| Example | What it demonstrates |
| --- | --- |
| [`stackchan_minigames`](./examples/stackchan_minigames/) | Mini App Showcase with JUMP, CATCH, UI Playground, and Touch Check |
| [`ai_conversation`](./examples/ai_conversation/) | Push-to-talk and Live WebRTC conversations |
| [`pose_sync`](./examples/pose_sync/) | Neck pose synchronization over Local Peer |
| [`dock_bridge`](./examples/dock_bridge/) | USB Dock conversation controls on M5StackChan CoreS3 |
| [`media_player`](./examples/media_player/) | Media player with Podcast and WebRadio |
| [`m5stackchan_smoke`](./examples/m5stackchan_smoke/) | [M5StackChan CoreS3 servo-power and head LED checks](../docs/host/m5stackchan-cores3-smoke.md) |

## References

- [MOD implementation guide (Host API 9)](../docs/mod/implementation-guide.md)
- [Build and flash programs](../docs/setup/flashing-firmware.md)
- [Firmware API](../docs/mod/api.md)
- [MOD package specification](../../../../docs/specs/stackchan-mod.md)
- [Localization](../docs/mod/localization.md)
- [Mini apps (experimental, Japanese)](../docs/mod/mini-apps_ja.md)

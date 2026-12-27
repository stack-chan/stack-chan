# Mini App Showcase

This sample registers four mini apps from one archive. Use **Back** in the AppBar to exit any of them.

- [Stack-chan JUMP](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/mini_app_sample) lets you tap to jump over obstacles.
- [Stack-chan CATCH](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/stackchan_catch) lets you move across three lanes to collect items and avoid bombs.
- [UI Playground](https://github.com/stack-chan/stack-chan/tree/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/mini_app_ui_sample) demonstrates choices, help, and notifications.
- [Touch Check](https://github.com/stack-chan/stack-chan/blob/develop/firmware/ports/moddable/mods/examples/stackchan_minigames/touch_check/miniapp.ts) shows where the screen detects your touch.

## Touch Check

If the controls are hidden, tap the face to show them. Tap the four-square Apps icon at the top right and choose **Touch Check**. Tap or drag with one finger anywhere below the AppBar. The crosshair follows your finger. The readout shows the touch state (`DOWN`, `MOVE`, `UP`, or `CANCEL`) and screen coordinates (`X`, `Y`). It switches between the top and bottom edges as your finger approaches it.

Each new contact increments `Count` once and starts a new trail. The trail shows the last 32 positions, skipping consecutive repeats. Tap **Back** and reopen Touch Check to clear the trail and reset the count.

Touch Check displays events delivered by Piu. In the web simulator, a browser `touchcancel` can leave `DOWN` or `MOVE` on screen until the next tap. `CANCEL` appears when Piu delivers a cancellation.

## Build the showcase

JUMP and CATCH use screen taps because the external mini-app API does not expose device buttons. Both games stop their `Port` timers when hidden.

The links above point to the component sources. `compose.mjs` combines their entry points into a single `miniapp.ts` that uses only permitted imports. After editing a component, run these commands from `firmware/`.

```console
node mods/examples/stackchan_minigames/compose.mjs
npm exec biome format --write mods/examples/stackchan_minigames/miniapp.ts
npm run mod:build -- mods/examples/stackchan_minigames/manifest.json --mode=release
```

## Sprite attribution

JUMP's `stack-chan.png` is based on [meganetaaan/mouse-follower](https://github.com/meganetaaan/mouse-follower/blob/3258fc6d0890019a3c94024e3a456175cd563a6a/packages/mouse-follower/assets/stack-chan.png) at commit `3258fc6d`. CATCH's player poses use the same image as their design reference. See [LICENSE.mouse-follower](./LICENSE.mouse-follower) for its terms.

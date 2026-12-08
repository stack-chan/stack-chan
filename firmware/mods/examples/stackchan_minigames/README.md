# Mini App Showcase

This sample registers three mini apps in the mini-app launcher from one archive:

- `Stack-chan JUMP`: tap to jump over incoming obstacles.
- `Stack-chan CATCH`: move across three lanes, collect regular items, and avoid bombs.
- `UI Playground` demonstrates choices, help, and notifications.

The [`mini_app_sample`](https://github.com/stack-chan/stack-chan/tree/develop/firmware/mods/examples/stackchan_minigames/mini_app_sample), [`stackchan_catch`](https://github.com/stack-chan/stack-chan/tree/develop/firmware/mods/examples/stackchan_minigames/stackchan_catch), and [`mini_app_ui_sample`](https://github.com/stack-chan/stack-chan/tree/develop/firmware/mods/examples/stackchan_minigames/mini_app_ui_sample) directories contain the component sources. `compose.mjs` combines their entry points into one import-allowlist-compatible `miniapp.ts`. See each source sample's README for gameplay and rendering details.

After changing a component, compose and build from `firmware/`:

```console
node mods/examples/stackchan_minigames/compose.mjs
npm exec biome format --write mods/examples/stackchan_minigames/miniapp.ts
npm run mod:build -- mods/examples/stackchan_minigames/manifest.json --mode=release
```

Each game stops its `Port` timer when undisplayed. Use the host-owned AppBar Back button to exit any of the three mini apps. The external mini-app API does not expose device-button capabilities, so both games use screen taps only.

## Sprite attribution

JUMP's `stack-chan.png` is based on [meganetaaan/mouse-follower](https://github.com/meganetaaan/mouse-follower/blob/3258fc6d0890019a3c94024e3a456175cd563a6a/packages/mouse-follower/assets/stack-chan.png) at commit `3258fc6d`. CATCH's player poses use the same image as their design reference. See [LICENSE.mouse-follower](./LICENSE.mouse-follower) for its terms.

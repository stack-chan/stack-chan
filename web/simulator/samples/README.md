# Stack-chan simulator sample MOD

`stackchan-sample-mod.xsa` is a small prebuilt Moddable MOD archive for browser-simulator smoke testing.

The archive uses XS 17.9.3 and the current Stack-chan Host API marker.
`ui.test.mjs` checks it against the host API version so an SDK update cannot leave an incompatible sample behind.

It was built from `sample-mod/manifest.json`, whose `mod.js` exports Stack-chan-style hooks:

```js
export function onLaunch() {
  trace('[sample-mod] onLaunch from browser simulator sample\n')
  return true
}

export async function onContextCreated(robot) {
  trace('[sample-mod] onContextCreated from browser simulator sample\n')
  robot.face.setColor('primary', 0x30, 0xe0, 0xff)
  robot.face.setColor('secondary', 0xff, 0x70, 0xd8)
  robot.ui.showBalloon('sample .xsa OK')
}
```

To rebuild it with Moddable SDK 10.5.0, use the release configuration so the
archive does not embed host-specific source paths:

```sh
cd firmware/ports/moddable
mcrun -m -p lin/m5stack -t build -o "$PWD/dist" ../web/simulator/samples/sample-mod/manifest.json
cp dist/bin/lin/mc/release/sample-mod/mc.xsa ../web/simulator/samples/stackchan-sample-mod.xsa
```

The file is intended for exercising download/upload/persistence and launch-archive plumbing; it is not a production MOD example. After installing it and clicking **Restart simulator**, the face colors should change to cyan/pink and a `sample .xsa OK` balloon should appear.

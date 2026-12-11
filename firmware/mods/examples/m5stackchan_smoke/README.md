# m5stackchan_smoke

A small MOD for checking, on real hardware, that the M5StackChan CoreS3 servo power and head LEDs work. It needs no secrets or network configuration.

About one second after start it turns servo torque on, moves to neutral, makes a small yaw/pitch move, returns to neutral, turns torque off (even after an error), then shows the LEDs red, blinking green, rainbow and off.

## Run

From `firmware/`:

```console
$ npm run mod:m5stackchan_cores3 -- ./mods/examples/m5stackchan_smoke/manifest.json
```

`[M5StackChan CoreS3 smoke] complete` in the `xsbug` log means every step ran. The motion is small, but keep the head clear before running it.

For building the host, the full list of log lines and the automated `npm run test:device` runner, see [M5StackChan CoreS3 smoke check](../../../docs/host/m5stackchan-cores3-smoke.md).

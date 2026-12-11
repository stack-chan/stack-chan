# calibration

Saves the center offset of the pan (left/right) and tilt (up/down) servos to the servos on a Stack-chan that uses SCServo (for example SCS0009).

> [!WARNING]
> As noted in the source, this MOD is under construction. Setting the pan/tilt offset may not work properly.

## Target

It assumes `driver.type` is `scservo` (the MOD calls the SCServo offset methods on `_driver._pan` and `_driver._tilt`). M5StackChan CoreS3 firmware locks the driver to `m5stackchan` and Stack-chan RT firmware locks it to `dynamixel` (see [Build and flash firmware](../../../docs/setup/flashing-firmware.md)).

## How to use

1. On start, the pan and tilt offsets are reset to 0. The current angles and offsets are logged every second
2. **Button C**: moves both servos to 100 degrees, then turns torque off after 0.5 s so the head can be moved by hand
3. Move the head by hand to face forward and level
4. **Button A**: reads the current pan angle, sets "angle − 90" as the offset and saves it
5. **Button B**: the same for tilt

Failures are logged, for example `pan offset failed`.

## Run

From `firmware/`:

```console
$ npm run mod -- ./mods/examples/calibration/manifest.json
```

# External SCServo calibration

This standalone MOD ports `firmware/mods/examples/calibration/mod.js`. Select the external
`scservo` motion driver and configure its pan and tilt IDs. The original example marks
offset calibration as experimental. Model-specific EEPROM and lock behavior require separate
verification before deployment. Merely loading this MOD writes zero to each servo's offset
register. It does not access ESP preferences or NVS.

| Event | Operations in order |
| --- | --- |
| Context created | Write offset 0 to pan, then tilt. No explicit save or unlock. |
| Button A press | Read pan angle, subtract 90 degrees, write offset, unlock servo settings, write offset again, relock. |
| Button B press | Same sequence for tilt. |
| Button C press | Set tilt to 100 degrees, then pan to 100 degrees. After 500 ms release tilt torque, then pan torque. |
| Every second | Read pan and tilt angles, then pan and tilt offset registers. Print both pairs to the host log. |

Release events do nothing. A missing physical button is replaced by its named drawer action.
The runtime retains fractional offsets for position conversions. The register holds a signed
integer in sign-magnitude format. The MOD attempts to relock after a failed offset write
inside an unlocked save. When closing with a scheduled torque release it releases immediately.
Up to 16 center/release requests can be pending simultaneously.

From `stackchan-idf`, build the independently replaceable package with the repository tool:

```sh
python3 tools/mod.py build packages/examples/calibration/mod.cpp -o calibration.scmod
```

The native test runs the guest event handlers and host calibration adapter against a simulated
register bus. Its save model records writes made during an explicit unlock. It verifies timing,
address, byte order, axis order, failure handling, persistence boundaries and drawer fallback.

```sh
g++ -std=c++17 -Wno-attributes -I ../abi/include -I sdk/core/include -I components/robot_io/include \
  packages/examples/calibration/test.cpp packages/examples/calibration/mod.cpp components/robot_io/servo_drivers.cpp \
  ../core/motion/neck_trajectory.cpp -o /tmp/calibration-test
/tmp/calibration-test
```

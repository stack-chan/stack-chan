# CoreS3 board sources

The base selection, servo and LED expander protocol, Si12T setup, GC0308 camera
adapter, camera pin settings and battery curve are adapted from
[ciniml/stackchan-idf](https://github.com/ciniml/stackchan-idf/tree/34ad86d375646e47e25594df9b9308fdca0512dc)
at `34ad86d375646e47e25594df9b9308fdca0512dc`, from `components/board` and
`main/battery.cpp`. Copyright 2026 Kenta IDA. See [Boost Software License 1.0](LICENSE-BSL-1.0).
The port uses the CoreS3 bus for all internal devices and retains only the
interfaces used by the runtime.

The CoreS3 power sequence and external power interlock in `power.cpp` follow
the [M5Stack power driver](https://github.com/m5stack/M5Unified/tree/8108bfad04a20ff4e57c0751f62dd6fdf6b137a6/src/utility).
Copyright 2021 M5Stack. See the [MIT license](LICENSE-M5Stack).

`bmi270_config.inc` contains the unchanged 8,192 bytes of `bmi270_config_file`
from Bosch Sensortec's [BMI270 SensorAPI v2.113.0](https://github.com/boschsensortec/BMI270_SensorAPI/blob/41129fcfe39c583ee5462d79195741945d51c1fe/bmi270.c).
The SHA-256 of the bytes is `2d75e68e343a13ff99be98261dfbd99d9e8c6f267da9e3c5aeb883276ad178db`.
Copyright 2023 Bosch Sensortec GmbH. Include [the Bosch notice and BSD-3-Clause terms](LICENSE-Bosch)
with binary distributions.

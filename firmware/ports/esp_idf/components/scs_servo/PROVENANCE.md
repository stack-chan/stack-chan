# SCS UART and servo protocol

Adapted from [ciniml/stackchan-idf, components/scs_servo](https://github.com/ciniml/stackchan-idf/tree/34ad86d375646e47e25594df9b9308fdca0512dc/components/scs_servo)
at revision `34ad86d375646e47e25594df9b9308fdca0512dc`.

Copyright 2026 Kenta IDA <fuga@fugafuga.org>. The original
[Boost Software License 1.0](LICENSE) and SPDX notices are retained.

The port uses the UART transport, SCS commands and errors, and a host UART
test double adapted from `test/host/idf_stub`. The local driver uses
`UART_NUM_MAX` to mark a moved-from bus. The test double records driver
releases. Motion planning and angle calibration remain in Stack-chan.

The public headers use [tl::expected](https://github.com/TartanLlama/expected)
by Sy Brand (CC0 1.0), supplied separately by the `tl_expected` component.

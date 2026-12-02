# setup_rs30x

Press button A to send alternating −10° and +10° goals to the configured RS30X pan servo.
On a board without button A or with another motion driver, the MOD stays idle.

The original example assigns the button A handler twice. Its second assignment is
the active one. Each press writes four bytes at register 30. The original driver
takes time in centiseconds and converts the example's `0.3` to the integer `0`.
Both time bytes are zero. There are no ID, EEPROM, torque or tilt writes.

Run the original example and protocol driver against a recording UART from the
repository root with Node 24 or later:

```sh
node --experimental-vm-modules stackchan-idf/packages/examples/setup_rs30x/original_uart.cjs
```

`original_uart.txt` contains that capture with pan ID 7. The native `setup-rs30x-uart`
test runs the independently packaged C++ MOD in wasm3, through the public host
operation and the serial driver's real RS30X encoder. It compares every UART
frame with the capture and also checks the other driver and button configurations.

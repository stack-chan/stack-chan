# CoreS3 avatar and WebRTC benchmark

Run on a test build with CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE, CONFIG_STACKCHAN_LIVE_PEER and FreeRTOS runtime statistics enabled. Keep the USB console on a trusted host. The test firmware accepts touch injection and temporary Wi-Fi settings. Do not enable the test console for distribution.

Use python -m serial.tools.list_ports -v to identify the board. Install pyserial and run these commands from firmware/ports/esp_idf, substituting the actual port and serial number.

    python tools/usb_pcm.py --port PORT --serial SERIAL question.wav
    python tools/usb_pcm.py --port PORT --serial SERIAL play

Upload one mono PCM16 WAV at 16 kHz, at most 10 seconds, before connecting. Verify the CRC acknowledgement. Open the WebRTC conversation from the Drawer, then play the clip once per scene. The command queues input and does not initiate a call. Reboot to restore microphone input or replace the clip. A real call transmits audio to the service and may incur charges. Close it from the Drawer and check for ended state=0.

With a separate serial terminal, send bench N 0 on a line. Choose 1 for classic, 2 for 3D front, 3 for rotation, 4 for Think, 5 for Guitar, and 0 to restore the normal scene. Release the port before using the Python tool.

## Reading the counters

See the [December 27 CoreS3 comparison](porting/cores3-acceptance-20261227.md)
for matched trials with synthetic input and a local WebRTC peer. The table
below describes the earlier direct-rendering experiment.

- `avbench` counts completed frames over the entire window. `draw` covers
  avatar preparation. `lcd` spans preparation through the end of that render
  pass, including composition and LCD calls. During a captured Drawer drag,
  the separate panel write can precede this interval. Use `ui-scroll` for
  [Drawer timing](../tests/hil/drawer_scroll.md).
- Each `duplex-stat` line covers 100 blocks of 10 ms. `waiting` counts
  blocks before capture, including the initial DMA drain. `drops` counts
  input blocks lost to a full queue. `ungated_drops` counts the subset
  lost while the microphone gate was open.
- `gaps` counts playback refills, including silence. `unmuted_gaps`
  counts refills while the amplifier was on. Neither count establishes what
  a listener heard. `delay10` estimates the interval between the last
  above-threshold input and the first above-threshold reply in 10 ms units.

## CoreS3 sample run

One run per scene with the same 3.2 second synthetic question. The baseline uses Wi-Fi without a call. Both versions use 60 ms Opus transmission and a 25 fps target.

| Scene | Previous call fps | Direct 240 call fps | Direct 240 baseline fps |
| --- | ---: | ---: | ---: |
| Classic | 21.75 | 21.95 | 25.02 |
| Front | 13.46 | 13.46 | 22.07 |
| Rotation | 9.24 | 9.23 | 16.80 |
| Think | 4.08 | 9.55 | 16.31 |
| Guitar | 2.92 | 7.15 | 12.50 |

Divide the sum of avbench frame counts by the sum of elapsed seconds for complete windows. Exclude the transition record if it reports elapsed time since boot. The lcd field includes preparation and display submission. It does not measure physical panel visibility.

No 10 ms input blocks were dropped during the five steady-state windows. This excludes connection setup and the first partial audio interval after switching. Playback refilled after a short gap twice. This test does not establish acoustic quality or real microphone performance.

Run python tests/avatar3d.py on the host with the pinned ShapoGFX checkout. The optional first argument saves 840 raw RGB565 frames at 320 by 240 for visual comparison.

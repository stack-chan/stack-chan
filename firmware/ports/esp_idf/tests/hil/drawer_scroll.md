# CoreS3 Drawer scroll measurement

The host uses ShapoGFX and LovyanHAL, not LVGL. The diagnostic build must enable
`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`. Use the same firmware, MOD, display,
audio configuration and input trace in both modes.

1. Open a drawer with enough rows to scroll. Send `scrl 2 0` over the test
   console to record the regular 40 ms face-render path.
2. Drag through the menu and send `scrl 0 0` to end the capture.
3. Repeat with `scrl 1 0` (one intermediate panel-only update between face
   frames). Alternate the two modes and use the same drag and duration.
4. To replay identical USB coordinates against the default-behavior MOD, first
   return to the face, then run:

   ```sh
   python tests/hil/drawer_scroll_cores3.py --port COM12 --serial-number <device-serial> \
     --log drawer-scroll.log --runs 3 --interval-ms 65
   ```

   Run `python tests/hil/drawer_scroll_stats.py <logs...>`. The summary rejects
   incomplete captures and reports the face cadence, panel-only update count,
   sample-to-LCD latency and interval between visible scroll changes.

`read_us` measures the touch read, `apply_us` the time from the sample through
the scroll state update, `render_us` elapsed work after that update excluding
LCD write/finish calls, and `lcd_us` time spent in those calls. These values
exclude the interval before the next sample and do not measure physical panel
scanout. They are not end-to-end finger latency. Confirm with real touch at
least once; test-console motion is a repeatable injected-coordinate comparison.

Check that a short list does not scroll, dragging back to the start restores its
offset, the last row remains reachable, release does not select a row after a
drag, and menu close or page change does not leave stale pixels. Compare audio
underruns and heap separately, using identical local audio fixtures if needed.

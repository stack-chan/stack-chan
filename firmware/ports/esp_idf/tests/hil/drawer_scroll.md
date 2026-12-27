# CoreS3 Drawer scroll measurement

The host uses ShapoGFX and LovyanHAL. The diagnostic build must enable
`CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE=y`. Use the same firmware, MOD, display,
audio configuration and input trace in both modes.

1. Open a drawer with enough rows to scroll. Send `scrl 2 0` over the test
   console to record the regular 40 ms face-render path.
2. Drag through the menu and send `scrl 0 0` to end the capture.
3. Repeat with `scrl 1 0`. During a captured drag on the face screen the
   host sends the right half first and completes the left half in the same
   frame. Both halves use one Drawer snapshot. If the scroll position,
   pressed row and menu contents are unchanged, the LCD retains the panel
   while the face continues drawing. A widget session, a moving edge or a
   full-screen probe keeps the full-frame path.
4. For identical USB coordinates, start on the face with at least six
   scrollable menu rows, or open the 3D Avatar submenu at the top of its
   list. Run this command while setup and calls are idle.

   ```sh
   python tests/hil/drawer_scroll_cores3.py --port COM12 --serial-number <device-serial> \
     --log drawer-scroll.log --runs 3 --interval-ms 65
   ```

   Run `python tests/hil/drawer_scroll_stats.py <logs...>`. The summary rejects
   incomplete captures and reports the face cadence, panel-first update count,
   sample-to-LCD completion time and interval between reported scroll changes.
   The replay checks every offset on the way down and back up, plus a zero
   release event. With at least nine rows the trace has 30 moves per run.

`read_us` measures the touch read, `apply_us` the time from the sample through
the scroll state update, `render_us` elapsed work after that update excluding
LCD write/finish calls, and `lcd_us` time spent in those calls. These values
exclude the interval before the next sample and do not measure physical panel
scanout. Measure finger latency separately with real touch. The test console
replays the same injected coordinates for both modes.

Check that a short list does not scroll, dragging back to the start restores its
offset, the last row remains reachable, release does not select a row after a
drag, and menu close or page change does not leave stale pixels. Compare audio
underruns and heap separately, using identical local audio fixtures if needed.

# WebRadio HTTP reception and reconnect fixture

The historical network observations are in [PR #838](https://github.com/stack-chan/stack-chan/pull/838). They are not a new hardware acceptance result.

Run `python -m unittest -v test_receive` here. The offline fixture verifies that the HTTP response and socket close before reconnect, and that delayed response headers do not count toward the reception window. To measure a local test stream, use `python receive.py 127.0.0.1:8000 /stream`. Use an authorized synthetic/owned audio fixture. The script counts bytes; it does not save media.

Actual board acceptance must separately verify audible playback, output counters, disconnect and automatic reconnect, and restore the original board/app/MOD configuration. Do not infer those results from the PC HTTP fixture.

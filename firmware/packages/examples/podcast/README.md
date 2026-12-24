# Podcast and WebRadio

From `stackchan-idf`, build either independently replaceable MOD:

```sh
python tools/mod.py build packages/examples/podcast/mod.cpp packages/examples/podcast/xml/yxml.c -o build/podcast.scmod
python tools/mod.py build packages/examples/web_radio/mod.cpp -o build/radio.scmod
python tools/mod.py install build/podcast.scmod --port COM12
```

Open Podcast from the AppBar. Tap 番組 to choose a show. Tap エピソード for a three-row episode page, 前へ or 次へ to page, and 戻る to leave the list. Select a title and tap 再生. Tap 一時停止 to pause, 再生 to resume, or 停止 to stop. Drag the timeline to seek when playback exposes a seekable duration. Closing the MiniApp returns to the face while playback and RSS loading continue. The two default feeds are the ones in the original MOD. The feed parser retains up to 20 MP3 items from a 256 KiB RSS 2.0 feed. Its fixed buffers hold up to 1023 bytes per enclosure URL and 127 bytes per title. The standalone MOD registers one MiniApp named `podcast`. Its ShapoGFX player and artwork selection are shared with the media-player collection. It follows supported HTTP redirects, tries the selected episode’s artwork first, then the feed artwork, and releases superseded images.

The separate WebRadio MOD waits for network connectivity and starts Groove Salad. Choose ラジオ in the Drawer to select among the original eight stations or ラジオ停止. The face shows floating music notes during playback. Both apps share the HTTP(S) MP3 player.

For a local hardware fixture, pick the Windows Wi-Fi address reachable from the CoreS3 and keep the fixture process running. It serves six episodes, stereo/mono-compatible MP3 audio and local endpoints for each station. Install each generated MOD separately.

```sh
python packages/examples/podcast/tests/fixture.py --bind 192.168.1.10 --port 8000 --output build/media-fixture
```

The Linux/WSL test runs the standalone Podcast, standalone WebRadio and the media-player collection under wasm3 against a loopback HTTP server. It checks Podcast artwork fallback and cancellation, decoded playback, pause and resume, background playback, and resource release. With `--renderer`, it also compares the English and Japanese Podcast and episode-list frames with the original Piu screens.

```sh
cmake -S packages/examples/podcast/tests -B /tmp/media-tests -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/media-tests
ctest --test-dir /tmp/media-tests --output-on-failure
python packages/examples/podcast/tests/fixture.py --host /tmp/media-tests/interaction --output build/media-fixture
```

The Podcast XML tokenizer is yxml from commit `66507906673bc6159d5d620414479954c9c21c24`. Its MIT notice is included in both source files. The local includes accommodate the freestanding MOD compiler. [Yxml](https://dev.yorhel.nl/yxml)

To repeat the four-MOD hardware trial, build fixtures on a PC with ffmpeg and the WASM toolchain. The default fixture address is the Windows hotspot gateway, `192.168.137.1`. On Windows, pass the CoreS3 diagnostic build directory, a prior DPAPI backup of that board, and the USB Wi-Fi provisioning image. The runner verifies a fresh backup, installs Podcast, UI Playground, hello_balloon and CATCH in sequence, then checks all six original flash regions and the original generation-47 boot. The hotspot's temporary network settings are part of that restoration. The startup log prints the new backup path for recovery after a power interruption.

```sh
python tests/hil/miniapps_acceptance_cores3.py prepare build/miniapp-fixtures
python tests/hil/miniapps_acceptance_cores3.py run build/miniapp-fixtures --port COM12 --build DIAGNOSTIC_BUILD --previous BOARD_BACKUP --provision PROVISION_APP.bin
python tests/hil/miniapps_acceptance_cores3.py restore NEW_BACKUP --port COM12
```

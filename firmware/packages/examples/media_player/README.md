# Podcast and WebRadio

Build the two-player MOD from `stackchan-idf` with `python packages/examples/media_player/build.py -o build/media-player.scmod`. Open Podcast or WebRadio from the app list and select Play. Returning to the face keeps the stream running. Starting the other player releases the previous stream. The volume Drawer offers four presets and shows the saved percentage. Look Around starts when its Drawer toggle is enabled.

Podcast uses the RSS reader and episode controls. It tries the selected episode's JPEG artwork first, then the feed's artwork, and renders a 64 × 64 RGB565 thumbnail. Changing the selection cancels the previous lookup. The secondary HTTP channel lets RSS load during radio playback. Media GETs follow up to five redirects and reject redirects from HTTPS to HTTP. WebRadio uses the eight stations from the standalone radio MOD.

The Podcast and WebRadio players, episode list and station list use SDK widgets rendered by ShapoGFX. To compare the English and Japanese layouts with the original XS frames, build `installed_mod_test` after running `prepare.py` and build the tests in `packages/examples/podcast/tests`. Run the Podcast test suite with `STACKCHAN_MEDIA_RENDERER` set to the absolute path of that `installed_mod_test` executable. The comparison covers every pixel in the 320 × 196 application area beneath the AppBar.

## Single-source player

From `stackchan-idf`, run `python prepare.py` to fetch the pinned dr_mp3 decoder. Build and flash the host with ESP-IDF. Build an independently replaceable MOD for an HTTP(S) URL that serves MP3 bytes directly.

```sh
python packages/examples/media_player/build.py --url http://192.168.1.10:8000/track.mp3 -o build/player.scmod
python tools/mod.py install build/player.scmod --port COM12
```

Tap the face to start. For finite tracks, tap again to pause and again to resume. With `--live`, tapping stops the radio and the next tap starts it again. The player retries a live stream after a network failure. A finite track ends after the decoder consumes its final frame.

A MOD can use `stackchan::media::MediaPlayer` directly. Call `open`, schedule `pump` using its returned delay in milliseconds, and call `stop` on disposal. A zero delay ends scheduling. Call `pause` and `resume` on a finite session. After `seek(seconds)`, schedule the pump again. Seeking reopens the URL and decodes forward to the next MP3 frame boundary. Cost scales with the distance from the start. `progress().position` is the submitted audio position in seconds. `duration` comes from the optional source hint.

The host decodes MPEG-1/2/2.5 Layer III frames with indexed bitrates, skips ID3v2/ID3v1 tags, and downmixes stereo to mono at the source rate. The player accepts CBR and VBR. Playlists, ICY metadata multiplexing, HTTP Range seeking, gapless delay/padding metadata, and RSS feed discovery remain separate features.

A reproducible LAN fixture can be served from a Windows directory containing an MP3:

```sh
ffmpeg -f lavfi -i sine=frequency=440:duration=15 -ar 44100 -c:a libmp3lame track.mp3
python -m http.server 8000 --directory .
```

Run `python packages/examples/media_player/tests/verify.py` with FFmpeg, libmp3lame and a C++17 compiler. It encodes a stereo VBR fixture, splits it across HTTP reads, exercises pause, resume, seek, reconnect, truncation and teardown, and compares the decoded waveform to FFmpeg's independent decoder.

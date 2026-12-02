# Monologue

Press button A or tap the face to hear one of the thirty lines from the original monologue. A press during speech is ignored. The installed C++ MOD synthesizes the lines locally with the cute Stack-chan voice at 24 kHz. Nineteen lines use the Japanese dictionary directly. Eleven supply a phonetic reading for words or punctuation that the dictionary misreads or cannot synthesize. The original surface text accompanies every reading in `lines.inc`.

## Verify the complete repertoire

Build the installed-MOD CTest project with its wasm3 replay executable, Node.js and the WASM C++ compiler available. Run these commands from `stackchan-idf` with the configured build directory in `BUILD`.

```sh
cmake --build "$BUILD" --target ai_stackchan_replay monologue_reference
ctest --test-dir "$BUILD" -R 'monologue-all-lines-wasm3|monologue-reference' --output-on-failure
```

The first test builds and runs both the ordinary random-selection package and a package that visits each line in source order. It replays the button A press through the input event queue, checks the text or reading against the original and checks that a second request during playback does not interrupt it. The second test synthesizes every line with the host dictionary and writes the expected sample counts to `$BUILD/monologue-reference.tsv`.

For a CoreS3 test, first back up factory, both MOD slots, NVS, PHY and the voice dictionary using the hardware verification workflow. Install a diagnostic host with the USB touch console and playback trace enabled, the matching voice dictionary, and `$BUILD/monologue-ordered.scmod`. Run the following using the IDF Python environment with pyserial and esptool installed.

```sh
python packages/examples/monologue/cores3.py --port COM12 --reference "$BUILD/monologue-reference.tsv"
```

The runner resets the board, waits for the installed MOD, taps once per line and compares the 24 kHz submitted frame count with the independent desktop synthesis. Each 48 kHz output count must be exactly twice that value, with a nonzero peak and zero underruns. These are measurements of digital speaker output. Restore the six backed-up regions and confirm that the original MOD boots after the test. For normal use, install the package built from `mod.cpp`.

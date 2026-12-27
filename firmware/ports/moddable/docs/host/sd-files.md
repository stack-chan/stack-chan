# SD files on M5StackChan CoreS3

The SDK10 ECMA-419 Files implementation owns FAT mounting, directory traversal,
and file IO. The card is mounted lazily when the MOD manager opens it, so a
missing or unreadable card does not stop firmware startup. `file.format` is 0:
mount failures never trigger formatting. The mounted root is `/sdcard`.

MODs remain read-only inputs from `mods/<name>.xsa`. Names are ASCII basenames
(letters, digits, `_`, `-`, with a lowercase `.xsa` suffix), at most 68 bytes.
Only regular files with positive sizes bounded by the `xs` partition are read.
Short reads fail. `mod-installer` checks archive layout and the compiled XS
version range before erasing or writing flash. The write and readback check and
restart flow run after archive validation.

## Shared LCD and SD pin

GPIO35 is shared between LCD DC and SD MISO. `withSDCard` deactivates LCD SPI,
connects MISO, and switches GPIO35 to an input before any Files call, including
the first lazy bootstrap. Its `finally` block restores LCD output even when
mount, status, or read fails. Calls are synchronous. Do not return a Promise,
use `await`, retain open handles, or access `device.files` outside this guard.
The board module holds only this hand-off and the archive version information
from the compiled XS headers.

The standard root module mounts on import, and XS caches a throwing module
evaluation. To let the MOD manager retry after a missing-card mount failure,
this board wraps the SDK root bootstrap binding in a deferred function and
caches only successful roots. Directory and file operations use the SDK
implementation directly.

The slot is `SPI3_HOST`, CS4, MISO35, MOSI37, SCK36, at 20 MHz. Hot-swap is not
supported. The card stays mounted for the rest of the boot.

## Audio and other files

Synchronous, bounded audio saves can use the SDK API through the same guard
without adding a second storage implementation:

```ts
import { withSDCard } from 'stackchan-sdcard'

withSDCard((files) => {
	const file = files.openFile({ path: 'audio/recording.wav', mode: 'w' })
	try {
		file.write(wavBytes, 0)
		file.flush()
	} finally {
		file.close()
	}
})
```

The application must create `audio` beforehand, choose a safe relative path,
and bound memory and file length. The MOD manager exposes no card write or
format operation. The firmware includes no recording UI or asynchronous SD
streamer.

## Verification

`npm run test:unit` covers invalid basenames, non-files, empty or oversized
inputs, exact-limit reads, truncated IO, and handle cleanup. Run the POSIX Files
smoke test with `STACKCHAN_MODULE_TEST_FILTER=mod-files npm run test:moddable`.
It creates and removes its own scratch directory on the simulator host and
refuses an existing scratch directory. It verifies SDK directory and file
semantics and archive acceptance or rejection, not hardware SD behavior.

`npm run build:release:m5stackchan_cores3` verifies the native FAT and SDSPI
link. Hardware verification uses a prepared card to list and install a known
MOD, reject an oversized or corrupt archive without flash writes, and confirm
missing-card recovery and LCD operation after each attempt. These build and test
commands do not format, erase, flash, or write to an SD card.

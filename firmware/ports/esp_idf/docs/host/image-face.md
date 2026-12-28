# Image faces and ImageAvatarPack (C++ host)

The CoreS3 C++ host renders image-based faces through two distinct paths under `firmware/ports/esp_idf/components/expression/`:

1. **Built-in masked face designs** embedded in `face_masks.bin` and rendered by [face_design.cpp](../../components/expression/face_design.cpp):
   - `"image"`: Moddable-avatar-style alpha masks for iris (16×16, shifted by eye gaze), 6-frame eyelid (24×24), and 6-frame mouth (80×40), tinted with the active RGB565 `Palette`.
   - `"stackchan-demo"` (`FaceDesign::imageAvatar`): Built-in demo image avatar using fixed per-emotion color presets (normal, happy/hot, sad/cold/sleepy, angry), a head mask (200×120), left/right hand masks (42×36), 4-frame eyes (28×28), and a 4-frame mouth (80×32).
2. **MOD-registered `ImageAvatarPack` (`IAP1` binary format)** registered at runtime via `ctx.ui.registerFace(...)` and rendered by [image_avatar.cpp](../../components/expression/image_avatar.cpp).

All built-in design keys recognized by `expression::faceDesign()` are `"simple"`, `"small-face"`, `"dog"`, `"image"`, `"jitome"`, `"deal-with-it"`, `"relaxed"`, and `"stackchan-demo"`. In `default_behavior` ([choices.hpp](../../../../packages/default_behavior/choices.hpp)), the Drawer selector exposes `"image"` (alongside `"simple"`, `"dog"`, `"jitome"`, and `"deal-with-it"`) and restores NVS `ui.type` at boot if it matches one of those choices. `"stackchan-demo"` and custom `IAP1` packs are selected from MOD code via `ctx.ui.setFace(...)`.

## Runtime rendering and state mapping

In `renderTask` ([stackchan_mod.cpp](../../main/stackchan_mod.cpp)), every face path consumes the same host `ExpressionState` snapshot on 30-row horizontal strips:

- **Emotion (`Emotion::neutral` .. `Emotion::hot`, 8 values)**:
  - `"stackchan-demo"` maps emotions onto 4 built-in presets (`normal`, `happy` for `happy`/`hot`, `sad` for `sad`/`cold`/`sleepy`, `angry`).
  - `ImageAvatar` (`IAP1`) indexes the 8-byte `emotionMap` in the pack header to pick an expression descriptor.
- **Eye opening (`leftEye * eyelid`, `rightEye * eyelid`)**: Clamped to `[0, 1]` and quantized to the sheet's frame count (`round(ratio * (frames - 1))`).
- **Mouth opening (`mouth`)**: Clamped to `[0, 1]`, driven by `ctx.face.setMouthOpen()`, local audio playback level, or USB Dock RMS.
- **Breath offset (`motion.breathOffset`)**: Shifts Y placement vertically unless disabled with `ctx.ui.setFaceMotionEnabled(false)`.
- **Theme palette (`primary` / `secondary` in RGB565)**:
  - `"image"` tints iris and mouth with `primary` and eyelid masks with `secondary`.
  - `"stackchan-demo"` and `IAP1` `ImageAvatar` use their own embedded colors for sprite pixels; `secondary` still fills the strip background before drawing.
- When any non-`"simple"` design or registered custom avatar is active, the ShapoGFX 3D face renderer (`avatar3d`) is bypassed.

## Registering a custom `ImageAvatarPack` (`IAP1`) in a MOD

Custom image packs are compiled into the MOD as `stackchan::ImageAvatarPack<N>` ([mod.hpp](../../../../sdk/core/include/stackchan/mod.hpp)): a 40-byte NUL-terminated name followed by an `IAP1` payload.

### `IAP1` binary layout and host limits

Validated strictly by `valid()` in [image_avatar.cpp](../../components/expression/image_avatar.cpp) and `SC_IMAGE_AVATAR_REGISTER` in [installed_mod.cpp](../../../../runtime/installed_mod.cpp):

- **Header (20 bytes, little-endian)**:
  - `0..3`: Magic `"IAP1"`
  - `4..7`: `uint16 width`, `uint16 height` (`1..1024` each; centered on the 320×240 screen)
  - `8..11`: `uint16 exprCount` (`1..64`), `uint16 sheetCount` (`1..128`)
  - `12..19`: `uint8 emotionMap[8]` (each `< exprCount`)
- **Expression table (`36 * exprCount` bytes)**: 6 layer entries per expression (`int16 x`, `int16 y`, `uint16 sheetIndex`). Layers 0–2 always show frame 0; layer 3 tracks left eye opening, layer 4 tracks right eye opening, and layer 5 tracks mouth opening.
- **Sheet headers (`10 * sheetCount` bytes)**: Each sheet header stores `uint16 w` (`1..1024`), `uint16 h` (`1..1024`), `uint16 frames` (`1..64`), and `uint32 rowOffsetTable` (byte offset from the start of the `IAP1` payload).
- **Row offset tables and RLE rows (contiguous, payload-relative, no gaps)**:
  - All offsets (`rowOffsetTable` and every row offset entry) are byte offsets from byte `0` of the `IAP1` payload (excluding the 40-byte `ImageAvatarPack` name prefix).
  - Sheet `0` must start immediately after the sheet headers (`rowOffsetTable == 20 + 36 * exprCount + 10 * sheetCount`).
  - Each sheet's `rowOffsetTable` contains `h * frames + 1` little-endian `uint32` entries (`(h * frames + 1) * 4` bytes, ordered frame `0` rows `0..h-1`, then frame `1`, etc., ending with the sheet end offset). Its first entry must point immediately after the table (`rowOffset[0] == rowOffsetTable + (h * frames + 1) * 4`).
  - Row `y` spans `[rowOffset[y], rowOffset[y + 1])` (`rowOffset[y + 1] >= rowOffset[y]`, length a multiple of 5 bytes) as 5-byte RLE runs (`uint16 runLength >= 1`, `uint16 rgb565`, `uint8 alpha`) whose `runLength` values sum to exactly `w`.
  - Sheets are packed back-to-back with no padding or trailing bytes: each subsequent sheet's `rowOffsetTable` must equal the previous sheet's sentinel `rowOffset[h * frames]`, and the final sheet's `rowOffset[h * frames]` must equal the total `IAP1` payload size.
- **Host limits**:
  - Maximum payload size: **256 KiB** (`256 * 1024` bytes), also bounded by the 512 KiB `.scmod` slot.
  - Maximum **4** simultaneously registered custom avatars per MOD (shared between `ImageAvatarPack` and AVDS `AvatarBytecode`; exceeding returns `SC_LIMIT`).
  - Names colliding with built-in face keys or already-registered avatars are rejected (`SC_INVALID`).

### Minimal MOD usage

See [`packages/examples/image_avatar_lite/mod.cpp`](../../../../packages/examples/image_avatar_lite/mod.cpp) for a complete example:

```cpp
#include "stackchan/mod.hpp"

constexpr auto slime =
#include "slime.inc"
;

stackchan::Status start(stackchan::StackchanContext& ctx) {
    auto result = ctx.ui.registerFace(slime);
    if (result.isOk()) result = ctx.ui.setFaceMotionEnabled(false);
    if (result.isOk()) result = ctx.ui.setFace("image-avatar-lite-slime");
    return result;
}
```

Use `ctx.ui.unregisterFace("image-avatar-lite-slime")` to release a slot; if that avatar is currently active, the host resets the active avatar.

## Differences and limitations compared to Moddable

- **No JSON manifest `config.ui.avatar` or runtime PNG loading**: There is no manifest-level avatar pack selection or SD card image decoder. Packs must be pre-converted to `IAP1` byte arrays embedded in the `.scmod`.
- **No automatic fallback on unknown face IDs**: Calling `ctx.ui.setFace("unknown")` returns `SC_INVALID` and leaves the current face unchanged rather than falling back to `"stackchan-demo"`. Handle `SC_INVALID` in your MOD if you want fallback behavior.
- **No eye-gaze offset in `IAP1` packs**: Only the built-in `"image"` design offsets iris masks by `leftGaze`/`rightGaze`; `IAP1` packs animate eye layers solely via openness ratios.

## Build and verification

Build and install the `image_avatar_lite` sample MOD from the repository root (`cd firmware`):

```sh
cd firmware
python3 ports/esp_idf/tools/mod.py build packages/examples/image_avatar_lite/mod.cpp --std c++20 -o image_avatar_lite.scmod
python3 ports/esp_idf/tools/mod.py install image_avatar_lite.scmod --port PORT
```

Verification checklist:

1. **Automated build checks**: Run `python prepare.py`, `idf.py build`, and `python tests/host_components.py build` from `firmware/ports/esp_idf`, plus `python ../../sdk/tests/standalone.py build/dist` once `build/dist/mod-sdk.zip` and `build/dist/cores3-host.zip` are packaged (which compiles `image_avatar_lite` with the standalone SDK).
2. **Custom `IAP1` on device (`image_avatar_lite`)**: Tap the display repeatedly and confirm emotion changes (`neutral` -> `sad` with open mouth -> `angry` with left eye closed) and clean alpha compositing over the background.
3. **Built-in `"image"` face (`default_behavior`)**: Select **Image** from the Drawer **Face** menu and confirm eye-gaze drift, blinking, mouth movement during **Speak**, and theme inversion via **Color Scheme**.
4. **Error handling**: Confirm registering a duplicate or built-in name or calling `setFace()` with an unknown name returns `SC_INVALID` without crashing or corrupting the active face.

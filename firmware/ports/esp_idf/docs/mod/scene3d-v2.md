# Retained Scene3D v2, first product slice

This additive capability leaves the v1 triangle packet, its opcodes, and the
64-triangle child-Wasm profile unchanged. The parent may explicitly delegate V2 foreground drawing. A normal installed Wasm MOD and a native C++ MOD use the same
SDK interface, host dispatcher and rasterizer.

## Scope and viewport

Query `RetainedScene::capabilities(role)` before opening a role.
`SC_SCENE3D_FOREGROUND` uses a current MainScreenHandle (320 × 196,
screen y=44); `SC_SCENE3D_FACE` uses the face layer (320 × 240).
Each open issues a new generation token including when the same foreground
screen is closed and reopened. A face provider may retain its mesh and last
frame while a foreground app is open; face presents during that app return
BUSY rather than doing hidden rendering. Normal app bar, drawer and subtitle
composition remain host-owned. Closing/losing a face provider uses the
ordinary 2D recovery design, never the native 3D face as a substitute for a
successful MOD frame.

## Dynamic indexed mesh

```cpp
#include <stackchan/scene3d_v2.hpp>
auto scene = RetainedScene::open(SC_SCENE3D_FOREGROUND, screen);
// Allocate staging metadata, upload sequential bytes, validate then publish.
auto candidate = scene.value().begin(vertexCount, triangleCount);
// write(candidate.value(), offset, bytes, count) in chunks <=4096 bytes
// commit(candidate.value()) atomically replaces the previous active mesh.
// present({candidate.value(), background, 0, eye, target, fov});
```

The first schema is little-endian XYZ binary32 vertices followed by indexed
RGB565 triangles (three local u16 indices and one u16 color). Counts are bounded
before multiplication: 1024 vertices and 1024 triangles, at most 20,480 bytes
per mesh. Each role owns at most one active mesh and one staging mesh. Staging
must be complete and valid before it replaces the committed mesh; invalid
data, non-finite values, index errors, partial and out-of-order writes fail
closed. The role/token/revision must match on all calls. Discarding a mesh
does not mutate an already-published immutable pixel snapshot; closing the
role clears its visual layer. Host rendering is synchronous through the
existing scene writer; it renders into a spare frame and publishes only on
success. The 40ms frame gate and actual native arena/triangle/span-drop
checks remain authoritative. The caps describe maximum accepted input,
not a guarantee that every camera/mesh fits the native arena.

One active renderer allocation uses the exact viewport: three RGB565
frames plus 128KiB arena. A face and an app may both retain their previous
frame while switching. On CoreS3, allocation must come from PSRAM; verify
combined memory/latency and network/audio coexistence before enabling the
standard face path by default.

## Remaining stages (not included)

The rigid profile below does not include textures, weighted skinning,
clip playback or imported model assets. The face-role fixture is original
test geometry with 162 triangles, not the existing standard 3DFace. The separate standard_face package uses a read-only display sample.
The existing native 3DFace tests remain its oracle for expressions, hands,
props and effects. Pixel parity, actual device performance, signed distribution and
factory-vs-installed artifact equality are release gates, not implied by
this slice. Do not enable this test face as default or claim parity.

## Schema 1 author contract and PC evidence

Use the public constants in stackchan/scene3d_v2_abi.h (operations 640–648).
Require schema 1 and both INDEXED and DYNAMIC bits for procedural updates.
Existing child permissions keep the v1 protocol. Only the parent owns the leases.
Write a complete replacement in ascending byte order. A short commit fails
and leaves staging open for the remaining bytes or discard. A complete mesh
with invalid indices or coordinates consumes staging and preserves the active
mesh. During disposal and SC_CLOSE only mesh discard and role close remain
available. Release reclaims any leases the guest leaves open.

The guarded PC fixture on 2027-01-01 loaded one generation-1 test package
through loadSlots in each slot. All four RGB565 snapshots matched across
slots (initial, updated, foreground, resumed). It rejected corruption, NaN,
invalid indices, oversized counts, invalid offsets, replay and stale tokens.
The fixture drives RetainedRuntime directly with a closing flag. It does
not exercise InstalledMod event scheduling, factory provisioning or the
standard face.

## Delegated TV drawing

| Capability | Ordinary MOD | V2 child | V1 child |
| --- | --- | --- | --- |
| Role | Foreground or face | Borrowed foreground only | Virtual main only |
| Mesh vertices / triangles | 1024 / 1024 | 256 / 128 | 64 explicit triangles |
| Active + staging payload | 2 × 20480 B per role | 2 × 4096 B per guest | One event packet |
| Draw calls | Shared 40 ms gate | One present last, up to 12 ABI calls, one mesh begin per event | One present |
| Network, nesting, role open/close | Parent policy | Denied | Denied |

Use permission 4 alone in the trusted parent catalog. Pin the exact normalized
Wasm length and SHA-256 before downloading. The parent owns the current main
screen and retains its foreground lease across channel changes.

```cpp
// Parent, after checking the download length
auto lease = RetainedScene::open(SC_SCENE3D_FOREGROUND, screen);
if (lease.isErr()) return Status::err(lease.error());
return child.open(screen, download, received, entry.hash, ChildDraw::retained);
```

Keep the lease handle for cleanup. Call child.frame() on subsequent events,
child.close() on zap and close the lease when leaving TV. The child includes
stackchan/child.hpp and uses auto scene = childForeground() in place of open.
Use the same capabilities, begin, write, commit, discard and present methods.
The local token cannot address the parent store. A new guest starts empty.
Any invalid child operation ends that guest. A trap after present leaves the
published image unchanged. SC_BUSY on a timer keeps the guest alive, including
its committed mesh. A busy launch requires reopening. The host checks lease
ownership before rendering and again before publishing. Native rendering
checks a cooperative 40 ms deadline every 16 primitives and 16 rows. This
does not preempt one renderer call or guarantee an audio deadline.

Run packages/examples/retained_scene/guard_pc.py in the pinned PC environment.
The 2027-01-01 loopback run rendered 158 frames through the Wasm TV parent,
rejecting the intentionally corrupted first download, then switching V2 to
V1 automatically and V1 to V1 by touch. Fifteen invalid child cases preserved
the old image. The fixture uses the native child runtime and a test dispatcher.
It measures neither device HTTPS nor the full InstalledMod lifecycle.

Set SC_V1_REFERENCE to the archived TV100 fixture directory to also rebuild the
archived V1 harness against the current loader and renderer. On 2027-01-01
all 100 final-candidate Wasm SHA-256 values matched, all 6500 events completed
under the original limits, and 400 PPM files matched byte for byte. This
harness captures V1 calls directly. The nested TV test separately exercises
the child dispatcher and the parent download path. The same option also
runs the archived TV binaries from temporary copies. The final run rendered
157 frames in the mixed V2/V1 player, 158 in V1 and 158 in 2D. The original
15 rejected guests and the busy-frame recovery checks passed. The initial
channel 0 error is an intentional corrupted download in each run.

## Rigid pose profile

Check schema 1 and feature SC_SCENE3D_V2_RIGID before presentPose (648).
The packet is 456 bytes, including the original 44-byte frame. Zero-initialize
it each tick. It references a committed mesh and never retains a guest pointer.

| Feature | Accepted values for ordinary MODs and delegated children |
| --- | --- |
| Local pose | 1–8 nodes, XYZW unit quaternion and XYZ translation |
| Hierarchy | parent 0 means root, otherwise one-based index of an earlier node |
| Material | RGB565 triangle color multiplied by node tint, white preserves color |
| Light | RGB565 ambient and directional diffuse with computed flat face normals |
| Camera | eye and target with Y up, FOV 25–100 degrees, orthographic half-height 0.25–64 or 0 for perspective |
| Time | 1–4 horizontal bands, 0–350 ms total delay, zero delay for one band |
| Work | triangles × requested bands ≤ 128 for children or 1024 for ordinary MODs |

Nodes consume contiguous triangles in order. Their counts must sum to the
mesh triangle count. A zero-count node can act as a pivot. The host applies
local rotation then translation, walking toward the root. Positions, velocities
and translations use components in [-64,64]. A nonzero diffuse color requires
a light direction of length at least 0.1. The renderer normalizes it.

```cpp
// One rigid part. Reuse the committed mesh across ticks.
sc_scene3d_pose p{};
p.frame = {mesh, 0x1082, 0, {0,0,6}, {0,0,0}, 55};
p.node_count = 1;
p.nodes[0].triangle_count = triangleCount;
p.nodes[0].w = 1;
p.nodes[0].tint = 0xffff;
p.ambient = 0x4208;
p.diffuse = 0xffff;
p.light_direction = {0,0,-1};
p.bands = 1;
return scene.presentPose(p);
```

For a second proof, use a rotating zero-count parent and a translated child
with parent=1. Set ortho_half_height=1.25, bands=4 and delay_ms=300.
Set the parent velocity.x to 2 units/s. Band j samples the current local
translation minus velocity × 0.1 × j. Supply the current pose once per tick.
This is linear motion sampling. Rotations and camera remain constant across
bands. No gameplay, audio or input callback runs per band. The PC fixture
compares the delegated Wasm result with four full native images using baked
geometry and tint, then checks zero delay and reversed lighting.

## Face compatibility gate

Applications keep the C++, JS and Wasm Face interfaces, including expression,
gaze, eye openness, lip sync, palette and motion. Preserve Simple, 2D, 3D,
custom avatar selection and defaults. Applications never need mesh commands.
The current host resolves semantic state once per display tick. An ordinary
Wasm provider reads a snapshot of that state and uses the
same public drawing ABI as any other provider. The face lease does not confer input, audio or camera access.

Before changing defaults, compile existing clients and replay identical inputs and
timestamps against existing renderers and both package origins. Verify gaze,
blink, speech, touch, props, hands, effects, overlays, cancellation, resume,
provider exit and restoration of the selected design. Keep native oracle
captures separate from MOD output and record recovery as a failure path.

A face button and a face provider have independent lifetimes. Removing a
button must leave the provider and its pixels intact. On provider loss the
host displays the explicit 2D recovery face. After the next MOD successfully
creates its context, a MOD without a face lease uses the configured design
again. A failed startup must not clear recovery.

The PC sample uses the existing C++ Face methods from Wasm in both slots.
Its dispatcher verifies emotion, gaze, eyelid, mouth and color payloads.
The harness syntax-checks installed_mod.cpp separately. It does not run the
device event loop. Run guard_pc.py --avatar for the existing CoreS3 native
oracle. On 2027-01-01 it passed 28 front-face comparisons, touch transforms,
drawer and band redraws, voice-driven mouth input, props, effects and hand
poses. These results apply only to the existing native renderer. The JS
Moddable tests remain a separate gate.

## Ordinary face provider

From firmware, build the independent package with
`python3 ports/esp_idf/tools/mod.py build --speed packages/standard_face/mod.cpp -o standard-face.scmod`.
It has no external assets. It is opt-in. It does not replace default_behavior.

Any ordinary provider holding the current face lease can call
`scene.readFaceFrame(sample)` (649). The display publishes the already
resolved eyelids, mouth, gaze, breath offset in pixels, emotion and palette.
The sample also carries the display clock, scene revision, touch contacts,
tracked hands, reaction, effect and sampled visual key. Only use visual
fields when animated is set. Repeated reads do not advance a timeline.
SC_BUSY means wait for a visible face tick. A retained present also returns
SC_BUSY when it misses the cooperative deadline or the face is covered
during rendering, even if it was uncovered before publication. Keep the
lease and start from a fresh sample. The last published pixels stay visible.
A revoked token remains SC_INVALID. Capacity and invalid layer failures
remain SC_LIMIT. Do not retry all errors indiscriminately.

A previous lease, a TV child or a foreground role cannot read this sample. Do not apply blink or lip
sync a second time. No raw audio, camera buffers or device handles cross
this boundary.

Use --speed for this package. Clang size optimization exhausted the ordinary
event budget on dense scenes. The guest rejects size optimization at build
time. Other MODs retain their default flags.

The guest handles the 2400 ms automatic cycle, expressions, touch, hand
poses, all 14 props, occlusion, magnification and five symbol effects.
Tracked hands override gestures and visual keys override tracked hands.
Speech takes precedence over automatic mouth motion. Up to six callbacks
share one sample. A hidden face, new revision, reaction or effect change,
or a sample older than 120 ms cancels unfinished work. Only the final
present publishes pixels. The host still composes bounded 2D effects,
captions, badges and drawer controls. Native 3D remains available through
the existing selection without a lease. It cannot supply a missing MOD frame.

## Optional composition pass

Query SC_SCENE3D_V2_LAYERS (8) alongside RIGID. Both full roles support
RetainedScene::compose(packet,count) (650). Delegated TV children cannot
request this pass or read Face state. TV proofs still use 648.
A packet begins with a pose, followed by 1 to 320 commands of 56 bytes.
Storage is borrowed synchronously. Validation and drawing use the spare
image under the same 40 ms deadline as the mesh. Failed passes leave the
visible image unchanged. No external pointers or texture handles are accepted.

Each command has a kind, a 24-bit RGB value and twelve finite binary32
values in [-2048,2048]. Zero unused fields. Vectors use xyz.
The oblique pass projects (x,y,z) to (40+x/2,(y-0.58z)/2) in viewport
pixels with a quarter-pixel sampling offset. Its 240 columns are centred
horizontally and clipped to viewport height. Tiles use viewport pixels.

| SC_LAYER kind | Payload in order |
| --- | --- |
| QUAD | Four vertices in winding order |
| DISC / FLAT_DISC | Centre, radius, aspect (1 for circular). Flat uses the xz plane |
| ROD | Two endpoints and width |
| MASK_BEGIN / MASK_END | Accumulate column coverage |
| LENS | Centre, radius 1 to 100, high and low bytes of RGB565 colour replaced by rgb. Magnification is 1.5x |
| TILE | Left and top in pixels. Nonzero rgb clips against accumulated coverage |
| ELLIPSOID | Tile-local centre, unit normal, equatorial radius, equatorial to polar ratio 1 to 4 |
| CAPSULE | Tile-local endpoints and radius |
| END | Composite the shaded 68 by 68 depth tile and outline |

Only solids and END are legal inside a tile. Limits are 6400 polygon
vertices (32 per disc, 4 per rod or quad), two lenses, four tiles and
40 solids. Tile scratch and mask add 16,304 bytes per scene storage
alongside the 128 KiB arena and three RGB565 images (460,800 bytes for
face or 376,320 for foreground). Guest linear memory remains capped at
512 KiB, stack at 16 KiB and gas at 2,000,000 per event.

## PC comparison, 2027-01-02

One 110,767-byte distribution archive round-trips through package_release,
load_release and flash_release as the selected initial MOD. The other path
runs mod.install_on_device on an empty memory device. Boot selection is
simulated. Non-MOD release files are synthetic. Both generation-1 images
match byte for byte. loadSlots then runs independently in A and B with
Wasm3. Production defaults and device contents remain unchanged.

- Distribution SHA-256 cf48dfa81e3adfeec659f97fbf03c64e7067de20853f573884a0059bed025fc3
- Wasm SHA-256 4ff9c7abbc84c10b298fe5ea0f3b2aeb8a3c70821b2566e4212cd720feea8ca9
- Both installed images SHA-256 2e3d0c54d5f84cba5c75608048789b036a26f80e40bcc30f7586e4fb15fe65ee

All 147 A/B pairs matched exactly. Against the original avatar3d renderer,
137 frames matched exactly, including all 28 upright neutral/happy samples.
Paint differed at 18 of 76,800 pixels, within the 24-pixel allowance.
Other differences were at most four pixels. The guest uses a shorter
eye contour and freestanding trigonometry. Peak gas was 1,746,028.
Tests include all scene selections, automatic wrap, reaction plus effect,
speech, tracked and keyframed hands, drag, zoom, reset, interruption
mid-frame, fresh-sample resume and stale lease. Both slots also exercised four interruptions in flight. A PC-only hook
covered the face after the first strip, covered and uncovered it within
one render, or stalled the mesh or layer pass for 50 ms. All eight cases
preserved the old frame and scheduled another timer. A fresh sample
changed the displayed background on the same module and token. The TV
and catalog tests link a separate build without these hooks.

Sixteen child refusals
and the mixed V1 child passed. The archived 100-program run reproduced
all 400 reference images over 6500 events. The independent --avatar run
also passed 28 face comparisons and 1200 band redraw frames.

On a configured WSL PC, point SC_TV_CACHE at an existing output directory
from packages/examples/meaningless_tv/test.sh (including native-build/build).
Put the matching clang++ and wasm-ld on PATH. Run
python3 packages/examples/retained_scene/guard_pc.py from firmware.
It uses the shared build lock. Outputs are in ~/scene3d-v2-pc/out.
For --avatar set STACKCHAN_SHAPOGFX_SOURCE to the prepared ShapoGFX tree.
Pass the output directory containing faces.csv and faces.rgb565 to
compare.py to generate comparison.html. Physical CoreS3 timing, heap
high water, audio/BGM with HTTPS and P4X remain separate checks.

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

Set SC_V1_REFERENCE=/home/sskw/tv-random-all-100 to also rebuild the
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
The current host resolves semantic state once per display tick. For the
future Wasm renderer, publish a read-only snapshot of that state and use the
same public drawing ABI as any other provider. The face lease does not confer input, audio or camera access.

Before migration, compile existing clients and replay identical inputs and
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
Moddable tests and standard Wasm provider parity remain separate gates.

## Ordinary face provider

From firmware, build the independent package with
`python3 ports/esp_idf/tools/mod.py build packages/standard_face/mod.cpp -o standard-face.scmod`.
It has no external assets. It is opt-in. It does not replace default_behavior.

Any ordinary provider holding the current face lease can call
`scene.readFaceFrame(sample)` (649). The display publishes the already
resolved eyelids, mouth, gaze, breath offset in pixels, emotion and palette.
The sample also carries the display clock, scene revision, touch contacts,
tracked hands, reaction, effect and sampled visual key. Only use visual
fields when animated is set. Repeated reads do not advance a timeline.
SC_BUSY means wait for a visible face tick. A previous lease, a TV child
or a foreground role cannot read this sample. Do not apply blink or lip
sync a second time. No raw audio, camera buffers or device handles cross
this boundary.

The PC test builds the ordinary distribution archive, verifies its CRC,
wraps the same Wasm in a generation-1 slot and runs loadSlots in both slots.
The native renderer is used only to produce independent expected pixels.
A/B slot equality is distinct from validating factory packaging or device
installation. The 28 upright neutral/happy samples exercise eyelid and
mouth opening at fixed times. Foreground suspension requires a fresh
display sample on return.

### PC results, 2027-01-02

The two slots matched exactly across all 48 compared display samples.
Against the existing avatar3d renderer the 28 neutral/happy samples and
six additional upright emotions matched exactly. The interaction sequence
covers drag, pinch, double tap, asymmetric gaze, breath, palette, speech,
timeline and release. Rotation uses a reduced iris contour. The test allowed
up to 24 different pixels per transformed frame and observed at most 4.
Peak measured timer gas was 1,046,496 of 2,000,000. The child test rejects
face input reads. The V1 archive regression passed again.

- Distribution SHA-256 7c877fa0a22603f24e01a73ec66667ffdcf139b36af582455ccc5835ea41288d
- Wasm SHA-256 211a687805b1118d8c6c7bdbf5b640b694425ead231338f4b584ed2637d765d4

This package renders the head only. Tracked hands, prop occlusion, effects,
automatic gesture sequences and integration with bundled behavior remain
open. The native comparison uses simulated display inputs. It cannot establish
device timing, audio coexistence or touch sampling fidelity.

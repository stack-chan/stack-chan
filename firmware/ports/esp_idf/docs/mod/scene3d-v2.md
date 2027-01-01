# Retained Scene3D v2, first product slice

This additive capability leaves the v1 triangle packet, its opcodes, and the
64-triangle child-Wasm profile unchanged. No new operation is in the child
allowlist. A normal installed Wasm MOD and a native C++ MOD use the same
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

This slice is procedural indexed unlit geometry, not the full SCV2
rig/texture/lighting/temporal/skin schema. The face-role fixture is original
test geometry with 162 triangles, not the existing standard 3DFace. The next
stage publishes a readonly complete face semantic snapshot and ports its
geometry/behaviors to a normally packaged Wasm provider; the existing
native 3DFace tests (including every expression and prop/effect) remain its
oracle. Pixel parity, actual device performance, signed distribution and
factory-vs-installed artifact equality are release gates, not implied by
this slice. Do not enable this test face as default or claim parity.
## Schema 1 author contract and PC evidence

Use the public constants in stackchan/scene3d_v2_abi.h (operations 640–647).
Require schema 1 and both INDEXED and DYNAMIC bits for procedural updates.
Child modules keep the v1 protocol. Only the parent can hold these leases.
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
standard face. Authors must query future capabilities before using rig,
lighting, textures or temporal bands. No child opcode is reserved for them.

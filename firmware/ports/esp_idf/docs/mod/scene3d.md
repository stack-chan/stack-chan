# 3D drawing from a C++ MOD

Build each frame and call MainScreenHandle::present(), just like MainCanvas. The host uses its existing ShapoGFX renderer.

    #include <stackchan/mod.hpp>
    using namespace stackchan;
    static MainScene3D<12> frame;
    Status draw(MainScreenHandle screen) {
        frame.scene.clear(0x18c4);
        frame.scene.camera({2,1.5f,5},{0,0,0});
        auto result=frame.scene.triangle({-1,-1,0},{1,-1,0},{0,1,0},0xf800);
        if(result.isErr()) return result;
        return screen.present(frame);
    }

Use the existing MainScreen lifecycle and timers. The viewport is 320×196 below the AppBar. The scene builder also offers quad and indexed mesh, using RGB565, Y up, and arbitrary model units. A clear resets geometry and background, not the camera. Default camera is (0,0,6) looking at the origin, 55 degrees vertical FOV. Coordinates are bounded to ±64, FOV 25–100 degrees, clip distances 0.25–256, fixed world-up with at least 0.1 units between eye and target in the XZ plane, opaque double-sided triangles only. No textures, custom shaders, native pointers, or persistent GPU handles.

Regular MODs submit up to 128 triangles. ChildDraw::scene3d explicitly grants up to 64 triangles and one atomic frame per event. The default ChildDraw::canvas remains 2D only; use ChildDraw::both for both. Child code uses the same SDK and virtual MainScreenHandle{1}. An invalid/trapped child cannot publish a partial frame. Hash and memory admission remain unchanged. The child artifact packaging strips only LLVM 18's single fixed empty table; the host rejects any table, element section, or unsupported metadata.

A successful present replaces the previous screen content, including a 2D frame. Retained LCD snapshots own immutable pixels and survive guest-buffer reuse. Invalid packets and stale sessions return SC_INVALID, exhausted memory or raster budget returns SC_LIMIT, retained frame slots, concurrent writer or less than 40ms since the last submission returns SC_BUSY, and a non-Shapo host returns SC_UNAVAILABLE. A rejected frame leaves the previous one intact. Back and switching screens release ownership.

See the [Meaningless TV example](../../../../packages/examples/meaningless_tv/README.md), and [Japanese API guide](scene3d_ja.md). PC verification is not a claim about ESP32 timing, PSRAM pressure or audio coexistence.

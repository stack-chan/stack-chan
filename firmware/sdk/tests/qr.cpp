#include "stackchan/mod_loader.hpp"
#include "../../runtime/qr.hpp"
#include <fstream>
#include <vector>
#include "stackchan/drawer_model.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace stackchan;
using namespace stackchan::expression;
static DrawerModel drawer;
static bool failUpload, scheduled;
namespace stackchan::expression {
bool hasDrawerIcon(std::string_view) { return false; }
bool drawDrawerIcon(Surface, std::string_view, Point, bool) { return false; }
bool drawDrawerIcon(Surface, std::string_view, Point, bool, uint16_t) { return false; }
}
int32_t dispatch(void*, uint32_t op, uint8_t* bytes, uint32_t size) {
    void* data = bytes;
    if (op == SC_SCHEDULE) {
        scheduled = *static_cast<uint32_t*>(data) != 0;
        return SC_OK;
    }
    if (op == SC_MAIN_OPEN)
        return drawer.setMain(*static_cast<sc_mini_app_view*>(data)) ? SC_OK : SC_INVALID;
    if (op == SC_MAIN_TEXT)
        return drawer.setMainText(*static_cast<sc_mini_app_view*>(data)) ? SC_OK : SC_INVALID;
    if (op == SC_MAIN_CLOSE) {
        drawer.closeMain(*static_cast<uint32_t*>(data));
        return SC_OK;
    }
    if (op == SC_MAIN_CURRENT) {
        *static_cast<uint32_t*>(data) = drawer.currentMain();
        return SC_OK;
    }
    if (op == SC_MAIN_QR)
        return failUpload ? SC_LIMIT : qr::upload(drawer, bytes, size);
    assert(op == SC_MAIN_CANVAS);
    return drawer.setMainCanvas(*static_cast<uint32_t*>(data), false,
                                static_cast<uint8_t*>(data) + 4, size - 4) ? SC_OK : SC_INVALID;
}

int main(int argc, char** argv) {
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> wasm(std::istreambuf_iterator<char>{input}, {});
    mod_loader::Module module;
    assert(module.open(wasm.data(), wasm.size(), dispatch, nullptr));
    assert(module.event(SC_LAUNCH));
    assert(module.event(SC_CONTEXT_CREATED));
    uint8_t invalid[sizeof(uint32_t) + SC_QR_MAX_BYTES + 1]{};
    assert(qr::upload(drawer, invalid, 4) == SC_INVALID);
    assert(qr::upload(drawer, invalid, sizeof(invalid)) == SC_INVALID);
    assert(qr::upload(drawer, invalid, 5) == SC_INVALID);
    auto tick = [&] {
        assert(scheduled);
        scheduled = false;
        if (!module.event(SC_TIMER)) {
            std::fprintf(stderr, "QR event: %s\n", module.error());
            std::abort();
        }
    };
    for (int i = 2; i < argc; ++i) {
        tick();
        auto snapshot = drawer.snapshot();
        assert(snapshot.canvas.visible());
        uint16_t pixels[320 * 240]{};
        for (int y = 0; y < 240; y += 16)
            drawDrawerBase({pixels + y * 320, 320, 16, 320, 0, y}, snapshot);
        auto image = std::fopen(argv[i], "wb");
        assert(image);
        std::fprintf(image, "P5\n320 240\n255\n");
        for (auto p : pixels) std::fputc(p == 0xffff ? 255 : 0, image);
        std::fclose(image);
    }
    for (int i = 0; i < 6; ++i) {
        failUpload = i == 5;
        tick();
        auto snapshot = drawer.snapshot();
        assert(!snapshot.canvas.visible());
        assert(std::strcmp(snapshot.view.text, "QR unavailable") == 0);
    }
    failUpload = false;
    tick();
    assert(drawer.snapshot().canvas.visible());
    tick();
    assert(!drawer.snapshot().canvas.visible());
}

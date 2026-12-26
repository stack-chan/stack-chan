#include "cores3_lcd.hpp"
#include <array>
#include <board/cores3.hpp>
#include <cassert>
#include <lhal/v2/hal/display/strip_session.hpp>
#include <stackchan/board_bus.hpp>
#include <thread>
#include <vector>

namespace {
namespace hal = lhal::v2;
using Status = lhal_if_v2_status_t;
using Rect = lhal_if_v2_image_rect_t;
using Source = hal::data::Source;

struct Panel {
    Source* pending{};
    size_t remaining{};
    bool open{};
    unsigned releases{};
    std::vector<uint8_t> bytes;
    std::vector<Rect> windows;
} panel;

const hal::display::detail::DeferredStreamExt stream{
    [](void*, uint64_t) noexcept -> hal::memory::Allocator* { return nullptr; },
    [](void*, uint64_t, const Rect& rect, Source& src, size_t size) noexcept -> Status {
        assert(panel.open && !panel.pending);
        assert(size == rect.w * rect.h * 2u);
        panel.windows.push_back(rect);
        panel.pending = &src;
        panel.remaining = size;
        return LHAL_IF_V2_OK;
    },
    [](void*, uint64_t) noexcept { return panel.pending != nullptr; },
    [](void*, uint64_t) noexcept -> hal::result_t<bool> {
        assert(panel.open && panel.pending && panel.remaining);
        auto chunk = panel.pending->peek(panel.remaining);
        assert(chunk.has_value() && chunk->size && chunk->size <= panel.remaining);
        panel.bytes.insert(panel.bytes.end(), chunk->data, chunk->data + chunk->size);
        panel.remaining -= chunk->size;
        const auto advanced = panel.pending->advance(chunk->size);
        assert(advanced.has_value());
        if (!panel.remaining)
            panel.pending = nullptr;
        return panel.remaining != 0;
    },
    [](void*, uint64_t) noexcept -> Status { return LHAL_IF_V2_OK; }};

lhal_if_v2_display_ops_t panelOps() {
    lhal_if_v2_display_ops_t ops{};
    ops.get_info = [](void*, uint64_t, lhal_if_v2_display_info_t* info) -> Status {
        *info = {320, 240, lhal_if_v2_pixel_format_rgb565_be(), 0, 1, 1};
        return LHAL_IF_V2_OK;
    };
    ops.write_rect = [](void*, uint64_t, uint16_t, uint16_t, const lhal_if_v2_image_const_view_t*,
                        uint32_t) -> Status { return LHAL_IF_V2_UNSUPPORTED; };
    ops.flush = [](void*, uint64_t, const Rect*, uint32_t, uint32_t) -> Status { return LHAL_IF_V2_OK; };
    ops.query_ext = [](void*, uint64_t, uint32_t id) -> const void* {
        return id == hal::display::detail::kPrivateDeferredStreamExtId ? &stream : nullptr;
    };
    ops.begin_access = [](void*, uint64_t) -> Status {
        assert(!panel.open);
        panel.open = true;
        return LHAL_IF_V2_OK;
    };
    ops.end_access = [](void*, uint64_t, uint8_t* consumed) -> Status {
        assert(panel.open && !panel.pending);
        ++panel.releases;
        panel.open = false;
        *consumed = 1;
        return LHAL_IF_V2_OK;
    };
    return ops;
}
} // namespace

lhal_if::v2::DisplayHandle stackchan::board::display() {
    static const auto ops = panelOps();
    return lhal_if_v2_display_handle_t{&panel, &ops, 1};
}

int main() {
    using namespace stackchan;
    lcd::begin();
    constexpr Rect bands[] = {
        {4, 12, 17, 7}, {5, 23, 3, 29}, {0, 50, 320, 30}, {200, 100, 1, 1}, {8, 19, 289, 17}};
    std::array<uint16_t, 324 * 30> pixels{};
    for (unsigned frame = 0; frame < 3; ++frame) {
        lcd::Frame transfer;
        std::vector<uint8_t> expected;
        panel.bytes.clear();
        panel.windows.clear();
        for (const Rect& r : bands) {
            for (unsigned y = 0; y < r.h; ++y) {
                for (unsigned x = 0; x < r.w; ++x) {
                    const auto value = uint16_t(54321 + frame + y * 320 + x);
                    pixels[y * 324 + x] = value;
                    expected.push_back(value >> 8);
                    expected.push_back(value & 255);
                }
            }
            const auto before = pixels;
            transfer.write({pixels.data(), r.w, r.h, 324, r.x, r.y});
            assert(panel.open && panel.pending && pixels == before);
            pixels.fill(0xbeef);
        }
        std::thread other([] {
            std::unique_lock i2c(board::i2cBus(), std::try_to_lock);
            std::unique_lock sd(board::spiBus(), std::try_to_lock);
            assert(i2c && !sd);
        });
        other.join();
        transfer.finish();
        std::unique_lock sd(board::spiBus(), std::try_to_lock);
        assert(sd);
        assert(!panel.open && !panel.pending && expected == panel.bytes);
        assert(panel.windows.size() == std::size(bands));
        for (size_t i = 0; i < std::size(bands); ++i) {
            const auto& window = panel.windows[i];
            assert(window.x == bands[i].x && window.y == bands[i].y);
            assert(window.w == bands[i].w && window.h == bands[i].h);
        }
        transfer.finish();
        assert(panel.releases == frame + 1);
    }
}

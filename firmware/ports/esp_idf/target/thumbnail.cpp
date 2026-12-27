#include "thumbnail.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#ifdef ESP_PLATFORM
#include "rom/tjpgd.h"
using InputSize = UINT;
using OutputResult = UINT;
#else
#include "tjpgd.h"
using InputSize = size_t;
using OutputResult = int;
#endif

namespace stackchan::thumbnail {
namespace {
struct Decoder {
    Input input;
    Image& image;
    unsigned w{}, h{}, fitW{}, fitH{}, left{}, top{}, received{}, tail{};
    bool eof{}, invalid{};
    uint8_t skip[512]{};
};
InputSize read(JDEC* jpeg, uint8_t* to, InputSize requested) {
    auto& d = *static_cast<Decoder*>(jpeg->device);
    InputSize done = 0;
    while (done < requested && !d.eof && !d.invalid && !d.input.cancelled(d.input.context)) {
        auto* target = to ? to + done : d.skip;
        auto count = std::min<unsigned>(unsigned(requested - done), to ? 4096 : sizeof(d.skip));
        auto n = d.input.read(d.input.context, target, count);
        if (n < 0 || unsigned(n) > count || unsigned(n) > 2 * 1024 * 1024 - d.received) {
            d.invalid = true;
            break;
        }
        if (!n) {
            d.eof = true;
            break;
        }
        d.received += unsigned(n);
        for (int i = 0; i < n; ++i)
            d.tail = ((d.tail << 8) | target[i]) & 65535;
        done += n;
    }
    return done;
}
OutputResult output(JDEC* jpeg, void* bytes, JRECT* rectangle) {
    auto& d = *static_cast<Decoder*>(jpeg->device);
    if (d.input.cancelled(d.input.context))
        return 0;
    const auto* rgb = static_cast<const uint8_t*>(bytes);
    unsigned block = rectangle->right - rectangle->left + 1;
    for (unsigned y = 0; y < d.fitH; ++y) {
        unsigned sy = ((2 * y + 1) * d.h) / (2 * d.fitH);
        if (sy < rectangle->top || sy > rectangle->bottom)
            continue;
        for (unsigned x = 0; x < d.fitW; ++x) {
            unsigned sx = ((2 * x + 1) * d.w) / (2 * d.fitW);
            if (sx < rectangle->left || sx > rectangle->right)
                continue;
            auto* p = rgb + 3 * ((sy - rectangle->top) * block + sx - rectangle->left);
            d.image.pixels[(y + d.top) * width + x + d.left] =
                uint16_t((p[0] & 248) << 8 | (p[1] & 252) << 3 | p[2] >> 3);
        }
    }
    return 1;
}
} // namespace
bool decode(Input input, Image& image) {
    if (!input.read || !input.cancelled)
        return false;
    constexpr unsigned workBytes = 4096;
    std::unique_ptr<uint8_t[]> workspace(new (std::nothrow) uint8_t[workBytes]);
    Decoder d{input, image};
    JDEC jpeg{};
    if (!workspace || jd_prepare(&jpeg, read, workspace.get(), workBytes, &d) != JDR_OK || !jpeg.width ||
        !jpeg.height || jpeg.width > 4096 || jpeg.height > 4096)
        return false;
    auto largest = std::max(jpeg.width, jpeg.height);
    unsigned scale = 0;
    while (scale < 3 && unsigned(largest >> (scale + 1)) >= width)
        ++scale;
    d.w = jpeg.width >> scale;
    d.h = jpeg.height >> scale;
    if (!d.w || !d.h)
        return false;
    largest = std::max(d.w, d.h);
    d.fitW = std::max(1u, (d.w * width + largest / 2) / largest);
    d.fitH = std::max(1u, (d.h * width + largest / 2) / largest);
    d.left = (width - d.fitW) / 2;
    d.top = (width - d.fitH) / 2;
    std::memset(image.pixels, 0, sizeof(image.pixels));
    if (jd_decomp(&jpeg, output, scale) != JDR_OK)
        return false;
    while (read(&jpeg, nullptr, 512)) {
    }
    return !input.cancelled(input.context) && !d.invalid && d.eof && d.tail == 0xffd9;
}
} // namespace stackchan::thumbnail

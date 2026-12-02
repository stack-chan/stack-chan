#include "thumbnail.hpp"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
using namespace stackchan::thumbnail;
struct Source {
    std::vector<unsigned char> bytes;
    size_t offset{}, failAfter{~size_t{}};
    static int read(void* p, uint8_t* dst, unsigned size) {
        auto& s = *static_cast<Source*>(p);
        auto n = std::min({s.bytes.size() - s.offset, size_t(size), size_t(17)});
        std::memcpy(dst, s.bytes.data() + s.offset, n);
        s.offset += n;
        return int(n);
    }
    static bool cancelled(void* p) {
        auto& s = *static_cast<Source*>(p);
        return s.offset >= s.failAfter;
    }
    bool run(Image& image) {
        offset = 0;
        return decode({this, read, cancelled}, image);
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream stream(argv[1], std::ios::binary);
    Source src{{std::istreambuf_iterator<char>(stream), {}}};
    Image image;
    assert(src.run(image));
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 64; ++x)
            assert(image.pixels[64 * y + x] == (y < 16 || y >= 48 ? 0 : 0xf800));
    src.failAfter = 100;
    assert(!src.run(image));
    src.failAfter = ~size_t{};
    src.bytes.pop_back();
    assert(!src.run(image));
    std::fill(src.bytes.begin(), src.bytes.end(), 0);
    assert(!src.run(image));
}

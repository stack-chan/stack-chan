#include "../../../../host/runtime/stackchan_koe.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
struct Line {
    std::string_view text, koe{};
};
constexpr Line corpus[]{
#include "lines.inc"
};

bool render(std::ostream& out, unsigned index, const Line& line) {
    const bool dictionary = line.koe.empty();
    const auto input = dictionary ? line.text : line.koe;
    const sc_koe_options voice{100, 1, 0};
    std::vector<uint8_t> request(sizeof(voice) + input.size());
    std::memcpy(request.data(), &voice, sizeof(voice));
    std::memcpy(request.data() + sizeof(voice), input.data(), input.size());
    KoeSynth synth;
    if (synth.start(request.data(), request.size(), dictionary) != SC_OK)
        return false;
    std::array<int16_t, 3 * SC_KOE_FRAME> pcm{};
    unsigned frames = 0;
    int peak = 0;
    for (;;) {
        const auto count = synth.read24(reinterpret_cast<uint8_t*>(pcm.data()), sizeof(pcm));
        if (count < 0 || count > int(pcm.size()))
            return false;
        if (count == 0)
            break;
        frames += unsigned(count);
        for (int i = 0; i < count; ++i)
            peak = std::max(peak, std::abs(int(pcm[i])));
    }
    if (!frames || !peak)
        return false;
    out << index << '\t' << line.text << '\t' << frames << '\n';
    return bool(out);
}
} // namespace
int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    std::ofstream reference(argv[1], std::ios::binary);
    unsigned index = 0;
    for (const auto& line : corpus) {
        if (!render(reference, ++index, line)) {
            std::cerr << "Could not render line " << index << ": " << line.text << '\n';
            return 1;
        }
    }
    return index == 30 ? 0 : 1;
}

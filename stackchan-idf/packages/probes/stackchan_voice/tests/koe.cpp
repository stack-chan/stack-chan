#include "stackchan_koe.hpp"
#include <cassert>
#include <vector>
#include <algorithm>

std::vector<int16_t> render(KoeSynth& synth, bool cute) {
    unsigned char request[]{100, 0, uint8_t(cute), 0, 'k','o','n','n','i','c','h','i','w','a'};
    assert(synth.start(request, sizeof(request)) == SC_OK);
    assert(synth.start(request, sizeof(request)) == SC_BUSY);
    std::memset(request, 0, sizeof(request));
    uint8_t buffer[SC_KOE_FRAME * 2 + 1];
    assert(synth.read(buffer, 8) == SC_INVALID);
    std::vector<int16_t> audio;
    for (int i = 0; i < 400; ++i) {
        int n = synth.read(buffer + 1, sizeof(buffer) - 1);
        assert(n >= 0 && n <= SC_KOE_FRAME);
        if (!n) {
            synth.close();
            assert(synth.read(buffer + 1, sizeof(buffer) - 1) == SC_UNAVAILABLE);
            return audio;
        }
        auto previous = audio.size();
        audio.resize(previous + n);
        std::memcpy(audio.data() + previous, buffer + 1, n * 2);
    }
    assert(false);
    return {};
}
int main() {
    KoeSynth synth;
    auto normal = render(synth, false);
    auto cute = render(synth, true);
    assert(normal.size() > 400 && normal != cute);
    assert(std::any_of(normal.begin(), normal.end(), [](int16_t s){ return s > 200; }));
    assert(normal == render(synth, false));
    uint8_t bad[]{100,0,0,0,'a',0,'a'};
    assert(synth.start(bad, sizeof(bad)) == SC_INVALID);
}

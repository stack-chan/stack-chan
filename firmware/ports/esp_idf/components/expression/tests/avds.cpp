#include "stackchan/avatar.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace stackchan::expression;
constexpr uint8_t standard[]{
#include "../../../../../packages/examples/avatar_dsl/default_face.inc"
};
constexpr uint8_t aokko[]{
#include "../../../../../packages/examples/avatar_dsl/aokko_face.inc"
};
constexpr uint8_t omega[]{
#include "../../../../../packages/examples/avatar_dsl/omega_mouth.inc"
};

void verify(const uint8_t* bytes, size_t size, int skipRows = 44) {
    std::vector<uint8_t> guest(bytes,bytes+size);
    auto face=loadAvds(guest.data(),guest.size());
    assert(face && !loadAvds(guest.data(),13));
    std::fill(guest.begin(),guest.end(),0);
    assert(face->prepare(stackchan::Emotion::neutral,1,1,.5f,{}, {},0));
    std::array<uint16_t,320*240> whole{}, strips{};
    face->draw({whole.data(),320,240,320});
    for (int y=0;y<240;y+=8) face->draw({strips.data()+y*320,320,8,320,0,y});
    assert(strips==whole && std::count(whole.begin(),whole.end(),uint16_t(0))<320*240);
    fwrite(whole.data() + skipRows * 320, sizeof(uint16_t), (240 - skipRows) * 320, stdout);
}
int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    if (argc == 2) {
        std::ifstream file(argv[1], std::ios::binary);
        std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        assert(!bytes.empty());
        verify(bytes.data(), bytes.size(), 0);
        return 0;
    }
    verify(standard,sizeof(standard));
    verify(aokko,sizeof(aokko));
    verify(omega,sizeof(omega));
}

#include "stackchan/avatar.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
namespace stackchan {
template<size_t N> struct ImageAvatarPack { char name[40]; uint8_t bytes[N]; };
}
constexpr auto slime =
#include "../../../../../packages/examples/image_avatar_lite/slime.inc"
    ;
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    using namespace stackchan::expression;
    auto avatar=loadImageAvatar(slime.bytes,sizeof(slime.bytes));
    assert(avatar && !loadImageAvatar(slime.bytes,sizeof(slime.bytes)-1));
    auto invalid=slime;
    invalid.bytes[12]=255;
    assert(!loadImageAvatar(invalid.bytes,sizeof(invalid.bytes)));
    for (int i=0;i<3;++i) {
        auto emotion=i==1 ? stackchan::Emotion::sad : i==2 ? stackchan::Emotion::angry : stackchan::Emotion::neutral;
        assert(avatar->prepare(emotion,i==2 ? 0:1,1,i==1 ? 1:0,{}, {},0));
        std::vector<uint16_t> full(320*240), split(320*240);
        avatar->draw({full.data(),320,240,320});
        for (int y=0;y<240;y+=30) avatar->draw({split.data()+y*320,320,30,320,0,y});
        assert(full==split);
        fwrite(full.data()+44*320,2,320*196,stdout);
    }
}

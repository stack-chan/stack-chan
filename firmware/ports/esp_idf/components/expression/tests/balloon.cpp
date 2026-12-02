#include "stackchan/balloon_model.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <fstream>
#include <string>

using namespace stackchan::expression;
using Image = std::array<uint16_t, 320*240>;

int main(int argc, char** argv) {
    assert(argc == 2);
    struct Packet { sc_balloon_header h{}; char text[1024]{}; } p;
    BalloonModel model;
    BalloonLayout state;
    uint64_t revision = 0;
    const auto base = sc_balloon_options{SC_BALLOON_AUTO,SC_BALLOON_AUTO,SC_BALLOON_AUTO,SC_BALLOON_AUTO,
                                         SC_BALLOON_AUTO,SC_BALLOON_AUTO,SC_BALLOON_AUTO_TAIL,0};
    p.h.options = base;
    auto show = [&](const std::string& text) {
        std::memcpy(p.text, text.data(), text.size());
        assert(model.show(&p,sizeof(p.h)+text.size()));
        model.snapshot(revision,state);
    };
    auto image = [&](int rows) {
        Image frame;
        frame.fill(0x3186);
        for (int y=0;y<240;y+=rows)
            drawBalloon({frame.data()+320*y,320,std::min(rows,240-y),320,0,y},state,{0xffff,0});
        return frame;
    };
    show("日本語");
    assert(state.x==16 && state.y==184 && state.width==288 && state.height==44 && state.lineCount==1);
    assert(state.tail==SC_BALLOON_TOP_LEFT);
    const auto initial = image(240);
    assert(image(17)==initial);
    std::ofstream(argv[1],std::ios::binary).write(reinterpret_cast<const char*>(initial.data()),sizeof(initial));
    p.h.options.width = 52;
    show("日本語です");
    assert(state.lineCount==3 && state.height==56 && state.lines[0].end==6);
    p.h.options.right=4; p.h.options.top=8;
    show("一\n二\n三");
    assert(state.x==264 && state.y==8 && state.tail==SC_BALLOON_BOTTOM_LEFT);
    p.h.options=base;
    p.h.rows=2; p.h.row_bytes[0]=6;p.h.row_bytes[1]=3;
    show("日本語");
    assert(state.lineCount==2 && state.lines[1].begin==6);
    p.h.row_bytes[0]=1;p.h.row_bytes[1]=8;
    assert(!model.show(&p,sizeof(p.h)+9));
    uint64_t previous=revision;model.snapshot(revision,state);assert(revision==previous);
    p.h.rows=9; assert(!model.show(&p,sizeof(p.h)+9));
    model.hide();model.snapshot(revision,state);assert(state.width==0);
    auto hidden=image(30); for (auto px:hidden) assert(px==0x3186);
    p.h.rows=0;p.h.options.width=1;
    show(std::string(1024,'a'));
    assert(state.lineCount<=state.lines.size());
    p.h.options.left=-20;p.h.options.top=-20;p.h.options.width=55;
    show("日本");
    assert(image(13)==image(240));
}

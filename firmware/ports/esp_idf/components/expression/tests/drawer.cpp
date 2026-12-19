#include "drawer_kinds_pixels.hpp"
#include "face_bar_pixels.hpp"
#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <vector>
using namespace stackchan::expression;

static void testCanvas() {
    DrawerModel menu;
    const sc_mini_app app{3,"jump","ｽﾀｯｸﾁｬﾝ JUMP",1,0};
    assert(menu.registerMiniApp(&app,sizeof(app)));
    auto enter=[&] {
        menu.openMiniAppLauncher();
        menu.touchBegin(100,74);
        assert(menu.touchEnd(100,74).event==SC_MINI_APP_CREATE_BASE+3);
    };
    enter();
    struct SpritePacket { sc_mini_sprite header; uint16_t pixels[4]; };
    SpritePacket sprite{{3,0,0,2,2,0xf81f},{0xffff,0xf81f,0x07e0,0xf800}};
    assert(menu.setMiniAppSprite(&sprite,sizeof(sprite)));
    assert(menu.setMiniAppSprite(&sprite,sizeof(sprite)));
    sprite.pixels[0]=0;
    assert(!menu.setMiniAppSprite(&sprite,sizeof(sprite)));
    struct FramePacket { sc_mini_canvas header; sc_mini_draw commands[5]; };
    FramePacket packet{{3,5,0xf800,0},{
        {SC_MINI_RECT,128,-2,-1,8,3,0x001f}, {SC_MINI_SPRITE,0,2,1,2,2,0},
        {SC_MINI_RECT,0,0,0,320,196,0}, {SC_MINI_RECT,255,319,195,30,30,0x07e0},
        {SC_MINI_RECT,255,-32000,-31000,2,2,0}
    }};
    assert(menu.setMiniAppCanvas(&packet,sizeof(packet)));
    auto first=menu.snapshot();
    std::vector<uint16_t> pixels(320*240,0x4444);
    first.canvas.draw({pixels.data(),320,240,320,0,0});
    auto at=[&](int x,int y){return pixels[y*320+x];};
    assert(at(0,43)==0x4444 && at(0,44)==0x7810 && at(6,44)==0xf800);
    assert(at(2,45)==0xffff && at(3,45)==0x7810 && at(2,46)==0x07e0 && at(3,46)==0xf800);
    assert(at(319,239)==0x07e0 && at(318,239)==0xf800);
    for (int y=0;y<240;y+=13) {
        uint16_t tile[13*12];
        std::fill_n(tile,13*12,0x4444);
        first.canvas.draw({tile,10,std::min(13,240-y),12,1,y});
        for (int dy=0;dy<std::min(13,240-y);++dy) {
            for (int x=0;x<10;++x) assert(tile[dy*12+x]==at(x+1,y+dy));
            assert(tile[dy*12+10]==0x4444 && tile[dy*12+11]==0x4444);
        }
    }
    auto press=menu.touchBegin(319,239);
    assert(press.event-SC_MINI_APP_TOUCH_BEGIN_BASE==((319u<<8)|195u));
    assert(menu.touchEnd(319,239).event==(SC_MINI_APP_TOUCH_BASE|(319u<<8)|195u));
    assert(!menu.touchBegin(22,22).event);
    menu.touchMove(100,22);
    menu.touchEnd(100,22);
    {
        struct GlyphPacket { sc_mini_canvas header; sc_mini_draw glyph; };
        GlyphPacket text{{3,1,0x2468,0},{SC_MINI_GLYPH,'A',-1,1,14,14,0x7fff}};
        assert(menu.setMiniAppCanvas(&text,sizeof(text)));
        auto view=menu.snapshot();
        std::array<uint16_t,14*14> rendered{};
        view.canvas.draw({rendered.data(),14,14,14,0,45});
        assert(std::count(rendered.begin(),rendered.end(),0x7fff)>0);
        text.glyph.height=15;
        assert(!menu.setMiniAppCanvas(&text,sizeof(text)));
    }
    packet.commands[1].sprite=9;
    assert(!menu.setMiniAppCanvas(&packet,sizeof(packet)));
    packet.commands[1].sprite=0;
    assert(!menu.setMiniAppCanvas(&packet,sizeof(packet)-1));
    sc_mini_canvas blank{3,0,0x2468,0};
    assert(menu.setMiniAppCanvas(&blank,sizeof(blank)));
    auto second=menu.snapshot();
    blank.background=0x1357;
    assert(menu.setMiniAppCanvas(&blank,sizeof(blank)));
    assert(!menu.setMiniAppCanvas(&packet,sizeof(packet)));
    auto pixel=[](const MiniCanvas &canvas) {
        uint16_t p=0;
        canvas.draw({&p,1,1,1,2,45});
        return p;
    };
    assert(pixel(menu.snapshot().canvas)==0x1357);
    assert(pixel(first.canvas)==0xffff && pixel(second.canvas)==0x2468);
    second={};
    assert(menu.setMiniAppCanvas(&packet,sizeof(packet)));
    assert(menu.exitMiniApp()==3);
    assert(!menu.snapshot().canvas.visible() && pixel(first.canvas)==0xffff);
    enter();
    assert(!menu.setMiniAppCanvas(&packet,sizeof(packet)));
    assert(menu.setMiniAppSprite(&sprite,sizeof(sprite)));
    assert(menu.setMiniAppCanvas(&packet,sizeof(packet)));
    assert(pixel(menu.snapshot().canvas)==0);
    sc_mini_app_view view{3,"text",{}};
    assert(menu.setMiniAppView(&view,sizeof(view)) && !menu.snapshot().canvas.visible());
    std::vector<uint8_t> large(sizeof(sc_mini_sprite)+64*64*2);
    for (uint8_t i=0;i<5;++i) {
        sc_mini_sprite header{3,i,0,64,64,0};
        std::memcpy(large.data(),&header,sizeof(header));
        assert(menu.setMiniAppSprite(large.data(),large.size())==(i<4));
    }
}

static void testMiniAppWidgets() {
    DrawerModel menu;
    const sc_mini_app app{37, "media", "Media", 1, 0};
    assert(menu.registerMiniApp(&app, sizeof(app)));
    sc_mini_app_view view{};
    assert(!menu.setMain(view, 37));
    menu.openMiniAppLauncher();
    menu.touchBegin(100, 74);
    assert(menu.touchEnd(100, 74).event == SC_MINI_APP_CREATE_BASE + 37);
    assert(!menu.setMain(view, 36));
    assert(menu.setMain(view, 37));
    const auto original = view.handle;
    assert(menu.snapshot().screen == ScreenKind::app && menu.activeMiniApp() == 37);
    sc_widget root{original, 0, 0, SC_WIDGET_CONTAINER, 0xffff, {0, 0, 320, 196}, {}};
    assert(menu.createWidget(root) == SC_OK);
    assert(menu.setMain(view, 37) && view.handle != original);
    root.id = 0;
    assert(menu.createWidget(root) == SC_INVALID);
    menu.touchBegin(22, 22);
    assert(menu.touchEnd(22, 22).event == SC_MINI_APP_DISPOSE_BASE + 37);
    assert(!menu.currentMain() && !menu.activeMiniApp() && menu.snapshot().screen == ScreenKind::face);
}

static void projectDrawer(DrawerModel& menu, int value, int target, unsigned now) {
    stackchan::animation::Command command;
    unsigned slot = 0;
    while (slot < menu.timelines.capacity &&
           (!menu.timelines.snapshot(slot, command) || command.owner != stackchan::animation::Owner::host))
        ++slot;
    assert(slot < menu.timelines.capacity && command.count == 1);
    auto step = command.steps[0];
    assert(step.target == target && step.duration_ms == 180 && step.curve == SC_TIMELINE_QUAD_OUT);
    auto values = command.values;
    values[0] = value;
    assert(menu.timelines.publish(slot, command, values, value != target));
    menu.tick(now);
}
static void testDrawerTransition() {
    DrawerModel menu;
    auto edge = [&] {
        std::array<uint16_t, 320> line{};
        drawDrawerOverlay({line.data(), 320, 1, 320, 0, 230}, menu.snapshot());
        return int(std::find(line.begin(), line.end(), uint16_t(0x2125)) - line.begin());
    };
    menu.tick(1000);
    menu.openDrawer();
    assert(edge() == 320);
    projectDrawer(menu, 200, 160, 1090);
    assert(edge() == 200);
    menu.closeDrawer();
    assert(menu.snapshot().drawerFrom == 200 && edge() == 200);
    projectDrawer(menu, 253, 321, 1135);
    assert(edge() == 253);
    menu.openDrawer();
    assert(menu.snapshot().drawerFrom == 253 && edge() == 253);
    projectDrawer(menu, 160, 160, 1315);
    assert(edge() == 160);
    menu.closeDrawer();
    projectDrawer(menu, 321, 321, 1495);
    assert(edge() == 320);
}
static void testBackAfterScrolling() {
    DrawerModel menu;
    for (unsigned i = 0; i < 6; ++i) {
        sc_drawer_button button{i + 1, "row", "Row", ""};
        button.key[3] = char('a' + i);
        assert(menu.addDrawerButton(&button, sizeof(button)));
    }
    struct {
        sc_drawer_item item;
        sc_drawer_option options[6];
    } choices{{{7, "face", "Face", ""}, SC_DRAWER_CHOICE, 0, 6, "a"}, {}};
    for (unsigned i = 0; i < 6; ++i) {
        choices.options[i] = {"a", "Option", 0, 0};
        choices.options[i].value[0] = char('a' + i);
    }
    assert(menu.addDrawerItem(&choices, sizeof(choices)) == SC_OK);
    menu.tick(0);
    menu.openDrawer();
    projectDrawer(menu, drawerOpenX, drawerOpenX, 180);

    const int x = drawerOpenX + 20;
    auto scroll = [&] {
        menu.touchBegin(x, 200);
        menu.touchMove(x, 60);
        assert(menu.touchEnd(x, 60).event == 0);
    };
    scroll();
    const int rootScroll = menu.snapshot().scroll;
    assert(rootScroll > 0);
    menu.touchBegin(x, 206);
    assert(menu.touchEnd(x, 206).event == 0 && menu.snapshot().drawerPage == 6);

    std::array<uint16_t, 160 * 44> heading{}, after{};
    drawDrawerOverlay({heading.data(), 160, 44, 160, 160, 0}, menu.snapshot());
    scroll();
    assert(menu.snapshot().scroll > 44);
    drawDrawerOverlay({after.data(), 160, 44, 160, 160, 0}, menu.snapshot());
    assert(heading == after);
    bool title = false;
    for (int y = 0; y < 44; ++y)
        title |= std::find(heading.begin() + y * 160 + 40, heading.begin() + (y + 1) * 160, 0xffff) !=
                 heading.begin() + (y + 1) * 160;
    assert(title);
    menu.touchBegin(x, 22);
    assert(menu.touchEnd(x, 22).event == 0);
    const auto state = menu.snapshot();
    assert(state.drawerPage == -1 && state.scroll == rootScroll && state.items[6].selected == 0);
}

static void testAvatarDrawer() {
    DrawerModel menu;
    menu.enableAvatar3d();
    assert(menu.snapshot().avatarScene == 4);
    for (unsigned i = 0; i < 16; ++i) {
        sc_drawer_button button{i + 1, "row", "Row", ""};
        button.key[3] = char('a' + i);
        assert(menu.addDrawerButton(&button, sizeof(button)));
    }
    assert(drawerRowCount(menu.snapshot()) == 17);
    std::vector<uint16_t> pixels(320 * 240);
    auto draw = [&] {
        drawDrawerOverlay({pixels.data(), 320, 240, 320, 0, 0}, menu.snapshot());
    };
    auto tap = [&](int y) {
        menu.touchBegin(240, y);
        auto result = menu.touchEnd(240, y);
        assert(!result.actionId && !result.event);
    };
    int now = 1000;
    for (int scene : {26, 25, -1}) {
        menu.tick(now);
        menu.openDrawer();
        projectDrawer(menu, 160, 160, now + 200);
        now += 400;
        for (int i = 0; i < 3; ++i) {
            menu.touchBegin(240, 220);
            menu.touchMove(240, 20);
            menu.touchEnd(240, 20);
        }
        draw();
        tap(220);
        draw();
        if (scene == 25) {
            for (int i = 0; i < 7; ++i) {
                menu.touchBegin(240, 220);
                menu.touchMove(240, 20);
                menu.touchEnd(240, 20);
            }
        }
        tap(scene == 25 ? 220 : scene == 26 ? 110 : 66);
        assert(!menu.snapshot().opened && menu.snapshot().avatarScene == scene);
    }
    assert(menu.snapshot().avatarRevision == 4);
    menu.reset();
    assert(menu.snapshot().avatarScene == 4);
}

int main() {
    testAvatarDrawer();
    testBackAfterScrolling();
    test::faceBarPixels();
    DrawerModel kinds;
    kinds.tick(0);
    kinds.openDrawer();
    projectDrawer(kinds, drawerOpenX, drawerOpenX, 180);
    test::drawerKindsPixels(kinds);
    testDrawerTransition();
    testCanvas();
    testMiniAppWidgets();
    DrawerModel menu;
    sc_drawer_button one{10, "one", "Volume", "volume"}, two{20, "two", "戻る", "back"};
    assert(menu.addDrawerButton(&one, sizeof(one)));
    menu.touchBegin(200, 24);
    assert(!menu.touchEnd(200, 24).consumed);
    menu.tick(0);
    menu.openDrawer();
    projectDrawer(menu, 160, 160, 180);
    assert(menu.addDrawerButton(&two, sizeof(two)));
    menu.touchBegin(180, 54);
    auto hit = menu.touchEnd(180, 54);
    assert(hit.consumed && hit.actionId == 20);
    std::array<uint16_t, 320 * 44> stripe{};
    auto draw = [&] { drawDrawer(Surface{stripe.data(), 320, 44, 320, 0, 44}, menu.snapshot()); };
    draw();
    assert(std::find(stripe.begin() + 196 + 320 * 17, stripe.begin() + 320 * 31, 0xffff) !=
           stripe.begin() + 320 * 31);
    auto japaneseTextPixels = 0;
    for (int y = 0; y < 44; ++y)
        for (int x = 196; x < 308; ++x)
            if (stripe[y * 320 + x] == 0xffff)
                ++japaneseTextPixels;
    assert(japaneseTextPixels > 0);
    for (int y = 0; y < 44; ++y)
        for (int x = 0; x < 160; ++x)
            assert(stripe[y * 320 + x] == 0);
    auto invalid = one;
    std::memset(invalid.key, '!', sizeof(invalid.key));
    const sc_drawer_button badSet[]{two, invalid};
    assert(!menu.setDrawerButtons(badSet, sizeof(badSet)));
    assert(menu.snapshot().count == 2);
    invalid = one;
    invalid.label[0] = char(0xff);
    assert(!menu.addDrawerButton(&invalid, sizeof(invalid)));
    menu.touchBegin(200, 20);
    menu.touchMove(200, 40);
    assert(menu.touchEnd(200, 40).actionId == 0);
    menu.touchBegin(90, 90);
    hit = menu.touchEnd(90, 90);
    assert(hit.consumed && !menu.snapshot().opened);
    one.action_id = 30;
    assert(menu.addDrawerButton(&one, sizeof(one)) && menu.snapshot().count == 2);
    assert(menu.removeDrawerButton("two"));
    menu.openDrawer();
    projectDrawer(menu, 160, 160, 360);
    menu.touchBegin(180, 20);
    assert(menu.touchEnd(180, 20).actionId == 30);
    assert(menu.setDrawerButtons(nullptr, 0));
    for (int i = 0; i < 12; ++i) {
        sc_drawer_button row{unsigned(i + 1), "row", "Row", "clock"};
        row.key[3] = 'A' + i;
        assert(menu.addDrawerButton(&row, sizeof(row)));
    }
    menu.touchBegin(200, 200);
    menu.touchMove(200, 24);
    assert(menu.touchEnd(200, 24).actionId == 0);
    menu.touchBegin(200, 24);
    assert(menu.touchEnd(200, 24).actionId == 5);
    menu.reset();
    assert(!menu.snapshot().opened && menu.snapshot().count == 0);

    auto tap = [&](int x,int y) {
        menu.touchBegin(x,y);
        return menu.touchEnd(x,y);
    };
    auto bar = [&] {
        std::array<uint16_t,320*44> pixels{};
        drawDrawer({pixels.data(),320,44,320,0,0},menu.snapshot());
        return pixels;
    };
    menu.tick(8000);
    const auto noApps = bar();
    assert(menu.snapshot().appBarVisible);
    menu.tick(12000);
    const auto hidden = bar();
    assert(std::none_of(hidden.begin(),hidden.end(),[](auto pixel){return pixel != 0;}));
    assert(!tap(100,120).consumed && bar()==noApps);
    sc_mini_app later{3,"z.test","Z",0,0}, first{2,"a.test","  A ",1,0};
    assert(menu.registerMiniApp(&later,sizeof(later)));
    assert(menu.registerMiniApp(&first,sizeof(first)));
    auto bad=first;
    bad.handle=5;
    std::strcpy(bad.id,"bad..id");
    assert(!menu.registerMiniApp(&bad,sizeof(bad)));
    std::strcpy(bad.id,"long-title");
    std::memset(bad.title,'a',33);bad.title[33]=0;
    assert(!menu.registerMiniApp(&bad,sizeof(bad)));
    assert(!menu.registerMiniApp(&first,sizeof(first)));
    assert(bar()!=noApps && menu.snapshot().appCount==2);
    assert(tap(298,22).consumed && menu.snapshot().opened);
    assert(tap(70,120).consumed && !menu.snapshot().opened);
    assert(tap(254,22).consumed && menu.snapshot().screen==ScreenKind::launcher);
    menu.tick(36000);
    assert(menu.snapshot().appBarVisible);
    assert(tap(22,22).consumed && menu.snapshot().screen==ScreenKind::face);
    tap(254,22);
    menu.touchBegin(120,74);
    menu.touchMove(120,120);
    assert(menu.touchEnd(120,120).event==0 && menu.activeMiniApp()==0);
    assert(tap(120,74).event==SC_MINI_APP_CREATE_BASE+2);
    assert(menu.activeMiniApp()==2 && std::strcmp(menu.snapshot().apps[0].title,"A")==0);
    assert(tap(150,43).event==0);
    assert(tap(319,44).event==(SC_MINI_APP_TOUCH_BASE|(319u<<8)));
    assert(tap(100,239).event==(SC_MINI_APP_TOUCH_BASE|(100u<<8)|195u));
    assert(tap(320,239).event==0);
    sc_mini_app_view view{2,"会話回数：1\n会話を開始",{}};
    assert(menu.setMiniAppView(&view,sizeof(view)));
    auto render = [&](int sliceRows) {
        std::vector<uint16_t> result(320*240,0xabcd);
        for (int y=0;y<240;y+=sliceRows) {
            drawDrawer({result.data()+320*y,320,std::min(sliceRows,240-y),320,0,y},menu.snapshot());
        }
        return result;
    };
    const auto screen = render(240);
    assert(screen==render(13));
    assert(std::find(screen.begin()+320*60,screen.begin()+320*98,0xffff)!=screen.begin()+320*98);
    assert(tap(22,22).event==SC_MINI_APP_DISPOSE_BASE+2);
    assert(menu.snapshot().screen==ScreenKind::face && !menu.setMiniAppView(&view,sizeof(view)));
    menu.openMiniAppLauncher();
    assert(tap(120,118).event==SC_MINI_APP_CREATE_BASE+3);
    assert(menu.unregisterMiniApp("z.test") && menu.activeMiniApp()==0);
    menu.openMiniAppLauncher();
    assert(menu.unregisterMiniApp("a.test") && menu.snapshot().screen==ScreenKind::face);
    for (int i=0;i<8;++i) {
        sc_mini_app app{unsigned(i+1),"a","A",1,0};
        app.id[0]=char('a'+i);app.title[0]=char('A'+i);
        assert(menu.registerMiniApp(&app,sizeof(app)));
    }
    menu.openMiniAppLauncher();
    menu.touchBegin(100,206);menu.touchMove(100,60);
    assert(menu.touchEnd(100,60).event==0);
    assert(menu.snapshot().listScroll>0 && render(240)==render(17));
    assert(tap(120,218).event==SC_MINI_APP_CREATE_BASE+8);
    assert(menu.exitMiniApp()==8 && menu.exitMiniApp()==0);
}

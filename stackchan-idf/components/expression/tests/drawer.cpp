#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <vector>
using namespace stackchan::expression;

int main() {
    DrawerModel menu;
    sc_drawer_button one{10, "one", "Volume", "volume"}, two{20, "two", "戻る", "back"};
    assert(menu.addDrawerButton(&one, sizeof(one)));
    menu.touchBegin(200, 24);
    assert(!menu.touchEnd(200, 24).consumed);
    menu.openDrawer();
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

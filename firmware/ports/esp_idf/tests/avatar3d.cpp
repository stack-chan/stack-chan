#include "../main/avatar3d.hpp"
#include "../examples/avatar3d/main/gestures.hpp"
#include "../main/band_update.hpp"
#include "stackchan/drawer_model.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace stackchan;
using namespace stackchan::expression;

static void copyArea(uint16_t* target, const Surface& band, BandUpdate::Area area) {
    for (int y = area.y; y < area.y + area.h; ++y) {
        const int offset = y * band.stride + area.x;
        std::copy_n(band.pixels + offset, area.w, target + offset);
    }
}

static void splitDrawerTransfer() {
    constexpr int width = 320, rows = 30, visible = drawerOpenX;
    std::vector<uint16_t> screen(width * rows, 0x2125), source(width * rows);
    BandUpdate update;
    int previousWidth = 0;
    uint16_t covered = screen.front();
    for (int step = 0; step < 7; ++step) {
        const bool force = step == 4, fullWidth = step == 5;
        const int columns = fullWidth ? width : visible;
        std::fill(source.begin(), source.end(), 0);
        for (int y = 0; y < rows; ++y) {
            auto row = source.data() + y * width;
            std::fill(row + visible, row + width, fullWidth ? 0 : 0xbeef);
            if (step != 3)
                std::fill(row + 7 * step, row + (force ? visible : 54 + 5 * step), uint16_t(y + 1));
        }
        const Surface band{source.data(), columns, rows, width};
        auto box = update.changed(band, 0, force);
        assert(box.x + box.w <= columns);
        if (force || columns != previousWidth)
            assert(box.w == columns && box.h == rows);
        copyArea(screen.data(), band, box);
        previousWidth = columns;
        if (fullWidth)
            covered = 0;
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < width; ++x)
                assert(screen[y * width + x] == (x < columns ? source[y * width + x] : covered));
    }
}

int main(int argc, char** argv) {
    splitDrawerTransfer();
    avatar3d::Renderer renderer;
    DrawerModel drawer;
    drawer.enableAvatar3d();
    auto menu = drawer.snapshot();
    avatar3d::Input input{menu.avatarScene, menu.avatarRevision, 0, Emotion::neutral, 1, 1, 0, false, {}, {}};
    std::vector<uint16_t> pixels(320 * 240), reference(pixels.size());
    auto render = [&](avatar3d::Touch touch = {}) {
        bool prepared = renderer.prepare(input, touch);
        assert(prepared);
        for (int y = 0; y < 240; y += 30)
            renderer.draw({pixels.data() + 320 * y, 320, 30, 320, 0, y});
    };
    auto classic = [&] {
        std::fill(reference.begin(), reference.end(), 0);
        drawFace({reference.data(), 320, 240, 320}, input.emotion, input.left, input.right, input.mouth);
    };
    for (auto emotion : {Emotion::neutral, Emotion::happy}) {
        for (int i = -1; i <= 12; i++) {
            input.emotion = emotion;
            input.left = i < 0 ? 1 : i / 12.f;
            input.right = i < 0 ? 1 : 1 - input.left;
            input.mouth = i < 0 ? 0 : input.left;
            render();
            classic();
            assert(pixels == reference);
        }
    }
    input.emotion = Emotion::neutral;
    input.right = 1;
    input.mouth = 0;
    render();
    auto front = pixels;
    const auto frontStorage = renderer.storage();
    printf("Front storage %zu bytes\n", renderer.storage());
    render({1, 140, 120});
    render({1, 204, 160});
    render();
    assert(pixels != front);
    auto rotated = pixels;
    assert(std::count_if(pixels.begin(), pixels.end(), [](uint16_t c) { return c != 0; }) > 400);
    render({2, 110, 120, 190, 120});
    render({2, 70, 120, 230, 120});
    render();
    assert(pixels != rotated);
    for (int t : {200, 300}) {
        input.now = t;
        render({1, 140, 120});
        input.now += 40;
        render();
    }
    assert(pixels == front);
    printf("28 face comparisons, rotate, pinch and double tap passed. Frame storage %zu bytes\n",
           renderer.storage());

    const char* moviePath = argc > 1 ? argv[1] : nullptr;
    drawer.tick(400);
    drawer.openDrawer();
    animation::Command command;
    unsigned slot = 0;
    while (slot < drawer.timelines.capacity && !drawer.timelines.snapshot(slot, command))
        ++slot;
    assert(slot < drawer.timelines.capacity);
    auto values = command.values;
    values[0] = command.steps[0].target;
    assert(drawer.timelines.publish(slot, command, values, false));
    drawer.tick(600);
    auto tap = [&](int y) {
        drawer.touchBegin(240, y);
        drawer.touchEnd(240, y);
    };
    tap(22);
    auto overlay = drawer.snapshot();
    auto composeDrawer = [&] {
        for (int row = 0; row < 240; row += 30) {
            Surface band{pixels.data() + 320 * row, 320, 30, 320, 0, row};
            drawDrawerBase(band, overlay);
            drawDrawerOverlay(band, overlay);
        }
    };
    render();
    composeDrawer();
    assert(pixels != front);
    auto panel = pixels;
    render({1, 80, 110});
    render({1, 140, 110});
    composeDrawer();
    assert(panel != pixels);
    for (int y = 0; y < 240; y++) {
        auto start = panel.begin() + y * 320 + 160;
        assert(std::equal(start, start + 160, pixels.begin() + y * 320 + 160));
    }
    if (moviePath) {
        FILE* image = fopen((std::string(moviePath) + ".drawer").c_str(), "wb");
        assert(image && fwrite(panel.data(), 2, pixels.size(), image) == pixels.size());
        fclose(image);
    }
    tap(110);
    menu = drawer.snapshot();
    assert(menu.avatarScene == ui::Reset);
    input.scene = menu.avatarScene;
    input.revision = menu.avatarRevision;
    FILE* movie = moviePath ? fopen(moviePath, "wb") : nullptr;
    assert(argc == 1 || movie);
    BandUpdate updates[8]{};
    auto lcd = pixels;
    long sent = 0, baseline = 0;
    for (int tick = 0; tick < (ui::Reset - ui::Frown) * 60; tick++) {
        input.now = 800 + tick * 40;
        render();
        for (int row = 0; row < 240; row += 30) {
            const Surface band{pixels.data() + 320 * row, 320, 30, 320};
            const auto area = updates[row / 30].changed(band, 0, false);
            sent += area.w * area.h;
            if (area.w)
                baseline += 320 * 30;
            copyArea(lcd.data() + row * 320, band, area);
        }
        assert(lcd == pixels);
        if (tick % 60 == 30) {
            const auto& actual = pixels;
            renderer.draw({reference.data(), 320, 240, 320});
            assert(actual == reference && actual != front);
        }
        if (movie && tick >= (ui::Mic - ui::Frown) * 60)
            assert(fwrite(pixels.data(), 2, pixels.size(), movie) == pixels.size());
    }
    printf("LCD pixels %ld versus %ld band pixels\n", sent, baseline);
    if (movie)
        fclose(movie);
    printf("Scene storage %zu bytes\n", renderer.storage());
    input.scene = ui::Loupe;
    ++input.revision;
    input.palette = {0, 65535};
    render();
    assert(pixels[96 * 320 + 230] == 0);
    assert(pixels[96 * 320 + 208] != 65535);
    input.palette = {};
    input.scene = ui::Mic;
    ++input.revision;
    render();
    input.now += 600;
    input.speaking = true;
    render();
    auto closed = pixels;
    input.mouth = 1;
    render();
    assert(pixels != closed);
    input.scene = ui::Free;
    ++input.revision;
    render();
    // Direct drawing must not allocate the rotation arena for unrotated hands.
    assert(renderer.storage() == frontStorage);
    std::vector<uint16_t> crop(246 * 240, 0x1234);
    renderer.draw({crop.data() + 3, 240, 240, 246, 40, 0});
    for (int y = 0; y < 240; ++y) {
        auto row = crop.begin() + y * 246;
        assert(row[2] == 0x1234 && row[243] == 0x1234);
        assert(std::equal(row + 3, row + 243, pixels.begin() + y * 320 + 40));
    }
    auto resting = pixels;
    render({1, 85, 200});
    render({1, 130, 180});
    render();
    assert(pixels != resting);
    assert(std::count_if(pixels.begin() + 165 * 320, pixels.begin() + 195 * 320,
                         [](uint16_t v) { return v != 0; }) > 200);
    // No hand or prop pixels may survive the transition to a clean face.
    input.scene = ui::None;
    ++input.revision;
    render();
    avatar3d::Renderer clean;
    assert(clean.prepare(input, {}));
    clean.draw({reference.data(), 320, 240, 320});
    assert(pixels == reference);
    assert(avatar3d::reactionScene("clap", {}) == ui::Clap);
    assert(avatar3d::reactionScene({}, "unknown") < 0);
    input.reaction = avatar3d::reactionScene({}, "read-book");
    assert(input.reaction == ui::Book);
    render();
    input.now += 800;
    render();
    assert(pixels != reference);
    input.reaction = -1;
    render();
    assert(clean.prepare(input, {}));
    clean.draw({reference.data(), 320, 240, 320});
    assert(pixels == reference);
    auto compareFresh = [&] {
        avatar3d::Renderer fresh;
        assert(fresh.prepare(input, {}));
        std::vector<uint16_t> expected(pixels.size());
        fresh.draw({expected.data(), 320, 240, 320});
        assert(pixels == expected);
    };
    int expectedProp = ui::Mic;
    for (auto key : {"sing", "read-book", "play-guitar", "drink-mug", "play-bongos", "scratch-record",
                     "type-keyboard", "pilot-joysticks", "turn-wheel", "take-photo", "whisk-bowl",
                     "paint-brush", "water-plant", "use-magnifier"}) {
        input.reaction = avatar3d::reactionScene({}, key);
        assert(input.reaction == expectedProp);
        ++expectedProp;
        render();
        compareFresh();
    }
    input.reaction = -1;
    for (auto key : {"heart", "angry", "tear", "sweat", "sleepy"}) {
        input.effect = avatar3d::effectScene(key);
        assert(input.effect >= 0);
        render();
        compareFresh();
    }
    input.effect = -1;
    for (int i = 0; i < 5; i++) {
        input.tracked.left = expression::HandState{expression::HandShape(i), {0, 0}, .2f};
        input.tracked.right = expression::HandState{expression::HandShape(i), {319, 239}, -.3f};
        render();
        compareFresh();
        assert(pixels != reference);
    }
    // The previous tiles were clipped at opposite corners. Reuse them over
    // moving eyes, then compare with a full, uncached render.
    input.tracked.left->position = {90, 96};
    input.tracked.right->position = {230, 96};
    for (float opening : {0.f, .5f, 1.f}) {
        auto saved = input.left;
        input.left = opening;
        render();
        compareFresh();
        input.left = saved;
    }
    input.tracked = {};
    VisualTrack track{};
    auto& a = track.animation;
    a.plan = {1000, 1, {{0, 1}}};
    a.count = 2;
    a.hands_mask = 1;
    a.keys[0].scale = 1;
    a.keys[1].scale = 1.2f;
    a.keys[1].ms = 800;
    a.keys[1].yaw = .6f;
    a.keys[1].hands[0].x = 200;
    a.keys[1].hands[0].y = 160;
    a.keys[1].hands[0].curl[2] = 1;
    assert(track.valid());
    sc_visual_key key{};
    assert(track.sample(400, key) && key.yaw == .3f && key.hands[0].curl[2] == .5f);
    input.visual = &track;
    input.clockMs = 400;
    render();
    assert(pixels != reference);
    input.clockMs = 1000;
    render();
    assert(pixels == reference);
    input.visual = nullptr;
    a.keys[1].scale = NAN;
    assert(!track.valid());
    input.scene = ui::Demo;
    ++input.revision;
    render();
    input.now += 6000;
    render();
    assert(pixels != front);
    input.scene = -1;
    assert(!renderer.prepare(input, {}));
    assert(renderer.storage() == 0);
    puts("Drawer auto play, 1200 frames with band comparison per scene, voice and classic fallback passed");
    if (argc < 3)
        return 0;
    for (int trial = 0; trial < 5; trial++) {
        for (int scene :
             {-1, int(ui::None), int(ui::Think), int(ui::Clap), int(ui::Guitar), int(ui::DJ), -2}) {
            input.scene = scene == -2 ? int(ui::DJ) : scene;
            ++input.revision;
            input.speaking = false;
            input.mouth = 0;
            auto start = std::chrono::steady_clock::now();
            unsigned long checksum = 0;
            for (int t = 0; t < 60; t++) {
                input.now += 40;
                if (scene == -1) {
                    std::fill(pixels.begin(), pixels.end(), 0);
                    for (int y = 0; y < 240; y += 30)
                        drawFace({pixels.data() + 320 * y, 320, 30, 320, 0, y}, input.emotion, 1, 1, 0);
                } else
                    render();
                if (scene == -2)
                    composeDrawer();
                checksum += std::count_if(pixels.begin(), pixels.end(), [](uint16_t c) { return c != 0; });
            }
            assert(checksum);
            auto elapsed = std::chrono::steady_clock::now() - start;
            printf("%d %d %.1f us/frame ink=%lu\n", trial, scene,
                   std::chrono::duration<double, std::micro>(elapsed).count() / 60, checksum);
        }
    }
}

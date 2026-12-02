#include "../../../../packages/examples/ai_stackchan/presentation.hpp"
#include <cassert>

struct Ui {
    bool enabled{}, open{}, effect{};
    unsigned updates{}, expression{};
    bool motion() { return enabled; }
    void motion(bool value) { enabled = value; }
    void mouth(bool value) {
        open = value;
        ++updates;
    }
    void heart(bool value) { effect = value; }
    void hideBalloon() {}
    void happy() { expression = 3; }
    void neutral() { expression = 0; }
    void doubtful() { expression = 5; }
};
int main() {
    constexpr bool initialModes[]{true, false};
    for (bool initial : initialModes) {
        Ui ui{initial};
        ai_stackchan::Presentation view(ui);
        auto generation = view.generation();
        view.press();
        assert(ui.effect && ui.expression == 3);
        view.release();
        assert(!ui.effect && !ui.enabled && !ui.open && ui.expression == 5);
        view.transcript(generation, false);
        assert(ui.enabled == initial && ui.expression == 0);
        view.press();
        view.release();
        view.transcript(generation, true);
        view.started(generation, 1);
        view.synthesis(generation, 1, 200);
        view.tick(299);
        assert(!ui.open);
        view.tick(300);
        assert(ui.open);
        view.press();
        view.release();
        view.ended(generation, 1);
        assert(!ui.enabled && !ui.open);
        view.transcript(generation, true);
        view.started(generation, 2);
        view.synthesis(generation, 2, 450);
        view.tick(550);
        view.synthesisClosed(generation, 1);
        view.ended(generation, 1);
        assert(ui.open);
        view.tick(650);
        assert(!ui.open);
        view.reset();
        auto updates = ui.updates;
        view.synthesis(generation, 2, 700);
        view.started(generation, 2);
        view.tick(810);
        assert(ui.updates == updates && ui.enabled == initial && ui.expression == 0);
    }
}

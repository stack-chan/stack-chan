#include "component_tree.hpp"
#include <cassert>

int main() {
    shapoui::ComponentTree<32> tree;
    sui_request request{SUI_VERSION, SUI_CREATE, 0, {}};
    auto& n = request.node;
    n.component = SUI_CONTAINER;
    n.session = 7;
    n.bounds = {0, 0, 160, 120};
    n.layout = SUI_COLUMN;
    n.gap = 2;
    n.padding = 4;
    assert(tree.apply(request));
    n.parent = n.id;
    n.id = 0;
    n.layout = SUI_ROW;
    n.bounds = {0, 0, 100, 32};
    assert(tree.apply(request));
    n.id = 0;
    assert(tree.apply(request));
    n.parent = n.id;
    n.component = SUI_SLIDER;
    n.layout = SUI_ABSOLUTE;
    n.bounds = {0, 0, 40, 20};
    for (unsigned i = 3; i < 32; ++i) {
        n.id = 0;
        assert(tree.apply(request));
    }
    n.id = 0;
    assert(!tree.apply(request) && tree.count == 32);
    shapoui::ComponentTree<32>::Cursor cursor{};
    for (unsigned i = 0; i < tree.count; ++i) {
        auto p = tree.position(i, cursor);
        if (i == 2) assert(p.x == 4 && p.y == 38);
        if (i == 4) assert(p.x == 46 && p.y == 4);
    }
    assert(tree.accepts({7, 4, SUI_CHANGE, 1, 100}));
    assert(!tree.accepts({8, 4, SUI_CHANGE, 1, 100}));
    assert(!tree.accepts({7, 4, SUI_PRESS, 1, 0}));
    request.operation = SUI_SET;
    request.property = SUI_VALUE;
    n.id = 4;
    n.color = 80;
    assert(tree.apply(request));
    n.color = 101;
    assert(!tree.apply(request));
    n.color = 20;
    n.session = 8;
    assert(!tree.apply(request) && tree.find(7, 4)->color == 80);
    tree = {};
    assert(!tree.find(7, 4));
}

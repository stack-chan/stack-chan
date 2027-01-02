#pragma once
#include "shapoui.h"
#include <array>
#include <cstdint>
#include <cstring>

namespace shapoui {
// Host components borrow content from a frame snapshot. The ABI variant
// owns its inline payload, but both use the same parent-first layout.
struct Component {
    uint16_t parent{};
    sui_rect bounds{};
    uint8_t layout{}, gap{}, padding{};
};

template<unsigned Capacity, class Item>
struct ComponentStorage {
    static_assert(Capacity && Capacity <= 256);
    std::array<Item, Capacity> nodes{};
    uint16_t count{};

    // Children are fixed-size. Row/column advance by sibling extent plus
    // gap, stack shares the padded origin. Absolute offsets remain local.
    using Cursor = std::array<int32_t, Capacity>;
    struct Point { int x, y; };
    Point position(unsigned i, Cursor& cursor) const {
        const auto& n = nodes[i];
        int x = n.bounds.x, y = n.bounds.y;
        if (n.parent) {
            const auto& p = nodes[n.parent - 1];
            auto& offset = cursor[n.parent - 1];
            x += p.padding;
            y += p.padding;
            if (p.layout == SUI_ROW) {
                x += offset;
                offset += n.bounds.width + p.gap;
            } else if (p.layout == SUI_COLUMN) {
                y += offset;
                offset += n.bounds.height + p.gap;
            }
        }
        return {x, y};
    }
};

template<unsigned Capacity, class Item = sui_node>
struct ComponentTree : ComponentStorage<Capacity, Item> {
    uint16_t append(const Item& item) {
        if (this->count == Capacity || item.parent > this->count)
            return 0;
        this->nodes[this->count++] = item;
        return this->count;
    }
};

template<unsigned Capacity>
struct ComponentTree<Capacity, sui_node> : ComponentStorage<Capacity, sui_node> {
    using ComponentStorage<Capacity, sui_node>::nodes;
    using ComponentStorage<Capacity, sui_node>::count;

    const sui_node* find(uint32_t session, uint16_t id) const {
        if (!id || id > count || nodes[id - 1].session != session)
            return nullptr;
        return &nodes[id - 1];
    }

    bool append(sui_node& node) {
        if (!node.session || node.id || count == Capacity || node.parent > count ||
            (count && nodes[0].session != node.session) || node.layout > SUI_STACK ||
            node.component < SUI_CONTAINER || node.component > SUI_EXTENSION ||
            node.bounds.width <= 0 || node.bounds.height <= 0 ||
            (node.component == SUI_LABEL && !std::memchr(node.text, 0, sizeof(node.text))) ||
            (node.component == SUI_SLIDER && node.color > 100))
            return false;
        node.id = count + 1;
        nodes[count++] = node;
        return true;
    }

    bool accepts(const sui_event& event) const {
        const auto* n = find(event.session, event.target);
        if (!n)
            return false;
        return (event.type == SUI_PRESS && n->component == SUI_BUTTON) ||
               (event.type == SUI_CHANGE && n->component == SUI_SLIDER &&
                event.value >= 0 && event.value <= 100 && event.final_value <= 1);
    }

    bool apply(sui_request& request) {
        auto& n = request.node;
        if (request.version != SUI_VERSION)
            return false;
        if (request.operation == SUI_CREATE)
            return !request.property && append(n);
        if (request.operation != SUI_SET || !find(n.session, n.id))
            return false;
        auto& target = nodes[n.id - 1];
        switch (request.property) {
        case SUI_TEXT:
            if (!std::memchr(n.text, 0, sizeof(n.text)) ||
                (target.component != SUI_LABEL && target.component != SUI_BUTTON))
                return false;
            std::memcpy(target.text, n.text, sizeof(n.text));
            return true;
        case SUI_VALUE:
            if (target.component != SUI_SLIDER || n.color > 100)
                return false;
            target.color = n.color;
            return true;
        case SUI_COLOR:
            if (target.component == SUI_SLIDER)
                return false;
            target.color = n.color;
            return true;
        case SUI_TOP:
            target.bounds.y = n.bounds.y;
            return true;
        default: return false;
        }
    }
};
} // namespace shapoui

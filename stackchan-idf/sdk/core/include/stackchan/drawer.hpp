#pragma once
#include "mod.hpp"

namespace stackchan {
inline Status UI::setDrawerButtons(const DrawerButton *buttons, uint32_t count) const {
    if (count > 16)
        return Status::err(SC_LIMIT);
    if (count && !buttons)
        return Status::err(SC_INVALID);
    return detail::call(SC_DRAWER_SET, const_cast<DrawerButton *>(buttons), count * sizeof(DrawerButton));
}
inline Status UI::addDrawerButton(const DrawerButton &button) const {
    return detail::call(SC_DRAWER_ADD, const_cast<DrawerButton *>(&button), sizeof(button));
}
inline Status UI::removeDrawerButton(Text key) const { return detail::text(SC_DRAWER_REMOVE, key); }
inline Status UI::setDrawerButtonState(Text key, bool active) const {
    sc_drawer_toggle state{};
    if (!key.data || !key.size || key.size >= sizeof(state.key))
        return Status::err(SC_INVALID);
    detail::copy(state.key, key.data, key.size);
    state.active = active;
    return detail::write(SC_DRAWER_STATE, state);
}
inline Status UI::openDrawer() const { return detail::call(SC_DRAWER_OPEN); }
inline Status UI::closeDrawer() const { return detail::call(SC_DRAWER_CLOSE); }
} // namespace stackchan

#pragma once
#include "mod.hpp"

namespace stackchan::usb {
struct AudioDock {
    Status start() const { return detail::call(SC_USB_DOCK_START); }
    Status poll() const { return detail::call(SC_USB_DOCK_POLL); }
    Status close() const { return detail::call(SC_USB_DOCK_CLOSE); }
};
} // namespace stackchan::usb

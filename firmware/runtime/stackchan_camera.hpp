#pragma once
#include "stackchan/mod_abi.h"

namespace stackchan::camera {
class Port {
public:
    virtual bool available() const = 0;
    virtual sc_status start(sc_camera_options) = 0;
    virtual sc_status capture(sc_camera_frame&) = 0;
    virtual sc_status read(sc_camera_read&, uint8_t*) const = 0;
    virtual sc_status release(uint32_t) = 0;
    virtual sc_status stop() = 0;
    virtual sc_status testPattern(bool) = 0;
protected:
    ~Port() = default;
};
Port& device(bool present);
}

#pragma once
#include <cstdint>
namespace stackchan::ble {
class Listener {
  public:
    virtual ~Listener() = default;
    virtual bool receive(const uint8_t*, uint16_t) = 0;
    virtual void state(bool connected, bool subscribed, uint32_t epoch) = 0;
};
bool openNus(Listener&);
bool openStk(Listener&);
void closeNus(Listener&);
bool notifyNus(uint32_t epoch, const uint8_t*, uint16_t, bool requireAuthenticated = false);
} // namespace stackchan::ble

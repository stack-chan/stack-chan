#pragma once
#include "stackchan/beacon_abi.h"
namespace stackchan {
struct Beacon {
    Status advertise(const sc_beacon& packet) const { return detail::write(SC_BEACON_ADVERTISE, packet); }
    Status scan(const sc_beacon& filter) const { return detail::write(SC_BEACON_SCAN, filter); }
    Result<sc_beacon> next() const { return detail::read<sc_beacon>(SC_BEACON_NEXT); }
    Status close() const { return detail::call(SC_BEACON_CLOSE); }
};
} // namespace stackchan

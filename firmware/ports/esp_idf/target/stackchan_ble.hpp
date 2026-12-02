#pragma once
#include "../../../runtime/ble_lifecycle.hpp"
#include <memory>
namespace stackchan::ble {
bool start(std::unique_ptr<Owner>);
bool stop(Owner&);
bool reap();
} // namespace stackchan::ble

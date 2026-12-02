#pragma once
#include "mod.hpp"
#include "stackchan/stk_ble_abi.h"
namespace stackchan::stkBle {
inline Status open() {
    return detail::call(SC_STK_BLE_OPEN);
}
inline Result<sc_stk_sample> read() {
    return detail::read<sc_stk_sample>(SC_STK_BLE_READ);
}
inline Status close() {
    return detail::call(SC_STK_BLE_CLOSE);
}
} // namespace stackchan::stkBle

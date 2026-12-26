// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <deque>
#include <initializer_list>
#include <vector>

namespace scs_hosttest {

struct FakeUart {
    std::vector<int> released;
    std::vector<std::uint8_t> tx;
    std::deque<std::uint8_t> rx;
    bool tx_done_ok = true;
    int forced_write_return = -2;

    void reset() {
        released.clear();
        tx.clear();
        rx.clear();
        tx_done_ok = true;
        forced_write_return = -2;
    }
    void push_rx(std::initializer_list<std::uint8_t> bytes) {
        for (auto b : bytes)
            rx.push_back(b);
    }
    void push_rx(const std::vector<std::uint8_t>& bytes) {
        for (auto b : bytes)
            rx.push_back(b);
    }
};

FakeUart& fake_uart();

} // namespace scs_hosttest

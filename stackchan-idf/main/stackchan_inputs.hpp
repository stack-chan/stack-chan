#pragma once
#include "../sdk/include/stackchan/mod_abi.h"

namespace stackchan::board { class Board; }
namespace stackchan::input {
class Port {
public:
    virtual sc_status call(unsigned op, uint8_t* data, uint32_t size) = 0;
    virtual void reset() = 0;
    virtual bool pending() = 0;
    virtual bool poll(uint32_t ticks) = 0;
    virtual void retryWake() = 0;
protected:
    ~Port() = default;
};
Port& device(board::Board&);
}

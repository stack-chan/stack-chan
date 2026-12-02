#pragma once
#include "mod.hpp"
#include "stackchan/rfid_abi.h"

namespace stackchan {
struct Rfid {
    static Result<bool> available() {
        uint32_t present{};
        return detail::call(SC_RFID_AVAILABLE, &present, sizeof(present)).map([&](Unit) {
            return present != 0;
        });
    }
    static Status open() { return detail::call(SC_RFID_OPEN); }
    static Status close() { return detail::call(SC_RFID_CLOSE); }
    static Status sample(sc_rfid_card& card) { return detail::call(SC_RFID_CARD, &card, sizeof(card)); }
    static Status readNDEF(sc_rfid_ndef& record) {
        return detail::call(SC_RFID_READ_NDEF, &record, sizeof(record));
    }
    static Status writeTestURI(sc_rfid_card card) {
        return detail::call(SC_RFID_WRITE_TEST_URI, &card, sizeof(card));
    }
};
} // namespace stackchan

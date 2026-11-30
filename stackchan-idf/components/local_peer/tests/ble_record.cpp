#include "../../../../host/runtime/local_peer/ble_record.hpp"
#include <cassert>
#include <cstdio>
using namespace stackchan::peer;
int main() {
    RecordDecoder decoder;
    unsigned count = 0;
    for (int c = std::getchar(); c != EOF; c = std::getchar()) {
        BleRecord record;
        if (!decoder.push(uint8_t(c), record))
            continue;
        uint8_t encoded[272];
        auto n = encodeRecord(record, encoded);
        std::fwrite(encoded, 1, n, stdout);
        ++count;
    }
    assert(count == 3);
}

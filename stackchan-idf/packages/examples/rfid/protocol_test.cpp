#include "../../../../host/drivers/rfid/st25r3916.hpp"
#include "../../../../host/drivers/rfid/type2.hpp"
#include <array>
#include <cassert>
#include <vector>
using namespace stackchan::rfid;
class SimulatedChip final : public RadioBus {
  public:
    int64_t time{};
    bool present = true, tag = true;
    uint8_t sak = 0;
    unsigned writes{}, rejectWrite{};
    std::array<uint8_t, 256> regs{}, storage{};
    uint8_t irq{}, timerIrq{};
    std::vector<uint8_t> tx, rx;
    SimulatedChip() {
        regs[0x3f] = 5 << 3;
        regs[0x31] = 0x10;
        storage[12] = 0xe1;
        storage[13] = 0x10;
        storage[14] = 18;
        storage[16] = 0xfe;
    }
    bool read(uint8_t cmd, uint8_t* data, size_t n) override {
        if (!present)
            return false;
        if (cmd == 0x5a) {
            assert(n == 4);
            std::memset(data, 0, 4);
            data[0] = irq;
            data[1] = timerIrq;
            irq = timerIrq = 0;
            return true;
        }
        if (cmd == 0x5e) {
            assert(n == 2);
            data[0] = rx.size();
            data[1] = 0;
            return true;
        }
        if (cmd == 0x9f) {
            assert(n == rx.size());
            std::memcpy(data, rx.data(), n);
            return true;
        }
        for (unsigned i = 0; i < n; ++i)
            data[i] = regs[(cmd & 63) + i];
        return true;
    }
    bool write(uint8_t cmd, const uint8_t* data, size_t n) override {
        if (!present)
            return false;
        if (cmd < 64) {
            for (unsigned i = 0; i < n; ++i)
                regs[cmd + i] = data[i];
            if (cmd == 2 && (data[0] & 0x80))
                irq |= 0x80;
        } else if (cmd == 0x80)
            tx.assign(data, data + n);
        else if (cmd == 0xd6)
            timerIrq = 0x80;
        else if (cmd == 0xc7 || cmd == 0xc6) {
            if (tag) {
                irq = 0x10;
                rx = {4, 0};
            }
        } else if (cmd == 0xc4 || cmd == 0xc5) {
            irq = 0x18;
            rx.clear();
            if (tx[0] == 0x93 && tx[1] == 0x20)
                rx = {4, 1, 2, 3, uint8_t(4 ^ 1 ^ 2 ^ 3)};
            else if (tx[0] == 0x93 && tx[1] == 0x70)
                rx = {sak};
            else if (tx[0] == 0x30) {
                auto p = storage.begin() + tx[1] * 4;
                rx.assign(p, p + 16);
            } else if (tx[0] == 0xa2) {
                assert(tx[1] >= 4);
                ++writes;
                if (writes == rejectWrite) {
                    rx = {0};
                    return true;
                }
                std::memcpy(storage.data() + tx[1] * 4, tx.data() + 2, 4);
                rx = {10};
            }
        }
        return true;
    }
    void delay(unsigned ms) override { time += ms; }
    int64_t now() override { return time; }
};
int main() {
    SimulatedChip b;
    ST25R3916 reader(b);
    b.present = false;
    assert(!reader.open());
    b.present = true;
    assert(reader.open());
    sc_rfid_card card{};
    assert(reader.activate(card) && card.length == 4 && card.uid[3] == 3 && card.sak == 0);
    sc_rfid_ndef ndef{};
    assert(readNdef(reader, ndef) && ndef.kind == SC_NDEF_EMPTY);
    b.storage[10] = 0x10;
    assert(!writeTestUri(reader) && !b.writes);
    b.storage[10] = 0;
    b.storage[15] = 15;
    assert(!writeTestUri(reader) && !b.writes);
    b.storage[15] = 0;
    b.storage[14] = 1;
    assert(!writeTestUri(reader) && !b.writes);
    b.storage[14] = 18;
    b.rejectWrite = 3;
    assert(!writeTestUri(reader));
    assert(readNdef(reader, ndef) && ndef.kind == SC_NDEF_EMPTY);
    b.rejectWrite = 0;
    assert(writeTestUri(reader) && b.writes > 1 && readNdef(reader, ndef) && ndef.kind == SC_NDEF_URI);
    constexpr char uri[] = "https://stack-chan.com/";
    assert(ndef.size == sizeof(uri) - 1 && !std::memcmp(ndef.text, uri, ndef.size));
    const uint8_t text[]{3, 10, 0xd1, 1, 6, 'T', 2, 'e', 'n', 'H', 'e', 'y', 254};
    std::memcpy(b.storage.data() + 16, text, sizeof(text));
    assert(readNdef(reader, ndef) && ndef.kind == SC_NDEF_TEXT && ndef.size == 3 &&
           !std::memcmp(ndef.text, "Hey", 3));
    b.storage[16] = 3;
    b.storage[17] = 255;
    b.storage[18] = 255;
    b.storage[19] = 255;
    assert(!readNdef(reader, ndef));
    reader.halt();
    b.tag = false;
    assert(reader.activate(card) && !card.length);
    b.present = false;
    assert(!reader.close());
    b.present = true;
    assert(reader.close());
    assert(!(b.regs[2] & 0x48));
}

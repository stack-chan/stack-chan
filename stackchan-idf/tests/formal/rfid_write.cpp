#include "../../../host/drivers/rfid/type2.hpp"
#include <cassert>

extern unsigned nondet_uint();

namespace {
struct Tag {
    uint8_t memory[48]{};
    unsigned writes{}, failAt{};
    bool loseAck{};
    bool readPages(uint8_t page, uint8_t (&out)[16]) {
        assert(page * 4u + sizeof(out) <= sizeof(memory));
        std::memcpy(out, memory + page * 4u, sizeof(out));
        return true;
    }
    bool writePage(uint8_t page, const uint8_t* in) {
        assert(page >= 4 && page * 4u + 4 <= sizeof(memory));
        bool failed = ++writes == failAt;
        if (!failed || loseAck)
            std::memcpy(memory + page * 4u, in, 4);
        return !failed;
    }
};

bool completeUri(const uint8_t* message) {
    constexpr uint8_t header[]{3, 20, 0xd1, 1, 16, 'U', 4};
    constexpr char host[] = "stack-chan.com/";
    return !std::memcmp(message, header, sizeof(header)) &&
           !std::memcmp(message + sizeof(header), host, sizeof(host) - 1) &&
           message[sizeof(header) + sizeof(host) - 1] == 254;
}
} // namespace

int main() {
    using namespace stackchan::rfid;
    Tag tag;
    tag.memory[12] = 0xe1;
    tag.memory[13] = 0x10;
    tag.memory[14] = 4;
    constexpr uint8_t old[]{3, 6, 0xd1, 1, 2, 'T', 0, 'A', 254};
    std::memcpy(tag.memory + 16, old, sizeof(old));
    tag.failAt = nondet_uint();
    tag.loseAck = nondet_uint() != 0;
    bool ok = writeTestUri(tag);
    const auto* message = tag.memory + 16;
    bool previous = !std::memcmp(message, old, sizeof(old));
    bool empty = message[0] == 3 && message[1] == 0 && message[2] == 254;
    assert(previous || empty || completeUri(message));
    assert(!ok || completeUri(message));
    tag.failAt = 0;
    assert(writeTestUri(tag) && completeUri(message));
}

#include "fake_uart.hpp"
#include "neck_registers.hpp"
#include <cassert>
#include <vector>
using namespace neck_probe;
using scs_hosttest::fake_uart;
void response(std::initializer_list<uint8_t> data) {
    std::vector<uint8_t> p{0xff, 0xff, 2, uint8_t(data.size() + 2), 0};
    p.insert(p.end(), data);
    unsigned sum = 0;
    for (size_t i = 2; i < p.size(); ++i)
        sum += p[i];
    p.push_back(uint8_t(~sum));
    fake_uart().push_rx(p);
}
int main() {
    ScsBus::Config cfg{};
    cfg.uart = 1;
    cfg.tx = 6;
    cfg.rx = 7;
    auto bus = ScsBus::create(cfg);
    assert(bus);
    response({0, 20, 3, 200});
    response({1, 8});
    response({3, 232});
    response({2, 142, 0, 0, 4, 5, 59, 26});
    auto v = sample(*bus, 2);
    assert(v && v->min == 20 && v->max == 968 && v->negativeDeadband == 8 && v->maxTorque == 1000 &&
           v->position == 654 && v->rawLoad == 1029 && v->decivolts == 59 && v->celsius == 26);
    const auto& tx = fake_uart().tx;
    assert(tx.size() == 32);
    constexpr unsigned reg[] = {9, 26, 16, 56};
    constexpr unsigned count[] = {4, 2, 2, 8};
    for (unsigned i = 0; i < 4; ++i) {
        auto p = &tx[8 * i];
        assert(p[0] == 255 && p[1] == 255 && p[2] == 2 && p[3] == 4 && p[4] == 2 && p[5] == reg[i] &&
               p[6] == count[i] && p[7] == uint8_t(~(8 + reg[i] + count[i])));
    }
    fake_uart().reset();
    response({0});
    auto off = read<1>(*bus, 2, 40);
    assert(off && (*off)[0] == 0);
    assert(fake_uart().tx == std::vector<uint8_t>({255, 255, 2, 4, 2, 40, 1, 206}));
    fake_uart().reset();
    response({1});
    assert(!sample(*bus, 2));
    assert(fake_uart().tx.size() == 8);
    fake_uart().reset();
    assert(!sample(*bus, 2));
    assert(fake_uart().tx.size() == 8);
}

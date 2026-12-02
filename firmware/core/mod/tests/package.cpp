#include "../package.hpp"
#include <cassert>
#include <cstring>

using namespace stackchan::package;
int main() {
    uint8_t header[headerBytes]{'S', 'C', 'M', '1', 8, 0, 0, 0, 18, 0, 0, 0, 7, 0, 0, 0, 91};
    auto a = inspect(header, 28, 91);
    assert(a.condition == Condition::valid && a.length == 8 && a.checksum == 18 && a.generation == 7);
    assert(first(a, a) == 0);
    auto b = a;
    b.generation += 1;
    assert(first(a, b) == 1 && first(b, a) == 0);
    b.condition = Condition::checksum;
    assert(first(a, b) == 0 && first(b, a) == 1);
    assert(inspect(header, 27, 91).condition == Condition::malformed);
    assert(inspect(header, 28, 92).condition == Condition::checksum);
    assert(inspect(header, 0, 91).condition == Condition::unreadable);
    header[12] = 0;
    assert(inspect(header, 28, 91).condition == Condition::malformed);
    std::memset(header, 255, sizeof(header));
    assert(inspect(header, 28, 91).condition == Condition::empty);
}

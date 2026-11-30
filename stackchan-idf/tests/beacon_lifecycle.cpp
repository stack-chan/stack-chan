#include "../../host/runtime/ble_lifecycle.hpp"
#include <cassert>
using namespace stackchan::ble;
namespace {
struct Client final : Owner {
    int& live;
    bool configured;
    Client(int& count, bool config) : live(count), configured(config) { ++live; }
    ~Client() override { --live; }
    bool configure() override { return configured; }
    bool synced() override { return true; }
};
struct Port {
    int fail{};
    int stops{}, joins{}, releases{};
    Owner* callback{};
    bool init(Owner& owner) {
        if (fail == 1)
            return false;
        callback = &owner;
        return true;
    }
    bool launch() const { return fail != 3; }
    bool ready() const { return fail != 4 && callback->synced(); }
    bool requestStop() {
        ++stops;
        return fail != 5;
    }
    bool join() {
        ++joins;
        return fail != 6;
    }
    bool deinit() {
        ++releases;
        if (fail == 7)
            return false;
        callback = nullptr;
        return true;
    }
};
} // namespace
int main() {
    for (int fault = 0; fault <= 7; ++fault) {
        Port port;
        Lifecycle lifecycle(port);
        int live = 0;
        port.fail = fault <= 4 ? fault : 0;
        auto candidate = std::make_unique<Client>(live, fault != 2);
        auto* first = candidate.get();
        if (fault && fault <= 4) {
            assert(!lifecycle.start(std::move(candidate)));
            assert(!live && !port.callback);
        } else {
            assert(lifecycle.start(std::move(candidate)));
            assert(!lifecycle.start(std::make_unique<Client>(live, true)));
            port.fail = fault;
            assert(lifecycle.stop(*first) == (fault == 0));
            if (fault) {
                assert(port.callback->synced() && live == 1);
                assert(!lifecycle.start(std::make_unique<Client>(live, true)));
            }
        }
        port.fail = 0;
        auto replacement = std::make_unique<Client>(live, true);
        auto* next = replacement.get();
        assert(lifecycle.start(std::move(replacement)) && live == 1);
        assert(lifecycle.stop(*next) && !live);
        if (fault == 6 || fault == 7)
            assert(port.stops == 2);
    }
}

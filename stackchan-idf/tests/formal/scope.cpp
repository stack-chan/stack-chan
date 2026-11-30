#include "stackchan/mod.hpp"
#include <cassert>

extern unsigned nondet_uint();
using namespace stackchan;

struct Lease {
    bool live{};
    unsigned opens{}, releases{};

    Result<Lease*> open() {
        assert(!live);
        ++opens;
        live = true;
        return Result<Lease*>::ok(this);
    }
    static void release(void* resource) {
        auto& lease = *static_cast<Lease*>(resource);
        assert(lease.live);
        lease.live = false;
        ++lease.releases;
    }
};

int main() {
    ModScope<1> scope;
    Lease first, second;
    auto initial = scope.acquire([&] { return first.open(); }, Lease::release);
    assert(initial.isOk() && first.live);

#ifdef CHECK_LATE_ACQUIRE
    bool closed = nondet_uint() == 0;
    if (closed)
        scope.close();
#else
    bool closed = false;
#endif
    auto next = scope.acquire([&] { return second.open(); }, Lease::release);
    if (next.isOk()) {
        assert(next.value()->live && "Successful acquire must return a live resource");
    } else {
        assert(!second.live && second.releases == second.opens);
        assert(first.live == !closed && first.releases == unsigned(closed));
    }
    scope.close();
    scope.close();
    assert(!first.live && first.releases == 1);
    assert(!second.live && second.releases == second.opens);
}

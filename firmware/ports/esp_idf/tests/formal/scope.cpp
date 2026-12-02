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

ModScope<1> scope;
Lease second;
bool closed{};

Result<Lease*> openSecond() {
    auto acquired = second.open();
#ifdef CHECK_LATE_ACQUIRE
    if (nondet_uint() == 0) {
        scope.close();
        closed = true;
    }
#endif
    return acquired;
}

int main() {
    Lease first;
    auto initial = scope.acquire([&] { return first.open(); }, Lease::release);
    assert(initial.isOk() && first.live);

#ifdef CHECK_LATE_ACQUIRE
    closed = nondet_uint() == 0;
    if (closed)
        scope.close();
#endif
    const bool closedBeforeOpen = closed;
    auto next = scope.acquire(openSecond, Lease::release);
    if (closedBeforeOpen)
        assert(second.opens == 0 && "Closed scope must not call open");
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

#include "stackchan/mod_host.hpp"
#include <cassert>
#include <string>

using namespace stackchan;
int main() {
    std::string events;
    ModHost<std::string> host(events);
    Mod<std::string> mod{nullptr, [](std::string& log, ModScope& scope) {
        log += "start ";
        scope.own([&log] { log += "first "; });
        scope.own([&log, &scope] {
            log += "second ";
            scope.own([&log] { log += "nested "; });
        });
        return ModResult::ok({});
    }};
    auto refused = mod;
    refused.onLaunch = [] { return false; };
    assert(!host.launch(refused).value() && events.empty());
    assert(host.launch(mod).value());
    assert(host.launch(mod).error() == ModError::busy);
    host.close();
    host.close();
    assert(events == "start second nested first ");
    auto broken = mod;
    broken.onContextCreated = [](std::string& log, ModScope& scope) {
        scope.own([&log] { log += "rollback "; });
        return ModResult::err(ModError::setupFailed);
    };
    assert(host.launch(broken).error() == ModError::setupFailed);
    assert(events == "start second nested first rollback ");
    assert(host.launch(mod).value());
    using R = Result<int, int>;
    bool invoked = false;
    auto error = R::err(42).andThen([&](int) { invoked = true; return R::ok(0); });
    assert(!invoked && error.mapErr([](int e) { return e + 1; }).error() == 43);
    assert(R::ok(4).map([](int v) { return v * 2; }).value() == 8);
}

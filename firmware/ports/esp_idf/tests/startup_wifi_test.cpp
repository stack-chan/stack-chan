#include "../main/boot_wifi_session.hpp"
#include <cassert>

int main() {
    using Session = stackchan::wifi::BootSession;
    using Action = Session::Action;
    Session s;
    auto first = s.open(false);
    assert(first && s.owns(first) && !s.open(true));
    assert(s.snapshot().state == SC_BOOT_WIFI_SKIPPED && s.poll(0, false) == Action::none);
    s.close();
    auto next = s.open(true);
    assert(next && !s.owns(first));
    int64_t time = 0;
    assert(s.poll(time, false) == Action::connect);
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        assert(s.snapshot().attempt == attempt);
        if (attempt == 2) {
            assert(s.joined(time, false) == Action::synchronize);
            assert(s.poll(time + 14999999, false) == Action::none);
            time += 15000000;
            assert(s.poll(time, false) == Action::stop);
            assert(s.snapshot().reason == SC_BOOT_WIFI_CLOCK_ERROR);
        } else
            assert(s.failed(time, SC_BOOT_WIFI_NOT_FOUND) == Action::stop);
        assert(s.joined(time, true) == Action::none &&
               s.failed(time, SC_BOOT_WIFI_CONNECTION_ERROR) == Action::none);
        if (attempt < 3) {
            assert(s.poll(time + 499999, false) == Action::none);
            time += 500000;
            assert(s.poll(time, false) == Action::connect);
        }
    }
    assert(s.snapshot().state == SC_BOOT_WIFI_CHOICE && s.snapshot().reason == SC_BOOT_WIFI_NOT_FOUND);
    assert(s.poll(time + 60000000, true) == Action::none);
    assert(s.choose(true) && !s.choose(false));
    assert(s.poll(time, false) == Action::connect && s.snapshot().attempt == 1);
    assert(s.joined(time, false) == Action::synchronize && s.poll(time + 1, true) == Action::none);
    assert(s.snapshot().state == SC_BOOT_WIFI_ONLINE && !s.controlsRetry());
    s.close();
    assert(!s.owns(next) && s.joined(time, false) == Action::none && s.poll(time, false) == Action::none);
    assert(s.open(true));
    for (unsigned i = 0; i < 3; ++i) {
        assert(s.poll(time, false) == Action::connect);
        time += 15000000;
        assert(s.poll(time, false) == Action::stop);
        time += 500000;
    }
    assert(s.choose(false) && !s.choose(true));
    assert(s.snapshot().state == SC_BOOT_WIFI_SKIPPED && !s.controlsRetry() &&
           s.poll(time, true) == Action::none);
}

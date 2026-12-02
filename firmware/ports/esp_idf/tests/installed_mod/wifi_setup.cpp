#include "wifi_setup_session.hpp"
#include <cassert>
#include <cstdio>
using namespace stackchan::wifi;
struct Radio : Port {
    Credentials active{}, saved{};
    bool scanOk = true, saveOk = true;
    unsigned scans{}, stops{}, routes{}, writes{};
    bool scan() override {
        ++scans;
        return scanOk;
    }
    void stopScan() override { ++stops; }
    bool route(const Credentials& c) override {
        active = c;
        ++routes;
        return true;
    }
    bool save(const Credentials& c) override {
        if (!saveOk)
            return false;
        saved = c;
        ++writes;
        return true;
    }
};
int main() {
    Radio radio;
    Setup s(radio);
    Credentials initial{"original", "fixture"};
    s.boot(initial);
    s.arrived();
    auto first = s.open();
    assert(first && !s.open());
    assert(s.scan(first));
    assert(!s.scan(first));
    s.found({"", -25, true});
    s.found({"one", -75, true});
    s.found({"two", -50, false});
    s.found({"one", -30, true});
    s.scanFinished(true);
    sc_wifi_status status{first};
    assert(s.read(status) && status.count == 2 && status.connected);
    sc_wifi_row row{first, status.revision, 0};
    assert(s.row(row) && !std::strcmp(row.name, "one") && row.signal == -30);
    sc_wifi_connect candidate{first, status.revision, 0};
    assert(!s.connect(candidate, nullptr, 0));
    assert(s.connect(candidate, "fixture", 7) && radio.writes == 0);
    assert(s.lostCandidate() && !std::strcmp(radio.active.name, initial.name) && !radio.writes);
    s.arrived();
    assert(s.read(status) && status.state == SC_WIFI_FAILED && status.connected);
    candidate.revision = status.revision;
    assert(s.connect(candidate, "fixture", 7));
    assert(s.cancel(first));
    assert(!radio.writes);
    assert(!s.connect(candidate, "fixture", 7));
    assert(s.read(status));
    candidate.revision = status.revision;
    assert(s.connect(candidate, "fixture", 7));
    radio.saveOk = false;
    s.arrived();
    assert(s.read(status) && status.state == SC_WIFI_FAILED && !std::strcmp(radio.active.name, initial.name));
    radio.saveOk = true;
    candidate.revision = status.revision;
    assert(s.connect(candidate, "fixture", 7));
    s.arrived();
    assert(radio.writes == 1 && !std::strcmp(radio.saved.name, "one"));
    assert(s.scan(first));
    assert(s.close(first) && radio.stops == 1);
    auto next = s.open();
    assert(next != first && !s.cancel(first));
    s.found({"late", -1, false});
    s.scanFinished(true);
    status.handle = next;
    assert(s.read(status) && !status.count);
    assert(s.scan(next));
    s.found({"public", -42, false});
    s.scanFinished(true);
    assert(s.read(status));
    sc_wifi_connect open{next, status.revision, 0};
    assert(s.connect(open, nullptr, 0));
    s.arrived();
    assert(!std::strcmp(radio.saved.name, "public") && !radio.saved.password[0]);
    radio.saveOk = false;
    assert(!s.offline(next) && !radio.active.empty());
    radio.saveOk = true;
    assert(s.offline(next) && radio.active.empty() && radio.saved.empty());
    s.closeOwner();
    assert(!s.read(status));
    Networks list;
    for (int i = 0; i < 32; ++i) {
        AccessPoint a{};
        std::snprintf(a.name, sizeof(a.name), "net-%02d", i);
        a.rssi = -100 + i;
        list.add(a);
    }
    assert(list.count() == 24 && !std::strcmp(list.get(0)->name, "net-31") &&
           !std::strcmp(list.get(23)->name, "net-08"));
}

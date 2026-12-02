#include "local_peer/peer.hpp"
#include <cassert>
#include <cstring>
#include <vector>
using namespace stackchan::peer;
struct Wire : Radio {
    Address self{};
    Session* other{};
    bool secure{}, dropAck{};
    unsigned acks{};
    std::vector<std::vector<uint8_t>> sent;
    bool add(Address) override { return true; }
    void remove(Address) override {}
    bool send(Address a, const uint8_t* d, size_t n) override {
        sent.emplace_back(d, d + n);
        if (d[4] == 4) {
            ++acks;
            if (dropAck) {
                dropAck = false;
                return true;
            }
        }
        if (other)
            other->receive(self, d, n, secure && a != broadcast, 100);
        return true;
    }
};
int main() {
    Wire tx, rx;
    tx.self = {1, 2, 3, 4, 5, 6};
    rx.self = {6, 5, 4, 3, 2, 1};
    Session a(tx), b(rx);
    tx.other = &b;
    rx.other = &a;
    sc_peer_open options{"tech.stackchan.examples.hello", "sender", "", 0};
    assert(!a.open(options, tx.self, 0));
    std::strcpy(options.name, "receiver");
    assert(!b.open(options, rx.self, 0));
    sc_peer_list list{};
    assert(!a.discover(list) && list.count == 1 && !strcmp(list.peers[0].id, "060504030201") &&
           !strcmp(list.peers[0].name, "receiver"));
    sc_peer_message m{};
    m.peer = list.peers[0];
    std::strcpy(m.type, "text");
    std::strcpy(m.payload, "{\"text\":\"hello\"}");
    rx.dropAck = true;
    assert(!a.send(m, false) && m.attempts == 2 && rx.acks == 2);
    sc_peer_message got{};
    assert(!b.next(got) && !strcmp(got.payload, m.payload) && !strcmp(got.message_id, m.message_id));
    assert(!b.ready());
    std::string large = "\"" + std::string(970, 'x') + "\"";
    std::strcpy(m.payload, large.c_str());
    tx.other = nullptr;
    tx.sent.clear();
    assert(!a.send(m, true) && tx.sent.size() == 5);
    for (auto it = tx.sent.rbegin(); it != tx.sent.rend(); ++it)
        b.receive(tx.self, it->data(), it->size(), false, 200);
    assert(!b.next(got) && !strcmp(got.payload, large.c_str()));
    for (auto& v : tx.sent)
        b.receive(tx.self, v.data(), v.size(), false, 220);
    assert(!b.ready());
    a.close();
    b.close();
    assert(a.send(m, false) == SC_PEER_CLOSED);
    tx.other = &b;
    tx.secure = rx.secure = true;
    std::strcpy(options.key, "example-key-with-16");
    assert(!a.open(options, tx.self, 0));
    assert(!b.open(options, rx.self, 0));
    assert(!a.discover(list));
    tx.secure = false;
    assert(a.send(m, false) == SC_PEER_TIMEOUT && !b.ready());
    tx.secure = true;
    assert(!a.send(m, false));
    assert(!b.next(got) && got.peer.secure);
    b.close();
    a.close();
}

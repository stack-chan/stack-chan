#include "../../../sdk/include/stackchan/balloon_abi.h"
#include "../../../sdk/include/stackchan/drawer_abi.h"
#include "../../../sdk/include/stackchan/mod_abi.h"
#include "local_peer/peer.hpp"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace stackchan::peer;
struct Endpoint : Radio {
    Address self;
    Endpoint* other{};
    Session session{*this};
    std::string balloon;
    bool open{};
    sc_drawer_item roleItem{};
    sc_drawer_option roles[3]{};
    stackchan::mod_loader::Module mod;
    explicit Endpoint(uint8_t id) : self{0, 0, 0, 0, 0, id} {}
    bool add(Address) override { return true; }
    void remove(Address) override {}
    bool send(Address dest, const uint8_t* data, size_t size) override {
        if (other && (dest == other->self || dest == broadcast))
            other->session.receive(self, data, size, false, 100);
        return true;
    }
    static int32_t call(void* p, uint32_t op, uint8_t* bytes, uint32_t size) {
        auto& e = *static_cast<Endpoint*>(p);
        switch (op) {
        case SC_DRAWER_ITEM_ADD: {
            assert(size == sizeof(e.roleItem) + sizeof(e.roles));
            std::memcpy(&e.roleItem, bytes, sizeof(e.roleItem));
            std::memcpy(e.roles, bytes + sizeof(e.roleItem), sizeof(e.roles));
            assert(e.roleItem.kind == SC_DRAWER_CHOICE && e.roleItem.count == 3);
            assert(!std::strcmp(e.roleItem.value, "stopped"));
            return SC_OK;
        }
        case SC_DRAWER_SELECTION_READ: {
            sc_drawer_selection selection{};
            assert(size == sizeof(selection));
            std::memcpy(&selection, bytes, size);
            assert(selection.token >= 1 && selection.token <= e.roleItem.count);
            selection.action_id = e.roleItem.button.action_id;
            std::memcpy(selection.value, e.roles[selection.token - 1].value, sizeof(selection.value));
            std::memcpy(bytes, &selection, size);
            return SC_OK;
        }
        case SC_PEER_OPEN: {
            sc_peer_open o{};
            assert(size == sizeof(o));
            std::memcpy(&o, bytes, size);
            auto result = e.session.open(o, e.self, 1);
            e.open = result == 0;
            return result;
        }
        case SC_PEER_CLOSE:
            e.open = false;
            e.session.close();
            return SC_OK;
        case SC_PEER_DISCOVER: {
            sc_peer_list l{};
            assert(size == sizeof(l));
            std::memcpy(&l, bytes, size);
            l.timeout_ms = 0;
            auto code = e.session.discover(l);
            std::memcpy(bytes, &l, size);
            return code;
        }
        case SC_PEER_SEND:
        case SC_PEER_NEXT: {
            sc_peer_message message{};
            assert(size == sizeof(message));
            std::memcpy(&message, bytes, size);
            auto code = op == SC_PEER_NEXT ? e.session.next(message) : e.session.send(message, false);
            std::memcpy(bytes, &message, size);
            return code;
        }
        case SC_BALLOON_SHOW:
            assert(size >= sizeof(sc_balloon_header));
            e.balloon.assign(reinterpret_cast<char*>(bytes + sizeof(sc_balloon_header)),
                             size - sizeof(sc_balloon_header));
            return SC_OK;
        case SC_SCHEDULE:
            return SC_OK;
        default:
            std::fprintf(stderr, "Unexpected SDK operation %u\n", op);
            return SC_INVALID;
        }
    }
    void event(uint32_t id) {
        if (!mod.event(id)) {
            std::fprintf(stderr, "event %u: %s\n", id, mod.error());
            std::abort();
        }
    }
    void choose(const char* value) {
        for (unsigned i = 0; i < roleItem.count; ++i) {
            if (!std::strcmp(roles[i].value, value)) {
                event(SC_DRAWER_SELECTION_BASE + i + 1);
                return;
            }
        }
        assert(false && "Requested P2P role is absent from the public Drawer");
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> image{std::istreambuf_iterator<char>(file), {}};
    assert(image.size() > 20);
    Endpoint sender(1), receiver(2);
    sender.other = &receiver;
    receiver.other = &sender;
    for (auto* guest : {&sender, &receiver}) {
        assert(guest->mod.open(image.data() + 20, image.size() - 20, Endpoint::call, guest));
        guest->event(SC_CONTEXT_CREATED);
    }
    receiver.choose("receiver");
    sender.choose("sender");
    assert(sender.open && receiver.open);
    for (unsigned i = 1; i <= 2; ++i) {
        sender.event(SC_TIMER);
        assert(receiver.session.ready());
        receiver.event(SC_PEER_READY);
        assert(receiver.balloon == "hello world " + std::to_string(i));
    }
    sc_peer_message custom{};
    formatId(receiver.self, custom.peer.id);
    std::strcpy(custom.type, "text");
    for (auto payload : {R"({"nested":[{"text":"ignored"}],"text":"  quote \" and \u3042  "})",
                         R"({"nested":{"text":"ignored"},"text":42})"}) {
        std::strcpy(custom.payload, payload);
        assert(sender.session.send(custom, false) == SC_PEER_RESULT_OK);
        receiver.event(SC_PEER_READY);
        assert(receiver.balloon == "quote \" and あ");
    }
    receiver.choose("stopped");
    sender.choose("receiver");
    receiver.choose("sender");
    receiver.event(SC_TIMER);
    sender.event(SC_PEER_READY);
    assert(sender.balloon == "hello world 1");
    receiver.choose("stopped");
    sender.event(SC_CLOSE);
    assert(!sender.open && !receiver.open && !receiver.session.ready());
    std::puts(
        "PASS two wasm3 local_peer_hello guests: discover, acknowledgement, two received balloons, close");
}

#include "../../../sdk/include/stackchan/balloon_abi.h"
#include "../../../sdk/include/stackchan/mod_abi.h"
#include "../../../sdk/include/stackchan/widget_abi.h"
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
    bool open{}, timeoutArmed{};
    uint32_t screen{}, serial{};
    uint16_t nodes{};
    std::vector<uint16_t> buttons;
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
        case SC_MAIN_OPEN: {
            assert(size == sizeof(sc_mini_app_view));
            e.screen = ++e.serial;
            e.nodes = 0;
            e.buttons.clear();
            std::memcpy(bytes, &e.screen, 4);
            return SC_OK;
        }
        case SC_MAIN_CURRENT:
            std::memcpy(bytes, &e.screen, 4);
            return SC_OK;
        case SC_MAIN_CLOSE:
            e.screen = 0;
            e.timeoutArmed = false;
            return SC_OK;
        case SC_WIDGET_CREATE: {
            sc_widget node{};
            assert(size == sizeof(node));
            std::memcpy(&node, bytes, size);
            assert(node.session == e.screen);
            node.id = ++e.nodes;
            if (node.kind == SC_WIDGET_BUTTON)
                e.buttons.push_back(node.id);
            std::memcpy(bytes, &node, size);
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
        case SC_WIDGET_SCHEDULE: {
            sc_widget_delay delay{};
            assert(size == sizeof(delay));
            std::memcpy(&delay, bytes, size);
            assert(e.screen && delay.session == e.screen);
            e.timeoutArmed = delay.ms != 0;
            return SC_OK;
        }
        case SC_SCHEDULE:
        case SC_DRAWER_ADD:
        case SC_DRAWER_CLOSE:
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
    void choose(unsigned index) {
        event(SC_DRAWER_ACTION_BASE + 1);
        if (timeoutArmed) {
            timeoutArmed = false;
            event(SC_WIDGET_TIMEOUT);
        }
        assert(screen && buttons.size() == 3);
        event(SC_WIDGET_TAP_BASE + buttons[index]);
        assert(!screen);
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
    receiver.choose(2);
    sender.choose(1);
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
    receiver.choose(0);
    sender.event(SC_CLOSE);
    assert(!sender.open && !receiver.open && !receiver.session.ready());
    std::puts(
        "PASS two wasm3 local_peer_hello guests: discover, acknowledgement, two received balloons, close");
}

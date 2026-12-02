#include "../main/mod_server_mailbox.hpp"
#include <array>
#include <cassert>
#include <future>
#include <thread>
using namespace std::chrono_literals;
int main() {
    ServerMailbox box;
    auto launch = [&](auto wait) {
        box.request = {};
        box.request.size = 3;
        std::memcpy(box.body, "abc", 3);
        return std::async(std::launch::async, [&box, wait] {
            sc_server_response result{};
            return box.serve(wait, result) ? result.status : 0u;
        });
    };
    std::array<uint8_t, sizeof(sc_server_request) + 3> packet{};
    sc_server_request request{};
    auto take = [&] {
        auto deadline = std::chrono::steady_clock::now() + 1s;
        do {
            assert(box.next(packet.data(), packet.size()) == SC_OK);
            std::memcpy(&request, packet.data(), sizeof(request));
            if (request.id)
                break;
            assert(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        } while (true);
        assert(request.size == 3 && std::memcmp(packet.data() + sizeof(request), "abc", 3) == 0);
        return request.id;
    };
    auto reply = [&](uint32_t id) {
        std::array<uint8_t, sizeof(sc_server_response) + 4> bytes{};
        sc_server_response result{0, id, 201, 1, 4};
        std::memcpy(bytes.data(), &result, sizeof(result));
        std::memcpy(bytes.data() + sizeof(result), "done", 4);
        return box.reply(bytes.data(), bytes.size());
    };
    auto first = launch(2s);
    auto id = take();
    assert(reply(id + 1) == SC_BUSY);
    assert(reply(id) == SC_OK && first.get() == 201 && !std::memcmp(box.body, "done", 4));
    auto expired = launch(100ms);
    id = take();
    assert(expired.get() == 0 && reply(id) == SC_BUSY);
    auto later = launch(2s);
    auto laterId = take();
    assert(laterId != id && reply(id) == SC_BUSY);
    box.stop();
    assert(later.get() == 0 && reply(laterId) == SC_BUSY);
}

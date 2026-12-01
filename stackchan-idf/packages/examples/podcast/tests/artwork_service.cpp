#include "esp_http_client.h"
#include "stackchan/drawer_model.hpp"
#include "stackchan_artwork.hpp"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
using namespace stackchan;
namespace {
void (*task)(void*);
void* arg;
int64_t clockUs;
int clients;
bool denyTask;
std::vector<char> jpeg;
std::function<void()> onRead;
void run() {
    auto f = std::exchange(task, nullptr);
    assert(f);
    f(arg);
    assert(!clients);
}
} // namespace
int xTaskCreate(void (*run)(void*), const char*, unsigned, void* data, unsigned, void*) {
    if (denyTask)
        return 0;
    assert(!task);
    task = run;
    arg = data;
    return 1;
}
int64_t esp_timer_get_time() {
    return clockUs;
}
struct Client {
    esp_http_client_config_t config;
    std::string path;
    int status{200};
    size_t cursor{};
};
Client* esp_http_client_init(const esp_http_client_config_t* config) {
    ++clients;
    assert(clients == 1 && config->disable_auto_redirect && config->crt_bundle_attach);
    return new Client{*config, config->url};
}
void esp_http_client_cleanup(Client* c) {
    assert(clients == 1);
    --clients;
    delete c;
}
int esp_http_client_set_header(Client*, const char*, const char*) {
    return 0;
}
int esp_http_client_open(Client*, int) {
    return 0;
}
int64_t esp_http_client_fetch_headers(Client* c) {
    auto send = [&](const char* name, const char* value) {
        esp_http_client_event_t h{HTTP_EVENT_ON_HEADER, name, value, c->config.user_data};
        c->config.event_handler(&h);
    };
    if (c->path.ends_with("/moved")) {
        c->status = 302;
        send("Location", "./red.jpg");
    }
    if (c->path.ends_with("/loop")) {
        c->status = 308;
        send("Location", "/loop");
    }
    if (c->path.ends_with("/down")) {
        c->status = 301;
        send("Location", "http://art.test/red.jpg");
    }
    if (c->path.ends_with("/huge"))
        return 2 * 1024 * 1024 + 1;
    if (c->path.ends_with("/gzip"))
        send("Content-Encoding", "gzip");
    send("Content-Type", c->path.ends_with("/png") ? "image/png" : "image/jpeg; charset=binary");
    return static_cast<int64_t>(jpeg.size());
}
int esp_http_client_get_status_code(Client* c) {
    return c->status;
}
bool esp_http_client_is_complete_data_received(Client* c) {
    return !c->path.ends_with("/short") && c->cursor == jpeg.size();
}
int esp_http_client_read(Client* c, char* out, int count) {
    if (onRead)
        std::exchange(onRead, {})();
    size_t n = std::min({jpeg.size() - c->cursor, size_t(count), size_t(37)});
    std::memcpy(out, jpeg.data() + c->cursor, n);
    c->cursor += n;
    return int(n);
}
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream f(argv[1], std::ios::binary);
    jpeg = {std::istreambuf_iterator<char>(f), {}};
    assert(jpeg.size() > 512);
    auto open = [](const char* url, uint32_t& id) {
        uint8_t data[256]{};
        auto n = std::strlen(url);
        assert(n + 4 < sizeof(data));
        std::memcpy(data + 4, url, n);
        auto result = thumbnail::call(SC_ARTWORK_START, data, n + 4, nullptr);
        std::memcpy(&id, data, 4);
        return result;
    };
    auto state = [](uint32_t id) {
        sc_artwork_state info{id, 0};
        return thumbnail::call(SC_ARTWORK_POLL, reinterpret_cast<uint8_t*>(&info), sizeof(info), nullptr) ==
                       SC_OK
                   ? int(info.state)
                   : -1;
    };
    uint32_t id = 0, other = 0;
    denyTask = true;
    assert(open("https://art.test/a", id) == SC_LIMIT);
    denyTask = false;
    assert(open("https://user@art.test/a", id) == SC_INVALID);
    assert(open("https://art.test/moved", id) == SC_OK && state(id) == SC_ARTWORK_LOADING);
    run();
    assert(state(id) == SC_ARTWORK_READY);
    expression::DrawerModel model;
    sc_artwork_attach view{id, 26, 3, 0};
    auto attach = [&] {
        return thumbnail::call(SC_ARTWORK_ATTACH, reinterpret_cast<uint8_t*>(&view), sizeof(view), &model);
    };
    assert(attach() == SC_INVALID);
    view.session = 27;
    assert(attach() == SC_OK);
    assert(model.image.pixels[16 * 64] == 0xf800 && model.image.pixels[0] == 0);
    thumbnail::close();
    assert(state(id) == -1);
    for (auto path : {"loop", "down", "huge", "gzip", "png", "short"}) {
        auto url = "https://art.test/" + std::string(path);
        assert(open(url.c_str(), id) == SC_OK);
        run();
        assert(state(id) == SC_ARTWORK_FAILED);
        thumbnail::close();
    }
    assert(open("https://art.test/moved", id) == SC_OK);
    onRead = [&] {
        thumbnail::close();
        assert(open("https://art.test/red.jpg", other) == SC_BUSY && state(id) == -1);
    };
    run();
    assert(open("https://art.test/red.jpg", other) == SC_OK && id != other);
    assert(attach() == SC_INVALID);
    clockUs = 60000001;
    run();
    assert(state(other) == SC_ARTWORK_FAILED);
    thumbnail::close();
}

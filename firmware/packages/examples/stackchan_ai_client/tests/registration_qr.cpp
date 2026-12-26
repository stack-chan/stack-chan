#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_abi.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
struct Host {
    std::string uri, body;
    uint64_t now{};
    std::bitset<4> slots;
    unsigned presents{};
    std::array<std::array<uint16_t, 60 * 60>, 4> tiles{};
    std::array<uint8_t, 320 * 196> canvas{};
};

int32_t call(void* context, uint32_t op, uint8_t* data, uint32_t size) {
    auto& host = *static_cast<Host*>(context);
    switch (op) {
    case SC_PREF_GET: {
        sc_preference pref{};
        if (size < sizeof(pref))
            return SC_INVALID;
        std::memcpy(&pref, data, sizeof(pref));
        std::string value;
        if (std::strncmp(pref.key, "hardwareId", sizeof(pref.key)) == 0)
            value = "stackchan:02:00:00:00:00:01";
        if (std::strncmp(pref.key, "baseUrl", sizeof(pref.key)) == 0)
            value = "https://hub.invalid";
        if (value.size() > size - sizeof(pref))
            return SC_LIMIT;
        pref.kind = value.empty() ? SC_PREF_MISSING : SC_PREF_TEXT;
        pref.length = static_cast<uint32_t>(value.size());
        std::memcpy(data, &pref, sizeof(pref));
        std::memcpy(data + sizeof(pref), value.data(), value.size());
        return SC_OK;
    }
    case SC_HTTP_OPEN: {
        sc_http_open request{};
        if (size < sizeof(request))
            return SC_INVALID;
        std::memcpy(&request, data, sizeof(request));
        if (request.url_size > size - sizeof(request))
            return SC_INVALID;
        std::string url(reinterpret_cast<char*>(data + sizeof(request)), request.url_size);
        if (url != "https://hub.invalid/device/v1/oauth/device_authorization")
            return SC_UNAVAILABLE;
        host.body = R"({"device_code":"test","user_code":"TEST-ABCD","verification_uri_complete":")" +
                    host.uri + R"(","expires_in":30,"interval":1})";
        request.status = 200;
        std::memcpy(data, &request, sizeof(request));
        return SC_OK;
    }
    case SC_HTTP_READ: {
        if (size < sizeof(sc_http_read))
            return SC_INVALID;
        sc_http_read response{static_cast<uint32_t>(std::min(host.body.size(), size - sizeof(sc_http_read)))};
        std::memcpy(data, &response, sizeof(response));
        std::memcpy(data + sizeof(response), host.body.data(), response.count);
        host.body.erase(0, response.count);
        return SC_OK;
    }
    case SC_EPOCH_MILLISECONDS:
        if (size != sizeof(host.now))
            return SC_INVALID;
        std::memcpy(data, &host.now, size);
        return SC_OK;
    case SC_MAIN_OPEN: {
        uint32_t session = 1;
        if (size < sizeof(session))
            return SC_INVALID;
        std::memcpy(data, &session, sizeof(session));
        return SC_OK;
    }
    case SC_MAIN_SPRITE: {
        sc_mini_sprite sprite{};
        if (size < sizeof(uint32_t) + sizeof(sprite))
            return SC_INVALID;
        std::memcpy(&sprite, data + sizeof(uint32_t), sizeof(sprite));
        if (sprite.slot >= host.slots.size() || sprite.width != 60 || sprite.height != 60)
            return SC_INVALID;
        auto& pixels = host.tiles[sprite.slot];
        constexpr size_t headerSize = sizeof(uint32_t) + sizeof(sprite);
        if (size < headerSize + sizeof(pixels))
            return SC_INVALID;
        std::memcpy(pixels.data(), data + headerSize, sizeof(pixels));
        host.slots.set(sprite.slot);
        return SC_OK;
    }
    case SC_MAIN_CANVAS: {
        sc_mini_canvas canvas{};
        constexpr size_t commands = sizeof(uint32_t) + sizeof(canvas);
        if (size < commands || !host.slots.all())
            return SC_INVALID;
        std::memcpy(&canvas, data + sizeof(uint32_t), sizeof(canvas));
        if (canvas.count > (size - commands) / sizeof(sc_mini_draw))
            return SC_INVALID;
        host.canvas.fill(255);
        std::bitset<4> drawn;
        for (unsigned i = 0; i < canvas.count; ++i) {
            sc_mini_draw draw{};
            std::memcpy(&draw, data + commands + i * sizeof(draw), sizeof(draw));
            if (draw.kind != SC_MINI_SPRITE)
                continue;
            if (draw.sprite >= host.tiles.size() || draw.width != 60 || draw.height != 60 || draw.x < 0 ||
                draw.y < 0 || draw.x + 60 > 320 || draw.y + 60 > 196)
                return SC_INVALID;
            drawn.set(draw.sprite);
            const auto& pixels = host.tiles[draw.sprite];
            for (int y = 0; y < 60; ++y)
                for (int x = 0; x < 60; ++x)
                    host.canvas[(draw.y + y) * 320 + draw.x + x] = pixels[y * 60 + x] ? 255 : 0;
        }
        if (!drawn.all() || std::find(host.canvas.begin(), host.canvas.end(), 0) == host.canvas.end())
            return SC_INVALID;
        ++host.presents;
        return SC_OK;
    }
    case SC_SCHEDULE:
    case SC_HTTP_CLOSE:
    case SC_MAIN_CLOSE:
        return SC_OK;
    default:
        return SC_UNAVAILABLE;
    }
}

bool run(const std::vector<uint8_t>& package, const std::string& uri, const char* dumpPrefix) {
    Host host{};
    host.uri = uri;
    stackchan::mod_loader::Module module;
    constexpr unsigned header = 20;
    if (!module.open(package.data() + header, package.size() - header, call, &host) ||
        !module.event(SC_LAUNCH) || !module.event(SC_CONTEXT_CREATED)) {
        std::fprintf(stderr, "Registration startup: %s\n", module.error());
        return false;
    }
    for (unsigned tick = 0; tick < 200 && !host.presents; ++tick) {
        host.now += 20;
        if (!module.event(SC_TIMER)) {
            std::fprintf(stderr, "URI %zu bytes, timer %u, %u submissions: %s\n", uri.size(), tick + 1,
                         host.presents, module.error());
            return false;
        }
    }
    std::printf("URI %zu bytes, %zu sprite slots, %u screen submission(s)\n", uri.size(), host.slots.count(),
                host.presents);
    if (dumpPrefix && host.presents) {
        std::ofstream image(std::string(dumpPrefix) + std::to_string(uri.size()) + ".pgm", std::ios::binary);
        image << "P5\n320 196\n255\n";
        image.write(reinterpret_cast<const char*>(host.canvas.data()), host.canvas.size());
        if (!image)
            return false;
    }
    return host.slots.all() && host.presents == 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3)
        return 1;
    std::ifstream stream(argv[1], std::ios::binary);
    std::vector<uint8_t> package{std::istreambuf_iterator<char>(stream), {}};
    if (package.size() <= 20 || std::memcmp(package.data(), "SCM1", 4) != 0)
        return 1;
    std::string shortUri = "https://hub.invalid/activate?user_code=TEST-ABCD";
    std::string longUri = shortUri + "&state=";
    longUri.resize(255, 'a');
    const char* dumpPrefix = argc == 3 ? argv[2] : nullptr;
    bool shortOk = run(package, shortUri, dumpPrefix);
    bool longOk = run(package, longUri, dumpPrefix);
    return shortOk && longOk ? 0 : 1;
}

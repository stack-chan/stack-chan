#include "../../../../ports/esp_idf/components/voice/playback_buffer.hpp"
#include "stackchan/drawer_abi.h"
#include "stackchan/localization.hpp"
#include "stackchan/localization_abi.h"
#include "stackchan/media_url.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_abi.h"
#include "stackchan/widget_abi.h"
#include "stackchan_mp3.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {
struct Host {
    std::vector<std::string> images;
    unsigned nextImage{}, image{}, imageState{}, attached{}, cancelled{};
    uint32_t operation{};
    uint32_t locale{SC_EN};
    Host* secondary{};
    std::vector<std::string> apps;
    std::vector<sc_widget> widgets;
    uint32_t mainSession{};
    bool widgetTimer{};

    std::string volume{"0.35"}, volumeTitle;
    unsigned saved{}, looks{}, torques{};
    uint64_t clockUs{};
    bool torque{};
    ModMp3 mp3;
    int port;
    std::vector<uint8_t> body;
    std::vector<std::string> paths;
    std::vector<sc_drawer_option> options;
    sc_drawer_selection selection{};
    stackchan::voice::PlaybackBuffer playback;
    unsigned now{}, remaining{}, fraction{}, gaps{}, played{}, sessionSamples{};
    bool running{}, draining{}, otherOwner{}, shortResponse{};
    unsigned releaseGaps{}, releasedSamples{};
    unsigned denied{};
    void advance(unsigned until) {
        for (; now < until; ++now) {
            if (!running)
                continue;
            fraction += 44100;
            unsigned needed = fraction / 1000;
            fraction %= 1000;
            while (needed) {
                if (!remaining) {
                    playback.retire(0);
                    if (!playback.ready()) {
                        if (!draining || played < sessionSamples)
                            ++gaps;
                        running = false;
                        break;
                    }
                    remaining = playback.next().count;
                    playback.submitted();
                }
                const auto take = std::min(remaining, needed);
                remaining -= take;
                needed -= take;
                played += take;
            }
        }
    }
    void write(const int16_t* data, unsigned frames) {
        sessionSamples += frames;
        while (frames) {
            auto n = playback.append(data, frames);
            frames -= n;
            data += n;
            if (playback.prefilled())
                running = true;
            if (frames)
                advance(now + 1);
        }
    }
    unsigned drawerItems{};
    size_t cursor{},samples{};
    bool http{},leased{},timer{};
    std::string redirectTarget;
    int get(const std::string& url) {
        const auto base = "http://127.0.0.1:" + std::to_string(port);
        assert(url.rfind(base + "/",0)==0);
        auto path=url.substr(base.size());
        paths.push_back(path);
        int fd=socket(AF_INET,SOCK_STREAM,0);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(port);
        assert(fd>=0 && !connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)));
        std::string req="GET "+path+" HTTP/1.0\r\nHost: localhost\r\nConnection: close\r\n\r\n";
        assert(send(fd,req.data(),req.size(),0)==ssize_t(req.size()));
        std::string received;char chunk[2048];ssize_t n;
        while ((n=recv(fd,chunk,sizeof(chunk),0))>0) received.append(chunk,n);
        close(fd);
        auto split=received.find("\r\n\r\n");
        assert(split!=received.npos && n==0);
        body.assign(received.begin()+split+4,received.end());cursor=0;
        const auto status = std::stoi(received.substr(9, 3));
        redirectTarget.clear();
        if (stackchan::media::isRedirect(status)) {
            const std::string key = "\r\nLocation: ";
            auto location = received.find(key);
            if (location != std::string::npos && location < split) {
                location += key.size();
                stackchan::media::Url resolved;
                auto relative = received.substr(location, received.find("\r\n", location) - location);
                if (resolved.resolve(relative.c_str(), url.c_str(), true))
                    redirectTarget = resolved.bytes;
            }
        }
        return status;
    }
};
int32_t call(void* state,uint32_t op,uint8_t* bytes,uint32_t size) {
    auto& h=*static_cast<Host*>(state);
    h.operation = op;
    switch (op) {
    case SC_ARTWORK_START: {
        assert(!h.image && size > 4);
        h.images.emplace_back(reinterpret_cast<char*>(bytes + 4), size - 4);
        h.image = ++h.nextImage;
        h.imageState = SC_ARTWORK_LOADING;
        memcpy(bytes, &h.image, 4);
        return SC_OK;
    }
    case SC_ARTWORK_POLL: {
        sc_artwork_state s;
        memcpy(&s, bytes, sizeof(s));
        assert(s.id == h.image);
        s.state = h.imageState;
        memcpy(bytes, &s, sizeof(s));
        return SC_OK;
    }
    case SC_ARTWORK_CANCEL: {
        uint32_t id;
        memcpy(&id, bytes, 4);
        assert(id && id == h.image);
        h.image = 0;
        ++h.cancelled;
        return SC_OK;
    }
    case SC_ARTWORK_ATTACH: {
        sc_artwork_attach a;
        memcpy(&a, bytes, sizeof(a));
        assert(a.id && a.id == h.image && a.session == h.mainSession && a.node && a.node <= h.widgets.size());
        assert(h.widgets[a.node - 1].kind == SC_WIDGET_IMAGE64 && h.imageState == SC_ARTWORK_READY);
        h.attached = a.id;
        return SC_OK;
    }
    case SC_MINI_APP_OPEN_WIDGETS: {
        sc_mini_app_view v;
        memcpy(&v, bytes, sizeof(v));
        assert(v.handle == 1 || v.handle == 2);
        v.handle = ++h.mainSession;
        memcpy(bytes, &v, sizeof(v));
        h.widgets.clear();
        return SC_OK;
    }
    case SC_MAIN_CURRENT:
        memcpy(bytes, &h.mainSession, 4);
        return SC_OK;
    case SC_WIDGET_SCHEDULE:
        h.widgetTimer = true;
        return SC_OK;
    case SC_WIDGET_CREATE: {
        sc_widget w;
        memcpy(&w, bytes, sizeof(w));
        assert(w.session == h.mainSession && h.widgets.size() < SC_WIDGET_LIMIT);
        w.id = h.widgets.size() + 1;
        h.widgets.push_back(w);
        memcpy(bytes, &w, sizeof(w));
        return SC_OK;
    }
    case SC_WIDGET_LABEL:
    case SC_WIDGET_SLIDER_VALUE:
        return SC_OK;
    case SC_LOCALE_GET: {
        memcpy(bytes, &h.locale, sizeof(h.locale));
        return SC_OK;
    }
    case SC_LOCALIZE:
        return stackchan::expression::localizedMessage(bytes, size);
    case SC_PREF_GET: {
        if (!h.secondary)
            return SC_UNAVAILABLE;
        sc_preference info;
        memcpy(&info, bytes, sizeof(info));
        info.kind = SC_PREF_TEXT;
        info.length = h.volume.size();
        memcpy(bytes, &info, sizeof(info));
        memcpy(bytes + sizeof(info), h.volume.c_str(), h.volume.size() + 1);
        return SC_OK;
    }
    case SC_PREF_SET: {
        sc_preference info;
        memcpy(&info, bytes, sizeof(info));
        assert(!strcmp(info.domain, "tts") && !strcmp(info.key, "volume"));
        h.volume.assign(reinterpret_cast<char*>(bytes + sizeof(info)), info.length);
        ++h.saved;
        return SC_OK;
    }
    case SC_HTTP_SECONDARY_OPEN:
        return call(h.secondary, SC_HTTP_OPEN, bytes, size);
    case SC_HTTP_SECONDARY_REDIRECT_TARGET:
        return call(h.secondary, SC_HTTP_REDIRECT_TARGET, bytes, size);
    case SC_HTTP_REDIRECT_TARGET:
        if (!h.http || h.redirectTarget.empty() || h.redirectTarget.size() >= size)
            return SC_IO;
        std::memcpy(bytes, h.redirectTarget.c_str(), h.redirectTarget.size() + 1);
        return SC_OK;
    case SC_HTTP_SECONDARY_READ:
        return call(h.secondary, SC_HTTP_READ, bytes, size);
    case SC_HTTP_SECONDARY_CLOSE:
        return call(h.secondary, SC_HTTP_CLOSE, bytes, size);
    case SC_TORQUE: {
        uint32_t v;
        memcpy(&v, bytes, 4);
        h.torque = v;
        ++h.torques;
        return SC_OK;
    }
    case SC_MOTION_LOOK_AT: {
        sc_point point;
        memcpy(&point, bytes, sizeof(point));
        assert(h.torque && point.x >= .4f && point.x <= 1.f && point.y >= -.4f && point.y <= .4f &&
               point.z >= -.02f && point.z <= .2f);
        ++h.looks;
        return SC_OK;
    }
    case SC_MOTION_LOOK_AWAY:
    case SC_DRAWER_STATE:
        return SC_OK;
    case SC_VOICE_TIMING: {
        sc_voice_timing r{};
        r.now_us = h.clockUs;
        memcpy(bytes, &r, sizeof(r));
        return SC_OK;
    }
    case SC_NETWORK: {uint32_t connected=1;std::memcpy(bytes,&connected,4);return SC_OK;}
    case SC_MINI_APP_REGISTER: {
        sc_mini_app app;
        memcpy(&app, bytes, sizeof(app));
        h.apps.emplace_back(app.id);
        if (std::string(app.id) == "podcast")
            assert(app.handle == 1 && app.icon == 1 && std::string(app.title) == "Podcast");
        return SC_OK;
    }
    case SC_DRAWER_ITEM_ADD: {
        ++h.drawerItems;
        sc_drawer_item item;
        std::memcpy(&item, bytes, sizeof(item));
        if (h.secondary) {
            if (item.kind == SC_DRAWER_CHOICE)
                h.volumeTitle = item.button.label;
            return SC_OK;
        }
        assert(item.kind == SC_DRAWER_CHOICE && !strcmp(item.value, "groovesalad") &&
               !strcmp(item.button.key, "web-radio:station"));
        assert(size == sizeof(item) + item.count * sizeof(sc_drawer_option));
        h.options.resize(item.count);
        std::memcpy(h.options.data(), bytes + sizeof(item), size - sizeof(item));
        return SC_OK;
    }
    case SC_DRAWER_SELECTION_READ:
        std::memcpy(bytes, &h.selection, sizeof(h.selection));
        return SC_OK;
    case SC_EFFECT: case SC_DRAWER_OPEN: case SC_BALLOON_HIDE: case SC_BALLOON_SHOW: return SC_OK;
    case SC_SCHEDULE: h.timer=true;return SC_OK;
    case SC_AUDIO_ACQUIRE: {
        if (h.otherOwner) {
            ++h.denied;
            return SC_BUSY;
        }
        assert(!h.leased);
        h.leased = true;
        sc_budget b;
        std::memcpy(&b, bytes, sizeof(b));
        assert(h.playback.open(std::min<unsigned>(unsigned(b.milliseconds) * 44100 / 1000, b.bytes / 2)));
        h.now = h.fraction = h.played = h.remaining = h.sessionSamples = 0;
        h.running = h.draining = false;
        return SC_OK;
    }
    case SC_AUDIO_RELEASE:
        assert(h.leased);
        h.leased = false;
        h.releaseGaps = h.gaps;
        h.playback.seal();
        h.draining = true;
        h.running = true;
        while (h.played < h.sessionSamples)
            h.advance(h.now + 1);
        assert(h.played == h.sessionSamples);
        h.releasedSamples = h.played;
        assert(h.gaps == h.releaseGaps);
        h.playback.close();
        return SC_OK;
    case SC_AUDIO_VOLUME: return SC_OK;
    case SC_HTTP_OPEN: {
        assert(!h.http);sc_http_open r;std::memcpy(&r,bytes,sizeof(r));
        r.status = h.get({reinterpret_cast<char*>(bytes + sizeof(r)), r.url_size});
        if (h.shortResponse) {
            // Keep the complete ID3v2 tag and the first complete MPEG frame.
            const auto& bytes = h.body;
            assert(bytes.size() > 10 && !std::memcmp(bytes.data(), "ID3", 3));
            size_t offset = 10;
            size_t tagSize = 0;
            for (unsigned i = 6; i < 10; ++i)
                tagSize = 128 * tagSize + bytes[i];
            offset += tagSize;
            assert(bytes[offset] == 255 && (bytes[offset + 2] >> 4) == 9);
            h.body.resize(offset + 417 + ((bytes[offset + 2] >> 1) & 1));
        }
        std::memcpy(bytes,&r,sizeof(r));h.http=true;return SC_OK;
    }
    case SC_HTTP_READ: {
        assert(h.http);
        if (h.leased) {
            unsigned packet = h.cursor / 2048;
            h.advance(packet * 128 + (packet % 4 == 3 ? 96 : 0));
        }
        size_t n=std::min({size-sizeof(sc_http_read),size_t(193),h.body.size()-h.cursor});
        if (h.leased)
            n = std::min(n, 2048 - h.cursor % 2048);
        sc_http_read read{uint32_t(n)};std::memcpy(bytes,&read,sizeof(read));
        if(n) std::memcpy(bytes+sizeof(read),h.body.data()+h.cursor,n);
        h.cursor+=n;return SC_OK;
    }
    case SC_HTTP_CLOSE: h.http=false;return SC_OK;
    case SC_MP3_OPEN: return h.mp3.open();
    case SC_MP3_CLOSE: h.mp3.close();return SC_OK;
    case SC_MP3_FEED: return h.mp3.feed(bytes,size);
    case SC_MP3_PUMP: {
        sc_media_frame f;std::memcpy(&f,bytes,sizeof(f));const int16_t* pcm{};
        auto code = h.mp3.next(f, pcm);
        if (pcm && !f.discard) {
            assert(h.leased);
            h.samples += f.frames;
            h.write(pcm, f.frames);
        }
        std::memcpy(bytes,&f,sizeof(f));return code;
    }
    default: return SC_UNAVAILABLE;
    }
}
}
int main(int argc,char** argv) {
    assert(argc==4);
    std::ifstream input(argv[1],std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(input),{}};
    Host host{};
    const char* requestedLocale = std::getenv("STACKCHAN_MEDIA_LOCALE");
    bool japanese = requestedLocale && std::strcmp(requestedLocale, "ja") == 0;
    host.locale = japanese ? SC_JA : SC_EN;
    host.port = std::stoi(argv[2]);
    Host secondary{};
    secondary.port = host.port;
    const std::string package(argv[3]);
    const bool rssReady = package == "podcast_rss_limit";
    const bool rssFailed = package == "podcast_rss_error";
    const bool standalone = package == "podcast" || package == "podcast_artwork" || rssReady || rssFailed;
    bool art = package == "media_artwork" || package == "podcast_artwork";
    bool suite = art || std::string(argv[3]) == "media_player";
    if (suite || standalone)
        host.secondary = &secondary;
    stackchan::mod_loader::Module mod;
    assert(mod.open(wasm.data(),wasm.size(),call,&host));
    auto event = [&](uint32_t kind) {
        if (!mod.event(kind)) {
            fprintf(stderr, "event %u after op %u bytes %zu PCM %zu paths %zu: %s\n", kind, host.operation,
                    host.cursor, host.samples, host.paths.size(), mod.error());
            abort();
        }
    };
    auto tick = [&] {
        assert(host.timer);
        host.timer = false;
        if (host.leased)
            host.advance(host.now + 2);
        event(SC_TIMER);
    };
    auto finishFrame = [&] {
        while (host.widgetTimer) {
            host.widgetTimer = false;
            event(SC_WIDGET_TIMEOUT);
        }
    };
    auto capture = [&](const char* name) {
        finishFrame();
        if (const char* dir = std::getenv("STACKCHAN_MEDIA_FRAMES")) {
            std::ofstream file(std::string(dir) + "/" + name + ".nodes", std::ios::binary);
            file.write(reinterpret_cast<const char*>(host.widgets.data()),
                       host.widgets.size() * sizeof(sc_widget));
            assert(file.good());
        }
    };
    auto tap = [&](unsigned x, unsigned y) {
        if (!suite && !standalone) {
            event(SC_MINI_APP_TOUCH_BASE + (x << 8) + y);
            return;
        }
        finishFrame();
        for (const auto& w : host.widgets) {
            auto r = w.bounds;
            if (sc_widget_is_button(w.kind) && int(x) >= r.x && int(x) < r.x + r.width && int(y) >= r.y &&
                int(y) < r.y + r.height) {
                const auto id = w.id;
                event(SC_WIDGET_TAP_BASE + id);
                return;
            }
        }
        assert(false && "tap did not hit an enabled control");
    };
    event(SC_LAUNCH);event(SC_CONTEXT_CREATED);
    if (standalone) {
        assert((host.apps == std::vector<std::string>{"podcast"}));
        assert(host.paths.empty() && secondary.paths.empty() && host.volumeTitle.empty() &&
               host.drawerItems == 0 && !host.looks && !host.torques && !host.saved);
    }
    if (rssReady || rssFailed) {
        event(SC_MINI_APP_CREATE_BASE + 1);
        unsigned ticks = 0;
        while ((secondary.body.empty() || secondary.http) && ticks < 25000) {
            ++ticks;
            tick();
        }
        assert(!secondary.http && ticks < 25000);
        finishFrame();

        if (rssReady) {
            assert(secondary.cursor == secondary.body.size());
            assert(host.images.size() == 1 && host.images.front().size() == 2047);
            tap(160, 65);
            finishFrame();
            assert(std::any_of(host.widgets.begin(), host.widgets.end(), [](const sc_widget& w) {
                return std::strstr(w.text, "Long URL episode") != nullptr;
            }));
            tap(160, 85);
            while (host.images.size() == 1 && ++ticks < 25000)
                tick();
            assert(host.images.size() == 2 &&
                   host.images.back() == "http://127.0.0.1:" + std::to_string(host.port) + "/fallback.jpg");
        } else {
            assert(host.images.empty());
            assert(std::any_of(host.widgets.begin(), host.widgets.end(), [](const sc_widget& w) {
                return sc_widget_is_button(w.kind) && w.bounds.x == 260 && w.bounds.y == 34;
            }));
        }
        assert(!host.leased && !host.looks && !host.torques);
        event(SC_CLOSE);
        return 0;
    }
    if (art) {
        const auto origin = "http://127.0.0.1:" + std::to_string(host.port);
        event(SC_MINI_APP_CREATE_BASE + 1);
        while (!host.image)
            tick();
        assert(host.images.back() == origin + "/first.jpg");
        host.imageState = SC_ARTWORK_FAILED;
        while (host.images.size() < 2)
            tick();
        assert(host.images.back() == origin + "/cover.jpg" && host.cancelled == 1);
        tap(110, 55);
        tap(40, 85);
        while (host.images.size() < 3)
            tick();
        assert(host.images.back() == origin + "/second.jpg" && host.cancelled == 2 && !host.attached);
        host.imageState = SC_ARTWORK_READY;
        tick();
        finishFrame();
        assert(host.attached == host.image);
        event(SC_CLOSE);
        assert(!host.image && host.cancelled == 3);
        return 0;
    }
    if (suite) {
        assert((host.apps == std::vector<std::string>{"podcast", "web-radio"}));
        assert(host.paths.empty() && secondary.paths.empty() && !host.leased && !host.torques && !host.saved);
        assert(host.volumeTitle == (japanese ? "音量: 35%" : "Volume: 35%"));
        event(SC_MINI_APP_CREATE_BASE + 2);
        capture("radio");
        tap(40, 30);
        capture("stations");
        tap(260, 175);
        tap(140, 175);
        tap(40, 76);
        assert(host.paths.empty());
        tap(40, 175);
        while (!host.samples)
            tick();
        assert(host.paths.back() == "/dronezone-128-mp3");
        host.selection.action_id = 1;
        strcpy(host.selection.value, "1");
        event(SC_DRAWER_SELECTION_BASE + 1);
        assert(host.volume == "1" && host.volumeTitle == (japanese ? "音量: 100%" : "Volume: 100%") &&
               host.paths.size() == 1 && host.leased);
        event(SC_DRAWER_ACTION_BASE + 2);
        assert(host.torque && host.looks == 1);
        host.clockUs = 4999999;
        tick();
        assert(host.looks == 1);
        host.clockUs = 5000000;
        tick();
        assert(host.looks == 2);
        event(SC_DRAWER_ACTION_BASE + 2);
        assert(!host.torque);
        event(SC_MINI_APP_DISPOSE_BASE + 2);
        event(SC_MINI_APP_CREATE_BASE + 1);
        do {
            tick();
        } while (secondary.http || secondary.paths.size() < 2);
        assert((secondary.paths == std::vector<std::string>{"/shows/current", "/feed.xml"}));
        assert(host.leased && host.paths.size() == 1);
        capture("podcast");
        tap(100, 55);
        capture("episodes");
        tap(260, 175);
        tap(140, 175);
        tap(100, 40);
        tap(40, 175);
        while (host.paths.size() == 1 || !host.leased)
            tick();
        assert(host.paths.back() == "/episode1.mp3");
        event(SC_MINI_APP_DISPOSE_BASE + 1);
        event(SC_MINI_APP_CREATE_BASE + 2);
        tap(40, 175);
        while (host.paths.size() == 2 || !host.leased)
            tick();
        assert(host.paths.back() == "/dronezone-128-mp3");
        tap(240, 175);
        assert(!host.leased && !host.http);
    } else if (std::string(argv[3]) == "podcast") {
        event(SC_MINI_APP_CREATE_BASE+1);
        while(host.timer) tick();
        assert(secondary.paths.size()==1 && secondary.paths.back()=="/feed.xml");
        capture("podcast");
        tap(110,55);
        capture("episodes");
        tap(260,175);
        tap(45,85);
        tap(45,175);
        while(!host.samples) tick();
        assert(host.paths.back()=="/episode5.mp3");
        tap(45,175);assert(!host.leased && !host.http);
        tap(45,175);while(!host.leased) tick();
        event(SC_MINI_APP_DISPOSE_BASE+1);
        auto first=host.samples;while(host.samples==first) tick();
        event(SC_MINI_APP_CREATE_BASE+1);
        tap(245,175);assert(!host.leased && !host.http && secondary.paths.size()==1);
        tap(45,175);
        host.gaps = 0;
        const auto startSamples = host.samples;
        while (host.timer)
            tick();
        assert(!host.leased && !host.http);
        assert(host.releasedSamples == host.samples - startSamples && host.releasedSamples >= 3 * 44100);
        fprintf(stderr, "finite 128 kbps playback gaps=%u; drained %u samples\n", host.releaseGaps,
                host.releasedSamples);
        assert(host.releaseGaps == 0);
        tap(45, 175);
        while (host.sessionSamples < 46080 || !host.leased)
            tick();
        tap(45, 175);
        assert(!host.leased);
        const auto beforeResume = host.samples;
        host.gaps = 0;
        tap(45, 175);
        while (host.timer)
            tick();
        assert(host.samples > beforeResume && host.releaseGaps == 0);
    } else {
        assert(host.options.size() == 9 && !strcmp(host.options[0].value, "off"));
        auto select = [&](unsigned i) {
            host.selection.action_id = 1;
            static_assert(sizeof(host.selection.value) == sizeof(host.options[i].value));
            memcpy(host.selection.value, host.options[i].value, sizeof(host.selection.value));
            event(SC_DRAWER_SELECTION_BASE + 1);
        };
        while (host.samples < 90000)
            tick();
        assert(host.paths.back()=="/groovesalad-128-mp3");
        fprintf(stderr, "128 kbps paced playback gaps=%u\n", host.gaps);
        assert(host.gaps == 0);
        select(2);
        auto first=host.samples;while(host.samples==first) tick();
        assert(host.paths.back()=="/dronezone-128-mp3");
        select(0);
        assert(!host.leased && !host.http);
        host.otherOwner = true;
        select(2);
        tick();
        assert(host.denied == 1 && !host.leased && !host.http);
        host.otherOwner = false;
        host.shortResponse = true;
        first = host.samples;
        select(2);
        do {
            tick();
        } while (host.http || host.samples == first);
        assert(!host.leased && host.played == 1152);
        assert(host.timer);
        tick();
        assert(host.http && host.leased);
        select(0);
        assert(!host.http && !host.leased);
    }
    event(SC_CLOSE);
}

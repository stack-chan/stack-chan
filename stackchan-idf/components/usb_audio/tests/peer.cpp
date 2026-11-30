#include "stackchan/usb_audio_wire.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

struct Audio final : stackchan::usb::Audio {
    bool acquired{}, recording{};
    unsigned writes{}, samples{}, aborts{}, drains{};
    bool begin(bool mic) override {
        assert(!acquired);
        acquired = true;
        recording = mic;
        return true;
    }
    bool read(int16_t *pcm, unsigned n) override {
        assert(acquired && recording);
        for (unsigned i = 0; i < n; ++i)
            pcm[i] = int16_t(i * 23 - 3000);
        return true;
    }
    bool write(const int16_t *pcm, unsigned n, unsigned rate) override {
        assert(acquired && !recording && (rate == 8000 || rate == 16000 || rate == 24000) && n > 0);
        assert(std::any_of(pcm, pcm + n, [](int16_t v) { return v != 0; }));
        ++writes;
        samples += n;
        return true;
    }
    bool finish(bool abort) override {
        assert(acquired);
        acquired = false;
        if (abort)
            ++aborts;
        else
            ++drains;
        return true;
    }
};
struct Events final : stackchan::usb::EventPort {
    stackchan::usb::Dock* dock{};
    bool ready{};
    void connection(bool connected, bool supportsEvents) override { ready = connected && supportsEvents; }
    void receive(uint16_t id, uint32_t seq, uint16_t flags, const uint8_t* bytes, unsigned count) override {
        assert(ready && dock->sendEventChunk(id, seq, flags, bytes, count));
        assert(!dock->sendEventChunk(id, seq, flags, bytes, count));
    }
};
struct Captions final : stackchan::usb::CaptionPort {
    std::string current;
    unsigned count{};
    void showCaption(const std::string& text) override {
        current = text;
        ++count;
    }
    void clearCaption() override { current.clear(); }
};
int main(int argc, char** argv) {
    Audio audio;
    const bool withEvents = argc == 2 && std::string(argv[1]) == "events";
    Events events;
    Captions captions;
    stackchan::usb::Dock dock(audio, withEvents ? &events : nullptr, withEvents ? nullptr : &captions);
    events.dock = &dock;
    std::string line;
    for (; std::getline(std::cin, line);) {
        std::vector<uint8_t> out;
        auto drain = [&] {
            while (dock.pending()) {
                auto n = std::min(7u, dock.pending());
                out.insert(out.end(), dock.output(), dock.output() + n);
                dock.consume(n);
            }
        };
        if (line == "exit") {
            assert(!audio.acquired &&
                   (withEvents || (audio.samples >= 800 && audio.drains >= 3 && audio.aborts >= 1)));
            return 0;
        }
        if (line == "caption") {
            out.assign(captions.current.begin(), captions.current.end());
        } else if (line == "caption-count") {
            out.push_back(static_cast<uint8_t>(captions.count));
        } else if (line == "capture") {
            dock.pump(true);
            drain();
        } else {
            for (size_t pos = 0; pos < line.size();) {
                uint8_t part[11];
                unsigned n = 0;
                for (; n < 11 && pos < line.size(); ++n, pos += 2)
                    part[n] = std::stoi(line.substr(pos, 2), nullptr, 16);
                assert(dock.accept(part, n) == n);
                dock.pump(false);
                drain();
            }
            for (unsigned n = 0; n < 4; ++n) {
                dock.pump(false);
                drain();
            }
        }
        for (auto b : out)
            std::cout << std::hex << std::setfill('0') << std::setw(2) << unsigned(b);
        std::cout << std::endl;
    }
}

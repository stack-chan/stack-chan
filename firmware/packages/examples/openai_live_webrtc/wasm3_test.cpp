#include "stackchan/balloon_abi.h"
#include "stackchan/drawer_abi.h"
#include "stackchan/live_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/wakeword_abi.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
namespace {
struct Host {
    bool available = true, motion = true, acquired = false;
    float mouth{};
    unsigned toggles{}, opens{}, closes{}, mutes{};
    bool configured{}, listening{}, detector{}, matched{}, failRelease{};
    sc_live_status state{};
    std::string balloon;
    static int32_t dispatch(void* self, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(self);
        switch (op) {
        case SC_LIVE_CONFIGURED:
        case SC_NETWORK: {
            const uint32_t value = op == SC_NETWORK ? 0 : uint32_t(h.configured);
            assert(size == sizeof(value));
            memcpy(data, &value, size);
            break;
        }
        case SC_AUDIO_ACQUIRE:
            assert(!h.listening && !h.acquired);
            h.listening = true;
            break;
        case SC_AUDIO_INPUT:
            assert(h.listening);
            break;
        case SC_AUDIO_RELEASE:
            assert(h.listening && !h.detector);
            if (h.failRelease)
                return SC_IO;
            h.listening = false;
            break;
        case SC_WAKE_START:
            assert(h.listening && !h.detector);
            h.detector = true;
            return 512;
        case SC_WAKE_CLOSE:
            assert(h.detector);
            h.detector = false;
            break;
        case SC_AUDIO_READ:
            assert(h.listening && h.detector && size == 644);
            memset(data + 4, 101, size - 4);
            break;
        case SC_WAKE_DETECT:
            assert(h.listening && h.detector && size == 640 && *data == 101);
            return h.matched;
        case SC_LIVE_STATUS:
            if (!h.available)
                return SC_UNAVAILABLE;
            assert(size == sizeof(h.state));
            memcpy(data, &h.state, size);
            break;
        case SC_LIVE_OPEN: {
            assert(!h.listening && !h.detector);
            sc_live_options o{};
            assert(sizeof(o) == size);
            memcpy(&o, data, size);
            assert(!strcmp(o.model, "gpt-live-1.2") && !strcmp(o.backend_model, "gpt-6-luna") &&
                   !strcmp(o.voice, "harema") && o.volume_percent == 10);
            ++h.opens;
            h.acquired = true;
            h.state.state = SC_LIVE_CONNECTING;
            break;
        }
        case SC_LIVE_CLOSE:
            ++h.closes;
            h.acquired = false;
            h.state.state = SC_LIVE_CLOSING;
            break;
        case SC_LIVE_MUTE:
            ++h.mutes;
            h.state.pending_mute = 1;
            break;
        case SC_MOUTH:
            memcpy(&h.mouth, data, sizeof(h.mouth));
            break;
        case SC_FACE_MOTION:
            h.motion = bool(*data);
            break;
        case SC_DRAWER_ITEM_ADD: {
            const auto* item = reinterpret_cast<const sc_drawer_item*>(data);
            assert(item->kind == SC_DRAWER_TOGGLE);
            ++h.toggles;
            break;
        }
        case SC_DRAWER_REMOVE:
            --h.toggles;
            break;
        case SC_BALLOON_SHOW:
            h.balloon.assign(reinterpret_cast<const char*>(data) + sizeof(sc_balloon_header),
                             size - sizeof(sc_balloon_header));
            break;
        case SC_DRAWER_STATE:
        case SC_SCHEDULE:
            break;
        default:
            return SC_INVALID;
        }
        return SC_OK;
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> binary{std::istreambuf_iterator<char>(input), {}};
    Host h;
    stackchan::mod_loader::Module guest;
    assert(binary.size() > 20 && guest.open(binary.data() + 20, binary.size() - 20, Host::dispatch, &h));
    auto event = [&](unsigned e) { assert(guest.event(e)); };
    h.available = false;
    event(SC_CONTEXT_CREATED);
    assert(h.balloon == "OpenAI WebRTC 対応ホストが必要です" && !h.toggles);
    h.available = true;
    event(SC_CONTEXT_CREATED);
    assert(h.toggles == 2 && !h.acquired);
    event(SC_DRAWER_ACTION_BASE + 1);
    assert(h.balloon == "OpenAI に接続中");
    event(SC_TIMER);
    assert(h.opens == 1 && h.acquired && !h.motion && h.balloon == "OpenAI に接続中");
    event(SC_DRAWER_ACTION_BASE + 1);
    event(SC_TIMER);
    assert(h.closes == 1 && h.balloon == "会話を終了中");
    h.state.state = SC_LIVE_FAILED;
    event(SC_TIMER);
    assert(h.motion && h.balloon == "会話エラー。もう一度開始してください");
    event(SC_DRAWER_ACTION_BASE + 1);
    h.state = {SC_LIVE_CONNECTED, 1200, 0, 0};
    event(SC_TIMER);
    assert(!h.motion && h.opens == 2 && h.mouth > .59f && h.mouth < .61f && h.balloon == "OpenAI 会話中");
    event(SC_DRAWER_ACTION_BASE + 2);
    event(SC_DRAWER_ACTION_BASE + 2);
    assert(h.mutes == 1);
    event(SC_CLOSE);
    assert(!h.acquired && !h.toggles && h.closes == 2 && h.motion && h.mouth == 0);
    h.state = {};
    h.configured = true;
    event(SC_CONTEXT_CREATED);
    assert(h.toggles == 3 && !h.listening);
    event(SC_DRAWER_ACTION_BASE + 3);
    event(SC_TIMER);
    event(SC_TIMER);
    assert(h.listening && h.detector && h.opens == 2);
    event(SC_DRAWER_ACTION_BASE + 2);
    assert(!h.listening && !h.detector && h.opens == 2);
    event(SC_DRAWER_ACTION_BASE + 3);
    event(SC_TIMER);
    h.matched = true;
    event(SC_TIMER);
    assert(!h.listening && !h.detector && h.opens == 3 && h.acquired);
    h.state.state = SC_LIVE_CONNECTED;
    event(SC_TIMER);
    assert(h.balloon == "話しかけてください");
    h.state = {};
    h.acquired = false;
    event(SC_TIMER);
    assert(h.listening);
    h.failRelease = true;
    event(SC_TIMER);
    event(SC_DRAWER_ACTION_BASE + 1);
    assert(h.opens == 3 && !h.detector && h.listening && h.balloon == "音声の解放を確認できません");
    h.failRelease = false;
    event(SC_CLOSE);
    assert(!h.listening && !h.detector && !h.toggles);
    assert(h.closes == 2);
    // A connected worker from another owner cannot be muted or closed here.
    h.state = {SC_LIVE_CONNECTED, 0, 0, 0};
    event(SC_CONTEXT_CREATED);
    event(SC_DRAWER_ACTION_BASE + 2);
    event(SC_DRAWER_ACTION_BASE + 1);
    event(SC_CLOSE);
    assert(h.mutes == 1 && h.closes == 2);
}

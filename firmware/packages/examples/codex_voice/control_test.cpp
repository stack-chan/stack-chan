#include "../../../core/conversation/approval_text.hpp"
#include "../../../runtime/remote_conversation.hpp"
#include "stackchan/balloon_abi.h"
#include "stackchan/drawer_abi.h"
#include "stackchan/input_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/remote_session_abi.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>

using namespace stackchan;
struct Silent final : usb::Audio {
    bool begin(bool) override { return false; }
    bool read(int16_t*, unsigned) override { return false; }
    bool write(const int16_t*, unsigned, unsigned) override { return false; }
    bool finish(bool) override { return true; }
};
struct Host {
    Silent audio;
    struct Captions final : usb::CaptionPort {
        void showCaption(const std::string&) override {}
        void clearCaption() override {}
    } captions;
    usb::RemoteControl control{12345};
    usb::Dock dock{audio, &control, &captions};
    uint64_t now{};
    bool toggle{}, mounted{}, listening{};
    sc_status activation{SC_BUSY}, requestError{SC_OK};
    std::string balloon;
    int swipe{-1};
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t n) {
        auto& h = *static_cast<Host*>(self);
        switch (op) {
        case SC_REMOTE_ACTIVATE:
            return h.activation;
        case SC_REMOTE_DEACTIVATE:
            h.control.request(conversation::Operation::stop, h.now);
            return SC_OK;
        case SC_REMOTE_START:
        case SC_REMOTE_STOP:
        case SC_REMOTE_STATUS: {
            if (op != SC_REMOTE_STATUS && h.requestError != SC_OK)
                return h.requestError;
            if (op != SC_REMOTE_STATUS)
                h.control.request(op == SC_REMOTE_START ? conversation::Operation::start
                                                        : conversation::Operation::stop,
                                  h.now);
            assert(n == sizeof(sc_remote_status));
            auto* view = reinterpret_cast<sc_remote_status*>(data);
            view->state = static_cast<unsigned>(h.control.session().state());
            return SC_OK;
        }
        case SC_USB_DOCK_POLL:
            h.control.pump(h.dock, h.now);
            h.dock.pump(false);
            return SC_OK;
        case SC_DRAWER_ITEM_ADD: {
            const auto& item = *reinterpret_cast<sc_drawer_item*>(data);
            assert(item.kind == SC_DRAWER_TOGGLE && std::string_view(item.button.label) == "Codex会話");
            h.mounted = true;
            return SC_OK;
        }
        case SC_DRAWER_REMOVE:
            h.mounted = false;
            return SC_OK;
        case SC_DRAWER_STATE:
            h.toggle = reinterpret_cast<sc_drawer_toggle*>(data)->active;
            return SC_OK;
        case SC_INPUT_CAPS:
            *reinterpret_cast<sc_input_caps*>(data) = {SC_TOUCH_PANEL, 0};
            return SC_OK;
        case SC_INPUT_LISTEN:
            h.listening = reinterpret_cast<sc_input_command*>(data)->enabled;
            return SC_OK;
        case SC_INPUT_NEXT: {
            auto* e = reinterpret_cast<sc_input_event*>(data);
            *e = {};
            if (h.swipe >= 0) {
                e->kind = SC_TOUCH_PANEL;
                e->code = h.swipe;
                h.swipe = -1;
            }
            return SC_OK;
        }
        case SC_BALLOON_SHOW:
            assert(n >= sizeof(sc_balloon_header));
            h.balloon.assign(reinterpret_cast<char*>(data) + sizeof(sc_balloon_header),
                             n - sizeof(sc_balloon_header));
            return SC_OK;
        case SC_BALLOON_HIDE:
            h.balloon.clear();
            return SC_OK;
        case SC_SCHEDULE:
            return SC_OK;
        default:
            return SC_UNAVAILABLE;
        }
    }
    void input(uint8_t type, uint16_t flags, uint16_t id, uint32_t sequence, std::string_view payload) {
        uint8_t frame[usb::Dock::maxPayload + 24]{0x43, 0x53, 2, type};
        auto put = [&](unsigned pos, uint32_t value, unsigned count) {
            for (unsigned i = 0; i < count; ++i)
                frame[pos + i] = uint8_t(value >> (i * 8));
        };
        assert(payload.size() <= usb::Dock::maxPayload);
        put(4, flags, 2);
        put(6, id, 2);
        put(8, sequence, 4);
        put(16, payload.size(), 4);
        std::memcpy(frame + 20, payload.data(), payload.size());
        put(20 + payload.size(), usb::crc(frame, 20 + payload.size()), 4);
        assert(dock.accept(frame, 24 + payload.size()) == 24 + payload.size());
        dock.pump(false);
    }
    std::string take() {
        assert(dock.pending() >= 24);
        std::string msg(reinterpret_cast<const char*>(dock.output() + 20), dock.pending() - 24);
        dock.consume(dock.pending());
        return msg;
    }
};
void approvalEvents() {
    Host h;
    h.input(0, 1, 0, 0, std::string_view("\0\x10\0\0\x3f\x06\0\0", 8));
    h.take();
    auto& queue = h.control.approvals();
    auto request = [&](std::string id) {
        std::string packet = R"({"schema":"stackchan.event.v1","type":"approval.request","requestId":)";
        json::quote(packet, id);
        packet += R"(,"kind":"fileChange","title":"変更","summary":"a","detail":"b","truncated":false})";
        h.input(6, 3, 1, 0, packet);
    };
    request("a");
    request("b");
    auto first = queue.revision();
    assert(queue.active()->request.title == "変更" && queue.active()->request.fileChange);
    assert(!queue.decide(first, conversation::ApprovalDecision::approve));
    h.control.pump(h.dock, 2);
    assert(!h.dock.pending());
    queue.displayed(first);
    h.control.pump(h.dock, 3);
    assert(h.take() == R"({"schema":"stackchan.event.v1","type":"approval.presented","requestId":"a"})");
    assert(queue.decide(first, conversation::ApprovalDecision::decline));
    h.control.pump(h.dock, 4);
    auto decline = h.take();
    assert(
        decline ==
        R"({"schema":"stackchan.event.v1","type":"approval.response","requestId":"a","decision":"decline"})");
    h.control.pump(h.dock, 2003);
    assert(!h.dock.pending());
    h.control.pump(h.dock, 2004);
    assert(h.take() == decline);
    h.input(6, 3, 2, 0, R"({"schema":"stackchan.event.v1","type":"approval.suspended","requestId":"a"})");
    h.control.pump(h.dock, 5000);
    assert(!h.dock.pending() && queue.active()->suspended);
    request("a");
    queue.displayed(queue.revision());
    h.control.pump(h.dock, 5001);
    assert(h.take() == decline);
    h.input(6, 3, 3, 0, R"({"schema":"stackchan.event.v1","type":"approval.resolved","requestId":"a"})");
    auto second = queue.revision();
    assert(queue.active()->request.id == "b" && second != first);
    queue.displayed(second);
    assert(!queue.decide(first, conversation::ApprovalDecision::approve));
    assert(queue.decide(second, conversation::ApprovalDecision::approve));
    h.control.pump(h.dock, 5002);
    assert(
        h.take() ==
        R"({"schema":"stackchan.event.v1","type":"approval.response","requestId":"b","decision":"approve"})");
    queue.request({"b", "changed", "new command", "new detail", false, false});
    queue.displayed(queue.revision());
    assert(queue.active()->decision == conversation::ApprovalDecision::undecided);
    assert(!queue.decide(second, conversation::ApprovalDecision::approve));
    queue.resolve("b");
    const std::string longId = std::string(700, 'x') + "\"";
    request(longId);
    queue.displayed(queue.revision());
    h.control.pump(h.dock, 5010);
    auto firstChunk = h.take();
    assert(firstChunk.size() == usb::Dock::micBytes);
    h.control.pump(h.dock, 5011);
    auto complete = firstChunk + h.take();
    std::string decoded;
    auto id = JsonView::parse(complete.data(), complete.size()).field("requestId");
    assert(id.valid() && json::decode({id.data(), id.size()}, decoded) && decoded == longId);
    h.control.closeApprovals();
    request("late");
    assert(queue.active() == nullptr);
}
void mediaStatusEvents() {
    using conversation::RemoteState;
    Host h;
    h.input(0, 1, 0, 0, std::string_view("\0\x10\0\0\x3f\x06\0\0", 8));
    h.take();
    h.control.request(conversation::Operation::start, 2);
    constexpr RemoteState expected[]{RemoteState::standby, RemoteState::recognizing, RemoteState::speaking,
                                     RemoteState::listening, RemoteState::connecting, RemoteState::blocked};
    for (char state : {1, 2, 3, 4, 5, 0}) {
        h.input(0, 48, 0, 0, std::string_view(&state, 1));
        assert(h.control.session().state() == expected[unsigned(state)] && h.control.session().pending());
        assert(int(h.dock.displayStatus()) == state && !h.dock.pending());
    }
    h.input(0, 48, 1, 0, "\x04");
    assert(h.take() == std::string("\x01\0\0\0", 4));
    h.input(0, 48, 0, 0, "\x06");
    assert(h.take() == std::string("\x01\0\0\0", 4));
    h.input(0, 48, 0, 0, "\x03");
    h.dock.reset();
    assert(h.control.session().state() == RemoteState::standby);
}
int main(int argc, char** argv) {
    mediaStatusEvents();
    using conversation::approvalPage;
    using conversation::approvalTitle;
    assert(approvalTitle("　 変更\t\n  内容　") == "変更 内容");
    const std::string prefix(29, 'a');
    assert(approvalTitle(prefix + "🙂　") == prefix + "🙂");
    assert(approvalTitle(prefix + "🙂b") == prefix + "…");
    std::string full;
    for (unsigned i = 0; i < 36 * 8; ++i)
        full += "あ";
    assert(approvalPage(full, false, 0).count == 1);
    assert(approvalPage(full + "🙂", false, 1).text == "🙂");
    assert(approvalPage("a\r\nb\rc\td", false, 0).text == "a\nb\nc  d");
    assert(approvalPage("末尾\r", true, 0, "\n\n（末尾は省略されています）").text ==
           "末尾\n\n（末尾は省略されています）");
    assert(approvalPage("末尾\r", true, 0).text == "末尾");
    assert(approvalPage("\n\n\n\n\n\n\n\n", false, 0).count == 2);
    approvalEvents();
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    Host h;
    mod_loader::Module guest;
    assert(bytes.size() > 20 && guest.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
    assert(guest.event(SC_CONTEXT_CREATED) && h.mounted && h.listening);
    assert(guest.event(SC_DRAWER_ACTION_BASE + 1) && !h.toggle);
    assert(h.balloon == "Codex有効化失敗\nUSB ポートを使用中");
    h.activation = SC_OK;
    h.requestError = SC_IO;
    assert(guest.event(SC_DRAWER_ACTION_BASE + 1) && !h.toggle);
    assert(h.balloon == "Codex開始失敗\nUSB 通信エラー");
    h.requestError = SC_OK;
    assert(guest.event(SC_DRAWER_ACTION_BASE + 1) && h.toggle);
    assert(h.balloon.empty());
    h.input(0, 1, 0, 0, std::string_view("\0\x10\0\0\x3f\x06\0\0", 8));
    auto hello = h.take();
    assert(hello.size() == 8 && uint8_t(hello[4]) == 0x7f && uint8_t(hello[5]) == 0xf);
    auto tick = [&] { assert(guest.event(SC_TIMER)); };
    tick();
    auto start = h.take();
    assert(start.find("conversation.start") != std::string::npos);
    h.now = 2000;
    tick();
    assert(h.take() == start);
    const std::string result =
        R"({"schema":"stackchan.event.v1","type":"conversation.result","requestId":"conversation-00003039-1","success":true,"state":"listening"})";
    h.input(6, 1, 17, 0, result.substr(0, 44));
    h.input(6, 3, 22, 0, R"({"schema":"stackchan.event.v1","type":"task.status","state":"running"})");
    assert(!h.control.taskRunning());
    const std::string running =
        R"({"schema":"stackchan.event.v1","type":"task.status","requestId":"task-1","state":"running"})";
    h.input(6, 1, 23, 0, running.substr(0, 32));
    assert(!h.control.taskRunning());
    h.input(6, 2, 23, 1, running.substr(32));
    assert(h.control.taskRunning());
    h.input(6, 3, 24, 0,
            R"({"schema":"stackchan.event.v1","type":"task.status","requestId":"task-1","state":"unknown"})");
    assert(h.control.taskRunning());
    h.input(6, 2, 17, 1, result.substr(44));
    tick();
    assert(h.control.session().state() == conversation::RemoteState::listening && h.toggle);
    h.requestError = SC_IO;
    assert(guest.event(SC_DRAWER_ACTION_BASE + 1) && h.toggle);
    assert(h.balloon == "Codex停止失敗\nUSB 通信エラー");
    h.requestError = SC_OK;
    h.swipe = SC_BACKWARD_SWIPE;
    assert(guest.event(SC_INPUT_CHANGED));
    tick();
    auto stop = h.take();
    assert(!h.toggle && stop.find("backwardSwipe") != std::string::npos);
    h.input(6, 3, 18, 0, result);
    assert(h.control.session().state() == conversation::RemoteState::standby);
    h.now = 12000;
    tick();
    assert(h.control.session().state() == conversation::RemoteState::blocked && !h.dock.pending());
    assert(guest.event(SC_CLOSE) && !h.mounted && !h.listening);
    h.control.pump(h.dock, h.now);
    const auto finalStop = h.take();
    assert(finalStop.find("conversation.stop") != std::string::npos);
    h.control.pump(h.dock, h.now + 2000);
    assert(h.take() == finalStop);
    h.input(6, 3, 25, 0,
            R"({"schema":"stackchan.event.v1","type":"task.status","requestId":"task-1","state":"idle"})");
    assert(!h.control.taskRunning());
    h.input(6, 3, 26, 0, running);
    h.dock.reset();
    assert(!h.control.taskRunning());
}

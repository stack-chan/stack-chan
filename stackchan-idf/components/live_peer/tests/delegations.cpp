#include "stackchan/live_delegations.hpp"
#include <cassert>
#include <vector>

int main() {
    using namespace stackchan::live;
    Delegations session;
    std::vector<std::pair<std::string, std::string>> sent;
    auto deliver = [&](const auto& id, auto message) { sent.emplace_back(id, message); };
    assert(!session.fragment(false, 7, 5, "invalid"));
    assert(!session.fragment(false, 0, 1, std::string(30000, char(0x80))));
    assert(session.fragment(false, 0, 1, "first"));
    assert(session.fragment(true, 1, 2, "reply"));
    assert(session.fragment(false, 2, 3, "later"));
    for (auto id : {"a", "b", "c", "d", "e", "b", "e"})
        session.request(id, 2, 100, deliver);
    assert(sent.size() == 1 && sent.front().second.find("device_busy") != std::string::npos);
    sc_live_delegation_input in{};
    session.take(&in);
    assert(in.job && in.count == 2 && in.bytes == 10);
    assert(in.fragments[1].assistant && in.fragments[1].serial == 2);
    assert(std::string(in.text, in.bytes) == "firstreply");
    std::string reply(119, 'a');
    reply += "🎵一";
    assert(session.submit(in.job, reply));
    session.dispatch(101, deliver);
    assert(sent.size() == 3 && sent[1].second == reply.substr(0, 123) && sent[2].second == "一");
    session.take(&in);
    auto running = in.job;
    session.dispatch(30000100, deliver);
    assert(sent.size() == 6 && sent[3].second.find("deadline_exceeded") != std::string::npos);
    session.request("b", 3, 30000101, deliver);
    session.take(&in);
    assert(!in.job && session.submit(running, "late"));
    session.dispatch(31000000, deliver);
    assert(sent.size() == 6);
    std::string longText(8193, 'x');
    session.fragment(false, 3, 4, longText);
    session.request("new", 4, 32000000, deliver);
    session.take(&in);
    assert(in.job && in.count == 1 && in.bytes == 8192);
    assert(session.submit(in.job, ""));
    session.dispatch(32000001, deliver);
    assert(sent.back().second.find("provider_failed") != std::string::npos);
    for (uint32_t format : {SC_LIVE_RESPONSES_INPUT, SC_LIVE_CHAT_MESSAGES}) {
        Delegations full;
        std::string expected;
        for (unsigned i = 0; i < 128; ++i) {
            assert(full.fragment(i % 2, i, i + 1, std::string(64, '\1')));
            if (i)
                expected += ',';
            if (format == SC_LIVE_CHAT_MESSAGES && i % 2)
                expected += R"({"role":"assistant","content":")";
            else if (format == SC_LIVE_CHAT_MESSAGES)
                expected += R"({"role":"user","content":[{"type":"text","text":")";
            else if (i % 2)
                expected += R"({"type":"message","role":"assistant","id":"fragment_)" +
                            std::to_string(i + 1) + R"(","content":[{"type":"output_text","text":")";
            else
                expected += R"({"type":"message","role":"user","content":[{"type":"input_text","text":")";
            for (unsigned j = 0; j < 64; ++j)
                expected += "\\u0001";
            expected += format == SC_LIVE_CHAT_MESSAGES && i % 2 ? "\"}" : "\"}]}";
        }
        full.request("bounded", 128, 1, deliver);
        sc_live_delegation_context data{};
        assert(!full.context(&data, 3));
        assert(full.context(&data, format) && data.job && data.format == format);
        assert(std::string_view(data.json, data.bytes) == expected);
        assert(full.context(&data, format) && !data.job);
    }
}

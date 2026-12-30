#include "stackchan/live.hpp"
#include "stackchan/live_channels.hpp"
#include "stackchan/opus.hpp"
#include "stackchan/opus_host.hpp"
#include "stackchan/live_exchange.hpp"
#include <cassert>
#include <cstring>
#include <string_view>

using namespace stackchan;

static live::Exchange exchangeForCall(true);
struct Codec {
    int openXiaozhi(unsigned rate, unsigned ms) { return rate != 24000 || ms != 20; }
    int encodeXiaozhi(const int16_t (&pcm)[960], uint8_t* packet, unsigned cap, unsigned& n) {
        assert(cap == 1275 && pcm[959] == 42);
        packet[0] = 3;
        n = 1;
        return 0;
    }
    int decode(const uint8_t* packet, unsigned length, int16_t* pcm, unsigned cap, unsigned& n) {
        assert(cap == 2880 && length == 1 && packet[0] == 3);
        pcm[479] = 42;
        n = 480;
        return 0;
    }
    void close() {}
};
static live::ModOpus<Codec> codec;
static unsigned closes;
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op >= SC_OPUS_OPEN && op <= SC_OPUS_CLOSE)
        return codec.request(op, static_cast<uint8_t*>(data), size);
    if (op == SC_LIVE_OPEN_PEER)
        return SC_OK;
    if (op == SC_LIVE_CLOSE) {
        ++closes;
        return SC_OK;
    }
    return exchangeForCall.request(op, data, size);
}

struct Adapter {
    int creates{}, polls{}, hangups{};
    bool createSession(StackchanContext&, Text sdp) {
        ++creates;
        return std::string_view(sdp.data, sdp.size) == "v=0 offer";
    }
    int poll(StackchanContext&, sc_live_answer& answer) {
        if (++polls == 1)
            return 0;
        strcpy(answer.sdp, "v=0 answer");
        strcpy(answer.session_id, "session-1");
        return 1;
    }
    bool hangup(StackchanContext&, Text id) {
        ++hangups;
        return std::string_view(id.data, id.size) == "session-1";
    }
};

static void channelRouting() {
    live::DataChannels legacy(live::ChannelLabel::openai);
    legacy.opened("events", 0);
    assert(!legacy.ready());
    legacy.opened("oai-events", 0);
    assert(legacy.receive(0, false) && !legacy.receive(0, true));
    legacy.opened("oai-events", 4);
    assert(legacy.stream() == 4 && !legacy.receive(0, false));

    live::DataChannels channels(live::ChannelLabel::events);
    assert(std::string_view(channels.label()) == "events");
    channels.opened("oai-events", 1);
    assert(!channels.ready());
    channels.opened("events", 0);
    channels.opened("events", 0);
    channels.opened("events", 2);
    assert(channels.ready() && channels.stream() == 0);
    assert(!channels.receive(3, false));
    assert(channels.receive(2, true) && channels.stream() == 2);
    assert(!channels.receive(0, false) && !channels.closed(0));
    assert(channels.receive(2, false));
    assert(channels.closed(2) && !channels.ready());
    channels.opened("events", 0);
    assert(!channels.ready());
    channels.reset();
    channels.opened("events", 2);
    channels.opened("events", 0);
    assert(!channels.closed(2) && channels.stream() == 0 && channels.receive(0, false));
}

int main() {
    channelRouting();
    sc_opus_encode capture{};
    sc_opus_decode playback{};
    assert(opus::encode(capture).error() == SC_UNAVAILABLE);
    assert(opus::open(0, 20).isErr());
    assert(opus::open(24000, 20).isOk());
    assert(opus::open(24000, 20).error() == SC_BUSY);
    capture.pcm[959] = 42;
    assert(opus::encode(capture).value() == 1);
    playback.length = 1276;
    assert(opus::decode(playback).error() == SC_INVALID);
    playback.length = 1;
    playback.packet[0] = capture.packet[0];
    assert(opus::decode(playback).value() == 480 && playback.pcm[479] == 42);
    codec.close();
    assert(opus::decode(playback).error() == SC_UNAVAILABLE);
    assert(opus::open(24000, 20).isOk());
    assert(opus::close().isOk() && opus::close().isOk());
    StackchanContext ctx{};
    Adapter adapter;
    live::PeerSession<Adapter> session;
    sc_live_peer_options options{};
    options.raw_channel = 1;
    assert(session.open(options, adapter).isOk());
    struct OtherAdapter : Adapter {
        bool hangup(StackchanContext&, Text id) { return !id.size; }
    };
    OtherAdapter other;
    live::PeerSession<OtherAdapter> next;
    assert(next.open(options, other).error() == SC_BUSY);
    assert(session.open(options, adapter).error() == SC_BUSY);
    assert(session.poll(ctx).isOk() && adapter.creates == 0);
    assert(exchangeForCall.publish("v=0 offer"));
    assert(!exchangeForCall.publish("v=0 duplicate"));
    assert(session.poll(ctx).isOk() && adapter.creates == 1);
    assert(session.poll(ctx).isOk() && !exchangeForCall.takeAnswer());
    assert(session.poll(ctx).isOk());
    auto* answer = exchangeForCall.takeAnswer();
    assert(answer && !strcmp(answer->sdp, "v=0 answer"));
    assert(!exchangeForCall.takeAnswer());
    assert(session.poll(ctx).isOk() && adapter.creates == 1 && adapter.polls == 2);
    sc_live_message msg{"hello"};
    assert(live::send(msg).error() == SC_LIMIT);
    assert(live::ready(false).isErr());
    exchangeForCall.channelOpened();
    assert(live::send(msg).isOk());
    assert(!strcmp(exchangeForCall.pending(), "hello"));
    exchangeForCall.sent();
    assert(!exchangeForCall.pending());
    assert(live::receive(msg).error() == SC_LIMIT);
    assert(exchangeForCall.receive("world"));
    assert(live::receive(msg).isOk() && !strcmp(msg.text, "world"));
    assert(live::ready(true).isOk() && exchangeForCall.takeCapture() == 1);
    assert(live::ready(false).isErr() && exchangeForCall.takeCapture() == -1);
    assert(session.close(ctx).isOk());
    assert(next.open(options, other).isOk());
    assert(session.finish(ctx).isOk() && closes == 1 && adapter.hangups == 1);
    assert(session.open(options, adapter).error() == SC_BUSY);
    assert(next.close(ctx).isOk() && closes == 2);

    assert(exchangeForCall.raw && !exchangeForCall.deferAudio);
    live::Exchange events(2);
    assert(events.raw && !events.deferAudio);
    live::Exchange standard(false);
    assert(!standard.raw && !standard.deferAudio);
    sc_live_offer offer{};
    sc_live_answer invalid{"v=0", ""};
    assert(standard.publish("v=0"));
    assert(standard.request(SC_LIVE_OFFER, &offer, sizeof(offer)) == SC_OK);
    assert(standard.request(SC_LIVE_ANSWER, &invalid, sizeof(invalid)) == SC_INVALID);
    assert(!standard.takeAnswer());
    assert(standard.request(SC_LIVE_SEND, &msg, sizeof(msg)) == SC_INVALID);

    live::Exchange standby(SC_LIVE_RAW_PRECONNECT);
    assert(standby.raw && standby.deferAudio);
    assert(standby.publish("v=0 standby"));
    assert(standby.request(SC_LIVE_OFFER, &offer, sizeof(offer)) == SC_OK);
    assert(!standby.takeAnswer() && standby.takeCapture() == -1);
    sc_live_answer accepted{"v=0 answer", ""};
    assert(standby.request(SC_LIVE_ANSWER, &accepted, sizeof(accepted)) == SC_OK);
    assert(standby.takeAnswer() && !standby.takeAnswer());
    standby.channelOpened();
    uint32_t mute = 0;
    assert(standby.request(SC_LIVE_READY, &mute, sizeof(mute)) == SC_OK);
    assert(standby.takeCapture() == 0);
}

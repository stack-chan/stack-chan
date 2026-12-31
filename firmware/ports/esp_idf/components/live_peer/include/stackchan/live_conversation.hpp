#pragma once
#include "stackchan/live_peer.hpp"
#include "stackchan/live_signaling.hpp"
namespace stackchan::live {
class Conversation final : private Events {
  public:
    Conversation(Post& post, Events& events, ChannelLabel label = ChannelLabel::openai)
        : peer_(*this, label), signaling_(post), events_(events) {}
    ~Conversation() { close(); }
    int open(std::string endpoint, std::string bearer, std::string sessionJson,
             const esp_peer_ops_t* driver = esp_peer_get_default_impl());
    int openPeer();
    int acceptAnswer(std::string_view sdp) { return peer_.acceptAnswer(sdp); }
    bool channelReady() const { return peer_.channelReady(); }
    int poll();
    int sendEvent(std::string_view json) { return peer_.sendEvent(json); }
    int sendOpus(uint32_t pts, const uint8_t* data, int length) { return peer_.sendOpus(pts, data, length); }
    SignalStatus close();
    int httpStatus() const { return signaling_.httpStatus(); }
    SignalStatus signalStatus() const { return result_; }
    const std::string& sessionId() const { return signaling_.id(); }
    void remoteFinalized() { signaling_.finalized(); }

  private:
    Peer peer_;
    Signaling signaling_;
    Events& events_;
    std::string endpoint_, bearer_, sessionJson_, pendingOffer_;
    bool running_{}, external_{};
    SignalStatus result_{SignalStatus::ok};
    int offer(std::string_view sdp) override;
    int opus(uint32_t pts, const uint8_t* data, int length) override {
        return events_.opus(pts, data, length);
    }
    int message(std::string_view json) override { return events_.message(json); }
    void state(esp_peer_state_t state) override { events_.state(state); }
};
} // namespace stackchan::live

#pragma once
#include "esp_peer_default.h"
#include "stackchan/live_channels.hpp"
#include <cstdint>
#include <string_view>

namespace stackchan::live {
class Events {
  public:
    virtual int offer(std::string_view sdp) = 0;
    virtual int opus(uint32_t pts, const uint8_t* data, int length) = 0;
    virtual int message(std::string_view json) = 0;
    virtual void state(esp_peer_state_t state) = 0;
    virtual ~Events() = default;
};

// Drive from one worker. Callbacks borrow packet storage until their return.
class Peer {
  public:
    explicit Peer(Events& listener, ChannelLabel label = ChannelLabel::openai)
        : listener_(listener), channels_(label) {}
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;
    ~Peer() { close(); }
    int start(const esp_peer_ops_t* driver = esp_peer_get_default_impl());
    int acceptAnswer(std::string_view sdp);
    bool channelReady() const { return channels_.ready(); }
    int poll();
    int sendOpus(uint32_t pts, const uint8_t* packet, int length);
    int sendEvent(std::string_view json);
    void close();

  private:
    Events& listener_;
    esp_peer_handle_t handle_{};
    esp_peer_default_cfg_t defaults_{};
    bool receivedOffer_{}, answered_{}, connected_{};
    DataChannels channels_;
    static int stateChanged(esp_peer_state_t, void*);
    static int localMessage(esp_peer_msg_t*, void*);
    static int audioFrame(esp_peer_audio_frame_t*, void*);
    static int dataFrame(esp_peer_data_frame_t*, void*);
    static int channelOpen(esp_peer_data_channel_info_t*, void*);
    static int channelClose(esp_peer_data_channel_info_t*, void*);
};
} // namespace stackchan::live

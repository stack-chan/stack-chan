#include "stackchan/live_peer.hpp"
#include <cstring>
namespace stackchan::live {
namespace {
bool validSdp(std::string_view value) {
    return value.size() <= 65536 && value.substr(0, 3) == "v=0" && value.find('\0') == value.npos;
}
uint8_t* bytes(std::string_view data) {
    return reinterpret_cast<uint8_t*>(const_cast<char*>(data.data()));
}
} // namespace
int Peer::start(const esp_peer_ops_t* driver) {
    if (handle_)
        return ESP_PEER_ERR_WRONG_STATE;
    // The same worker must encode a 60 ms microphone packet even when the peer sends no audio.
    defaults_.agent_recv_timeout = 20;
    defaults_.rtp_cfg.audio_recv_jitter.cache_size = 32768;
    defaults_.rtp_cfg.send_pool_size = 32768;
    defaults_.rtp_cfg.send_queue_num = 64;
    esp_peer_cfg_t cfg{};
    cfg.role = ESP_PEER_ROLE_CONTROLLING;
    cfg.audio_info = {ESP_PEER_AUDIO_CODEC_OPUS, 16000, 1};
    cfg.audio_dir = ESP_PEER_MEDIA_DIR_SEND_RECV;
    cfg.video_dir = ESP_PEER_MEDIA_DIR_NONE;
    cfg.enable_data_channel = cfg.manual_ch_create = cfg.no_auto_reconnect = true;
    cfg.extra_cfg = &defaults_;
    cfg.extra_size = sizeof(defaults_);
    cfg.on_state = stateChanged;
    cfg.on_msg = localMessage;
    cfg.on_audio_data = audioFrame;
    cfg.on_data = dataFrame;
    cfg.on_channel_open = channelOpen;
    cfg.on_channel_close = channelClose;
    cfg.ctx = this;
    int status = esp_peer_open(&cfg, driver, &handle_);
    if (status)
        return status;
    status = esp_peer_new_connection(handle_);
    if (status)
        close();
    return status;
}
int Peer::stateChanged(esp_peer_state_t state, void* ctx) {
    auto& self = *static_cast<Peer*>(ctx);
    if (state == ESP_PEER_STATE_CONNECTED)
        self.connected_ = true;
    if (state == ESP_PEER_STATE_DISCONNECTED || state == ESP_PEER_STATE_CONNECT_FAILED ||
        state == ESP_PEER_STATE_CLOSED) {
        self.connected_ = false;
        self.channels_.reset();
    }
    if (state == ESP_PEER_STATE_DATA_CHANNEL_CLOSED && self.channels_.events())
        return 0;
    if (state == ESP_PEER_STATE_DATA_CHANNEL_DISCONNECTED || state == ESP_PEER_STATE_DATA_CHANNEL_CLOSED)
        self.channels_.reset();
    self.listener_.state(state);
    if (state != ESP_PEER_STATE_DATA_CHANNEL_CONNECTED)
        return 0;
    esp_peer_data_channel_cfg_t ch{};
    ch.label = self.channels_.label();
    ch.type = ESP_PEER_DATA_CHANNEL_RELIABLE;
    ch.ordered = true;
    return esp_peer_create_data_channel(self.handle_, &ch);
}
int Peer::localMessage(esp_peer_msg_t* msg, void* ctx) {
    if (msg->type != ESP_PEER_MSG_TYPE_SDP)
        return 0;
    if (!msg->data || msg->size <= 0)
        return ESP_PEER_ERR_BAD_DATA;
    std::string_view sdp(reinterpret_cast<const char*>(msg->data), msg->size);
    if (sdp.back() == '\0')
        sdp.remove_suffix(1);
    if (!validSdp(sdp))
        return ESP_PEER_ERR_BAD_DATA;
    auto& self = *static_cast<Peer*>(ctx);
    if (self.receivedOffer_)
        return 0;
    self.receivedOffer_ = true;
    return self.listener_.offer(sdp);
}
int Peer::acceptAnswer(std::string_view sdp) {
    if (!handle_ || !receivedOffer_ || answered_)
        return ESP_PEER_ERR_WRONG_STATE;
    if (!validSdp(sdp))
        return ESP_PEER_ERR_BAD_DATA;
    esp_peer_msg_t msg{ESP_PEER_MSG_TYPE_SDP, bytes(sdp), int(sdp.size())};
    int status = esp_peer_send_msg(handle_, &msg);
    if (!status)
        answered_ = true;
    return status;
}
int Peer::channelOpen(esp_peer_data_channel_info_t* channel, void* ctx) {
    static_cast<Peer*>(ctx)->channels_.opened(channel->label, channel->stream_id);
    return 0;
}
int Peer::channelClose(esp_peer_data_channel_info_t* channel, void* ctx) {
    auto& self = *static_cast<Peer*>(ctx);
    if (self.channels_.closed(channel->stream_id) && self.channels_.events())
        self.listener_.state(ESP_PEER_STATE_DATA_CHANNEL_CLOSED);
    return 0;
}
int Peer::dataFrame(esp_peer_data_frame_t* frame, void* ctx) {
    auto& self = *static_cast<Peer*>(ctx);
    if (self.channels_.events() && (!frame->data || frame->size <= 0))
        return 0;
    const bool binary = frame->type == ESP_PEER_DATA_CHANNEL_DATA;
    if ((!binary && frame->type != ESP_PEER_DATA_CHANNEL_STRING) ||
        !self.channels_.receive(frame->stream_id, binary))
        return 0;
    if (!frame->data || frame->size <= 0)
        return ESP_PEER_ERR_BAD_DATA;
    return self.listener_.message({reinterpret_cast<const char*>(frame->data), size_t(frame->size)});
}
int Peer::audioFrame(esp_peer_audio_frame_t* frame, void* ctx) {
    if (!frame->data || frame->size <= 0)
        return ESP_PEER_ERR_BAD_DATA;
    return static_cast<Peer*>(ctx)->listener_.opus(frame->pts, frame->data, frame->size);
}
int Peer::sendOpus(uint32_t pts, const uint8_t* data, int length) {
    if (!handle_ || !connected_)
        return ESP_PEER_ERR_WRONG_STATE;
    if (!data || length <= 0)
        return ESP_PEER_ERR_INVALID_ARG;
    esp_peer_audio_frame_t frame{pts, const_cast<uint8_t*>(data), length};
    return esp_peer_send_audio(handle_, &frame);
}
int Peer::sendEvent(std::string_view json) {
    if (!handle_ || !channelReady())
        return ESP_PEER_ERR_WRONG_STATE;
    if (json.empty() || json.size() > 65536)
        return ESP_PEER_ERR_INVALID_ARG;
    esp_peer_data_frame_t frame{ESP_PEER_DATA_CHANNEL_STRING, channels_.stream(), bytes(json),
                                int(json.size())};
    return esp_peer_send_data(handle_, &frame);
}
int Peer::poll() {
    return handle_ ? esp_peer_main_loop(handle_) : ESP_PEER_ERR_WRONG_STATE;
}
void Peer::close() {
    if (handle_)
        esp_peer_close(handle_);
    handle_ = nullptr;
    receivedOffer_ = answered_ = connected_ = false;
    channels_.reset();
}
} // namespace stackchan::live

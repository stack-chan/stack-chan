#include "stackchan/live_conversation.hpp"
#include <utility>
namespace stackchan::live {
int Conversation::open(std::string endpoint, std::string bearer, std::string sessionJson,
                       const esp_peer_ops_t* driver) {
    if (running_ || !signaling_.id().empty())
        return ESP_PEER_ERR_WRONG_STATE;
    if (!bearer.empty() && endpoint != "https://api.openai.com/v1/live/sessions")
        return ESP_PEER_ERR_INVALID_ARG;
    endpoint_ = std::move(endpoint);
    bearer_ = std::move(bearer);
    sessionJson_ = std::move(sessionJson);
    auto status = peer_.start(driver);
    running_ = !status;
    if (status)
        close();
    return status;
}
int Conversation::openPeer() {
    if (running_ || !signaling_.id().empty())
        return ESP_PEER_ERR_WRONG_STATE;
    external_ = true;
    int status = peer_.start();
    running_ = !status;
    if (status)
        close();
    return status;
}
int Conversation::offer(std::string_view sdp) {
    if (!external_)
        pendingOffer_ = sdp;
    return events_.offer(sdp);
}
int Conversation::poll() {
    if (!running_)
        return ESP_PEER_ERR_WRONG_STATE;
    int status = peer_.poll();
    if (!status && !pendingOffer_.empty()) {
        result_ = signaling_.create(endpoint_, bearer_, pendingOffer_, sessionJson_.c_str());
        pendingOffer_.clear();
        status = result_ == SignalStatus::ok ? peer_.acceptAnswer(signaling_.answer()) : ESP_PEER_ERR_FAIL;
    }
    if (status)
        close();
    return status;
}
SignalStatus Conversation::close() {
    running_ = false;
    external_ = false;
    peer_.close();
    pendingOffer_.clear();
    sessionJson_.clear();
    auto result = signaling_.hangup(endpoint_, bearer_);
    if (result == SignalStatus::ok) {
        bearer_.clear();
        endpoint_.clear();
    }
    return result;
}
} // namespace stackchan::live

#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#ifndef STACKCHAN_HUB_ORIGIN
#define STACKCHAN_HUB_ORIGIN "https://stackchan-ai-api-dev.raas-dev.workers.dev"
#endif

namespace stackchan::live {
inline constexpr char hubUrl[] = STACKCHAN_HUB_ORIGIN "/device/v3/live/sessions";
inline constexpr char dockUrl[] = STACKCHAN_HUB_ORIGIN "/device/v3/dock/live/sessions";
struct Reply {
    int status{};
    std::string body;
};
class Post {
  public:
    virtual Reply send(const std::string& url, const std::string& authorization, const char* body) = 0;
    virtual ~Post() = default;
};
class HttpsPost final : public Post {
  public:
    Reply send(const std::string&, const std::string&, const char*) override;
};
enum class SignalStatus : uint8_t {
    ok,
    invalidOffer,
    invalidOptions,
    allocation,
    httpError,
    invalidResponse,
    busy
};
class Signaling {
  public:
    explicit Signaling(Post& http) : http_(http) {}
    SignalStatus create(const std::string& endpoint, const std::string& key, std::string_view offer,
                        const char* sessionJson);
    SignalStatus hangup(const std::string& endpoint, const std::string& key);
    const std::string& id() const { return id_; }
    const std::string& answer() const { return answer_; }
    int httpStatus() const { return status_; }
    void finalized() {
        id_.clear();
        answer_.clear();
        control_.clear();
        appSession_.clear();
    }

  private:
    Post& http_;
    int status_{};
    std::string id_, answer_, control_, appSession_;
};
} // namespace stackchan::live

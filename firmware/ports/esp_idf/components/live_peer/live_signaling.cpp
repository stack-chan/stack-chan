#include "stackchan/live_signaling.hpp"
#include "cJSON.h"
#include <cstring>
#include <memory>

namespace stackchan::live {
namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
bool validSdp(std::string_view s) {
    return s.size() <= 65536 && s.substr(0, 3) == "v=0" && s.find('\0') == s.npos;
}
const char* field(cJSON* object, const char* name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
}
std::string encodeId(const std::string& id) {
    const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : id) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            strchr("-_.!~*'()", c))
            out += char(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
} // namespace
SignalStatus Signaling::create(const std::string& endpoint, const std::string& key, std::string_view offer,
                               const char* opts) {
    if (!id_.empty())
        return SignalStatus::busy;
    if (!validSdp(offer))
        return SignalStatus::invalidOffer;
    Json session(opts ? cJSON_ParseWithOpts(opts, nullptr, true) : nullptr, cJSON_Delete);
    if (!cJSON_IsObject(session.get()))
        return SignalStatus::invalidOptions;
    Json request(cJSON_CreateObject(), cJSON_Delete);
    if (!request || !cJSON_AddItemToObject(request.get(), "session", session.get()))
        return SignalStatus::allocation;
    session.release();
    cJSON* transport = cJSON_AddObjectToObject(request.get(), "transport");
    if (!transport || !cJSON_AddStringToObject(transport, "type", "webrtc") ||
        !cJSON_AddStringToObject(transport, "sdp", std::string(offer).c_str()))
        return SignalStatus::allocation;
    std::unique_ptr<char, decltype(&cJSON_free)> body(cJSON_PrintUnformatted(request.get()), cJSON_free);
    if (!body)
        return SignalStatus::allocation;
    auto reply = http_.send(endpoint, key.empty() ? "" : "Bearer " + key, body.get());
    status_ = reply.status;
    if (status_ != 201)
        return SignalStatus::httpError;
    if (reply.body.size() > 131072 || reply.body.find('\0') != reply.body.npos)
        return SignalStatus::invalidResponse;
    Json response(cJSON_ParseWithOpts(reply.body.c_str(), nullptr, true), cJSON_Delete);
    auto* desc = cJSON_GetObjectItemCaseSensitive(response.get(), "transport");
    auto* id = field(cJSON_GetObjectItemCaseSensitive(response.get(), "session"), "id");
    if (!id || !*id)
        return SignalStatus::invalidResponse;
    id_ = id;
    auto* type = field(desc, "type");
    auto* answer = field(desc, "sdp");
    if (!type || strcmp(type, "webrtc") || !answer || !validSdp(answer))
        return SignalStatus::invalidResponse;
    answer_ = answer;
    return SignalStatus::ok;
}
SignalStatus Signaling::hangup(const std::string& endpoint, const std::string& key) {
    if (id_.empty())
        return SignalStatus::ok;
    auto reply =
        http_.send(endpoint + "/" + encodeId(id_) + "/hangup", key.empty() ? "" : "Bearer " + key, nullptr);
    status_ = reply.status;
    if (status_ < 200 || status_ >= 300)
        return SignalStatus::httpError;
    id_.clear();
    answer_.clear();
    return SignalStatus::ok;
}
} // namespace stackchan::live

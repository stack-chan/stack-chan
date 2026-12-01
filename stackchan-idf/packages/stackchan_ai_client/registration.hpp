#pragma once

#include "response_json.hpp"
#include "response_text.hpp"
#include <stackchan/json_view.hpp>
#include <stackchan/preferences.hpp>
#include <stackchan/web_json.hpp>

namespace hub {
using stackchan::Text;

class Registration {
    using Http = stackchan::Http;
    using Json = stackchan::JsonView;
    template <unsigned N> using Buffer = stackchan::web::Buffer<N>;
    enum class Phase : uint8_t {
        idle,
        load,
        authorize,
        readAuthorization,
        readCache,
        readToken,
        readConfig,
        saveToken,
        receive,
        poll,
        config,
        ready,
        revoke
    };
    Phase phase_ = Phase::idle, responsePhase_ = Phase::idle;
    Buffer<256> origin_, verification_;
    Buffer<128> hardware_, device_, agent_, deviceCode_;
    Buffer<128> candidateAgent_, candidateRevision_;
    Buffer<64> userCode_;
    Buffer<1024> token_;
    Http http_;
    Http::Request<4096> request_{};
    Http::Chunk<1024> chunk_{};
    Buffer<32768> response_;
    stackchan::PreferenceBuffer<2048> pref_;
    uint32_t authorizedAt_{}, deadline_{}, due_{}, interval_{}, delay_{};
    bool waiting_{}, hasConfig_{};
    ResponseJson reader_;
    Text fields_[5]{};
    int httpStatus_{};
    bool duplicate_{}, choseAgent_{}, choseDefault_{}, currentDefault_{};
    Text currentId_, chosenId_;

    static Json json(Text raw) { return Json::parse(raw.data, raw.size); }

    static bool reached(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }
    static bool equal(Text a, Text b) {
        if (a.size != b.size)
            return false;
        for (unsigned i = 0; i < a.size; ++i)
            if (a.data[i] != b.data[i])
                return false;
        return true;
    }
    template <unsigned N> static void formValue(Buffer<N>& out, Text value) {
        constexpr char hex[] = "0123456789ABCDEF";
        for (unsigned i = 0; i < value.size; ++i) {
            const auto c = static_cast<unsigned char>(value.data[i]);
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                c == '.' || c == '_' || c == '~')
                out.byte(c);
            else {
                out.byte('%');
                out.byte(hex[c >> 4]);
                out.byte(hex[c & 15]);
            }
        }
    }
    void wait(uint32_t now, uint32_t ms) {
        waiting_ = true;
        due_ = now + ms;
    }
    void dismiss() {
        verification_.clear();
        userCode_.clear();
        deviceCode_.clear();
    }
    void forget() {
        token_.clear();
        device_.clear();
        agent_.clear();
        hasConfig_ = false;
        clearCandidate();
        dismiss();
    }
    void load() {
        if (stackchan::Preference::get("scAiHub", "credential", pref_).isErr())
            return;
        phase_ = Phase::authorize;
        if (pref_.header.kind != SC_PREF_TEXT || pref_.header.length >= sizeof(pref_.data))
            return;
        startRead(Phase::readCache, pref_.text());
    }
    void finishCache(bool valid) {
        phase_ = Phase::authorize;
        Buffer<256> origin{stackchan::web::ReserveBuffer{}};
        Buffer<128> hardware{stackchan::web::ReserveBuffer{}};
        if (valid && decodeIdentifier(fields_[0], origin) && equal(origin.text(), origin_.text()) &&
            decodeIdentifier(fields_[1], hardware) && equal(hardware.text(), hardware_.text()) &&
            decodeIdentifier(fields_[2], token_) && decodeIdentifier(fields_[3], device_))
            phase_ = Phase::config;
        else
            forget();
    }
    bool save() {
        Buffer<2047> record{stackchan::web::ReserveBuffer{}};
        record.append("{\"origin\":");
        quoteIdentifier(record, origin_.text());
        record.append(",\"hardware\":");
        quoteIdentifier(record, hardware_.text());
        record.append(",\"token\":");
        quoteIdentifier(record, token_.text());
        record.append(",\"device\":");
        quoteIdentifier(record, device_.text());
        record.byte('}');
        return record.good() &&
               stackchan::Preference::setText("scAiHub", "credential", record.text(), pref_).isOk();
    }
    void request(Phase reply, uint32_t now, Text path, Text form = {}) {
        Buffer<384> url{stackchan::web::ReserveBuffer{}};
        url.append(origin_.text());
        url.append(path);
        Buffer<1040> auth{stackchan::web::ReserveBuffer{}};
        if (!form.size) {
            auth.append("Bearer ");
            auth.append(token_.text());
        }
        response_.clear();
        responsePhase_ = reply;
        httpStatus_ = 0;
        if (url.good() && auth.good()) {
            auto opened = http_.open(request_, form.size ? Http::Method::post : Http::Method::get, url.text(),
                                     form.size ? Text{"application/x-www-form-urlencoded"} : Text{},
                                     auth.text(), {reinterpret_cast<const uint8_t*>(form.data), form.size});
            if (opened.isOk()) {
                httpStatus_ = opened.value();
                if (reply == Phase::readConfig && httpStatus_ == 401) {
                    http_.close();
                    revoke();
                    return;
                }
                phase_ = Phase::receive;
                return;
            }
        }
        finishResponse(now);
    }
    void receive(uint32_t now) {
        auto chunk = http_.read(chunk_);
        if (chunk.isOk() && chunk.value().size) {
            auto bytes = chunk.value();
            response_.append({reinterpret_cast<const char*>(bytes.data), bytes.size});
            if (response_.good())
                return;
        }
        if ((chunk.isErr() || !response_.good()) && httpStatus_ != 401)
            httpStatus_ = 0;
        http_.close();
        finishResponse(now);
    }
    void finishResponse(uint32_t now) {
        if (responsePhase_ == Phase::readAuthorization && httpStatus_ != 200)
            retryAuthorization(now);
        else if (responsePhase_ == Phase::readConfig && httpStatus_ != 200) {
            phase_ = Phase::config;
            wait(now, 5000);
        } else
            startRead(responsePhase_, response_.text());
    }
    void startRead(Phase phase, Text body) {
        phase_ = phase;
        reader_.begin(body);
        for (auto& field : fields_)
            field = {};
        duplicate_ = choseAgent_ = choseDefault_ = currentDefault_ = false;
        currentId_ = chosenId_ = {};
    }
    void authorize(uint32_t now) {
        Buffer<1024> form{stackchan::web::ReserveBuffer{}};
        form.append("client_id=stackchan-ai-firmware&scope=device%3Aconnect&hardware_id=");
        formValue(form, hardware_.text());
        form.append("&device_name=Stack-chan&firmware_version=1.0&capabilities=");
        formValue(form, "{\"audioOutput\":\"audio/opus;rate=24000;frame_duration=20\",\"websocket\":true}");
        authorizedAt_ = now;
        request(Phase::readAuthorization, now, "/device/v1/oauth/device_authorization", form.text());
    }
    void retryAuthorization(uint32_t now) {
        dismiss();
        phase_ = Phase::authorize;
        wait(now, 5000);
    }
    void collect(unsigned depth, Text key, Text value) {
        if (phase_ == Phase::readConfig && depth >= 2 && depth <= 3 && reader_.array(2) &&
            ResponseJson::named(reader_.key(1), "agents")) {
            if (depth == 3 && !reader_.array(3)) {
                if (ResponseJson::named(key, "id"))
                    currentId_ = currentId_.data ? Text{"null"} : value;
                else if (ResponseJson::named(key, "isDefault"))
                    currentDefault_ = value.size == 4 && !__builtin_memcmp(value.data, "true", 4);
            }
            if (depth == 2) {
                if (!choseAgent_ || (!choseDefault_ && currentDefault_)) {
                    choseAgent_ = true;
                    choseDefault_ = currentDefault_;
                    chosenId_ = currentId_;
                }
                currentId_ = {};
                currentDefault_ = false;
            }
            return;
        }
        if (depth != 1 || key.size > 152)
            return;
        static constexpr const char* cache[]{"origin", "hardware", "token", "device", nullptr};
        static constexpr const char* authorization[]{"device_code", "user_code", "verification_uri_complete",
                                                     "expires_in",  "interval",  nullptr};
        static constexpr const char* token[]{"access_token", "device_id", "error", nullptr};
        static constexpr const char* config[]{"agents", "configRevision", nullptr};
        auto names = phase_ == Phase::readCache           ? cache
                     : phase_ == Phase::readAuthorization ? authorization
                     : phase_ == Phase::readToken         ? token
                                                          : config;
        Json name = json(key);
        for (unsigned i = 0; names[i]; ++i)
            if (name.identifierEquals(names[i])) {
                if (fields_[i].data)
                    duplicate_ = true;
                fields_[i] = value;
                return;
            }
    }
    void finishAuthorization(bool valid, uint32_t now) {
        int seconds{}, interval{};
        if (valid && decodeIdentifier(fields_[0], deviceCode_) && decodeIdentifier(fields_[1], userCode_) &&
            decodeIdentifier(fields_[2], verification_) && fields_[3].size <= 11 && fields_[4].size <= 11 &&
            json(fields_[3]).integer(seconds) && json(fields_[4]).integer(interval) && seconds > 0 &&
            seconds <= INT32_MAX / 1000 && interval > 0 && interval <= INT32_MAX / 1000) {
            deadline_ = authorizedAt_ + seconds * 1000u;
            interval_ = delay_ = interval * 1000u;
            wait(authorizedAt_, interval_);
            phase_ = Phase::poll;
        } else {
            retryAuthorization(now);
        }
    }
    void poll(uint32_t now) {
        Buffer<768> form{stackchan::web::ReserveBuffer{}};
        form.append("grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&client_id=stackchan-"
                    "ai-firmware&device_code=");
        formValue(form, deviceCode_.text());
        request(Phase::readToken, now, "/device/v1/oauth/token", form.text());
    }
    void finishToken(bool valid, uint32_t now) {
        phase_ = Phase::poll;
        if (valid && httpStatus_ == 200 && decodeIdentifier(fields_[0], token_) &&
            decodeIdentifier(fields_[1], device_)) {
            phase_ = Phase::saveToken;
            return;
        }
        token_.clear();
        device_.clear();
        auto error = valid && fields_[2].size <= 152 ? json(fields_[2]) : Json{};
        if (error.identifierEquals("expired_token") || error.identifierEquals("invalid_grant") ||
            error.identifierEquals("access_denied")) {
            dismiss();
            phase_ = Phase::authorize;
            wait(now, 5000);
            return;
        }
        if (error.identifierEquals("slow_down")) {
            if (interval_ <= INT32_MAX - 5000u)
                interval_ += 5000;
            delay_ = interval_;
        } else if (error.identifierEquals("authorization_pending"))
            delay_ = interval_;
        else
            delay_ = delay_ < 15000 ? delay_ * 2 : (interval_ > 30000 ? interval_ : 30000);
        wait(now, delay_);
    }
    void clearCandidate() {
        candidateAgent_.clear();
        candidateRevision_.clear();
    }
    void finishConfig(bool valid, uint32_t now) {
        clearCandidate();
        if (valid && fields_[0].size && fields_[0].data[0] == '[' &&
            decodeIdentifier(fields_[1], candidateRevision_) &&
            (!choseAgent_ || decodeIdentifier(chosenId_, candidateAgent_))) {
            if (!hasConfig_)
                applyConfig();
            phase_ = Phase::ready;
        } else {
            clearCandidate();
            phase_ = Phase::config;
            wait(now, 5000);
        }
    }
    void advanceRead(uint32_t now) {
        auto result =
            reader_.advance([&](unsigned depth, Text key, Text value) { collect(depth, key, value); });
        if (result == ResponseJson::Result::more)
            return;
        bool valid = result == ResponseJson::Result::done && !duplicate_;
        if (phase_ == Phase::readCache)
            finishCache(valid);
        else if (phase_ == Phase::readAuthorization)
            finishAuthorization(valid, now);
        else if (phase_ == Phase::readToken)
            finishToken(valid, now);
        else
            finishConfig(valid, now);
    }

  public:
    void cancelRequest() {
        if (phase_ == Phase::receive) {
            http_.close();
            phase_ = Phase::idle;
        }
    }
    bool begin(Text baseUrl, Text hardwareId) {
        cancelRequest();
        forget();
        origin_.clear();
        hardware_.clear();
        waiting_ = false;
        phase_ = Phase::idle;
        if (!baseUrl.data || !hardwareId.data || !hardwareId.size)
            return false;
        while (baseUrl.size && baseUrl.data[baseUrl.size - 1] == '/')
            --baseUrl.size;
        constexpr unsigned scheme = 8;
        if (baseUrl.size <= scheme || !equal({baseUrl.data, scheme}, "https://"))
            return false;
        for (unsigned i = scheme; i < baseUrl.size; ++i) {
            unsigned char c = baseUrl.data[i];
            if (c <= 32 || c >= 127 || c == '@' || c == '/' || c == '\\' || c == '#' || c == '?')
                return false;
        }
        origin_.append(baseUrl);
        hardware_.append(hardwareId);
        if (!origin_.good() || !hardware_.good())
            return false;
        phase_ = Phase::load;
        return true;
    }
    bool requestOpen() const { return phase_ == Phase::receive; }
    void cancelRefresh() {
        clearCandidate();
        if (phase_ == Phase::config || phase_ == Phase::readConfig ||
            (phase_ == Phase::receive && responsePhase_ == Phase::readConfig)) {
            cancelRequest();
            phase_ = Phase::ready;
            waiting_ = false;
        }
    }
    void refresh(uint32_t now, uint32_t delay = 0) {
        clearCandidate();
        phase_ = Phase::config;
        wait(now, delay);
    }
    void revoke() {
        cancelRequest();
        forget();
        waiting_ = false;
        phase_ = Phase::revoke;
    }
    bool tick(uint32_t now, bool drawing) {
        if (phase_ == Phase::poll && reached(now, deadline_)) {
            dismiss();
            phase_ = Phase::authorize;
            waiting_ = false;
        }
        if ((phase_ == Phase::poll && drawing) || (waiting_ && !reached(now, due_)))
            return false;
        waiting_ = false;
        switch (phase_) {
        case Phase::load:
            load();
            if (phase_ == Phase::load)
                wait(now, 5000);
            break;
        case Phase::authorize:
            authorize(now);
            break;
        case Phase::receive:
            receive(now);
            break;
        case Phase::readCache:
        case Phase::readAuthorization:
        case Phase::readToken:
        case Phase::readConfig:
            advanceRead(now);
            break;
        case Phase::saveToken:
            if (save()) {
                dismiss();
                phase_ = Phase::config;
            } else {
                forget();
                retryAuthorization(now);
            }
            break;
        case Phase::poll:
            poll(now);
            break;
        case Phase::config:
            request(Phase::readConfig, now, "/device/v1/config");
            break;
        case Phase::revoke:
            if (stackchan::Preference::remove("scAiHub", "credential").isOk())
                phase_ = Phase::authorize;
            else
                wait(now, 5000);
            break;
        default:
            return false;
        }
        return true;
    }
    bool ready() const { return phase_ == Phase::ready; }
    Text deviceId() const { return device_.text(); }
    Text token() const { return token_.text(); }
    Text agentId() const { return agent_.text(); }
    bool hasConfig() const { return hasConfig_; }
    Text candidateRevision() const { return candidateRevision_.text(); }
    void applyConfig() {
        agent_.clear();
        agent_.append(candidateAgent_.text());
        hasConfig_ = true;
    }
    Text verificationUri() const { return verification_.text(); }
    Text userCode() const { return userCode_.text(); }
};
} // namespace hub

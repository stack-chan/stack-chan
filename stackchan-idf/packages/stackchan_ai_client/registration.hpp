#pragma once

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
        parseAuthorization,
        readAuthorization,
        finishAuthorization,
        poll,
        config,
        ready,
        revoke
    };
    Phase phase_ = Phase::idle;
    Buffer<256> origin_, verification_;
    Buffer<128> hardware_, device_, agent_, deviceCode_;
    Buffer<64> userCode_;
    Buffer<1024> token_;
    Http http_;
    Http::Request<4096> request_{};
    Http::Chunk<1024> chunk_{};
    Buffer<32768> response_;
    stackchan::PreferenceBuffer<2048> pref_;
    uint32_t authorizedAt_{}, deadline_{}, due_{}, interval_{}, delay_{};
    bool waiting_{};
    Json authorization_;
    struct AuthorizationFields {
        Json device, code, uri, expires, interval;
    } fields_;

    static bool reached(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }
    static bool equal(Text a, Text b) {
        if (a.size != b.size)
            return false;
        for (unsigned i = 0; i < a.size; ++i)
            if (a.data[i] != b.data[i])
                return false;
        return true;
    }
    template <unsigned N> static bool field(Json object, const char* name, Buffer<N>& out) {
        return decode(object.uniqueAsciiIdentifier(name), out);
    }
    template <unsigned N> static bool decode(Json v, Buffer<N>& out) {
        // JsonView has already validated the literal. Plain strings can use
        // the SDK bulk copy instead of appending and checking each byte twice.
        if (v.size() >= 2 && v.data()[0] == '"') {
            unsigned i = 1;
            for (; i + 1 < v.size(); ++i) {
                if (v.data()[i] == 127)
                    return false;
                if (v.data()[i] == '\\')
                    break;
            }
            if (i + 1 == v.size()) {
                out.clear();
                out.append({v.data() + 1, uint32_t(v.size() - 2)});
                return out.good() && out.text().size;
            }
        }
        if (!out.decode(Text{v.data(), uint32_t(v.size())}) || !out.text().size)
            return false;
        for (unsigned i = 0; i < out.text().size; ++i) {
            if (static_cast<unsigned char>(out.text().data[i]) < 32 || out.text().data[i] == 127)
                return false;
        }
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
        dismiss();
    }
    void load() {
        if (stackchan::Preference::get("scAiHub", "credential", pref_).isErr())
            return;
        phase_ = Phase::authorize;
        if (pref_.header.kind != SC_PREF_TEXT || pref_.header.length >= sizeof(pref_.data))
            return;
        Json cache = Json::parse(pref_.text().data, pref_.text().size);
        Buffer<256> origin;
        Buffer<128> hardware;
        if (field(cache, "origin", origin) && equal(origin.text(), origin_.text()) &&
            field(cache, "hardware", hardware) && equal(hardware.text(), hardware_.text()) &&
            field(cache, "token", token_) && field(cache, "device", device_))
            phase_ = Phase::config;
        else
            forget();
    }
    bool save() {
        Buffer<2047> record;
        record.append("{\"origin\":");
        record.quote(origin_.text());
        record.append(",\"hardware\":");
        record.quote(hardware_.text());
        record.append(",\"token\":");
        record.quote(token_.text());
        record.append(",\"device\":");
        record.quote(device_.text());
        record.byte('}');
        return record.good() &&
               stackchan::Preference::setText("scAiHub", "credential", record.text(), pref_).isOk();
    }
    int request(Text path, Text form = {}) {
        Buffer<384> url;
        url.append(origin_.text());
        url.append(path);
        Buffer<1040> auth;
        if (!form.size) {
            auth.append("Bearer ");
            auth.append(token_.text());
        }
        response_.clear();
        if (!url.good() || !auth.good())
            return 0;
        auto opened = http_.open(request_, form.size ? Http::Method::post : Http::Method::get, url.text(),
                                 form.size ? Text{"application/x-www-form-urlencoded"} : Text{}, auth.text(),
                                 {reinterpret_cast<const uint8_t*>(form.data), form.size});
        if (opened.isErr())
            return 0;
        int status = opened.value();
        for (;;) {
            auto chunk = http_.read(chunk_);
            if (chunk.isErr()) {
                if (status != 401)
                    status = 0;
                break;
            }
            auto bytes = chunk.value();
            if (!bytes.size)
                break;
            response_.append({reinterpret_cast<const char*>(bytes.data), bytes.size});
            if (!response_.good()) {
                if (status != 401)
                    status = 0;
                break;
            }
        }
        http_.close();
        return status;
    }
    Json body() const { return Json::parse(response_.text().data, response_.text().size); }
    void authorize(uint32_t now) {
        Buffer<1024> form;
        form.append("client_id=stackchan-ai-firmware&scope=device%3Aconnect&hardware_id=");
        formValue(form, hardware_.text());
        form.append("&device_name=Stack-chan&firmware_version=1.0&capabilities=");
        formValue(form, "{\"audioOutput\":\"audio/opus;rate=24000;frame_duration=20\",\"websocket\":true}");
        const int status = request("/device/v1/oauth/device_authorization", form.text());
        if (status == 200) {
            authorizedAt_ = now;
            phase_ = Phase::parseAuthorization;
        } else
            retryAuthorization(now);
    }
    void retryAuthorization(uint32_t now) {
        dismiss();
        phase_ = Phase::authorize;
        wait(now, 5000);
    }
    bool readAuthorization() {
        fields_ = {};
        return authorization_.members([&](Json name, Json value) {
            Json* field = nullptr;
            if (name.identifierEquals("device_code"))
                field = &fields_.device;
            else if (name.identifierEquals("user_code"))
                field = &fields_.code;
            else if (name.identifierEquals("verification_uri_complete"))
                field = &fields_.uri;
            else if (name.identifierEquals("expires_in"))
                field = &fields_.expires;
            else if (name.identifierEquals("interval"))
                field = &fields_.interval;
            if (field) {
                if (field->valid())
                    return false;
                *field = value;
            }
            return true;
        });
    }
    void finishAuthorization(uint32_t now) {
        int seconds{}, interval{};
        if (decode(fields_.device, deviceCode_) && decode(fields_.code, userCode_) &&
            decode(fields_.uri, verification_) && fields_.expires.integer(seconds) &&
            fields_.interval.integer(interval) && seconds > 0 && seconds <= INT32_MAX / 1000 &&
            interval > 0 && interval <= INT32_MAX / 1000) {
            deadline_ = authorizedAt_ + seconds * 1000u;
            interval_ = delay_ = interval * 1000u;
            wait(authorizedAt_, interval_);
            phase_ = Phase::poll;
        } else {
            retryAuthorization(now);
        }
    }
    void poll(uint32_t now) {
        Buffer<768> form;
        form.append("grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&client_id=stackchan-"
                    "ai-firmware&device_code=");
        formValue(form, deviceCode_.text());
        int status = request("/device/v1/oauth/token", form.text());
        auto json = body();
        if (status == 200 && field(json, "access_token", token_) && field(json, "device_id", device_)) {
            if (save()) {
                dismiss();
                phase_ = Phase::config;
                return;
            }
            forget();
            phase_ = Phase::authorize;
            wait(now, 5000);
            return;
        }
        token_.clear();
        device_.clear();
        auto error = json.field("error");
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
    void config(uint32_t now) {
        const int status = request("/device/v1/config");
        if (status == 401) {
            revoke();
            return;
        }
        if (status == 200) {
            Json choice;
            bool haveDefault = false;
            auto agents = body().field("agents");
            if (agents.elements([&](Json row) {
                    if (!choice.valid() || (!haveDefault && row.field("isDefault").equals("true"))) {
                        choice = row;
                        haveDefault = row.field("isDefault").equals("true");
                    }
                    return true;
                })) {
                if (!choice.valid() || field(choice, "id", agent_)) {
                    if (!choice.valid())
                        agent_.clear();
                    phase_ = Phase::ready;
                    return;
                }
            }
        }
        wait(now, 5000);
    }

  public:
    bool begin(Text baseUrl, Text hardwareId) {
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
    void refresh() {
        if (phase_ == Phase::ready) {
            phase_ = Phase::config;
            waiting_ = false;
        }
    }
    void revoke() {
        forget();
        waiting_ = false;
        phase_ = Phase::revoke;
    }
    void tick(uint32_t now, bool drawing) {
        if (phase_ == Phase::poll && reached(now, deadline_)) {
            dismiss();
            phase_ = Phase::authorize;
            waiting_ = false;
        }
        if ((phase_ == Phase::poll && drawing) || (waiting_ && !reached(now, due_)))
            return;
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
        case Phase::parseAuthorization:
            authorization_ = body();
            phase_ = Phase::readAuthorization;
            break;
        case Phase::readAuthorization:
            if (readAuthorization())
                phase_ = Phase::finishAuthorization;
            else
                retryAuthorization(now);
            break;
        case Phase::finishAuthorization:
            finishAuthorization(now);
            break;
        case Phase::poll:
            poll(now);
            break;
        case Phase::config:
            config(now);
            break;
        case Phase::revoke:
            if (stackchan::Preference::remove("scAiHub", "credential").isOk())
                phase_ = Phase::authorize;
            else
                wait(now, 5000);
            break;
        default:
            break;
        }
    }
    bool ready() const { return phase_ == Phase::ready; }
    Text deviceId() const { return device_.text(); }
    Text token() const { return token_.text(); }
    Text agentId() const { return agent_.text(); }
    Text verificationUri() const { return verification_.text(); }
    Text userCode() const { return userCode_.text(); }
};
} // namespace hub

#pragma once
#include "openai.hpp"

namespace chat_audioio {
class AgentManagement {
    enum class Step : uint8_t { idle, list, listBody, remove, create, createBody };
    Step step_{Step::idle};
    bool hume_{}, httpOwned_{};
    web::Buffer<128> id_;
    Http::Request<9216> request_{};
    Http::Chunk<1024> chunk_{};
    using Reply = websocket::WorkerEvent<SC_WS_MESSAGE_LIMIT>;
    Reply& reply_;
    uint32_t used_{};

    bool safeId(Text id) const {
        if (!id.size)
            return false;
        for (unsigned i = 0; i < id.size; ++i) {
            char c = id.data[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                  c == '_' || c == '.' || c == '~'))
                return false;
        }
        return true;
    }
    Status read(const Http& http) {
        auto r = http.read(chunk_);
        if (r.isErr())
            return Status::err(r.error());
        auto n = r.value().size;
        if (n) {
            if (n > sizeof(reply_.bytes) - used_)
                return Status::err(SC_LIMIT);
            detail::copy(reply_.bytes + used_, chunk_.data, n);
            used_ += n;
            return Status::ok({});
        }
        http.close();
        httpOwned_ = false;
        const bool list = step_ == Step::listBody;
        reply_.header = {list ? (hume_ ? SC_CHAT_HUME_FIND : SC_CHAT_ELEVEN_FIND)
                              : (hume_ ? SC_CHAT_HUME_ID : SC_CHAT_ELEVEN_ID),
                         used_};
        auto rc = detail::call(SC_CHAT_OPENAI_EVENT, &reply_, sizeof(sc_chat_event) + used_);
        if (rc.isErr())
            return rc;
        Text name{reinterpret_cast<const char*>(reply_.bytes), reply_.header.length};
        if ((!list || name.size) && !safeId(name))
            return Status::err(SC_INVALID);
        id_.clear();
        id_.append(name);
        if (!id_.good())
            return Status::err(SC_LIMIT);
        step_ = list ? (name.size ? Step::remove : Step::create) : Step::idle;
        return Status::ok({});
    }

  public:
    constexpr explicit AgentManagement(Reply& scratch) : reply_(scratch) {}
    bool active() const { return step_ != Step::idle; }
    Text id() const { return id_.text(); }
    void start(bool hume) {
        hume_ = hume;
        id_.clear();
        step_ = Step::list;
    }
    void close(const Http& http) {
        if (httpOwned_)
            http.close();
        httpOwned_ = false;
        step_ = Step::idle;
        used_ = 0;
        id_.clear();
    }
    Status advance(ConversationWorker& worker, const Http& http, Text token, Text instructions,
                   Text options) {
        if (step_ == Step::listBody || step_ == Step::createBody)
            return read(http);
        if (!token.size)
            return Status::err(SC_INVALID);
        web::Buffer<512> url;
        url.append(hume_ ? Text{"https://api.hume.ai/v0/evi/configs"}
                         : Text{"https://api.elevenlabs.io/v1/convai/agents"});
        auto method = Http::Method::get;
        Bytes body{};
        if (step_ == Step::list) {
            if (hume_)
                url.append("?name=Moddable");
        } else if (step_ == Step::remove) {
            method = Http::Method::remove;
            url.byte('/');
            url.append(id_.text());
        } else if (step_ == Step::create) {
            method = Http::Method::post;
            if (!hume_)
                url.append("/create");
            auto encoded = worker.encode(hume_ ? SC_HUME_CREATE : SC_ELEVEN_CREATE, instructions, options);
            if (encoded.isErr())
                return Status::err(encoded.error());
            body = encoded.value();
        } else
            return Status::err(SC_INVALID);
        if (!url.good())
            return Status::err(SC_LIMIT);
        auto opened = http.open(request_, method, url.text(), "application/json", token, body,
                                Http::Timeout::perOperation,
                                hume_ ? Http::Credential::humeKey : Http::Credential::elevenLabsKey);
        if (opened.isErr())
            return Status::err(opened.error());
        httpOwned_ = true;
        if (opened.value() < 200 || opened.value() >= 300) {
            close(http);
            return Status::err(SC_IO);
        }
        if (step_ == Step::remove) {
            http.close();
            httpOwned_ = false;
            step_ = Step::create;
        } else {
            used_ = 0;
            step_ = step_ == Step::list ? Step::listBody : Step::createBody;
        }
        return Status::ok({});
    }
};
} // namespace chat_audioio

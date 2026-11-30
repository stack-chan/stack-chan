#pragma once
#include "chat_audioio_wire.hpp"
#include "websocket_fifo.hpp"

namespace stackchan::chat_audioio {
// The SDK parser reports a completed Base64 scalar immediately. Partial input
// is published in aligned blocks only after outputRate / 2 bytes are available.
class OpenAiPcmStream {
    std::string pending_;
    size_t offset_{}, search_{}, previous_{};
    unsigned used_{};
    char quantum_[4]{};
    bool audio_{}, ended_{}, padding_{};

    bool locate(std::string_view text) {
        for (;;) {
            auto key = text.find("\"delta\"", search_);
            if (key == text.npos) {
                search_ = text.size() > 6 ? text.size() - 6 : 0;
                return false;
            }
            auto next = text.find_first_not_of(" \r\n\t", key + 7);
            if (next == text.npos)
                return false;
            if (text[next] == ':') {
                next = text.find_first_not_of(" \r\n\t", next + 1);
                if (next == text.npos)
                    return false;
                if (text[next] == '"') {
                    std::string prefix(text.substr(0, next + 1));
                    prefix += "\"}";
                    auto obj = JsonView::parse(prefix.data(), prefix.size());
                    if (obj.field("type").identifierEquals("response.output_audio.delta") &&
                        obj.field("delta").equals("\"\"")) {
                        audio_ = true;
                        offset_ = next + 1;
                        return true;
                    }
                }
            }
            search_ = key + 7;
        }
    }
    bool decode(char c) {
        if (padding_)
            return false;
        quantum_[used_++] = c;
        if (used_ != 4)
            return true;
        used_ = 0;
        const int a = digit(quantum_[0]), b = digit(quantum_[1]), d = digit(quantum_[2]),
                  e = digit(quantum_[3]);
        const bool pad1 = quantum_[2] == '=', pad2 = quantum_[3] == '=';
        if (a < 0 || b < 0 || (!pad1 && d < 0) || (!pad2 && e < 0) || (pad1 && !pad2) || (pad1 && (b & 15)) ||
            (pad2 && !pad1 && (d & 3)))
            return false;
        pending_ += char((a << 2) | (b >> 4));
        if (!pad1)
            pending_ += char((b << 4) | (d >> 2));
        if (!pad2)
            pending_ += char((d << 6) | e);
        padding_ = pad2;
        return true;
    }

  public:
    using Part = websocket::ProcessedText;
    static Part visit(void* context, std::string_view text, bool final, bool fresh) {
        auto& self = *static_cast<OpenAiPcmStream*>(context);
        return self.consume(text, final, fresh);
    }
    Part consume(std::string_view text, bool final, bool fresh) {
        if (fresh) {
            pending_.clear();
            offset_ = search_ = previous_ = used_ = 0;
            audio_ = ended_ = padding_ = false;
        }
        if (previous_) {
            pending_.erase(0, previous_);
            previous_ = 0;
        }
        if (!audio_ && !locate(text))
            return {};
        while (!ended_ && offset_ < text.size()) {
            char c = text[offset_++];
            if (c == '"') {
                if (used_ || pending_.size() % 2)
                    return {SC_WS_FAILED, {}};
                ended_ = true;
                break;
            }
            if (c == '\\') {
                if (offset_ == text.size()) {
                    --offset_;
                    break;
                }
                c = text[offset_++];
                if (c != '/')
                    return {SC_WS_FAILED, {}};
            }
            if (!decode(c))
                return {SC_WS_FAILED, {}};
        }
        if (final && (!ended_ || !JsonView::parse(text.data(), text.size()).valid()))
            return {SC_WS_FAILED, {}};
        if (ended_ || pending_.size() >= 12000)
            previous_ = pending_.size() & ~size_t(1);
        return {SC_WS_PCM, std::string_view(pending_).substr(0, previous_)};
    }
};

class DeepgramPcmStream {
    std::string pending_;
    size_t taken_{}, published_{};
    void reclaim() {
        if (published_) {
            pending_.erase(0, published_);
            published_ = 0;
        }
    }

  public:
    static websocket::ProcessedText binary(void* ctx, std::string_view data, bool final, bool fresh) {
        auto& s = *static_cast<DeepgramPcmStream*>(ctx);
        s.reclaim();
        if (fresh)
            s.taken_ = 0;
        s.pending_.append(data.substr(s.taken_));
        s.taken_ = data.size();
        if (final && s.pending_.size() % 2)
            return {SC_WS_FAILED, {}};
        if (s.pending_.size() >= 8000)
            s.published_ = s.pending_.size() & ~size_t(1);
        return {SC_WS_PCM, std::string_view(s.pending_).substr(0, s.published_)};
    }
    static websocket::ProcessedText text(void* ctx, std::string_view data, bool final, bool) {
        auto& s = *static_cast<DeepgramPcmStream*>(ctx);
        if (!final)
            return {};
        s.reclaim();
        if (s.pending_.empty() ||
            !JsonView::parse(data.data(), data.size()).field("type").identifierEquals("AgentAudioDone"))
            return {};
        s.published_ = s.pending_.size();
        return {0, s.pending_};
    }
};
} // namespace stackchan::chat_audioio

#pragma once
#include "chat_audioio_wire.hpp"
#include "websocket_fifo.hpp"
#include <array>

namespace stackchan::chat_audioio {
// Keep JSON control fields until FIN and release PCM without retaining the encoded scalar.
class AudioFragments {
    enum class Key : uint8_t { other, type, mimeType, data, delta, audio64 };
    struct Scope {
        Key key{};
        bool object{}, expectKey{}, pcmMime{};
    };
    using Inbox = websocket::WorkerInbox;
    std::array<Scope, 32> scopes_{};
    std::string metadata_, samples_;
    size_t depth_{}, start_{}, skip_{};
    uint32_t codec_{};
    unsigned quantumSize_{};
    char quantum_[4]{};
    bool inString_{}, escaped_{}, inAudio_{}, keyString_{}, rootAudio_{}, stripped_{}, padded_{};
    size_t threshold() const {
        if (codec_ == SC_WS_HUME_PCM)
            return 24000;
        if (codec_ == SC_WS_ELEVEN_PCM || codec_ == SC_WS_DEEPGRAM_PCM)
            return 8000;
        return 12000;
    }
    bool audioField(const Scope& scope) const {
        if (codec_ == SC_WS_OPENAI_PCM)
            return depth_ == 1 && rootAudio_ && scope.key == Key::delta;
        if (codec_ == SC_WS_GEMINI_PCM)
            return scope.pcmMime && scope.key == Key::data;
        if (codec_ == SC_WS_HUME_PCM)
            return rootAudio_ && scope.key == Key::data;
        return codec_ == SC_WS_ELEVEN_PCM && scope.key == Key::audio64;
    }
    static Key key(JsonView token) {
        if (token.identifierEquals("type"))
            return Key::type;
        if (token.identifierEquals("mimeType"))
            return Key::mimeType;
        if (token.identifierEquals("data"))
            return Key::data;
        if (token.identifierEquals("delta"))
            return Key::delta;
        if (token.identifierEquals("audio_base_64"))
            return Key::audio64;
        return Key::other;
    }
    bool publish(Inbox& inbox, bool last) {
        if (!last && samples_.size() < threshold())
            return true;
        size_t n = samples_.size() & ~size_t(1);
        if (last && n != samples_.size())
            return false;
        while (n) {
            size_t count = std::min(n, size_t(SC_WS_MESSAGE_LIMIT));
            if (!inbox.emit(SC_WS_PCM, {samples_.data(), count}))
                return false;
            samples_.erase(0, count);
            n -= count;
        }
        return true;
    }
    void sample(char byte) {
        if (skip_)
            --skip_;
        else
            samples_ += byte;
    }
    bool decode(char c) {
        if (padded_)
            return false;
        quantum_[quantumSize_++] = c;
        if (quantumSize_ != 4)
            return true;
        quantumSize_ = 0;
        int a = digit(quantum_[0]), b = digit(quantum_[1]), d = digit(quantum_[2]), e = digit(quantum_[3]);
        bool p = quantum_[2] == '=', q = quantum_[3] == '=';
        if (a < 0 || b < 0 || (!p && d < 0) || (!q && e < 0) || (p && !q) || (p && (b & 15)) ||
            (q && !p && (d & 3)))
            return false;
        sample(char((a << 2) | (b >> 4)));
        if (!p)
            sample(char((b << 4) | (d >> 2)));
        if (!q)
            sample(char((d << 6) | e));
        padded_ = q;
        return true;
    }
    bool text(Inbox& inbox, std::string_view data, bool final, bool fresh) {
        if (fresh) {
            metadata_.clear();
            depth_ = 0;
            inString_ = escaped_ = inAudio_ = keyString_ = rootAudio_ = stripped_ = false;
            if (codec_ != SC_WS_DEEPGRAM_PCM)
                samples_.clear();
        }
        for (char c : data) {
            if (inString_ && inAudio_) {
                if (escaped_) {
                    escaped_ = false;
                    if (c != '/' || !decode(c))
                        return false;
                    continue;
                }
                if (c == '\\') {
                    escaped_ = true;
                    continue;
                }
                if (c != '"') {
                    if (!decode(c))
                        return false;
                    if (samples_.size() >= SC_WS_MESSAGE_LIMIT && !publish(inbox, false))
                        return false;
                    continue;
                }
                if (skip_ || quantumSize_ || !publish(inbox, true))
                    return false;
                inString_ = inAudio_ = false;
                metadata_ += '"';
                continue;
            }
            if (metadata_.size() >= SC_WS_MESSAGE_LIMIT)
                return false;
            metadata_ += c;
            if (inString_) {
                if (escaped_) {
                    escaped_ = false;
                    continue;
                }
                if (c == '\\') {
                    escaped_ = true;
                    continue;
                }
                if (c != '"')
                    continue;
                inString_ = false;
                if (depth_ && scopes_[depth_ - 1].object) {
                    auto& scope = scopes_[depth_ - 1];
                    if (keyString_ || scope.key == Key::type || scope.key == Key::mimeType) {
                        auto token = JsonView::parse(metadata_.data() + start_, metadata_.size() - start_);
                        if (!token.valid())
                            return false;
                        if (keyString_) {
                            scope.key = key(token);
                            scope.expectKey = false;
                        } else if (scope.key == Key::mimeType)
                            scope.pcmMime = token.identifierEquals("audio/pcm;rate=24000");
                        else if (depth_ == 1)
                            rootAudio_ = token.identifierEquals(
                                codec_ == SC_WS_HUME_PCM ? "audio_output" : "response.output_audio.delta");
                    }
                }
                continue;
            }
            if (c == '"') {
                inString_ = true;
                start_ = metadata_.size() - 1;
                keyString_ = depth_ && scopes_[depth_ - 1].expectKey;
                if (depth_ && !keyString_ && audioField(scopes_[depth_ - 1])) {
                    stripped_ = inAudio_ = true;
                    skip_ = codec_ == SC_WS_HUME_PCM ? 44 : 0;
                    quantumSize_ = 0;
                    padded_ = false;
                }
            } else if (c == '{' || c == '[') {
                if (depth_ == scopes_.size())
                    return false;
                scopes_[depth_++] = {Key::other, c == '{', c == '{', false};
            } else if (c == '}' || c == ']') {
                if (!depth_ || scopes_[--depth_].object != (c == '}'))
                    return false;
            } else if (c == ',' && depth_ && scopes_[depth_ - 1].object)
                scopes_[depth_ - 1].expectKey = true;
        }
        if (inAudio_ && !publish(inbox, false))
            return false;
        if (!final)
            return true;
        auto json = JsonView::parse(metadata_.data(), metadata_.size());
        if (!json.valid() || inString_ || depth_)
            return false;
        if (codec_ == SC_WS_DEEPGRAM_PCM && json.field("type").identifierEquals("AgentAudioDone") &&
            !publish(inbox, true))
            return false;
        if (stripped_ && codec_ == SC_WS_OPENAI_PCM)
            return true;
        return inbox.emit(stripped_ ? SC_WS_AUDIO_METADATA : SC_WS_TEXT, metadata_);
    }

  public:
    explicit AudioFragments(uint32_t codec) : codec_(codec) {}
    static bool ingest(void* context, Inbox& inbox, unsigned opcode, std::string_view bytes, bool final,
                       bool fresh) {
        auto& parser = *static_cast<AudioFragments*>(context);
        if (opcode == 1)
            return parser.text(inbox, bytes, final, fresh);
        if (parser.codec_ != SC_WS_DEEPGRAM_PCM)
            return false;
        while (!bytes.empty()) {
            const auto n = std::min(bytes.size(), size_t(SC_WS_MESSAGE_LIMIT) - parser.samples_.size());
            parser.samples_.append(bytes.substr(0, n));
            bytes.remove_prefix(n);
            if (!parser.publish(inbox, false))
                return false;
        }
        return !final || !(parser.samples_.size() & 1);
    }
};
} // namespace stackchan::chat_audioio

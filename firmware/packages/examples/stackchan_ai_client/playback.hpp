#pragma once
#include "response_text.hpp"
#include <stackchan/json_view.hpp>
#include <stackchan/opus.hpp>
#include <stackchan/web_json.hpp>

namespace stackchan_ai {
class Playback {
    using Text = stackchan::Text;
    using Json = stackchan::JsonView;
    using WebJson = stackchan::web::WebJson;
    template <unsigned N> using Buffer = stackchan::web::Buffer<N>;

    static bool equal(Text a, Text b) {
        if (a.size != b.size)
            return false;
        unsigned i = 0;
        for (; i + 8 <= a.size; i += 8) {
            uint64_t left, right;
            __builtin_memcpy(&left, a.data + i, sizeof(left));
            __builtin_memcpy(&right, b.data + i, sizeof(right));
            if (left != right)
                return false;
        }
        return i == a.size || !__builtin_memcmp(a.data + i, b.data + i, a.size - i);
    }
    static Json scalar(WebJson event, const char* key) {
        auto value = event.field(key).raw();
        // The longest protocol discriminator fits even with every ASCII byte escaped as Unicode.
        return value.size <= 160 ? Json::parse(value.data, value.size) : Json{};
    }
    template <unsigned N> static bool decodeId(Buffer<N>& out, WebJson value) {
        const auto text = value.raw();
        if (text.size < 3 || text.size > 6 * N + 2 || text.data[0] != '"')
            return false;
        // The selector has validated the JSON. Plain strings can be copied as one span.
        const Text content{text.data + 1, text.size - 2};
        if (!hub::plainJsonText(content))
            return out.decode(text);
        out.clear();
        out.append(content);
        return out.good();
    }
    static bool sequenceNumber(Text raw, int& out) {
        if (!raw.size || raw.size > 10)
            return false;
        unsigned value = 0;
        for (unsigned i = 0; i < raw.size; ++i) {
            unsigned digit = static_cast<unsigned>(raw.data[i] - '0');
            if (digit > 9 || value > INT_MAX / 10 || (value == INT_MAX / 10 && digit > INT_MAX % 10))
                return false;
            value = value * 10 + digit;
        }
        out = static_cast<int>(value);
        return out > 0;
    }
    struct Attempt {
        Buffer<128> turn;
        Buffer<256> token;
        int sequence{};
        constexpr Attempt() = default;
        explicit Attempt(stackchan::web::ReserveBuffer reserve) : turn(reserve), token(reserve) {}
        bool matches(const Attempt& other) const {
            return sequence && sequence == other.sequence && equal(turn.text(), other.turn.text()) &&
                   equal(token.text(), other.token.text());
        }
    };
    struct Receipt {
        Attempt id;
        const char* error{};
    };

    Buffer<128> session_;
    Attempt active_;
    int stoppedThrough_{};
    bool receiving_{}, ending_{}, drained_{}, audioOwned_{}, codecOwned_{}, wrote_{};
    const char* error_{};
    Receipt history_[64]{};
    unsigned count_{}, next_{};
    Buffer<3584> ack_;

    stackchan::voice::Speaker speaker_;
    sc_opus_decode frame_{};
    stackchan::voice::MonoPcm<480> pcm_{24000, {}};

    bool readId(WebJson event, Attempt& id) const {
        Buffer<128> session{stackchan::web::ReserveBuffer{}};
        return decodeId(session, event.field("sessionId")) && session_.text().size &&
               equal(session.text(), session_.text()) &&
               sequenceNumber(event.field("sequence").raw(), id.sequence) &&
               decodeId(id.turn, event.field("turnId")) &&
               decodeId(id.token, event.field("deliveryAttemptToken"));
    }
    void closePlayer(bool abort) {
        if (audioOwned_) {
            if (abort)
                speaker_.runtime.abortPlayback();
            else
                speaker_.runtime.release();
            audioOwned_ = false;
        }
        if (codecOwned_) {
            stackchan::opus::close();
            codecOwned_ = false;
        }
    }
    void discard() {
        closePlayer(true);
        active_.sequence = 0;
        receiving_ = ending_ = drained_ = wrote_ = false;
        error_ = nullptr;
    }
    void fail(const char* reason) {
        error_ = reason;
        closePlayer(true);
    }
    void makeAck(const Attempt& id, const char* error) {
        ack_.clear();
        ack_.append("{\"type\":\"ensemble.playback.ack\",\"sessionId\":");
        hub::quoteIdentifier(ack_, session_.text());
        ack_.append(",\"turnId\":");
        hub::quoteIdentifier(ack_, id.turn.text());
        ack_.append(",\"deliveryAttemptToken\":");
        hub::quoteIdentifier(ack_, id.token.text());
        ack_.append(",\"sequence\":");
        char digits[10];
        unsigned n = 0;
        for (unsigned v = id.sequence; v; v /= 10)
            digits[n++] = char('0' + v % 10);
        while (n)
            ack_.byte(digits[--n]);
        if (error) {
            ack_.append(",\"status\":\"failed\",\"errorCode\":");
            unsigned length = 0;
            while (error[length])
                ++length;
            ack_.quote({error, length});
        } else {
            ack_.append(",\"status\":\"played\"");
        }
        ack_.byte('}');
    }

  public:
    bool begin(Text session) {
        if (session.data && session.size && equal(session_.text(), session))
            return true;
        stop();
        if (!session.data || !session.size || session.size > 128)
            return false;
        session_.append(session);
        return true;
    }
    void disconnect() {
        discard();
        ack_.clear();
    }
    void stop() {
        disconnect();
        session_.clear();
        count_ = next_ = 0;
        stoppedThrough_ = 0;
    }
    bool interrupt(WebJson event) {
        Attempt id{stackchan::web::ReserveBuffer{}};
        if (!readId(event, id))
            return false;
        if (active_.sequence == id.sequence && !active_.matches(id))
            return false;
        if (id.sequence > stoppedThrough_)
            stoppedThrough_ = id.sequence;
        if (active_.matches(id))
            discard();
        return true;
    }
    bool message(WebJson event) {
        Attempt id{stackchan::web::ReserveBuffer{}};
        if (!readId(event, id))
            return false;
        auto type = scalar(event, "type");
        if (type.identifierEquals("ensemble.playback.start")) {
            if (!scalar(event, "contentType").identifierEquals("audio/opus") ||
                !equal(event.field("sampleRate").raw(), "24000") ||
                !equal(event.field("frameDurationMs").raw(), "20"))
                return false;
            if (active_.sequence)
                return false; // Binary frames carry no ID to distinguish overlapping deliveries.
            if (id.sequence <= stoppedThrough_)
                return true;
            stackchan::detail::copy(&active_, &id, sizeof(id));
            receiving_ = true;
            codecOwned_ = stackchan::opus::open(24000, 20).isOk();
            if (!codecOwned_)
                fail("device_opus_open_failed");
            else {
                audioOwned_ = speaker_.runtime.acquire({1000, 48000}).isOk();
                if (!audioOwned_)
                    fail("device_player_open_failed");
            }
            return true;
        }
        if (!type.identifierEquals("ensemble.playback.end"))
            return false;
        for (unsigned i = 0; i < count_; ++i) {
            if (history_[i].id.matches(id)) {
                if (ack_.text().size)
                    return false;
                makeAck(id, history_[i].error);
                return ack_.good();
            }
        }
        if (active_.matches(id)) {
            receiving_ = false;
            ending_ = true;
        }
        return true;
    }
    void binary(stackchan::Bytes packet) {
        if (!receiving_ || error_)
            return;
        if (!packet.data || !packet.size || packet.size > sizeof(frame_.packet)) {
            fail("device_opus_packet_invalid");
            return;
        }
        frame_.length = packet.size;
        stackchan::detail::copy(frame_.packet, packet.data, packet.size);
        auto samples = stackchan::opus::decode(frame_);
        if (samples.isErr() || samples.value() != 480) {
            fail("device_opus_decode_failed");
            return;
        }
        stackchan::detail::copy(pcm_.samples, frame_.pcm, sizeof(pcm_.samples));
        if (speaker_.write(pcm_).isErr())
            fail("device_playback_write_failed");
        else
            wrote_ = true;
    }
    bool completing() const { return ending_ || ack_.text().size; }
    bool poll() {
        if (!ending_ || ack_.text().size)
            return true;
        if (!drained_) {
            if (!error_ && !wrote_)
                fail("device_playback_empty");
            if (!error_ && speaker_.runtime.drainPlayback().isErr())
                fail("device_playback_drain_failed");
            closePlayer(false);
            drained_ = true;
            // Process queued control and disconnect events on the next tick before publishing the receipt.
            return true;
        }
        makeAck(active_, error_);
        if (!ack_.good())
            return false;
        auto& receipt = history_[next_];
        stackchan::detail::copy(&receipt.id, &active_, sizeof(active_));
        receipt.error = error_;
        next_ = (next_ + 1) % 64;
        if (count_ < 64)
            ++count_;
        if (active_.sequence > stoppedThrough_)
            stoppedThrough_ = active_.sequence;
        discard();
        return true;
    }
    Text ack() const { return ack_.text(); }
    void sent() { ack_.clear(); }
};
} // namespace stackchan_ai

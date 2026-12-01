#pragma once
#include <stackchan/json_view.hpp>
#include <stackchan/opus.hpp>
#include <stackchan/web_json.hpp>

namespace stackchan_ai {
class Playback {
    using Text = stackchan::Text;
    using Json = stackchan::JsonView;
    template <unsigned N> using Buffer = stackchan::web::Buffer<N>;

    static bool equal(Text a, Text b) {
        return a.size == b.size && (!a.size || !__builtin_memcmp(a.data, b.data, a.size));
    }
    static Text raw(Json value) { return {value.data(), static_cast<uint32_t>(value.size())}; }
    struct Attempt {
        Buffer<128> turn;
        Buffer<256> token;
        int sequence{};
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
    bool activeAck_{};

    stackchan::voice::Speaker speaker_;
    sc_opus_decode frame_{};
    stackchan::voice::MonoPcm<480> pcm_{24000, {}};

    bool readId(Json event, Attempt& id) const {
        Buffer<128> session;
        return session.decode(raw(event.field("sessionId"))) && session_.text().size &&
               equal(session.text(), session_.text()) && event.field("sequence").integer(id.sequence) &&
               id.sequence > 0 && id.turn.decode(raw(event.field("turnId"))) && id.turn.text().size &&
               id.token.decode(raw(event.field("deliveryAttemptToken"))) && id.token.text().size;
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
        ack_.quote(session_.text());
        ack_.append(",\"turnId\":");
        ack_.quote(id.turn.text());
        ack_.append(",\"deliveryAttemptToken\":");
        ack_.quote(id.token.text());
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
        activeAck_ = false;
    }
    void stop() {
        disconnect();
        session_.clear();
        count_ = next_ = 0;
        stoppedThrough_ = 0;
    }
    bool interrupt(Json event) {
        Attempt id;
        if (!readId(event, id))
            return false;
        if (active_.sequence == id.sequence && !active_.matches(id))
            return false;
        if (id.sequence > stoppedThrough_)
            stoppedThrough_ = id.sequence;
        if (active_.matches(id)) {
            discard();
            if (activeAck_) {
                ack_.clear();
                activeAck_ = false;
            }
        }
        return true;
    }
    bool message(Json event) {
        Attempt id;
        if (!readId(event, id))
            return false;
        auto type = event.field("type");
        if (type.identifierEquals("ensemble.playback.start")) {
            int rate, ms;
            if (!event.field("contentType").identifierEquals("audio/opus") ||
                !event.field("sampleRate").integer(rate) || rate != 24000 ||
                !event.field("frameDurationMs").integer(ms) || ms != 20)
                return false;
            if (id.sequence <= stoppedThrough_) {
                receiving_ = false;
                return true;
            }
            if (active_.sequence)
                return false;
            active_ = id;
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
        activeAck_ = true;
        return ack_.good();
    }
    Text ack() const { return ack_.text(); }
    void sent() {
        if (activeAck_) {
            history_[next_] = {active_, error_};
            next_ = (next_ + 1) % 64;
            if (count_ < 64)
                ++count_;
            if (active_.sequence > stoppedThrough_)
                stoppedThrough_ = active_.sequence;
            discard();
            activeAck_ = false;
        }
        ack_.clear();
    }
};
} // namespace stackchan_ai

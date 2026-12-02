#include "../../../../core/conversation/usb_caption.hpp"
#include "stackchan/usb_audio_wire.hpp"
#include <algorithm>
#include <cstring>

namespace stackchan::usb {
namespace {
constexpr uint16_t hello = 1, helloAck = 2, failure = 3, micStart = 16, micStarted = 17, micStop = 18,
                   micStopped = 19, speakerStart = 32, speakerCredit = 33, speakerEnd = 34, speakerDone = 35,
                   speakerAbort = 36, speakerText = 37, mediaStatus = 48;
constexpr uint32_t capabilities = 0x3f | (1 << 9); // PCM, credit, 8/16/24 kHz, stream IDs.
constexpr uint32_t eventCapability = 1u << 10;
uint16_t u16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t u32(const uint8_t *p) { return uint32_t(u16(p)) | (uint32_t(u16(p + 2)) << 16); }
void put16(uint8_t *p, uint16_t n) {
    p[0] = uint8_t(n);
    p[1] = uint8_t(n >> 8);
}
void put32(uint8_t *p, uint32_t n) {
    put16(p, n);
    put16(p + 2, n >> 16);
}
} // namespace
uint32_t crc(const uint8_t *p, unsigned size) {
    uint32_t n = ~0u;
    while (size--) {
        n ^= *p++;
        for (int i = 0; i < 8; ++i)
            n = (n >> 1) ^ ((0u - (n & 1u)) & 0xedb88320u);
    }
    return ~n;
}
bool Dock::stop(bool abort) {
    bool ok = direction_ == Direction::none || audio_.finish(abort);
    if (direction_ == Direction::speaker) {
        lastSpeaker_ = id_;
        if (presentationStatus_ == MediaStatus::speaking)
            presentationStatus_ = MediaStatus::idle;
        if (captions_)
            captions_->clearCaption();
    }
    captionCount_ = 0;
    direction_ = Direction::none;
    id_ = 0;
    credit_ = rate_ = 0;
    return ok;
}
void Dock::reset() {
    stop(true);
    setStatus(MediaStatus::idle);
    if (events_ && limit_)
        events_->connection(false, false);
    eventsReady_ = false;
    filled_ = sent_ = length_ = limit_ = lastMic_ = 0;
    lastSpeaker_ = 0;
    ctlSequence_ = micSequence_ = rxSequence_ = 0;
}
void Dock::setStatus(MediaStatus status) {
    if (status == status_)
        return;
    status_ = status;
    presentationStatus_ = status;
    if (events_)
        events_->mediaStatusChanged(status);
}
unsigned Dock::accept(const uint8_t *p, unsigned n) {
    n = std::min(n, unsigned(sizeof(rx_)) - filled_);
    if (n)
        std::memcpy(rx_ + filled_, p, n);
    filled_ += n;
    return n;
}
void Dock::consume(unsigned n) {
    sent_ += std::min(n, pending());
    if (sent_ == length_)
        sent_ = length_ = 0;
}
void Dock::frame(uint8_t type, uint16_t flags, uint16_t id, uint32_t seq, uint32_t rate, const void *data,
                 unsigned size) {
    put16(tx_, 0x5343);
    tx_[2] = 2;
    tx_[3] = type;
    put16(tx_ + 4, flags);
    put16(tx_ + 6, id);
    put32(tx_ + 8, seq);
    put32(tx_ + 12, rate);
    put32(tx_ + 16, size);
    if (size && data != tx_ + header)
        std::memcpy(tx_ + header, data, size);
    put32(tx_ + header + size, crc(tx_, header + size));
    sent_ = 0;
    length_ = header + size + 4;
}
void Dock::control(uint16_t cmd, uint16_t id, uint32_t rate, const void *data, unsigned size) {
    frame(0, cmd, id, ctlSequence_++, rate, data, size);
}
bool Dock::sendEventChunk(uint16_t id, uint32_t sequence, uint16_t flags, const uint8_t* bytes,
                          unsigned size) {
    if (!eventsReady_ || pending() || !id || (flags & ~3u) || (sequence == 0) != bool(flags & 1u) ||
        size > micBytes || size > limit_ || (size && !bytes))
        return false;
    frame(6, flags, id, sequence, 0, bytes, size);
    return true;
}
void Dock::error(uint32_t code, uint16_t id) {
    uint8_t p[4];
    put32(p, code);
    control(failure, id, 0, p, 4);
}
void Dock::grant(uint32_t bytes) {
    uint8_t p[4];
    put32(p, bytes);
    credit_ += bytes;
    control(speakerCredit, id_, rate_, p, 4);
}
void Dock::handle(const uint8_t *p) {
    auto type = p[3];
    auto cmd = u16(p + 4);
    auto id = u16(p + 6);
    auto seq = u32(p + 8), rate = u32(p + 12), n = u32(p + 16);
    p += header;
    if (!type && cmd == hello) {
        if (id || n != 8 || u32(p) < micBytes || !(u32(p + 4) & (1 << 9))) {
            error(1, 0);
            return;
        }
        stop(true);
        setStatus(MediaStatus::idle);
        lastMic_ = 0;
        lastSpeaker_ = 0;
        limit_ = std::min(u32(p), uint32_t(maxPayload));
        uint8_t payload[8];
        put32(payload, limit_);
        constexpr uint32_t presentationCapabilities = (1u << 6) | (1u << 8) | (1u << 11);
        put32(payload + 4, capabilities | (events_ ? eventCapability : 0u) |
              (captions_ ? presentationCapabilities : 0u));
        control(helloAck, 0, 0, payload, 8);
        eventsReady_ = events_ && (u32(p + 4) & eventCapability);
        if (events_)
            events_->connection(true, eventsReady_);
        return;
    }
    if (!limit_)
        return;
    if (type == 6) {
        if (eventsReady_ && id && n <= limit_)
            events_->receive(id, seq, cmd, p, n);
        return;
    }
    if (type == 2) {
        if (direction_ != Direction::speaker || id != id_)
            return;
        if (rate != rate_ || !n || (n & 1) || n > limit_) {
            stop(true);
            error(2, id);
            return;
        }
        if (seq != rxSequence_) {
            stop(true);
            error(6, id);
            return;
        }
        if (n > credit_) {
            stop(true);
            error(2, id);
            return;
        }
        ++rxSequence_;
        credit_ -= n;
        for (unsigned i = 0; i < n / 2; ++i)
            pcm_[i] = int16_t(u16(p + i * 2));
        if (!audio_.write(pcm_, n / 2, rate)) {
            stop(true);
            error(4, id);
            return;
        }
        for (unsigned i = 0; i < captionCount_; ++i)
            captions_->showCaption(queuedCaptions_[i]);
        captionCount_ = 0;
        grant(n);
        return;
    }
    if (type)
        return;
    if (cmd == mediaStatus && captions_) {
        if (id || rate || n != 1 || p[0] > uint8_t(MediaStatus::error))
            error(1, id);
        else
            setStatus(static_cast<MediaStatus>(p[0]));
        return;
    }
    if (cmd == speakerText && captions_) {
        if (!id || (rate != 8000 && rate != 16000 && rate != 24000)) {
            error(1, id);
            return;
        }
        if (direction_ != Direction::speaker || id != id_) {
            if (direction_ != Direction::speaker && id == lastSpeaker_)
                error(1, id);
            return;
        }
        if (rate != rate_ || !n || n > 1024) {
            error(1, id);
            return;
        }
        if (captionCount_ == queuedCaptions_.size()) {
            error(8, id);
            return;
        }
        auto text = conversation::usbCaption({reinterpret_cast<const char*>(p), n});
        if (!text)
            error(1, id);
        else
            queuedCaptions_[captionCount_++] = std::move(*text);
        return;
    }
    if (cmd == micStart || cmd == speakerStart) {
        bool mic = cmd == micStart;
        if (!id || n || (mic ? rate != 16000 : rate != 8000 && rate != 16000 && rate != 24000)) {
            error(2, id);
            return;
        }
        Direction want = mic ? Direction::mic : Direction::speaker;
        if (direction_ != Direction::none) {
            if (direction_ != want || id_ != id || rate_ != rate)
                error(5, id);
            else if (mic)
                control(micStarted, id, rate);
            return;
        }
        if (!audio_.begin(mic)) {
            error(5, id);
            return;
        }
        direction_ = want;
        id_ = id;
        rate_ = rate;
        rxSequence_ = micSequence_ = 0;
        if (mic)
            control(micStarted, id, rate);
        else
            grant(limit_);
        return;
    }
    if (cmd == micStop || cmd == speakerEnd || cmd == speakerAbort) {
        bool mic = cmd == micStop;
        if (!id || n || (mic ? rate != 16000 : rate != 8000 && rate != 16000 && rate != 24000)) {
            error(2, id);
            return;
        }
        if (direction_ == (mic ? Direction::mic : Direction::speaker) && id == id_ && rate == rate_) {
            if (!stop(cmd == speakerAbort)) {
                error(4, id);
                return;
            }
            if (mic)
                lastMic_ = id;
            if (cmd != speakerAbort)
                control(mic ? micStopped : speakerDone, id, rate);
        } else if (mic && direction_ == Direction::none && id == lastMic_)
            control(micStopped, id, rate);
        return;
    }
    error(1, id);
}
void Dock::pump(bool capture) {
    if (pending())
        return;
    unsigned offset = 0;
    while (filled_ - offset >= 2) {
        const auto *p = rx_ + offset;
        if (u16(p) != 0x5343) {
            ++offset;
            continue;
        }
        const auto avail = filled_ - offset;
        if (avail < header)
            break;
        const auto n = u32(p + 16);
        if (p[2] != 2 || p[3] > 6 || n > maxPayload) {
            ++offset;
            continue;
        }
        if (avail < header + n + 4)
            break;
        if (u32(p + header + n) != crc(p, header + n)) {
            ++offset;
            continue;
        }
        handle(p);
        offset += header + n + 4;
        break;
    }
    if (offset) {
        filled_ -= offset;
        std::memmove(rx_, rx_ + offset, filled_);
    }
    if (capture && !pending() && direction_ == Direction::mic) {
        if (!audio_.read(pcm_, micBytes / 2)) {
            auto id = id_;
            stop(true);
            error(4, id);
            return;
        }
        for (unsigned i = 0; i < micBytes / 2; ++i)
            put16(tx_ + header + i * 2, uint16_t(pcm_[i]));
        frame(1, 0, id_, micSequence_++, 16000, tx_ + header, micBytes);
    }
}
} // namespace stackchan::usb

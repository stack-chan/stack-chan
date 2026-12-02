#pragma once
#include <cstddef>
#include <cstdint>
#include <array>
#include <string>

namespace stackchan::usb {
enum class MediaStatus : uint8_t { idle, recognizing, speaking, listening, connecting, error };
struct Audio {
    virtual bool begin(bool microphone) = 0;
    virtual bool read(int16_t *samples, unsigned count) = 0;
    virtual bool write(const int16_t *samples, unsigned count, unsigned rate) = 0;
    virtual bool finish(bool abort) = 0;

  protected:
    ~Audio() = default;
};
struct EventPort {
    virtual void mediaStatusChanged(MediaStatus) {}
    virtual void connection(bool connected, bool supportsEvents) = 0;
    virtual void receive(uint16_t id, uint32_t sequence, uint16_t flags, const uint8_t* bytes,
                         unsigned count) = 0;

  protected:
    ~EventPort() = default;
};
struct CaptionPort {
    virtual void showCaption(const std::string& text) = 0;
    virtual void clearCaption() = 0;
  protected:
    ~CaptionPort() = default;
};
class Dock {
  public:
    static constexpr unsigned maxPayload = 4096, header = 20, micBytes = 640;
    explicit Dock(Audio& audio, EventPort* events = nullptr, CaptionPort* captions = nullptr)
        : audio_(audio), events_(events), captions_(captions) {}
    ~Dock() { reset(); }
    Dock(const Dock &) = delete;
    // Incoming transport fragments may be smaller or larger than a protocol frame.
    unsigned accept(const uint8_t *data, unsigned size);
    // Produce one bounded control or microphone frame, retaining bytes until consumed.
    void pump(bool capture);
    const uint8_t *output() const { return tx_ + sent_; }
    unsigned pending() const { return length_ - sent_; }
    unsigned space() const { return sizeof(rx_) - filled_; }
    void consume(unsigned n);
    void reset();
    MediaStatus displayStatus() const {
        return direction_ == Direction::speaker ? MediaStatus::speaking : presentationStatus_;
    }
    void abortAudio() { stop(true); }
    bool sendEventChunk(uint16_t id, uint32_t sequence, uint16_t flags, const uint8_t* bytes, unsigned size);

  private:
    enum class Direction { none, mic, speaker };
    Audio &audio_;
    EventPort* events_;
    CaptionPort* captions_;
    std::array<std::string, 16> queuedCaptions_;
    unsigned captionCount_{};
    MediaStatus status_{}, presentationStatus_{};
    void setStatus(MediaStatus status);
    uint16_t lastSpeaker_{};
    bool eventsReady_{};
    alignas(4) uint8_t rx_[header + maxPayload + 4]{};
    uint8_t tx_[header + micBytes + 4]{};
    int16_t pcm_[maxPayload / 2]{};
    unsigned filled_{}, length_{}, sent_{};
    uint32_t limit_{}, rate_{}, rxSequence_{}, micSequence_{}, ctlSequence_{}, credit_{};
    uint16_t id_{}, lastMic_{};
    Direction direction_{};
    void frame(uint8_t type, uint16_t flags, uint16_t id, uint32_t sequence, uint32_t rate, const void *,
               unsigned size);
    void control(uint16_t command, uint16_t id = 0, uint32_t rate = 0, const void *data = nullptr,
                 unsigned size = 0);
    void error(uint32_t code, uint16_t id);
    void grant(uint32_t amount);
    void handle(const uint8_t *);
    bool stop(bool abort);
};
uint32_t crc(const uint8_t *data, unsigned size);
} // namespace stackchan::usb

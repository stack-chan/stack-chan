#pragma once
#include <cstddef>
#include <cstdint>

namespace stackchan::live {
class Duplex {
  public:
    Duplex() = default;
    Duplex(const Duplex&) = delete;
    Duplex& operator=(const Duplex&) = delete;
    ~Duplex() { close(); }
    bool reserve(unsigned volume);
    bool start();
    void close();
    void mute(bool value);
    bool read(int16_t (&pcm)[320]);
    bool write(const int16_t* mono, size_t samples);
    unsigned referenceLevel() const;
    bool healthy() const;

  private:
    struct Device;
    Device* device_{};
};
} // namespace stackchan::live

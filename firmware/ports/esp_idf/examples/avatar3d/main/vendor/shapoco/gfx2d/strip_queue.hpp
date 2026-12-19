#ifndef SHAPOGFX2D_STRIP_QUEUE_HPP
#define SHAPOGFX2D_STRIP_QUEUE_HPP

// StripQueue: a frame sent to the panel as a stream of small strips.
//
// Instead of two tall strip buffers, a ring of a few short ones (4 to 8 rows
// each): a strip is acquired, drawn and committed, and the queue hands the
// committed strips to the platform's transfer (DMA) in the order of their
// rows, whichever core finished first. A strip is free again when the
// platform reports it sent. The queue itself knows no platform: it is given
// a StripPort.
//
//   StripQueue q;
//   q.init({PixelFormat::RGB565_SWAPPED, 320, 8, 8, pixels, port});
//   every frame, on every core that draws:
//     q.beginFrame(0, 0, 320, 240);      // once, before the cores start
//     Strip s;
//     for (;;) {
//       StripStatus st = q.acquire(s);
//       if (st == StripStatus::DONE) break;
//       if (st == StripStatus::BUSY) { q.waitFree(); continue; }
//       ... draw the rows s.y .. s.y + s.target.height - 1 into s.target ...
//       q.commit(s);
//     }
//   from the completion interrupt or callback of the transfer: q.sent();
//
// Header only, so that sent() can be compiled into an interrupt handler
// wherever the platform wants it (IRAM, RAM).

#include <cstddef>
#include <cstdint>

#include "shapoco/gfx2d/pixel.hpp"
#include "shapoco/gfx2d/surface.hpp"

namespace shapoco::gfx2d {

// Rows of a frame, acquired from a StripQueue
struct Strip {
  Surface target;  // target.height rows, target.width the frame's width
  int16_t x, y;    // of its first pixel on the screen
  uint8_t slot;    // of the queue
  bool first;      // of its frame: the port sets the panel's window before it
  bool last;       // of its frame

  size_t bytes() const { return (size_t)target.stride * (size_t)target.height; }
};

// The platform's side of a StripQueue
struct StripPort {
  // A critical section among everything that calls the queue: the cores that
  // draw and the context sent() is called from (so on most targets it
  // disables interrupts, and on two cores it is a spinlock as well). Both may
  // be null when one thread does everything and sent() is called from it.
  void (*lock)(void *user) = nullptr;
  void (*unlock)(void *user) = nullptr;
  // Start the transfer of a strip, or queue it in the driver, and return at
  // once. Called in the order of the rows, outside the critical section, and
  // never for two strips at a time; from commit(), and from sent() too when
  // maxInFlight is less than the number of strips.
  void (*send)(void *user, const Strip &strip) = nullptr;
  // Block until sent() may have been called (a semaphore, WFE, a yield);
  // null: StripQueue::waitFree() returns at once and the caller spins
  void (*wait)(void *user) = nullptr;
  void *user = nullptr;
  // Strips send() may have been called for and sent() not yet: 1 for a
  // transfer that takes one buffer at a time (a DMA channel with a completion
  // interrupt), the number of strips or more for a driver with a queue of its
  // own
  int maxInFlight = 1;
};

enum class StripStatus : uint8_t {
  ACQUIRED,  // a strip to draw
  BUSY,      // none is free now: try again after waitFree()
  DONE,      // every row of the frame has been taken
};

class StripQueue {
 public:
  static constexpr int STRIPS_MAX = 32;

  struct Config {
    PixelFormat format;
    int16_t width;   // of the widest frame
    int16_t rows;    // per strip
    int16_t strips;  // 2 .. STRIPS_MAX; a core that draws holds one
    void *pixels;    // pixelBytes(format, width, rows, strips) bytes, as the
                     // platform's transfer wants them (DMA capable, aligned)
    StripPort port;
  };

  static constexpr size_t pixelBytes(PixelFormat format, int width, int rows, int strips) {
    return surfaceBytes(format, width, rows) * (size_t)strips;
  }

  bool init(const Config &cfg) {
    initialized_ = false;
    if (cfg.width <= 0 || cfg.rows <= 0 || cfg.rows > 255 || cfg.strips < 2 || cfg.strips > STRIPS_MAX ||
        !cfg.pixels || !cfg.port.send || (cfg.port.lock == nullptr) != (cfg.port.unlock == nullptr)) {
      return false;
    }
    cfg_ = cfg;
    if (cfg_.port.maxInFlight < 1) cfg_.port.maxInFlight = 1;
    stripBytes_ = surfaceBytes(cfg.format, cfg.width, cfg.rows);
    allocSlot_ = sendSlot_ = 0;
    busy_ = unsent_ = inFlight_ = 0;
    pumping_ = false;
    nextY_ = endY_ = 0;
    for (Slot &s : slots_) s = {};
    initialized_ = true;
    return true;
  }

  bool isInitialized() const { return initialized_; }
  PixelFormat format() const { return cfg_.format; }
  int16_t width() const { return cfg_.width; }
  int16_t rows() const { return cfg_.rows; }
  int16_t strips() const { return cfg_.strips; }

  // The next frame: the rows y .. y + h - 1 of the screen, w pixels from x.
  // Strips of the frame before may still be on their way; they go first.
  // False (and a frame of no rows) when w exceeds the queue's width.
  bool beginFrame(int16_t x, int16_t y, int16_t w, int16_t h) {
    const bool ok = initialized_ && w > 0 && w <= cfg_.width && h > 0;
    lock();
    frameX_ = x;
    frameW_ = ok ? w : 0;
    nextY_ = y;
    endY_ = ok ? y + h : y;
    frameStarted_ = false;
    unlock();
    return ok;
  }

  // The next rows of the frame, with a buffer to draw them into
  StripStatus acquire(Strip &strip) {
    lock();
    StripStatus r;
    if (nextY_ >= endY_) {
      r = StripStatus::DONE;
    } else if (busy_ >= cfg_.strips) {
      r = StripStatus::BUSY;
    } else {
      const int slot = allocSlot_;
      allocSlot_ = next(slot);
      busy_++;
      unsent_++;
      Slot &s = slots_[slot];
      const int rows = endY_ - nextY_ < cfg_.rows ? endY_ - nextY_ : cfg_.rows;
      s.x = frameX_;
      s.y = (int16_t)nextY_;
      s.width = frameW_;
      s.rows = (uint8_t)rows;
      s.flags = (uint8_t)((frameStarted_ ? 0 : FIRST) | (nextY_ + rows >= endY_ ? LAST : 0));
      frameStarted_ = true;
      nextY_ += rows;
      stripOf(slot, strip);
      r = StripStatus::ACQUIRED;
    }
    unlock();
    return r;
  }

  // The strip is drawn: it is sent once every strip above it has been
  void commit(const Strip &strip) {
    lock();
    slots_[strip.slot].flags |= READY;
    pump();
    unlock();
  }

  // The platform's report that a strip has left (they leave in the order
  // they were sent in); its buffer is free again
  void sent() {
    lock();
    busy_--;
    inFlight_--;
    pump();
    unlock();
  }

  // After StripStatus::BUSY: wait for a strip to come free, as the port can
  void waitFree() {
    if (cfg_.port.wait) cfg_.port.wait(cfg_.port.user);
  }

  // Nothing acquired that has not been sent (strips being drawn count)
  bool idle() {
    lock();
    const bool r = busy_ == 0;
    unlock();
    return r;
  }

  // Wait until idle(): before the panel is used some other way
  void flush() {
    while (!idle()) waitFree();
  }

 private:
  enum : uint8_t { READY = 1, FIRST = 2, LAST = 4 };
  struct Slot {
    int16_t x, y, width;
    uint8_t rows, flags;
  };

  void lock() {
    if (cfg_.port.lock) cfg_.port.lock(cfg_.port.user);
  }
  void unlock() {
    if (cfg_.port.unlock) cfg_.port.unlock(cfg_.port.user);
  }
  int next(int slot) const { return slot + 1 == cfg_.strips ? 0 : slot + 1; }

  void stripOf(int slot, Strip &strip) const {
    const Slot &s = slots_[slot];
    strip.target = makeSurface(cfg_.format, s.width, s.rows, (uint8_t *)cfg_.pixels + (size_t)slot * stripBytes_);
    strip.x = s.x;
    strip.y = s.y;
    strip.slot = (uint8_t)slot;
    strip.first = (s.flags & FIRST) != 0;
    strip.last = (s.flags & LAST) != 0;
  }

  // Hand the strips at the head that are drawn to the port, in order. Called
  // and left with the lock held; send() runs without it, and whoever comes by
  // meanwhile leaves the rest to the one who is sending.
  void pump() {
    if (pumping_) return;
    pumping_ = true;
    while (unsent_ > 0 && (slots_[sendSlot_].flags & READY) && inFlight_ < cfg_.port.maxInFlight) {
      Strip strip;
      stripOf(sendSlot_, strip);
      slots_[sendSlot_].flags &= (uint8_t)~READY;
      sendSlot_ = next(sendSlot_);
      unsent_--;
      inFlight_++;
      unlock();
      cfg_.port.send(cfg_.port.user, strip);
      lock();
    }
    pumping_ = false;
  }

  Config cfg_ = {};
  size_t stripBytes_ = 0;
  bool initialized_ = false;
  // All below under the port's lock
  Slot slots_[STRIPS_MAX] = {};
  int allocSlot_ = 0, sendSlot_ = 0;  // the next to acquire, the next to send
  int busy_ = 0;      // acquired and not yet sent()
  int unsent_ = 0;    // acquired and not yet given to send()
  int inFlight_ = 0;  // given to send() and not yet sent()
  bool pumping_ = false;
  bool frameStarted_ = false;
  int16_t frameX_ = 0, frameW_ = 0;
  int nextY_ = 0, endY_ = 0;
};

}  // namespace shapoco::gfx2d

#endif

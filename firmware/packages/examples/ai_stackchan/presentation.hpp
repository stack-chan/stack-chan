#pragma once
#include <stdint.h>

namespace ai_stackchan {
template <class Ui> class Presentation {
    Ui& ui_;
    uint32_t generation_{1}, turn_{}, pending_{};
    uint64_t nextLip_{};
    bool previousMotion_{}, quiet_{}, recording_{}, awaiting_{}, mouth_{}, heart_{};

    void heart(bool visible) {
        if (heart_ != visible) {
            heart_ = visible;
            ui_.heart(visible);
        }
    }
    void quiet() {
        if (!quiet_) {
            previousMotion_ = ui_.motion();
            quiet_ = true;
            ui_.motion(false);
            ui_.mouth(false);
        }
        heart(false);
        ui_.hideBalloon();
        ui_.doubtful();
    }
    void idle() {
        if (recording_ || awaiting_ || pending_ || turn_)
            return;
        if (quiet_) {
            stopLip();
            ui_.mouth(false);
            ui_.motion(previousMotion_);
            quiet_ = false;
        }
        heart(false);
        ui_.neutral();
    }
    void stopLip() {
        if (nextLip_) {
            nextLip_ = 0;
            mouth_ = false;
            ui_.mouth(false);
        }
    }

  public:
    explicit Presentation(Ui& ui) : ui_(ui) {}
    uint32_t generation() const { return generation_; }
    void press() {
        if (recording_)
            return;
        recording_ = true;
        heart(!quiet_);
        ui_.happy();
    }
    void release() {
        if (!recording_)
            return;
        recording_ = false;
        ++pending_;
        quiet();
    }
    void transcript(uint32_t generation, bool hasText) {
        if (generation != generation_)
            return;
        if (pending_)
            --pending_;
        awaiting_ = hasText;
        idle();
    }
    void started(uint32_t generation, uint32_t turn) {
        if (generation != generation_ || !turn)
            return;
        if (turn_ != turn)
            stopLip();
        awaiting_ = false;
        turn_ = turn;
        quiet();
    }
    void synthesis(uint32_t generation, uint32_t turn, uint64_t nowMs) {
        if (generation == generation_ && turn && turn_ == turn && quiet_ && !nextLip_)
            nextLip_ = nowMs + 100;
    }
    void tick(uint64_t nowMs) {
        if (!nextLip_ || nowMs < nextLip_)
            return;
        mouth_ = !mouth_;
        ui_.mouth(mouth_);
        nextLip_ = nowMs + 100;
    }
    void synthesisClosed(uint32_t generation, uint32_t turn) {
        if (generation == generation_ && turn_ == turn)
            stopLip();
    }
    void ended(uint32_t generation, uint32_t turn) {
        if (generation != generation_ || turn_ != turn)
            return;
        stopLip();
        turn_ = 0;
        idle();
    }
    void reset() {
        if (!++generation_)
            ++generation_;
        recording_ = awaiting_ = false;
        pending_ = turn_ = 0;
        idle();
    }
    void supersede() {
        if (!++generation_)
            ++generation_;
        stopLip();
        recording_ = awaiting_ = false;
        pending_ = turn_ = 0;
    }
};
} // namespace ai_stackchan

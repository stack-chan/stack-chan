#pragma once
#include "stackchan/mod.hpp"
namespace default_behavior {
using namespace stackchan;
inline Text effect(Emotion mood) {
    switch (mood) {
    case Emotion::happy:
        return "heart";
    case Emotion::angry:
        return "angry";
    case Emotion::sad:
        return "tear";
    case Emotion::hot:
        return "sweat";
    case Emotion::sleepy:
        return "sleepy";
    default:
        return {};
    }
}
class Reactions {
    uint32_t random_ = 0x486932bu;
    float between(float lo, float hi) {
        random_ ^= random_ << 13;
        random_ ^= random_ >> 17;
        random_ ^= random_ << 5;
        return lo + (hi - lo) * (float(random_ >> 8) / 16777216.f);
    }
    Emotion selected_ = Emotion::neutral, current_ = Emotion::neutral, imu_ = Emotion::neutral;
    uint32_t imuAt_{}, petAt_{}, lookAt_ = 5000, nextMove_{}, forward_{}, backward_{};
    bool wasForward_{}, wasBackward_{}, following_{}, torque_{}, petMotion_{}, servoTest_{};
    unsigned step_{}, preparePet_{};
    Text feedback_{};
    sc_pose original_{}, up_{}, left_{}, right_{};
    bool (*faceOverride_)(){};
    void setMood(StackchanContext& ctx, Emotion mood) {
        current_ = mood;
        if (faceOverride_ && faceOverride_())
            return;
        ctx.face.setEmotion(mood);
        auto key = effect(mood);
        if (key.size)
            ctx.ui.addEffect(key);
        else
            ctx.ui.removeEffect();
    }
    void release(StackchanContext& ctx) {
        if (torque_)
            ctx.motion.setTorque(false);
        torque_ = false;
    }

  public:
    void setFaceOverride(bool (*active)()) { faceOverride_ = active; }
    void select(StackchanContext& ctx, Emotion mood) {
        selected_ = mood;
        imuAt_ = petAt_ = 0;
        setMood(ctx, mood);
    }
    bool following() const { return following_; }
    void toggleFollow(StackchanContext& ctx) {
        if (preparePet_ || servoTest_ || petMotion_)
            return;
        if (ctx.motion.setTorque(!following_).isErr()) {
            ctx.ui.showBalloon("servo error");
            return;
        }
        torque_ = following_ = !following_;
        if (!following_)
            ctx.motion.lookAway();
        feedback_ = following_ ? Text("looking") : Text("look away");
    }
    void servo(StackchanContext& ctx, uint32_t now) {
        if (preparePet_ || servoTest_ || petMotion_)
            return;
        following_ = false;
        ctx.motion.lookAway();
        if (ctx.motion.setTorque(true).isErr()) {
            ctx.ui.showBalloon("servo error");
            return;
        }
        torque_ = servoTest_ = true;
        step_ = 0;
        nextMove_ = now;
        feedback_ = "moving...";
    }
    void imu(StackchanContext& ctx, unsigned code, uint32_t now) {
        imu_ = code == SC_SHAKE ? Emotion::hot : code == SC_UPSIDE_DOWN ? Emotion::sad : Emotion::angry;
        imuAt_ = now + 5000;
        setMood(ctx, imu_);
    }
    void panel(StackchanContext& ctx, const InputEvent& e, uint32_t now) {
        if (e.code == SC_FORWARD_SWIPE) {
            wasForward_ = true;
            forward_ = e.ticks;
        } else if (e.code == SC_BACKWARD_SWIPE) {
            wasBackward_ = true;
            backward_ = e.ticks;
        } else
            return;
        if (!wasForward_ || !wasBackward_ || e.ticks - forward_ > 1500 || e.ticks - backward_ > 1500)
            return;
        wasForward_ = wasBackward_ = false;
        petAt_ = now + 5000;
        setMood(ctx, Emotion::happy);
        if (preparePet_ || petMotion_ || servoTest_ || following_)
            return;
        preparePet_ = 1;
    }
    bool preparePet(StackchanContext& ctx, uint32_t now) {
        if (!preparePet_)
            return false;
        if (preparePet_ == 1) {
            auto position = ctx.motion.getPose();
            original_ = position.isOk() ? position.value() : sc_pose{};
            ++preparePet_;
            return true;
        }
        if (preparePet_ == 2) {
            if (ctx.motion.setTorque(true).isErr())
                preparePet_ = 0;
            else {
                torque_ = true;
                ++preparePet_;
            }
            return true;
        }
        preparePet_ = 0;
        up_ = original_;
        up_.seconds = .22f;
        up_.pitch -= between(.314f, .393f);
        if (up_.pitch < -.7854f)
            up_.pitch = -.7854f;
        left_ = right_ = up_;
        float yaw = between(.21f, .314f) * (between(0, 1) < .5f ? -1.f : 1.f);
        left_.yaw += yaw;
        right_.yaw -= yaw;
        auto clamp = [](float v) { return v < -.524f ? -.524f : v > .524f ? .524f : v; };
        left_.yaw = clamp(left_.yaw);
        right_.yaw = clamp(right_.yaw);
        petMotion_ = true;
        step_ = 0;
        nextMove_ = now;
        return true;
    }
    bool feedback(StackchanContext& ctx) {
        if (!feedback_.size)
            return false;
        auto msg = feedback_;
        feedback_ = {};
        ctx.ui.showBalloon(msg);
        return true;
    }
    void tick(StackchanContext& ctx, uint32_t now) {
        if (imuAt_ && int32_t(now - imuAt_) >= 0) {
            imuAt_ = 0;
            if (current_ == imu_)
                setMood(ctx, petAt_ ? Emotion::happy : selected_);
        }
        if (petAt_ && int32_t(now - petAt_) >= 0) {
            petAt_ = 0;
            if (current_ == Emotion::happy)
                setMood(ctx, imuAt_ ? imu_ : selected_);
        }
        if (int32_t(now - lookAt_) >= 0) {
            lookAt_ = now + 5000;
            if (following_)
                ctx.motion.lookAt({between(.4f, 1), between(-.4f, .4f), between(-.02f, .2f)});
            else
                ctx.motion.lookAway();
        }
        if ((!servoTest_ && !petMotion_) || int32_t(now - nextMove_) < 0)
            return;
        if (servoTest_) {
            constexpr sc_pose rotations[] = {{.523599f, 0, 0, .5f},
                                             {-.523599f, 0, 0, .5f},
                                             {0, .098175f, 0, .5f},
                                             {0, -.523599f, 0, .5f},
                                             {0, 0, 0, .5f}};
            if (step_ == 5 || ctx.motion.setPose(rotations[step_]).isErr()) {
                if (step_ == 5)
                    ctx.ui.hideBalloon();
                else
                    ctx.ui.showBalloon("servo error");
                servoTest_ = false;
                release(ctx);
                return;
            }
            ++step_;
            nextMove_ = now + 1000;
        } else {
            if (step_ == 5 && petAt_)
                return;
            if (step_ == 6) {
                petMotion_ = false;
                release(ctx);
                return;
            }
            sc_pose p = step_ == 1 || step_ == 3 ? left_ : step_ == 2 ? right_ : step_ == 5 ? original_ : up_;
            if (step_ == 3)
                p.yaw = original_.yaw + (p.yaw - original_.yaw) * .55f;
            p.seconds = .22f;
            ctx.motion.setPose(p);
            ++step_;
            nextMove_ = now + 220;
        }
    }
    void close(StackchanContext& ctx) {
        ctx.motion.lookAway();
        release(ctx);
        following_ = servoTest_ = petMotion_ = false;
        preparePet_ = 0;
        imuAt_ = petAt_ = 0;
    }
};
} // namespace default_behavior

#pragma once
#include "reactions.hpp"
#include <stackchan/live.hpp>
#include <stackchan/temporary_motion.hpp>

namespace stackchan::live {
constexpr sc_live_subscription decisions{
    R"([{"type":"decisions","event_type":"session.input_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"Choose the robot's expression while listening to the user. Use neutral unless the words clearly call for a reaction.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"gesture","instructions":"Choose nod only for a clear moment of acknowledgment while listening to the user. Otherwise choose none.","choices":[{"value":"none"},{"value":"nod"}]}]}},{"type":"decisions","event_type":"session.output_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"Choose the robot's expression while speaking to the user. Use neutral unless the words clearly call for a reaction.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"gesture","instructions":"Choose nod only for a clear moment of acknowledgment while speaking to the user. Otherwise choose none.","choices":[{"value":"none"},{"value":"nod"}]}]}}])",
    {"session.input_transcript.delta", "session.output_transcript.delta", "decision.event"},
    {paths[0], paths[1], paths[2], paths[3], paths[4], paths[5], paths[6], paths[7], paths[8], paths[9]}};

class DecisionMode {
    Reactions history_;
    sc_live_event event_{};
    sc_pose previous_{};
    uint64_t deadline_{}, nextNod_{};
    bool moved_{}, returning_{}, changedFace_{};
    Emotion emotion_{};

    void advance(uint64_t now) {
        if (!moved_ || now < deadline_)
            return;
        if (!returning_) {
            temporary_motion::setPose(previous_);
            returning_ = true;
            deadline_ = now + 180;
        } else if (temporary_motion::end().isOk()) {
            returning_ = moved_ = false;
        }
    }
    void react(StackchanContext& ctx, Reaction reaction, uint64_t now) {
        if (reaction.changeExpression && (!changedFace_ || emotion_ != reaction.emotion) &&
            ctx.face.setEmotion(reaction.emotion).isOk()) {
            changedFace_ = true;
            emotion_ = reaction.emotion;
        }
        if (!reaction.nod || moved_ || now < nextNod_)
            return;
        auto pose = ctx.motion.getPose();
        if (pose.isErr() || temporary_motion::begin().isErr())
            return;
        previous_ = pose.value();
        previous_.seconds = .18f;
        auto tilt = previous_;
        tilt.pitch += .12f;
        moved_ = true;
        nextNod_ = now + 1500;
        deadline_ = temporary_motion::setPose(tilt).isOk() ? now + 180 : now;
    }

  public:
    uint32_t tick(StackchanContext& ctx, bool connected) {
        auto clock = ctx.lifecycle.epochMilliseconds();
        if (clock.isErr())
            return 100;
        auto now = clock.value();
        advance(now);
        if (connected) {
            auto got = nextEvent(event_);
            if (got.isErr()) {
                if (got.error() == SC_LIMIT) {
                    history_.clear();
                    return 1;
                }
                return 100;
            }
            if (event_.present) {
                react(ctx, history_.consume(event_), now);
                return 1;
            }
        }
        if (!moved_ || deadline_ >= now + 100)
            return 100;
        return deadline_ > now ? uint32_t(deadline_ - now) : 1;
    }
    void reset(StackchanContext& ctx, bool unloading) {
        history_.clear();
        if (changedFace_)
            ctx.face.setEmotion(Emotion::neutral);
        changedFace_ = false;
        if (moved_ && unloading) {
            if (!returning_)
                temporary_motion::setPose(previous_);
            temporary_motion::end();
            moved_ = returning_ = false;
        }
    }
};
} // namespace stackchan::live

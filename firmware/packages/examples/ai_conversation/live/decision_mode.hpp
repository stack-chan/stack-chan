#pragma once
#include "reactions.hpp"
#include <stackchan/live.hpp>
#include <stackchan/scene.hpp>
#include <stackchan/temporary_motion.hpp>

namespace stackchan::live {
constexpr sc_live_subscription decisions{
    R"([{"type":"decisions","event_type":"session.input_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"React to clear emotion in this utterance, otherwise neutral.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"gesture","instructions":"Nod for agreement, otherwise none.","choices":[{"value":"none"},{"value":"nod"}]},{"type":"choice","name":"hands","instructions":"Use clap for celebration, think for reflection, janken for rock paper scissors, props only on explicit topic or request. Otherwise none.","choices":[{"value":"none"},{"value":"clap"},{"value":"think"},{"value":"janken"},{"value":"book"},{"value":"guitar"},{"value":"mug"},{"value":"camera"}]}]}},{"type":"decisions","event_type":"session.output_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"React to clear emotion in this utterance, otherwise neutral.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"gesture","instructions":"Nod for agreement, otherwise none.","choices":[{"value":"none"},{"value":"nod"}]},{"type":"choice","name":"hands","instructions":"Use clap for celebration, think for reflection, janken for rock paper scissors, props only on explicit topic or request. Otherwise none.","choices":[{"value":"none"},{"value":"clap"},{"value":"think"},{"value":"janken"},{"value":"book"},{"value":"guitar"},{"value":"mug"},{"value":"camera"}]}]}}])",
    {"session.input_transcript.delta", "session.output_transcript.delta", "decision.event"},
    {paths[0], paths[1], paths[2], paths[3], paths[4], paths[5], paths[6], paths[7], paths[8], paths[9],
     paths[10]}};

class DecisionMode {
    Reactions history_;
    sc_live_event event_{};
    sc_pose previous_{};
    enum Cue : uint8_t { Start = 1, Return, Release, Finish };
    Reaction pending_{};
    uint64_t nextNeck_{}, nextHands_{};
    bool running_{}, moved_{}, returning_{}, changedFace_{}, hand_{}, prop_{};

    void restore() {
        if (moved_ && !returning_)
            returning_ = temporary_motion::setPose(previous_).isOk();
    }
    void release() {
        restore();
        if (moved_ && temporary_motion::end().isOk())
            returning_ = moved_ = false;
    }
    void clear(StackchanContext& ctx) {
        release();
        if (hand_)
            ctx.ui.setHandAnimation("");
        if (prop_)
            ctx.ui.playHandProp("");
        if (changedFace_)
            ctx.face.setEmotion(Emotion::neutral);
        changedFace_ = hand_ = prop_ = running_ = false;
    }
    bool acquire(StackchanContext& ctx) {
        // Match the host scene path: M5Base cannot read a pose with the rail off.
        if (temporary_motion::begin().isErr())
            return false;
        moved_ = returning_ = true;
        auto pose = ctx.motion.getPose();
        if (pose.isErr()) {
            release();
            return false;
        }
        previous_ = pose.value();
        previous_.seconds = .32f;
        return true;
    }
    void start(StackchanContext& ctx) {
        if (pending_.changeExpression)
            changedFace_ = ctx.face.setEmotion(pending_.emotion).isOk();
        if (pending_.hand.size)
            hand_ = ctx.ui.setHandAnimation(pending_.hand).isOk();
        if (pending_.prop.size)
            prop_ = ctx.ui.playHandProp(pending_.prop).isOk();
        if (!pending_.nod)
            return;
        auto target = previous_;
        target.seconds = .24f;
        target.pitch += .09f;
        returning_ = false;
        if (temporary_motion::setPose(target).isErr())
            release();
    }
    uint32_t advance(StackchanContext& ctx) {
        if (!running_)
            return 100;
        auto batch = scene::poll();
        if (batch.isErr() || batch.value().next_ms < 0) {
            clear(ctx);
            return 100;
        }
        auto cues = batch.value();
        for (unsigned i = 0; i < cues.count; ++i) {
            switch (cues.actions[i]) {
            case Start:
                start(ctx);
                break;
            case Return:
                restore();
                break;
            case Release:
                release();
                break;
            case Finish:
                clear(ctx);
                scene::stop();
                break;
            }
        }
        return cues.next_ms > 100 ? 100 : cues.next_ms ? cues.next_ms : 1;
    }
    void react(StackchanContext& ctx, Reaction r, uint64_t now) {
        if (running_ || moved_)
            return;
        // Transcript deltas often repeat one decision. Cool down each actuator separately.
        if (now < nextNeck_)
            r.nod = false;
        if (now < nextHands_)
            r.hand = r.prop = {};
        if (!r.nod && !r.hand.size && !r.prop.size && (!r.changeExpression || r.emotion == Emotion::neutral))
            return;
        const uint32_t duration = r.prop.size ? 3600 : r.hand.size ? 2200 : (r.nod) ? 1550 : 1100;
        sc_cue_plan plan{duration + 1, 4, {{0, Start}, {320, Return}, {780, Release}, {duration, Finish}}};
        if (!r.nod)
            plan = {duration + 1, 2, {{0, Start}, {duration, Finish}}};
        // Power settling can take 1.5 s. Start the cue clock only after acquiring the neck.
        if (r.nod) {
            nextNeck_ = now + 6000;
            if (!acquire(ctx)) {
                // Avoid repeated rail cycling when resting outside the configured travel.
                nextNeck_ = now + 60000;
                r.nod = false;
            }
        }
        if (scene::play(plan).isErr()) {
            release();
            return;
        }
        pending_ = r;
        running_ = true;
        if (r.hand.size || r.prop.size)
            nextHands_ = now + duration + 1200;
        advance(ctx);
    }

  public:
    uint32_t tick(StackchanContext& ctx, bool connected) {
        if (!running_ && moved_)
            release();
        auto delay = advance(ctx);
        if (!connected)
            return delay;
        auto got = nextEvent(event_);
        if (got.isErr()) {
            if (got.error() == SC_LIMIT)
                history_.clear();
            return delay;
        }
        if (!event_.present)
            return delay;
        auto clock = ctx.lifecycle.epochMilliseconds();
        if (clock.isOk())
            react(ctx, history_.consume(event_), clock.value());
        return 1;
    }
    void reset(StackchanContext& ctx) {
        history_.clear();
        if (running_)
            scene::stop();
        clear(ctx);
        nextHands_ = nextNeck_ = 0;
    }
};
} // namespace stackchan::live

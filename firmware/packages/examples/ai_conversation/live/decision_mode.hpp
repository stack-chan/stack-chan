#pragma once
#include "reactions.hpp"
#include <stackchan/live.hpp>
#include <stackchan/scene.hpp>

namespace stackchan::live {
constexpr sc_live_subscription decisions{
    R"([{"type":"decisions","event_type":"session.input_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"React to clear emotion in this utterance, otherwise neutral.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"hands","instructions":"Use clap for celebration, think for reflection, janken for rock paper scissors, props only on explicit topic or request. Otherwise none.","choices":[{"value":"none"},{"value":"clap"},{"value":"think"},{"value":"janken"},{"value":"book"},{"value":"guitar"},{"value":"mug"},{"value":"camera"}]}]}},{"type":"decisions","event_type":"session.output_transcript.delta","decisions":{"questions":[{"type":"choice","name":"expression","instructions":"React to clear emotion in this utterance, otherwise neutral.","choices":[{"value":"neutral"},{"value":"happy"},{"value":"sad"},{"value":"concerned"}]},{"type":"choice","name":"hands","instructions":"Use clap for celebration, think for reflection, janken for rock paper scissors, props only on explicit topic or request. Otherwise none.","choices":[{"value":"none"},{"value":"clap"},{"value":"think"},{"value":"janken"},{"value":"book"},{"value":"guitar"},{"value":"mug"},{"value":"camera"}]}]}}])",
    {"session.input_transcript.delta", "session.output_transcript.delta", "decision.event"},
    {paths[0], paths[1], paths[2], paths[3], paths[4], paths[5], paths[6], paths[7], paths[8], paths[9]}};

class DecisionMode {
    Reactions history_;
    sc_live_event event_{};
    enum Cue : uint8_t { Start = 1, Finish };
    Reaction pending_{};
    uint64_t nextHands_{};
    bool running_{}, changedFace_{}, hand_{}, prop_{};

    void clear(StackchanContext& ctx) {
        if (hand_)
            ctx.ui.setHandAnimation("");
        if (prop_)
            ctx.ui.playHandProp("");
        if (changedFace_)
            ctx.face.setEmotion(Emotion::neutral);
        changedFace_ = hand_ = prop_ = running_ = false;
    }
    void start(StackchanContext& ctx) {
        if (pending_.changeExpression)
            changedFace_ = ctx.face.setEmotion(pending_.emotion).isOk();
        if (pending_.hand.size)
            hand_ = ctx.ui.setHandAnimation(pending_.hand).isOk();
        if (pending_.prop.size)
            prop_ = ctx.ui.playHandProp(pending_.prop).isOk();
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
            case Finish:
                clear(ctx);
                scene::stop();
                break;
            }
        }
        return cues.next_ms > 100 ? 100 : cues.next_ms ? cues.next_ms : 1;
    }
    void react(StackchanContext& ctx, Reaction r, uint64_t now) {
        if (running_)
            return;
        if (now < nextHands_)
            r.hand = r.prop = {};
        if (!r.hand.size && !r.prop.size && (!r.changeExpression || r.emotion == Emotion::neutral))
            return;
        const uint32_t duration = r.prop.size ? 3600 : r.hand.size ? 2200 : 1100;
        sc_cue_plan plan{duration + 1, 2, {{0, Start}, {duration, Finish}}};
        if (scene::play(plan).isErr())
            return;
        pending_ = r;
        running_ = true;
        if (r.hand.size || r.prop.size)
            nextHands_ = now + duration + 1200;
        advance(ctx);
    }

  public:
    uint32_t tick(StackchanContext& ctx, bool connected) {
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
        nextHands_ = 0;
    }
};
} // namespace stackchan::live

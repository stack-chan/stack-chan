#include "installed_scene.hpp"
#include "gaze_tracking.hpp"
#include "stackchan/mod_abi.h"
#include "visual_track.hpp"
#include <cstring>
#include <limits>

using namespace stackchan;
using namespace scene_core;

namespace {
constexpr int32_t samplePeriod = 20;
static_assert(int(SC_RES_NECK) == SC_SCENE_WIRE_NECK && int(SC_RES_EXPRESSION) == SC_SCENE_WIRE_EXPRESSION &&
              int(SC_RES_HANDS) == SC_SCENE_WIRE_HANDS && int(SC_RES_EFFECT) == SC_SCENE_WIRE_EFFECT &&
              int(SC_RES_LIGHT) == SC_SCENE_WIRE_LIGHT && int(SC_RES_AUDIO) == SC_SCENE_WIRE_AUDIO);
static_assert(int(SC_SCENE_WIRE_SEGMENTS) == SC_SCENE_MAX_SEGMENTS &&
              int(SC_SCENE_WIRE_MARKERS) == SC_SCENE_MAX_EVENTS &&
              int(SC_SCENE_WIRE_LIGHTS) == SC_SCENE_MAX_LIGHT_STEPS);
static_assert(sizeof(struct ::sc_scene_start) == 916 && sizeof(sc_scene_notice) == 16);

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Marker/SFX payloads are guest tags from admission to delivery. Only visual
// cues carry indices into Entry::cues; those are consumed before callbacks.
constexpr bool isNoticeCue(uint16_t kind) {
    return kind == SC_SCENE_MARKER || kind == SC_SCENE_SFX;
}

struct CueNotice {
    uint32_t sceneId, offsetMs;
    int32_t tag;
    uint16_t kind;
    sc_scene_notice wire() const { return {sceneId, offsetMs, tag, kind, 0}; }
};

struct TerminalNotice {
    uint32_t sceneId;
    uint8_t reason;
    sc_scene_notice wire() const {
        const uint16_t kind = reason == SC_SCENE_END_CANCELLED  ? SC_SCENE_CANCELLED
                              : reason == SC_SCENE_END_REPLACED ? SC_SCENE_REPLACED
                                                                : SC_SCENE_COMPLETED;
        return {sceneId, 0, 0, kind, 0};
    }
};

bool parse(const struct ::sc_scene_start& packet, uint32_t owner, sc_scene_desc& desc) {
    if (packet.id || packet.reserved || packet.loop > 1 || packet.lane > SC_LANE_EXCLUSIVE ||
        packet.policy > SC_POLICY_REJECT || packet.segment_count > SC_SCENE_WIRE_SEGMENTS ||
        packet.event_count > SC_SCENE_WIRE_MARKERS || packet.light_count > SC_SCENE_WIRE_LIGHTS)
        return false;
    const auto used = sc_scene_wire_usage(&packet);
    if (packet.resource_mask != used)
        return false;
    desc.owner_id = owner;
    desc.resource_mask = used;
    desc.duration_ms = packet.duration_ms;
    desc.lane = packet.lane;
    desc.policy = packet.policy;
    desc.loop = packet.loop;
    desc.segment_count = packet.segment_count;
    desc.event_count = packet.event_count;
    desc.light_step_count = packet.light_count;

    for (unsigned i = 0; i < packet.segment_count; ++i) {
        const auto& src = packet.segments[i];
        if (src.track > SC_SCENE_ROLL || src.mode > SC_TRACK_POS_REL || !std::isfinite(src.value) ||
            std::abs(src.value) > 6.284f || !sc_scene_wire_offset_valid(&packet, src.offset_ms) ||
            !sc_scene_wire_segment_ordered(&packet, i, src.track, src.offset_ms))
            return false;
        desc.segments[i] = {src.track, src.offset_ms, src.duration_ms, src.mode, src.curve, src.value};
    }
    for (unsigned i = 0; i < packet.event_count; ++i) {
        const auto& src = packet.events[i];
        const auto required = sc_scene_wire_cue_resource(src.kind);
        const bool named = sc_scene_wire_cue_named(src.kind);
        if (src.reserved || (!required && src.kind != SC_SCENE_MARKER) ||
            !sc_scene_wire_offset_valid(&packet, src.offset_ms) ||
            (src.kind == SC_SCENE_EXPRESSION && (src.tag < 0 || src.tag > int(Emotion::hot))) ||
            (named && (!src.key[0] || !std::memchr(src.key, 0, sizeof(src.key)) || src.tag)) ||
            (!named && src.key[0]))
            return false;
        desc.events[i] = {src.offset_ms, src.kind, isNoticeCue(src.kind) ? src.tag : int32_t(i)};
    }
    for (unsigned i = 0; i < packet.light_count; ++i) {
        const auto& src = packet.lights[i];
        if (src.reserved || !sc_scene_wire_offset_valid(&packet, src.offset_ms) ||
            !sc_scene_wire_light_ordered(&packet, i, src.offset_ms) ||
            !(src.sat >= 0.0f && src.sat <= 1.0f) || !(src.val >= 0.0f && src.val <= 1.0f))
            return false;
        desc.light_steps[i] = {src.offset_ms, src.duration_ms, src.period_ms, src.pattern, src.curve,
                               src.hue_mode,  src.hue_deg,     src.sat,       src.val};
    }
    return true;
}

bool needsSamples(const sc_scene_desc& desc) {
    for (unsigned i = 0; i < desc.segment_count; ++i) {
        const auto& a = desc.segments[i];
        if (a.curve != SC_CURVE_NATIVE || a.duration_ms > std::numeric_limits<uint16_t>::max())
            return true;
        for (unsigned j = i + 1; j < desc.segment_count; ++j) {
            const auto& b = desc.segments[j];
            if (a.track_id == b.track_id)
                continue;
            const auto aEnd = uint64_t(a.offset_ms) + std::max<uint32_t>(1, a.duration_ms);
            const auto bEnd = uint64_t(b.offset_ms) + std::max<uint32_t>(1, b.duration_ms);
            if (a.offset_ms < bEnd && b.offset_ms < aEnd && (a.offset_ms != b.offset_ms || aEnd != bEnd))
                return true;
        }
    }
    return false;
}

Animation animation(const sc_scene_wire_marker& cue) {
    Animation result{};
    std::copy_n(cue.key, result.name.size(), result.name.begin());
    result.startMs = ExpressionState::nowMs();
    return result;
}

double& axis(robot_io::Rotation& pose, unsigned track) {
    if (track == SC_SCENE_YAW)
        return pose.y;
    if (track == SC_SCENE_PITCH)
        return pose.p;
    return pose.r;
}
} // namespace

InstalledScene::~InstalledScene() {
    stopMotion();
    if (light_)
        context_.lighting->lightOff("head");
    context_.ui.setSceneOverlay({});
}

bool InstalledScene::active(uint32_t mask) const {
    return std::any_of(std::begin(engine_.slots), std::end(engine_.slots),
                       [mask](const auto& slot) { return slot.active && (slot.desc.resource_mask & mask); });
}

InstalledScene::Entry* InstalledScene::find(uint32_t id) {
    for (auto& entry : entries_)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

int32_t InstalledScene::compatibility(uint32_t op, void* data, uint32_t size, int64_t now) {
    // A polling MOD must not advance or discard a callback scene's events.
    if (op == SC_SCENE_PLAY &&
        std::any_of(entries_.begin(), entries_.end(), [](const auto& entry) { return entry.id != 0; }))
        return SC_BUSY;
    return ModScene::call(op, data, size, now);
}

int32_t InstalledScene::start(struct ::sc_scene_start& request, uint32_t owner, uint32_t directResources,
                              std::shared_ptr<VisualTrack> visual) {
    sc_scene_desc desc{};
    if (!owner || !parse(request, owner, desc))
        return SC_INVALID;
    if (visual) {
        visual->animation.plan.duration_ms = request.duration_ms;
        if (!request.duration_ms || !visual->valid())
            return SC_INVALID;
        visual->loop = request.loop;
        desc.resource_mask |= SC_RES_EXPRESSION;
        if (visual->animation.hands_mask)
            desc.resource_mask |= SC_RES_HANDS;
    }
    if (!sc_scene_validate(&desc))
        return SC_INVALID;
    if (polling_ || (desc.resource_mask & directResources))
        return SC_BUSY;
    if ((desc.segment_count && (!context_.motion || !context_.gaze)) ||
        (desc.light_step_count && !context_.lighting))
        return SC_UNAVAILABLE;
    auto* slot = find(0);
    if (!slot || !sc_scene_can_start(&engine_, &desc))
        return SC_BUSY;

    const bool hasMotion = desc.segment_count != 0;
    if (hasMotion && temporary_ && !sampleMotion_)
        return SC_BUSY;
    const bool takeMotion = hasMotion && !temporary_;
    if (takeMotion) {
        if (!context_.gaze->beginTemporary())
            return SC_BUSY;
        temporary_ = true;
        const auto position = context_.motion->getPose();
        if (!position) {
            stopMotion();
            return SC_IO;
        }
        pose_ = position->rotation;
        for (unsigned i = 0; i <= SC_SCENE_ROLL; ++i) {
            auto& track = engine_.tracks[i];
            track.pos = float(axis(pose_, i));
            track.was_velocity = 0;
        }
    }
    const auto startTime = nowMs();
    const auto id = scene_core::sc_scene_start(&engine_, &desc, startTime);
    if (!id) {
        if (takeMotion)
            stopMotion();
        return SC_BUSY;
    }
    if (hasMotion)
        sampleMotion_ |= !takeMotion || needsSamples(desc) || context_.motion->sceneUsesSamples();
    request.id = id;
    slot->id = id;
    slot->lane = request.lane;
    slot->neck = hasMotion;
    if (visual) {
        visual->start = startTime;
        slot->overlay.visual = std::move(visual);
    }
    std::copy_n(request.events, request.event_count, slot->cues.begin());
    delay_ = 0;
    return SC_OK;
}

bool InstalledScene::cancel(uint32_t id, uint32_t owner) {
    for (const auto& slot : engine_.slots)
        if (slot.active && slot.scene_id == id && slot.desc.owner_id == owner) {
            sc_scene_cancel(&engine_, id);
            delay_ = 0;
            return true;
        }
    return false;
}

void InstalledScene::release(uint32_t owner) {
    resetPolling();
    sc_scene_cancel_owner(&engine_, owner);
    for (auto& entry : entries_)
        entry = {};
    stopMotion();
    if (light_) {
        context_.lighting->lightOff("head");
        light_ = false;
    }
    context_.ui.setSceneOverlay({});
    delay_ = -1;
}

void InstalledScene::stopMotion(bool cancelled) {
    if (temporary_) {
        if (!context_.gaze->endTemporary()) {
            context_.motion->detach();
            context_.gaze->reset();
        }
        if (cancelled && context_.motion->sceneUsesSamples())
            context_.motion->detach();
        sampled_.fill(0);
        sampleMotion_ = false;
        temporary_ = false;
    }
}

void InstalledScene::refreshMotion() {
    if (!temporary_)
        return;
    const bool neckActive = active(SC_RES_NECK);
    auto goal = pose_;
    bool update = false;
    bool naturalEnd = false;
    uint32_t remaining = 0;
    for (unsigned i = 0; i <= SC_SCENE_ROLL; ++i) {
        if (out_.samples[i].active)
            continue;
        const auto ending = sampled_[i];
        sampled_[i] = 0;
        for (unsigned j = 0; ending && j < out_.ended_count; ++j) {
            const auto& ended = out_.ended[j];
            if (ended.scene_id == ending && ended.reason == SC_SCENE_END_COMPLETED) {
                axis(goal, i) = engine_.tracks[i].pos;
                update = true;
            }
        }
    }
    if (!neckActive) {
        if (update)
            context_.gaze->temporaryPose(goal, 0);
        for (unsigned j = 0; j < out_.ended_count; ++j)
            if (auto* entry = find(out_.ended[j].scene_id); entry && entry->neck)
                naturalEnd |= out_.ended[j].reason == SC_SCENE_END_COMPLETED;
        stopMotion(!naturalEnd);
        return;
    }
    if (sampleMotion_) {
        for (unsigned i = 0; i <= SC_SCENE_ROLL; ++i) {
            const auto& sample = out_.samples[i];
            if (sample.active) {
                update |= axis(pose_, i) != sample.value;
                axis(goal, i) = sample.value;
                sampled_[i] = sample.scene_id;
            }
        }
        delay_ = delay_ < 0 ? samplePeriod : std::min(delay_, samplePeriod);
    } else {
        for (unsigned i = 0; i < out_.cmd_count; ++i) {
            const auto& cmd = out_.cmds[i];
            if (cmd.track_id > SC_SCENE_ROLL)
                continue;
            axis(goal, cmd.track_id) = cmd.value;
            remaining = cmd.remaining_ms;
            update = true;
        }
    }
    if (update) {
        if (context_.gaze->temporaryPose(goal, remaining * .001))
            pose_ = goal;
        else {
            for (const auto& slot : engine_.slots)
                if (slot.active && (slot.desc.resource_mask & SC_RES_NECK))
                    sc_scene_cancel(&engine_, slot.scene_id);
            stopMotion();
            delay_ = 0;
        }
    }
}

void InstalledScene::refreshLight() {
    if (!out_.light.active) {
        if (light_) {
            context_.lighting->lightOff("head");
            light_ = false;
        }
        return;
    }
    const std::array next{out_.light.r, out_.light.g, out_.light.b};
    if (!light_ || out_.light.changed || next != rgb_) {
        context_.lighting->lightOn("head", next[0], next[1], next[2]);
        light_ = true;
        rgb_ = next;
    }
    if (out_.light.pattern >= scene_core::SC_LIGHT_BLINK &&
        (out_.light.pattern != scene_core::SC_LIGHT_FADE || out_.light.remaining_ms > 0))
        delay_ = delay_ < 0 ? samplePeriod : std::min(delay_, samplePeriod);
}

void InstalledScene::refreshOverlay() {
    SceneOverlay overlay{};
    auto choose = [this](auto field) {
        const Entry* best = nullptr;
        for (const auto& slot : engine_.slots) {
            if (!slot.active)
                continue;
            if (auto* entry = find(slot.scene_id);
                entry && entry->overlay.*field &&
                (!best || entry->lane > best->lane || (entry->lane == best->lane && entry->id > best->id)))
                best = entry;
        }
        return best ? best->overlay.*field : std::decay_t<decltype(overlay.*field)>{};
    };
    overlay.visual = choose(&SceneOverlay::visual);
    overlay.emotion = choose(&SceneOverlay::emotion);
    overlay.hand = choose(&SceneOverlay::hand);
    overlay.prop = choose(&SceneOverlay::prop);
    overlay.effect = choose(&SceneOverlay::effect);
    context_.ui.setSceneOverlay(overlay);
}

void InstalledScene::tick(int64_t now) {
    sc_scene_step(&engine_, now, &out_);
    marker_ = terminal_ = 0;
    delay_ = out_.next_delay_ms;
    for (unsigned i = 0; i < out_.event_count; ++i) {
        const auto& event = out_.events[i];
        if (isNoticeCue(event.kind))
            continue;
        auto* entry = find(event.scene_id);
        if (!entry || event.payload < 0 || event.payload >= SC_SCENE_WIRE_MARKERS)
            continue;
        const auto& cue = entry->cues[unsigned(event.payload)];
        switch (event.kind) {
        case SC_SCENE_EXPRESSION:
            entry->overlay.emotion = Emotion(cue.tag);
            break;
        case SC_SCENE_HAND:
            entry->overlay.prop = Animation{};
            entry->overlay.hand = animation(cue);
            break;
        case SC_SCENE_PROP:
            entry->overlay.hand = Animation{};
            entry->overlay.prop = animation(cue);
            break;
        case SC_SCENE_EFFECT:
            entry->overlay.effect = animation(cue);
            break;
        default:
            break;
        }
    }
    refreshOverlay();
    refreshMotion();
    refreshLight();
    // Free all completed slots before delivering even the first marker. A MOD
    // may start again from that callback, while terminal notices remain queued.
    for (unsigned i = 0; i < out_.ended_count; ++i)
        if (auto* entry = find(out_.ended[i].scene_id))
            *entry = {};
}

std::optional<sc_scene_notice> InstalledScene::next() {
    while (marker_ < out_.event_count) {
        const auto& event = out_.events[marker_++];
        if (!isNoticeCue(event.kind))
            continue;
        const auto live = std::any_of(std::begin(engine_.slots), std::end(engine_.slots), [&](const auto& s) {
            return s.active && s.scene_id == event.scene_id;
        });
        bool completed = false;
        for (unsigned i = 0; i < out_.ended_count; ++i)
            completed |=
                out_.ended[i].scene_id == event.scene_id && out_.ended[i].reason == SC_SCENE_END_COMPLETED;
        if (live || completed)
            return CueNotice{event.scene_id, event.offset_ms, event.payload, event.kind}.wire();
    }
    if (terminal_ < out_.ended_count) {
        const auto& ended = out_.ended[terminal_++];
        return TerminalNotice{ended.scene_id, ended.reason}.wire();
    }
    return {};
}

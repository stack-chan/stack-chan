#pragma once
#include "stackchan/scene_abi.h"

namespace stackchan {
enum class SceneEventKind : uint8_t {
    marker = SC_SCENE_MARKER,
    completed = SC_SCENE_COMPLETED,
    cancelled = SC_SCENE_CANCELLED,
    replaced = SC_SCENE_REPLACED,
    expression = SC_SCENE_EXPRESSION,
    hand = SC_SCENE_HAND,
    effect = SC_SCENE_EFFECT,
    sfx = SC_SCENE_SFX,
    prop = SC_SCENE_PROP,
};

struct SceneEvent {
    uint32_t sceneId;
    SceneEventKind kind;
    int32_t tag;
    uint32_t offsetMs;
};
} // namespace stackchan

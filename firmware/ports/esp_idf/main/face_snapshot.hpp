#pragma once
#include "avatar3d.hpp"
#include "stackchan/face_frame_abi.h"

namespace stackchan {
inline sc_face_frame faceSnapshot(uint32_t token, const avatar3d::Input& in, avatar3d::Touch touch) {
    sc_face_frame out{};
    out.token = token;
    out.now_ms = in.now;
    out.revision = in.revision;
    out.speaking = in.speaking;
    out.pose = {in.left,in.right,in.mouth,float(in.motion.breathOffset),
                in.motion.left.x,in.motion.left.y,in.motion.right.x,in.motion.right.y,
                unsigned(in.emotion),in.palette.primary,in.palette.secondary};
    out.scene = in.scene;
    out.reaction = in.reaction;
    out.effect = in.effect;
    out.effect_start_ms = in.effectStart;
    out.turn = in.turn;
    if (touch.count > 0) {
        out.contacts = touch.count > 1 ? 2 : 1;
        out.x = touch.x;
        out.y = touch.y;
        if (out.contacts == 2) {
            out.x2 = touch.x2;
            out.y2 = touch.y2;
        }
    }
    for (unsigned i=0; i<2; ++i) {
        const auto& hand = i ? in.tracked.right : in.tracked.left;
        if (hand) out.hands[i] = {1,unsigned(hand->shape),float(hand->position.x),
                                 float(hand->position.y),hand->rotation};
    }
    if (in.visual && in.visual->sample(in.clockMs,out.visual)) {
        out.animated = 1;
        out.hands_mask = in.visual->animation.hands_mask;
    }
    return out;
}
}

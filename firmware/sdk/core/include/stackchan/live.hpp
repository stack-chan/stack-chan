#pragma once
#include "mod.hpp"
#include "stackchan/live_abi.h"

namespace stackchan::live {
// A MOD has one live channel. Keep it reserved across worker exit until
// the MOD thread has finished its signaling callbacks, across adapter types.
namespace session_detail {
inline bool reserved = false;
}

inline Result<uint32_t> configured() {
    return detail::read<uint32_t>(SC_LIVE_CONFIGURED);
}
inline Result<sc_live_status> status() {
    return detail::read<sc_live_status>(SC_LIVE_STATUS);
}
inline Status open(const sc_live_options& options) {
    if (session_detail::reserved)
        return Status::err(SC_BUSY);
    return detail::call(SC_LIVE_OPEN, const_cast<sc_live_options*>(&options), sizeof(options));
}
inline Status open(const sc_live_subscribed_options& options) {
    if (session_detail::reserved)
        return Status::err(SC_BUSY);
    return detail::call(SC_LIVE_OPEN_SUBSCRIBED, const_cast<sc_live_subscribed_options*>(&options),
                        sizeof(options));
}
inline Status nextEvent(sc_live_event& event) {
    return detail::call(SC_LIVE_NEXT_EVENT, &event, sizeof(event));
}
inline Status open(const sc_live_route_options& options) {
    if (session_detail::reserved)
        return Status::err(SC_BUSY);
    return detail::call(SC_LIVE_OPEN_ROUTED, const_cast<sc_live_route_options*>(&options), sizeof(options));
}
inline Status open(const sc_live_peer_options& options) {
    if (session_detail::reserved)
        return Status::err(SC_BUSY);
    return detail::call(SC_LIVE_OPEN_PEER, const_cast<sc_live_peer_options*>(&options), sizeof(options));
}
inline Status offer(sc_live_offer& value) {
    return detail::call(SC_LIVE_OFFER, &value, sizeof(value));
}
inline Status answer(const sc_live_answer& value) {
    return detail::call(SC_LIVE_ANSWER, const_cast<sc_live_answer*>(&value), sizeof(value));
}
inline Status receive(sc_live_message& value) {
    return detail::call(SC_LIVE_RECEIVE, &value, sizeof(value));
}
inline Status send(const sc_live_message& value) {
    return detail::call(SC_LIVE_SEND, const_cast<sc_live_message*>(&value), sizeof(value));
}
inline Status ready(bool muted) {
    return detail::write(SC_LIVE_READY, uint32_t(muted));
}
inline Status mute(bool value) {
    return detail::write(SC_LIVE_MUTE, uint32_t(value));
}
inline Status nextDelegation(sc_live_delegation_input& input) {
    return detail::call(SC_LIVE_DELEGATE, &input, sizeof(input));
}
inline Status finishDelegation(const sc_live_delegation_reply& reply) {
    return detail::call(SC_LIVE_DELEGATE, const_cast<sc_live_delegation_reply*>(&reply), sizeof(reply));
}
inline Status nextDelegation(sc_live_delegation_context& context) {
    return detail::call(SC_LIVE_DELEGATE, &context, sizeof(context));
}
inline Status close() {
    return detail::call(SC_LIVE_CLOSE);
}

// The adapter lives in the MOD and must outlive the call. Give the session static
// storage so that the SDP buffers never occupy the MOD worker's stack.
template<class Signaling> class PeerSession {
    enum class Stage { idle, offering, creating, active };
    Stage stage_ = Stage::idle;
    Signaling* signaling_{};
    sc_live_offer offer_{};
    sc_live_answer answer_{};

    template<size_t N> static Text text(const char (&s)[N]) {
        uint32_t n = 0;
        while (n < N && s[n])
            ++n;
        return n < N ? Text{s, n} : Text{};
    }

  public:
    PeerSession() = default;
    PeerSession(const PeerSession&) = delete;
    PeerSession& operator=(const PeerSession&) = delete;

    Status open(const sc_live_peer_options& options, Signaling& signaling) {
        if (stage_ != Stage::idle)
            return Status::err(SC_BUSY);
        auto result = live::open(options);
        if (result.isOk()) {
            session_detail::reserved = true;
            signaling_ = &signaling;
            stage_ = Stage::offering;
        }
        return result;
    }

    Status poll(StackchanContext& ctx) {
        if (stage_ == Stage::offering) {
            auto result = live::offer(offer_);
            if (result.error() == SC_LIMIT)
                return Status::ok({});
            Text sdp{offer_.sdp, offer_.bytes};
            if (result.isErr() || !sdp.size || sdp.size >= sizeof(offer_.sdp) ||
                !signaling_->createSession(ctx, sdp)) {
                close(ctx);
                return Status::err(SC_INVALID);
            }
            stage_ = Stage::creating;
            return Status::ok({});
        }
        if (stage_ == Stage::creating) {
            int state = signaling_->poll(ctx, answer_);
            if (!state)
                return Status::ok({});
            auto result = state < 0 ? Status::err(SC_INVALID) : live::answer(answer_);
            if (result.isErr()) {
                close(ctx);
                return result;
            }
            stage_ = Stage::active;
        }
        return Status::ok({});
    }

    Status finish(StackchanContext& ctx) {
        if (!signaling_)
            return Status::ok({});
        auto* adapter = signaling_;
        signaling_ = nullptr;
        stage_ = Stage::idle;
        bool ok = adapter->hangup(ctx, text(answer_.session_id));
        answer_.sdp[0] = answer_.session_id[0] = offer_.sdp[0] = 0;
        offer_.bytes = 0;
        session_detail::reserved = false;
        return ok ? Status::ok({}) : Status::err(SC_IO);
    }

    Status close(StackchanContext& ctx) {
        if (!signaling_)
            return Status::ok({});
        auto result = live::close();
        auto cleanup = finish(ctx);
        return result.isErr() ? result : cleanup;
    }
};
} // namespace stackchan::live

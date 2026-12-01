#include "platform.hpp"
#include "playback.hpp"
#include "registration.hpp"
#include "transport.hpp"
#include <stackchan/web_json.hpp>

namespace {
using namespace stackchan;
using hub::Lane;
using web::Buffer;
using web::WebJson;
hub::Platform& platform() {
    static hub::Platform instance;
    return instance;
}
hub::Registration registration;
stackchan_ai::Playback playback;
hub::Event frame;
Buffer<128> session, sessionAgent, openRequest, configRequest, appliedRevision;
bool showingRegistration{};
bool controlOpen{}, ensembleOpen{}, ensembleReady{}, heartbeatPending{};
uint32_t controlRetry{}, ensembleRetry{}, heartbeatDue{}, openDeadline{};

bool same(Text a, Text b) {
    return a.size == b.size && (!a.size || !__builtin_memcmp(a.data, b.data, a.size));
}
bool due(uint32_t now, uint32_t time) {
    return int32_t(now - time) >= 0;
}
bool is(WebJson value, Text expected) {
    return same(value.raw(), expected);
}
template <unsigned N> bool field(Buffer<N>& out, WebJson value) {
    return out.decode(value) && out.text().size;
}
void dropEnsemble() {
    if (ensembleOpen)
        hub::close(Lane::ensemble);
    ensembleOpen = ensembleReady = false;
    playback.disconnect();
}
void endSession() {
    dropEnsemble();
    playback.stop();
    session.clear();
    sessionAgent.clear();
    openRequest.clear();
}
void dropControl() {
    endSession();
    if (controlOpen)
        hub::close(Lane::control);
    controlOpen = heartbeatPending = false;
    configRequest.clear();
    appliedRevision.clear();
}
bool reply(Text request, bool ok) {
    Buffer<512> msg;
    msg.append("{\"type\":\"conversation.audio.ack\",\"requestId\":");
    msg.quote(request);
    msg.append(ok ? Text{",\"ok\":true}"} : Text{",\"ok\":false}"});
    return msg.good() && hub::send(Lane::control, msg.text()).isOk();
}
bool settle(bool ok) {
    if (!openRequest.text().size)
        return true;
    bool sent = reply(openRequest.text(), ok);
    openRequest.clear();
    return sent;
}
bool heartbeat(uint32_t now) {
    heartbeatPending = true;
    heartbeatDue = now + 20000;
    return hub::send(Lane::control, "{\"type\":\"heartbeat\",\"firmwareVersion\":\"idf-ensemble-1\","
                                    "\"configurationNotifications\":true}")
        .isOk();
}
bool controlMessage(WebJson msg, uint32_t now) {
    auto type = msg.field("type");
    if (is(type, "\"heartbeat.ack\"") || is(type, "\"configuration.changed\"") || is(type, "\"ready\"")) {
        if (is(type, "\"heartbeat.ack\""))
            heartbeatPending = false;
        Buffer<128> revision;
        if (field(revision, msg.field("configRevision")) && !same(appliedRevision.text(), revision.text())) {
            configRequest = revision;
            registration.refresh();
        }
        return true;
    }
    const bool opening = is(type, "\"conversation.audio.open\"");
    const bool closing = is(type, "\"conversation.audio.close\"");
    const bool stopping = is(type, "\"conversation.audio.stop\"");
    if (!opening && !closing && !stopping)
        return true;
    Buffer<128> id, request, agent;
    if (!field(request, msg.field("requestId")))
        return true;
    if (!field(id, msg.field("sessionId")))
        return reply(request.text(), false);
    bool matches = same(id.text(), session.text());
    if (stopping)
        return reply(request.text(), matches && playback.interrupt(msg));
    bool downstream = is(msg.field("direction"), "\"downstream\"");
    if (closing) {
        if (matches && downstream) {
            if (!settle(false))
                return false;
            endSession();
        }
        return reply(request.text(), !matches || downstream);
    }
    auto assigned = msg.field("agentId");
    if (!downstream || (assigned.data() && !field(agent, assigned)))
        return reply(request.text(), false);
    if (matches)
        return reply(request.text(), ensembleReady && same(sessionAgent.text(), agent.text()));
    if (!settle(false))
        return false;
    endSession();
    if (!playback.begin(id.text()))
        return reply(request.text(), false);
    session = id;
    sessionAgent = agent;
    openRequest = request;
    openDeadline = now + 10000;
    ensembleRetry = now;
    return true;
}
bool receiveOne(Lane lane, uint32_t now, bool& idle) {
    if (hub::next(lane, frame).isErr() || frame.header.length > sizeof(frame.bytes))
        return false;
    switch (frame.header.kind) {
    case SC_WS_IDLE:
        idle = true;
        return true;
    case SC_WS_CONNECTED:
        if (lane == Lane::control && !heartbeat(now))
            return false;
        break;
    case SC_WS_BINARY:
        if (lane != Lane::ensemble || !ensembleReady)
            return false;
        playback.binary({frame.bytes, frame.header.length});
        break;
    case SC_WS_TEXT: {
        auto json = WebJson::parse(reinterpret_cast<char*>(frame.bytes), frame.header.length);
        if (!json.data())
            return false;
        if (lane == Lane::control) {
            return controlMessage(json, now);
        }
        const bool ready = is(json.field("type"), "\"ensemble.playback.ready\"");
        if (ready) {
            Buffer<128> device;
            if (!is(json.field("protocolVersion"), "1") || !field(device, json.field("deviceId")) ||
                !same(device.text(), registration.deviceId()))
                return false;
            ensembleReady = true;
            if (!settle(true)) {
                dropControl();
                return false;
            }
        } else if (!ensembleReady || !playback.message(json))
            return false;
        break;
    }
    default:
        return false;
    }
    return true;
}
void update(uint32_t now) {
    const bool registrationWorked = registration.tick(now, platform().drawing());
    Text uri = registration.verificationUri();
    // Registration clears the old challenge before requesting a replacement.
    if (bool(uri.size) != showingRegistration) {
        showingRegistration = uri.size != 0;
        platform().beginRegistration(uri);
    } else if (platform().drawing() && !platform().drawRegistration(uri, registration.userCode())) {
        platform().hideRegistration();
        showingRegistration = false;
    }
    if (!registration.token().size) {
        if (controlOpen)
            dropControl();
        return;
    }
    // Keep registration work and connection work in separate metered events.
    if (registrationWorked || platform().drawing())
        return;
    if (!controlOpen) {
        if (!registration.ready() || !due(now, controlRetry))
            return;
        controlRetry = now + 1000;
        controlOpen = hub::open(Lane::control, platform().origin(), registration.token()).isOk();
        if (!controlOpen) {
            if (hub::unauthorized())
                registration.revoke();
            return;
        }
        heartbeatDue = now + 20000;
        return;
    }
    if (registration.ready() && configRequest.text().size) {
        Buffer<512> msg;
        msg.append("{\"type\":\"configuration.ack\",\"configRevision\":");
        msg.quote(configRequest.text());
        msg.byte('}');
        if (!msg.good() || hub::send(Lane::control, msg.text()).isErr()) {
            dropControl();
            return;
        }
        appliedRevision = configRequest;
        configRequest.clear();
        return;
    }
    bool controlIdle = false;
    if (!receiveOne(Lane::control, now, controlIdle)) {
        dropControl();
        controlRetry = now + 1000;
        return;
    }
    if (due(now, heartbeatDue)) {
        if (heartbeatPending || !heartbeat(now)) {
            dropControl();
            controlRetry = now + 1000;
        }
        return;
    }
    // Give queued control messages priority over audio and receipt publication.
    if (!controlIdle || !session.text().size)
        return;
    if (openRequest.text().size && due(now, openDeadline)) {
        if (!settle(false))
            dropControl();
        else
            endSession();
        return;
    }
    if (!ensembleOpen) {
        if (!due(now, ensembleRetry))
            return;
        ensembleRetry = now + 1000;
        ensembleOpen = hub::open(Lane::ensemble, platform().origin(), registration.token()).isOk();
        if (!ensembleOpen) {
            if (hub::unauthorized()) {
                dropControl();
                registration.revoke();
            }
        }
        return;
    }
    bool idle = false;
    if (!receiveOne(Lane::ensemble, now, idle) || (idle && !playback.poll())) {
        dropEnsemble();
        ensembleRetry = now + 1000;
        return;
    }
    if (idle && playback.ack().size) {
        if (hub::send(Lane::ensemble, playback.ack()).isOk())
            playback.sent();
        else
            dropEnsemble();
    }
}
Status start(StackchanContext& ctx) {
    if (!platform().load() || !registration.begin(platform().origin(), platform().hardwareId()))
        return Status::err(SC_INVALID);
    auto clock = ctx.lifecycle.epochMilliseconds();
    if (clock.isOk())
        controlRetry = uint32_t(clock.value());
    return ctx.lifecycle.schedule(20);
}
Status tick(StackchanContext& ctx) {
    auto clock = ctx.lifecycle.epochMilliseconds();
    if (clock.isOk())
        update(uint32_t(clock.value()));
    return ctx.lifecycle.schedule(20);
}
Status showAssignment(StackchanContext& ctx) {
    if (!registration.ready())
        return Status::ok({});
    auto agent = registration.agentId();
    return ctx.showBalloon(agent.size ? agent : Text{"No agent assigned"});
}
Status stop(StackchanContext& ctx) {
    registration.cancelRequest();
    dropControl();
    platform().hideRegistration();
    showingRegistration = false;
    return ctx.lifecycle.cancelTimer();
}
} // namespace
STACKCHAN_MOD((stackchan::Mod{nullptr, start, showAssignment, stop, nullptr, tick}))

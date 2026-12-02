#include "../remote_session.hpp"
#include <cassert>

int main() {
    using namespace stackchan::conversation;
    RemoteSession session;
    assert(session.request(Operation::start, 0).operation == Operation::none);
    const auto first = session.lastRequest();
    assert(session.state() == RemoteState::connecting);
    assert(session.connect(DockState::ready).sequence == first);
    assert(session.tick(1999).operation == Operation::none);
    assert(session.tick(2000).sequence == first);
    assert(session.request(Operation::start, 2001).operation == Operation::none);
    auto stop = session.request(Operation::stop, 2500);
    assert(stop.operation == Operation::stop && stop.sequence != first);
    session.result(first, true, RemoteState::speaking, {});
    assert(session.state() == RemoteState::standby && session.tick(4500).sequence == stop.sequence);
    session.result(stop.sequence, false, RemoteState::blocked, "Dock busy");
    assert(session.error() == "Dock busy" && session.tick(10000).operation == Operation::none);

    auto current = session.request(Operation::start, 11000);
    session.queueFull(first);
    assert(session.state() == RemoteState::connecting);
    session.queueFull(current.sequence);
    assert(session.state() == RemoteState::blocked &&
           session.error() == "conversation.start send queue is full");
    session.connect(DockState::disconnected);
    session.request(Operation::start, 12000);
    assert(session.tick(21700).operation == Operation::none);
    assert(session.state() == RemoteState::connecting);
    assert(session.tick(22000).operation == Operation::none);
    assert(session.state() == RemoteState::blocked &&
           session.error() == "conversation.start timed out after 10000 ms");
    session.connect(DockState::unsupported);
    session.request(Operation::stop, 23000);
    assert(session.state() == RemoteState::blocked &&
           session.error().find("does not support EVENT") != std::string::npos);
    session.connect(DockState::ready);
    current = session.request(Operation::start, 25000);
    session.result(current.sequence, true, RemoteState::listening, {});
    assert(session.state() == RemoteState::listening && session.error().empty());
    session.request(Operation::stop, 26000);
    session.connect(DockState::unsupported);
    assert(session.state() == RemoteState::blocked && session.tick(28000).operation == Operation::none);
}

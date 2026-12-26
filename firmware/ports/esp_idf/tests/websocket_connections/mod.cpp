#include <stackchan/websocket.hpp>

using namespace stackchan;
using namespace stackchan::websocket;
static Connection control, playback, old;
static ConnectionEvent<8> event;
static ConnectionPayload<8> payload;

static bool received(Connection c, unsigned kind, uint8_t expected = 0) {
    return event.next(c).isOk() && event.header.kind == kind && event.header.length == (expected ? 1u : 0u) &&
           (!expected || event.bytes[0] == expected);
}
extern "C" int stackchan_abi_version() {
    return 1;
}
extern "C" int stackchan_event(unsigned phase) {
    switch (phase) {
    case 0: {
        Connection third;
        return !(control.open("ws://fixture/control").isOk() &&
                 playback.open("ws://fixture/playback").isOk() && control.id && playback.id &&
                 control.id != playback.id && third.open("ws://fixture/full").error() == SC_BUSY &&
                 openWorker("ws://fixture/default").error() == SC_BUSY);
    }
    case 1:
        if (!received(playback, SC_WS_CONNECTED) || !received(control, SC_WS_CONNECTED) ||
            !received(control, SC_WS_TEXT, 'c') || !received(playback, SC_WS_BINARY, 0xfe) ||
            !received(playback, SC_WS_TEXT, 'p') || !received(control, SC_WS_BINARY, 0xfc))
            return 1;
        payload.bytes[0] = 'x';
        if (payload.sendText(control, 1).isErr())
            return 2;
        payload.bytes[0] = 0xf1;
        return payload.sendBinary(playback, 1).error();
    case 2:
        old = control;
        return !(received(control, SC_WS_CLOSED) && control.close().isOk() &&
                 control.open("ws://fixture/replacement").isOk() && old.id != control.id);
    case 3:
        return !(event.next(old).error() == SC_UNAVAILABLE &&
                 payload.sendText(old, 1).error() == SC_UNAVAILABLE &&
                 old.close().error() == SC_UNAVAILABLE && received(control, SC_WS_CONNECTED) &&
                 received(control, SC_WS_IDLE) && received(playback, SC_WS_TEXT, 's') &&
                 payload.sendBinary(playback, 1).isOk());
    case 4: {
        WorkerEvent<8> legacy;
        return !(control.close().isOk() && openWorker("ws://fixture/default").isOk() &&
                 legacy.next().isOk() && legacy.header.kind == SC_WS_CONNECTED && close().isOk() &&
                 payload.sendBinary(playback, 1).isOk() && control.open("ws://fixture/final").isOk());
    }
    case 6:
        return control.open("ws://fixture/control").error();
    case 7:
        return !(playback.open("ws://fixture/playback").error() == SC_IO && !playback.id);
    case 8:
        return playback.open("ws://fixture/playback").error();
    default:
        return SC_IO;
    }
}

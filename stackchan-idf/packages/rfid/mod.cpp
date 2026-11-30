#include "stackchan/rfid.hpp"
namespace {
using namespace stackchan;
constexpr Text uri = "https://stack-chan.com/";
unsigned period;
sc_rfid_card last{};
sc_rfid_ndef record{};
bool equal(const sc_rfid_card& a, const sc_rfid_card& b) {
    if (a.length != b.length || a.sak != b.sak || a.length > 10)
        return false;
    for (unsigned i = 0; i < a.length; ++i)
        if (a.uid[i] != b.uid[i])
            return false;
    return true;
}
Status readCard(StackchanContext& ctx, bool announce) {
    sc_rfid_card card{};
    auto read = Rfid::sample(card);
    if (read.isErr() || card.length > 10) {
        last = {};
        return ctx.ui.showBalloon("RFID poll failed: reader unavailable");
    }
    bool changed = !equal(card, last);
    last = card;
    if (!announce || !changed)
        return Status::ok({});
    if (!card.length)
        return ctx.ui.showBalloon("RFID: card removed");
    constexpr char hex[] = "0123456789ABCDEF";
    char text[26] = "UID: ";
    for (unsigned i = 0; i < card.length; ++i) {
        text[5 + 2 * i] = hex[card.uid[i] >> 4];
        text[6 + 2 * i] = hex[card.uid[i] & 15];
    }
    return ctx.ui.showBalloon(Text(text, 5 + 2u * card.length));
}
Status poll(StackchanContext& ctx) {
    if (!period)
        return Status::ok({});
    auto result = readCard(ctx, true);
    return result.isErr() ? result : ctx.lifecycle.schedule(period);
}
Status stop(StackchanContext& ctx) {
    period = 0;
    last = {};
    ctx.lifecycle.cancelTimer();
    return Rfid::close();
}
Status mode(StackchanContext& ctx, uint16_t id, Text value) {
    if (id != 1)
        return Status::err(SC_INVALID);
    unsigned next = 0;
    if (value.size == 3 && !__builtin_memcmp(value.data, "250", 3))
        next = 250;
    else if (value.size == 4 && !__builtin_memcmp(value.data, "1000", 4))
        next = 1000;
    else if (value.size != 3 || __builtin_memcmp(value.data, "off", 3))
        return Status::err(SC_INVALID);
    auto stopped = stop(ctx);
    if (stopped.isErr())
        return stopped;
    if (!next)
        return ctx.ui.showBalloon("RFID: stopped (antenna OFF)");
    if (Rfid::open().isErr())
        return ctx.ui.showBalloon("RFID start failed: ST25R3916 unavailable");
    period = next;
    auto shown = ctx.ui.showBalloon(next == 250 ? Text("RFID: polling 250 ms (antenna ON)")
                                                : Text("RFID: polling 1000 ms (antenna ON)"));
    return shown.isErr() ? shown : ctx.lifecycle.schedule(period);
}
Status action(StackchanContext& ctx, uint16_t which) {
    if (which != 2 && which != 3)
        return Status::err(SC_INVALID);
    if (!period)
        return ctx.ui.showBalloon("RFID: start polling first");
    readCard(ctx, false);
    if (!last.length)
        return ctx.ui.showBalloon("RFID: no card detected");
    if (last.sak)
        return ctx.ui.showBalloon("NDEF: Type 2 only (no MIFARE Classic IO)");
    if (which == 3 && Rfid::writeTestURI(last).isErr())
        return ctx.ui.showBalloon("NDEF failed: write failed");
    record.card = last;
    if (Rfid::readNDEF(record).isErr() || record.size > sizeof(record.text))
        return ctx.ui.showBalloon("NDEF failed: read failed");
    if (which == 3) {
        bool match = record.kind == SC_NDEF_URI && record.size == uri.size;
        for (unsigned i = 0; match && i < uri.size; ++i)
            match = record.text[i] == uri.data[i];
        return ctx.ui.showBalloon(match ? Text("NDEF: write/read-back OK")
                                        : Text("NDEF failed: URI read-back mismatch"));
    }
    if (record.kind == SC_NDEF_URI || record.kind == SC_NDEF_TEXT)
        return ctx.ui.showBalloon(Text(record.text, record.size));
    return ctx.ui.showBalloon(record.kind == SC_NDEF_EMPTY ? Text("NDEF: empty or unavailable")
                                                           : Text("NDEF: see log"));
}
Status setup(StackchanContext& ctx) {
    period = 0;
    last = {};
    auto capability = Rfid::available();
    if (capability.isErr() || !capability.value())
        return ctx.ui.showBalloon("RFID: M5StackChan CoreS3 required");
    static constexpr DrawerChoices<3> polling{
        {{1, "rfidPolling", "RFID polling", {}}, SC_DRAWER_CHOICE, 0, 3, "off"},
        {{"off", "OFF"}, {"250", "250 ms"}, {"1000", "1000 ms"}}};
    auto added = ctx.ui.addDrawerItem(polling);
    if (added.isErr())
        return added;
    constexpr DrawerButton buttons[] = {{2, "rfidRead", "Read NDEF", ""},
                                        {3, "rfidWrite", "Write test URI", ""}};
    for (const auto& button : buttons) {
        auto result = ctx.ui.addDrawerButton(button);
        if (result.isErr())
            return result;
    }
    return ctx.ui.showBalloon("RFID: stopped. Write test URI overwrites a Type 2 tag.");
}
constexpr Mod mod{.onContextCreated = setup,
                  .onClose = stop,
                  .onDrawerAction = action,
                  .onTimer = poll,
                  .onDrawerSelection = mode};
} // namespace
STACKCHAN_MOD(mod)

#include "stackchan/preferences.hpp"

namespace {
using namespace stackchan;
constexpr Text domain = "sc-pref-test";
constexpr Text keys[]{"value", "label", "bytes", "ready"};
constexpr uint8_t bytes[]{0, 0xff, 42};
PreferenceBuffer<128> buffer;
unsigned step;
bool reading;
bool equal(Text a, Text b) {
    if (a.size != b.size) return false;
    for (uint32_t i = 0; i < a.size; ++i)
        if (a.data[i] != b.data[i]) return false;
    return true;
}
Status setup(StackchanContext &ctx) {
    return ctx.ui.miniApps.registerApp({1, "preference-check", "Preferences", 1, 0});
}
Status open(StackchanContext &ctx, uint16_t handle) {
    step = 0;
    auto result = Preference::get(domain, "ready", buffer);
    if (result.isErr()) return result;
    reading = buffer.header.kind != SC_PREF_MISSING;
    if (reading && (buffer.header.kind != SC_PREF_BOOL || !buffer.header.number)) return Status::err(SC_IO);
    return ctx.ui.miniApps.scheduleFrame(handle, 40);
}
Status writeValue() {
    switch (step) {
    case 0: return Preference::set(domain, keys[0], -42);
    case 1: return Preference::setText(domain, keys[1], "設定", buffer);
    case 2: return Preference::setBytes(domain, keys[2], {bytes, sizeof(bytes)}, buffer);
    default: return Preference::set(domain, keys[3], true);
    }
}
Status readValue() {
    if (step < 3) {
        auto result = Preference::get(domain, keys[step], buffer);
        if (result.isErr()) return result;
        bool valid;
        if (step == 0) valid = buffer.header.kind == SC_PREF_INT && buffer.header.number == -42;
        else if (step == 1) valid = buffer.header.kind == SC_PREF_TEXT && equal(buffer.text(), "設定");
        else valid = buffer.header.kind == SC_PREF_BYTES && buffer.header.length == 3 &&
            buffer.data[0] == 0 && buffer.data[1] == 0xff && buffer.data[2] == 42;
        return valid ? Status::ok({}) : Status::err(SC_IO);
    }
    if (step == 3) {
        auto result = Preference::keys(domain, buffer);
        if (result.isErr()) return result;
        unsigned found = 0;
        buffer.forEachKey([&](Text key) {
            for (unsigned i = 0; i < 4; ++i)
                if (equal(key, keys[i])) found |= 1u << i;
        });
        return found == 15 ? Status::ok({}) : Status::err(SC_IO);
    }
    if (step < 8) return Preference::remove(domain, keys[step - 4]);
    auto result = Preference::get(domain, keys[3], buffer);
    if (result.isErr()) return result;
    return buffer.header.kind == SC_PREF_MISSING ? Status::ok({}) : Status::err(SC_IO);
}
Status frame(StackchanContext &ctx, uint16_t handle) {
    auto result = reading ? readValue() : writeValue();
    if (result.isErr()) return result;
    if (++step < (reading ? 9u : 4u)) return ctx.ui.miniApps.scheduleFrame(handle, 40);
    if (reading) return ctx.ui.miniApps.setView({handle, "verified after reset", {}});
    return ctx.ui.miniApps.setView({handle, "written", {}});
}
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, open, nullptr, nullptr, frame};
}
STACKCHAN_MOD(mod)

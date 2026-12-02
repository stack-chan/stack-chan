#include "../../../../packages/default_behavior/volume_settings.hpp"
#include <cassert>
extern unsigned nondet_uint();
extern void __ESBMC_assume(bool);
using namespace stackchan;
enum Owner { free_device, conversation, preview };
Owner owner = free_device;
Owner caller = conversation;
unsigned attempts, foreign_changes;
extern "C" int32_t stackchan_call(uint32_t op, void* bytes, uint32_t) {
    switch (op) {
    case SC_WIDGET_CREATE:
        static_cast<sc_widget*>(bytes)->id = 1;
        return SC_OK;
    case SC_LOCALIZE:
    case SC_LOCALE_GET:
        __builtin_memset(bytes, 0, 4);
        return SC_OK;
    case SC_AUDIO_ACQUIRE:
        if (caller == preview)
            ++attempts;
        if (owner != free_device)
            return SC_BUSY;
        owner = caller;
        return SC_OK;
    case SC_AUDIO_RELEASE:
    case SC_AUDIO_ABORT:
        if (owner == conversation)
            ++foreign_changes;
        owner = free_device;
        return SC_OK;
    case SC_AUDIO_READ:
        return owner == caller ? SC_OK : SC_UNAVAILABLE;
    case SC_AUDIO_VOLUME:
        if (owner == conversation)
            ++foreign_changes;
        return SC_OK;
    case SC_WIDGET_LABEL:
    case SC_PREF_SET:
    case SC_WIDGET_SCHEDULE:
    case SC_WIDGET_SLIDER_VALUE:
        return SC_OK;
    default:
        assert(false && "Unhandled SDK operation");
        return SC_UNAVAILABLE;
    }
}
int main() {
    StackchanContext ctx{};
    auto acquired = ctx.audio.microphone.runtime.acquire({300, 12288});
    assert(acquired.isOk());
    caller = preview;
    default_behavior::VolumeSettings settings;
    MainScreenHandle screen{1};
    auto built = settings.build(ctx, screen, 4);
    assert(built.isOk());
    settings.slide(ctx, screen, {1, 1}, 25, true);
    settings.timeout(ctx, screen);
    assert(attempts == 1);
    for (unsigned i = 0; i < 3; ++i) {
        unsigned event = nondet_uint();
        __ESBMC_assume(event < 3);
        if (event == 0)
            settings.timeout(ctx, screen);
        if (event == 1)
            settings.slide(ctx, screen, {1, 1}, 75, true);
        if (event == 2)
            break;
    }
    settings.close(ctx);
    caller = conversation;
    voice::MonoPcm<1> frame{16000, {}};
    auto recorded = ctx.audio.microphone.read(frame);
    assert(recorded.isOk() && "Conversation can still record after preview closes");
    assert(owner == conversation && foreign_changes == 0);
}

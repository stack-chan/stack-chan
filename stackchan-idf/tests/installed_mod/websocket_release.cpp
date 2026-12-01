#include "stackchan_mod_installed.hpp"
#include "stackchan_websocket.hpp"
#include <cassert>
#include <esp_heap_caps.h>
#include <esp_websocket_client.h>

void websocketReleaseContract(stackchan::StackchanContext& context) {
    ModPlatform platform{};
    platform.websocketCall = stackchan::websocket::hostCall;
    platform.release = stackchan::websocket::closeHost;
    InstalledMod mod(context, platform);
    for (bool fail : {false, true}) {
        const auto first = sockets.size();
        assert(mod.start() == stackchan::mod_loader::Installed::loaded);
        assert(sockets.size() == first + 2);
        assert(!sockets[first].destroyed && !sockets[first + 1].destroyed);
        assert(allocations == 2);
        if (fail)
            mod.touchEnded();
        else
            mod.close();
        assert(sockets[first].destroyed && sockets[first + 1].destroyed);
        assert(allocations == 0);
        mod.close();
    }
}

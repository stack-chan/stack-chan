#include "xs.h"
#include "xsmc.h"
#include "../../../../../core/conversation/turn.h"
#include <string.h>

void xs_sc_turn_apply(xsMachine* the) {
    const uint32_t owner = xsmcToUnsigned(xsArg(1));
    const uint32_t event = xsmcToUnsigned(xsArg(2));
    void* bytes;
    xsUnsignedValue size;
    xsmcGetBufferWritable(xsArg(0), &bytes, &size);
    if (size != sizeof(struct sc_turn_state))
        xsRangeError("turn state");
    struct sc_turn_state state;
    memcpy(&state, bytes, sizeof(state));
    const int accepted = sc_turn_apply(&state, owner, event);
    memcpy(bytes, &state, sizeof(state));
    xsResult = xsBoolean(accepted);
}

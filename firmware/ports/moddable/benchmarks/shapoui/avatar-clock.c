#include "xsmc.h"
uint32_t benchmarkAvatarMs;
void xs_avatar_clock(xsMachine* the) {
    benchmarkAvatarMs = xsmcToInteger(xsArg(0));
}

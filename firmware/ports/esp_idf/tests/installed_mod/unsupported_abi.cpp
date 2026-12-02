#include <stdint.h>

// This guest intentionally advertises a future ABI; the host must reject it before startup.
extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version() {
    return 2;
}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t) {
    return 0;
}

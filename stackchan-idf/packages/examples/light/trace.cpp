#include "stackchan/mod.hpp"
#undef STACKCHAN_MOD
#define STACKCHAN_MOD(definition)
#include "mod.cpp"

extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version() {
    return 1;
}
extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t event) {
    if (event == SC_CONTEXT_CREATED) {
        const auto status = stackchan::detail::write(SC_LIGHT_TRACE, 1u);
        if (status.isErr())
            return status.error();
    }
    return stackchan::dispatch(mod, event);
}

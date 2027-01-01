#include "stackchan/mod_loader.hpp"
#include "wasm3.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace stackchan::mod_loader {
namespace {
bool signature(IM3Function f, uint32_t arguments) {
    return m3_GetArgCount(f) == arguments && m3_GetRetCount(f) == 1 &&
           m3_GetRetType(f, 0) == c_m3Type_i32 &&
           (!arguments || m3_GetArgType(f, 0) == c_m3Type_i32);
}
}

Module::~Module() { close(); }
void Module::close() {
    if (runtime_) m3_FreeRuntime(runtime_);
    if (env_) m3_FreeEnvironment(env_);
    std::free(ownedBytes_);
    runtime_ = nullptr;
    env_ = nullptr;
    event_ = nullptr;
    ownedBytes_ = nullptr;
    binding_ = {};
}
bool Module::fail(const char* reason) {
    std::snprintf(error_.data(), error_.size(), "%s", reason);
    return false;
}

bool Module::open(const uint8_t* wasm, size_t size, Dispatch dispatch, void* context, Limits limits) {
    close();
    error_[0] = 0;
    if (!wasm || !size || size > limits.moduleBytes || !dispatch || !limits.gas) return fail("invalid module input");
    gas_ = limits.gas;
    env_ = m3_NewEnvironment();
    if (!env_) return fail("no memory for interpreter");
    binding_ = {dispatch, context, false};
    runtime_ = m3_NewRuntime(env_, limits.stackBytes, &binding_);
    if (!runtime_) return fail("no memory for runtime");
    IM3Module mod{};
    IM3Function version{}, handler{};
    M3Result err = m3_SetResourceLimit(runtime_, c_m3Limit_MemoryBytes, limits.memoryBytes);
    if (!err) err = m3_SetResourceLimit(runtime_, c_m3Limit_TableElements, 256);
    if (!err) err = m3_SetResourceLimit(runtime_, c_m3Limit_GasUnits, gas_);
    if (!err) err = m3_ParseModule(env_, &mod, wasm, size);
    if (!err) err = m3_LoadModule(runtime_, mod);
    if (!err) {
        auto call = [](IM3Runtime runtime, IM3ImportContext, uint64_t* _sp, void* _mem) -> const void* {
            m3ApiReturnType(int32_t)
            m3ApiGetArg(uint32_t, op)
            m3ApiGetArg(uint32_t, offset)
            m3ApiGetArg(uint32_t, length)
            const size_t bounds = _mem ? m3_GetMemorySizeAt(_mem) : 0;
            if (!_mem || offset > bounds || length > bounds - offset)
                m3ApiTrap(m3Err_trapOutOfBoundsMemoryAccess);
            auto& binding = *static_cast<Binding*>(m3_GetUserData(runtime));
            if (!binding.active) m3ApiTrap("host import during MOD validation");
            m3ApiReturn(binding.dispatch(binding.context, op, static_cast<uint8_t*>(_mem) + offset, length));
        };
        err = m3_LinkRawFunction(mod, "stackchan", "call", "i(iii)", call);
        if (err == m3Err_functionLookupFailed) err = nullptr;
    }
    if (!err) err = m3_CompileModule(mod);
    if (!err) err = m3_FindFunction(&version, runtime_, "stackchan_abi_version");
    if (!err) err = m3_FindFunction(&handler, runtime_, "stackchan_event");
    if (err) return fail(err);
    if (!signature(version, 0) || !signature(handler, 1)) return fail("incorrect export signature");
    uint32_t abi{};
    err = m3_CallV(version);
    if (!err) err = m3_GetResultsV(version, &abi);
    if (err) return fail(err);
    if (abi != 1) return fail("unsupported MOD ABI");
    event_ = handler;
    binding_.active = true;
    return true;
}

uint64_t Module::consumedGas() const {
    return runtime_ ? m3_GetResourceUsage(runtime_, c_m3Limit_GasUnits) : 0;
}

bool Module::event(uint32_t kind) {
    if (!event_) return fail("MOD is not active");
    auto err = m3_SetResourceLimit(runtime_, c_m3Limit_GasUnits, gas_);
    if (!err) err = m3_CallV(event_, kind);
    int32_t status{};
    if (!err) err = m3_GetResultsV(event_, &status);
    if (err) return fail(err);
    if (status) {
        std::snprintf(error_.data(), error_.size(), "MOD event %u returned %d", unsigned(kind), int(status));
        return false;
    }
    return true;
}
}

#pragma once
#include "result.hpp"
#include <functional>
#include <optional>
#include <vector>

namespace stackchan {

enum class ModError { busy, setupFailed, unavailable };
using ModResult = Result<Unit, ModError>;

class ModScope {
    enum class State { open, closing, closed };
    std::vector<std::function<void()>> handlers_;
    State state_ = State::open;
public:
    ModScope() = default;
    ModScope(const ModScope&) = delete;
    ModScope& operator=(const ModScope&) = delete;
    ~ModScope() { close(); }

    void own(std::function<void()> cleanup) {
        if (state_ == State::closed) cleanup();
        else handlers_.push_back(std::move(cleanup));
    }

    void close() {
        if (state_ != State::open) return;
        state_ = State::closing;
        while (!handlers_.empty()) {
            auto cleanup = std::move(handlers_.back());
            handlers_.pop_back();
            cleanup();
        }
        state_ = State::closed;
    }
};

template<class Context>
struct Mod {
    bool (*onLaunch)() = nullptr;
    ModResult (*onContextCreated)(Context&, ModScope&) = nullptr;
    void (*onClose)() = nullptr;
};

// Lifecycle hooks run on the host task. A rendering task only reads snapshots.
template<class Context>
class ModHost {
    enum class State { idle, launching, active, closing };
    Context& context_;
    State state_ = State::idle;
    Mod<Context> active_{};
    std::optional<ModScope> scope_;
public:
    explicit ModHost(Context& context) : context_(context) {}
    ~ModHost() { close(); }
    ModHost(const ModHost&) = delete;
    ModHost& operator=(const ModHost&) = delete;

    Result<bool, ModError> launch(Mod<Context> mod) {
        using Launch = Result<bool, ModError>;
        if (state_ != State::idle) return Launch::err(ModError::busy);
        state_ = State::launching;
        if (mod.onLaunch && !mod.onLaunch()) {
            state_ = State::idle;
            return Launch::ok(false);
        }
        scope_.emplace();
        if (mod.onContextCreated) {
            auto result = mod.onContextCreated(context_, *scope_);
            if (result.isErr()) {
                scope_.reset();
                state_ = State::idle;
                return Launch::err(result.error());
            }
        }
        active_ = mod;
        state_ = State::active;
        return Launch::ok(true);
    }

    void close() {
        if (state_ != State::active) return;
        state_ = State::closing;
        if (active_.onClose) active_.onClose();
        scope_.reset();
        active_ = {};
        state_ = State::idle;
    }
};

} // namespace stackchan

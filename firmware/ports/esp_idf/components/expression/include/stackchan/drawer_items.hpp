#pragma once
#include "stackchan/drawer_abi.h"
#include <atomic>
#include <memory>
#include <utility>

namespace stackchan::expression {
struct DrawerOptions {
    std::atomic<unsigned> references{1};
    uint32_t token{};
    uint16_t count{};
    uint8_t kind{};
    std::unique_ptr<sc_drawer_option[]> options;
};
class DrawerOptionRef {
    DrawerOptions* value_{};

  public:
    DrawerOptionRef() = default;
    void adopt(std::unique_ptr<DrawerOptions> value) {
        DrawerOptionRef previous;
        previous.value_ = std::exchange(value_, value.release());
    }
    DrawerOptionRef(const DrawerOptionRef& other) : value_(other.value_) {
        if (value_)
            value_->references.fetch_add(1, std::memory_order_relaxed);
    }
    DrawerOptionRef(DrawerOptionRef&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    DrawerOptionRef& operator=(DrawerOptionRef other) noexcept {
        std::swap(value_, other.value_);
        return *this;
    }
    ~DrawerOptionRef() {
        if (value_ && value_->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete value_;
    }
    bool operator==(const DrawerOptionRef& other) const { return value_ == other.value_; }
    explicit operator bool() const { return value_ != nullptr; }
    const DrawerOptions* operator->() const { return value_; }
};
struct DrawerItemState {
    DrawerOptionRef spec;
    int selected = -1;
    bool active{};
    bool operator==(const DrawerItemState& other) const {
        return spec == other.spec && selected == other.selected && active == other.active;
    }
};
} // namespace stackchan::expression

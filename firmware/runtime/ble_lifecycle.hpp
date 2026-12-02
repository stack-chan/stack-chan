#pragma once
#include <memory>
#include <mutex>
#include <utility>
namespace stackchan::ble {
class Owner {
  public:
    virtual ~Owner() = default;
    virtual bool configure() { return true; }
    virtual bool synced() = 0;
};
template <class Port> class Lifecycle {
    Port& port_;
    std::mutex mutex_;
    std::unique_ptr<Owner> owner_;
    bool initialized_{}, running_{}, stopping_{}, retry_{};

    bool release() {
        retry_ = true;
        if (running_) {
            if (!stopping_ && !port_.requestStop())
                return false;
            stopping_ = true;
            if (!port_.join())
                return false;
            running_ = stopping_ = false;
        }
        if (initialized_ && !port_.deinit())
            return false;
        initialized_ = retry_ = false;
        owner_.reset();
        return true;
    }

  public:
    explicit Lifecycle(Port& port) : port_(port) {}
    bool start(std::unique_ptr<Owner> candidate) {
        std::lock_guard guard(mutex_);
        if (!candidate || (retry_ && !release()) || owner_)
            return false;
        owner_ = std::move(candidate);
        initialized_ = port_.init(*owner_);
        if (initialized_ && owner_->configure()) {
            running_ = port_.launch();
            if (running_ && port_.ready())
                return true;
        }
        release();
        return false;
    }
    bool stop(Owner& expected) {
        std::lock_guard guard(mutex_);
        return owner_.get() == &expected && release();
    }
    bool reap() {
        std::lock_guard guard(mutex_);
        return !retry_ || release();
    }
};
} // namespace stackchan::ble

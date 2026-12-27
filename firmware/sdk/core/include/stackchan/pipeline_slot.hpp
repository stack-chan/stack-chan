#pragma once
#include "voice.hpp"

namespace stackchan::voice {
struct PipelineStorage {
    void* address;
};
} // namespace stackchan::voice
inline void* operator new(size_t, stackchan::voice::PipelineStorage slot) noexcept {
    return slot.address;
}

namespace stackchan::voice {
// Wasm MODs have no allocator or global destructor registration. Close the slot
// on unload, before destroying its provider. Only reuse after successful cleanup.
template <class Provider> class PipelineSlot {
    using Pipeline = ConversationPipeline<Provider>;
    alignas(Pipeline) unsigned char storage_[sizeof(Pipeline)]{};
    Pipeline* current_{};
    bool starting_{}, closing_{}, quarantined_{};
    Status begin(PipelineOptions<Provider> options, const float* volume) {
        if (current_ || quarantined_)
            return Status::err(SC_BUSY);
        starting_ = true;
        current_ = new (PipelineStorage{storage_}) Pipeline(Pipeline::create(options));
        auto result = volume ? current_->setVolume(*volume) : Status::ok({});
        if (result.isOk())
            result = current_->start();
        starting_ = false;
        if (result.isErr())
            close();
        return result;
    }

  public:
    constexpr PipelineSlot() = default;
    PipelineSlot(const PipelineSlot&) = delete;
    PipelineSlot& operator=(const PipelineSlot&) = delete;
    explicit operator bool() const { return current_ != nullptr; }
    Pipeline* operator->() { return current_; }
    Status start(PipelineOptions<Provider> options) { return begin(options, nullptr); }
    Status start(PipelineOptions<Provider> options, float volume) { return begin(options, &volume); }
    Status close() {
        if (quarantined_)
            return Status::err(SC_IO);
        if (!current_)
            return Status::ok({});
        if (closing_)
            return Status::err(SC_BUSY);
        closing_ = true;
        auto result = current_->close();
        if (!starting_) {
            quarantined_ = result.isErr();
            // A failed provider may still call its listener. Keep the closed
            // object alive and do not recycle the address for another session.
            if (!quarantined_)
                current_->~Pipeline();
            current_ = nullptr;
        }
        closing_ = false;
        return result.isErr() ? Status::err(result.error()) : Status::ok({});
    }
};
} // namespace stackchan::voice

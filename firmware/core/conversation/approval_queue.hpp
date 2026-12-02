#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace stackchan::conversation {
enum class ApprovalDecision : uint8_t { undecided, approve, decline };
struct ApprovalRequest {
    std::string id, title, summary, detail;
    bool fileChange{}, truncated{};
    size_t bytes() const { return id.size() + title.size() + summary.size() + detail.size(); }
};
struct ApprovalEntry {
    ApprovalRequest request;
    ApprovalDecision decision{};
    bool suspended{};
};

class ApprovalQueue {
    std::vector<ApprovalEntry> entries_;
    size_t bytes_{};
    uint32_t revision_{};
    uint64_t retryAt_{};
    bool shown_{}, due_{};

    auto find(const std::string& id) {
        return std::find_if(entries_.begin(), entries_.end(),
                            [&](const auto& e) { return e.request.id == id; });
    }
    void refresh() {
        if (!++revision_)
            ++revision_;
        shown_ = due_ = false;
        retryAt_ = 0;
    }

  public:
    const ApprovalEntry* active() const { return entries_.empty() ? nullptr : &entries_.front(); }
    uint32_t revision() const { return revision_; }
    bool request(ApprovalRequest request) {
        auto it = find(request.id);
        const auto previous = it == entries_.end() ? 0 : it->request.bytes();
        if (request.id.empty() || request.bytes() > 65536 - (bytes_ - previous))
            return false;
        if (it == entries_.end()) {
            if (entries_.size() >= 32)
                return false;
            bytes_ += request.bytes();
            entries_.push_back({std::move(request)});
            if (entries_.size() == 1)
                refresh();
        } else {
            bytes_ = bytes_ - previous + request.bytes();
            const auto& old = it->request;
            if (old.fileChange != request.fileChange || old.title != request.title ||
                old.summary != request.summary || old.detail != request.detail ||
                old.truncated != request.truncated)
                it->decision = ApprovalDecision::undecided;
            it->request = std::move(request);
            it->suspended = false;
            if (it == entries_.begin())
                refresh();
        }
        return true;
    }
    void resolve(const std::string& id) {
        auto it = find(id);
        if (it == entries_.end())
            return;
        if (it == entries_.begin())
            refresh();
        bytes_ -= it->request.bytes();
        entries_.erase(it);
    }
    void suspend(const std::string& id) {
        auto it = find(id);
        if (it == entries_.end() || it->suspended)
            return;
        it->suspended = true;
        if (it == entries_.begin())
            refresh();
    }
    void displayed(uint32_t revision) {
        if (!active() || revision != revision_ || shown_ || active()->suspended)
            return;
        shown_ = due_ = true;
    }
    bool decide(uint32_t revision, ApprovalDecision decision) {
        if (!shown_ || revision != revision_ || !active() || active()->suspended ||
            active()->decision != ApprovalDecision::undecided || decision == ApprovalDecision::undecided)
            return false;
        entries_.front().decision = decision;
        due_ = true;
        return true;
    }
    bool due(uint64_t now) const {
        return shown_ && active() && !active()->suspended &&
               (due_ || (active()->decision != ApprovalDecision::undecided && now >= retryAt_));
    }
    void sent(uint64_t now) {
        due_ = false;
        retryAt_ = now + 2000;
    }
};
} // namespace stackchan::conversation

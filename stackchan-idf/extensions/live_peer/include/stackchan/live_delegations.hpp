#pragma once
#include "../../../../../host/runtime/json_string.hpp"
#include "../../../../sdk/include/stackchan/live_abi.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>

namespace stackchan::live {
class Delegations {
    struct Fragment {
        uint32_t serial;
        bool assistant;
        double end;
        unsigned units;
        std::string text;
    };
    enum class State : uint8_t { free, queued, running, completed, expired };
    struct Job {
        State state{};
        std::string id, result;
        int64_t deadline{};
        sc_live_delegation_input input;
    };
    std::array<Job, 4> jobs_{};
    std::deque<Fragment> transcript_;
    std::deque<std::string> completed_;
    std::deque<std::pair<std::string, std::string>> comments_;
    unsigned units_{}, serial_{};
    uint32_t sequence_{};
    static unsigned units(std::string_view text) {
        unsigned result{};
        for (size_t i = 0; i < text.size();) {
            auto first = static_cast<unsigned char>(text[i++]);
            if (first <= 127) {
                ++result;
                continue;
            }
            unsigned extra = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
            if (first < 0xc2 || first > 0xf4 || extra > text.size() - i)
                return UINT32_MAX;
            uint32_t scalar = first & (0x7f >> (extra + 1));
            for (unsigned j = 0; j < extra; ++j) {
                auto tail = static_cast<unsigned char>(text[i++]);
                if ((tail & 0xc0) != 0x80)
                    return UINT32_MAX;
                scalar = (scalar << 6u) | (tail & 63);
            }
            if ((extra == 2 && scalar < 0x800) || (extra == 3 && scalar < 0x10000) ||
                (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff)
                return UINT32_MAX;
            result += extra == 3 ? 2 : 1;
        }
        return result;
    }
    static size_t next(std::string_view text, size_t pos) {
        ++pos;
        while (pos < text.size() && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80)
            ++pos;
        return pos;
    }
    void remember(const std::string& id) {
        completed_.push_back(id);
        if (completed_.size() > 256)
            completed_.pop_front();
    }
    static constexpr auto failed = R"({"status":"failed","error":"provider_failed"})";
    static constexpr auto timeout = R"({"status":"failed","error":"deadline_exceeded"})";

  public:
    bool enqueue(std::string_view id, std::string_view text) {
        if (comments_.size() >= 144)
            return false;
        comments_.emplace_back(id, text);
        return true;
    }
    bool pop(std::pair<std::string, std::string>& comment) {
        if (comments_.empty())
            return false;
        comment = std::move(comments_.front());
        comments_.pop_front();
        return true;
    }
    bool fragment(bool assistant, double start, double end, std::string_view text) {
        if (!std::isfinite(start) || !std::isfinite(end) || end < start)
            return false;
        auto count = units(text);
        if (count == UINT32_MAX)
            return false;
        size_t first{};
        bool split{};
        while (count > 8192) {
            auto consumed = static_cast<unsigned char>(text[first]) >= 0xf0 ? 2u : 1u;
            split = count == 8193 && consumed == 2;
            count -= consumed;
            first = next(text, first);
        }
        std::string suffix(split ? "\xef\xbf\xbd" : "");
        suffix += text.substr(first);
        count += unsigned(split);
        transcript_.push_back({++serial_, assistant, end, count, std::move(suffix)});
        units_ += count;
        while (units_ > 8192 || transcript_.size() > 128) {
            units_ -= transcript_.front().units;
            transcript_.pop_front();
        }
        return true;
    }
    template <class Busy> void request(std::string_view id, double offset, int64_t now, Busy busy) {
        if (id.empty() || id.size() > 256 ||
            std::find(completed_.begin(), completed_.end(), id) != completed_.end())
            return;
        Job* slot{};
        for (auto& job : jobs_) {
            if (job.state != State::free && job.id == id)
                return;
            if (!slot && job.state == State::free)
                slot = &job;
        }
        if (!slot) {
            remember(std::string(id));
            busy(id, R"({"status":"failed","error":"device_busy"})");
            return;
        }
        slot->state = State::queued;
        slot->deadline = now + 30000000;
        slot->id = id;
        slot->result.clear();
        auto& input = slot->input;
        if (!++sequence_)
            ++sequence_;
        input.job = sequence_;
        input.count = input.bytes = 0;
        for (const auto& frag : transcript_) {
            if (!(frag.end <= offset))
                continue;
            auto& part = input.fragments[input.count++];
            part = {
                frag.serial, uint16_t(input.bytes), uint16_t(frag.text.size()), uint8_t(frag.assistant), {}};
            memcpy(input.text + input.bytes, frag.text.data(), frag.text.size());
            input.bytes += frag.text.size();
        }
    }

  private:
    Job* nextJob() {
        Job* oldest{};
        for (auto& job : jobs_)
            if (job.state == State::queued && (!oldest || job.deadline < oldest->deadline))
                oldest = &job;
        return oldest;
    }

  public:
    void take(void* raw) {
        uint32_t zero{};
        memcpy(raw, &zero, sizeof(zero));
        if (auto* oldest = nextJob()) {
            auto& in = oldest->input;
            memcpy(raw, &in, offsetof(sc_live_delegation_input, text) + in.bytes);
            oldest->state = State::running;
        }
    }
    bool context(void* raw, uint32_t format) {
        if (format > SC_LIVE_CHAT_MESSAGES)
            return false;
        uint32_t header[]{format, 0, 0};
        auto* job = nextJob();
        if (job) {
            auto& in = job->input;
            std::string json;
            json.reserve(in.bytes + in.count * 80);
            for (unsigned i = 0; i < in.count; ++i) {
                const auto& f = in.fragments[i];
                auto text = std::string_view(in.text + f.offset, f.bytes);
                if (i)
                    json += ',';
                if (format == SC_LIVE_CHAT_MESSAGES) {
                    if (f.assistant) {
                        json += R"({"role":"assistant","content":)";
                        stackchan::json::quote(json, text);
                        json += '}';
                        continue;
                    }
                    json += R"({"role":"user","content":[{"type":"text","text":)";
                } else if (f.assistant) {
                    json += R"({"type":"message","role":"assistant","id":"fragment_)";
                    json += std::to_string(f.serial);
                    json += R"(","content":[{"type":"output_text","text":)";
                } else {
                    json += R"({"type":"message","role":"user","content":[{"type":"input_text","text":)";
                }
                stackchan::json::quote(json, text);
                json += "}]}";
            }
            if (json.size() > sizeof(sc_live_delegation_context::json))
                return false;
            header[1] = in.job;
            header[2] = uint32_t(json.size());
            memcpy(static_cast<char*>(raw) + sizeof(header), json.data(), json.size());
            job->state = State::running;
        }
        memcpy(raw, header, sizeof(header));
        return true;
    }
    bool submit(uint32_t token, std::string_view text) {
        for (auto& job : jobs_) {
            if (job.input.job != token || (job.state != State::running && job.state != State::expired))
                continue;
            if (job.state == State::expired)
                job.state = State::free;
            else {
                job.result = text.empty() || units(text) > 4096 ? failed : std::string(text);
                job.state = State::completed;
            }
            return true;
        }
        return false;
    }
    template <class Send> void dispatch(int64_t now, Send send) {
        for (auto& job : jobs_) {
            if (job.state == State::free || job.state == State::expired)
                continue;
            if (now >= job.deadline) {
                send(job.id, timeout);
                remember(job.id);
                job.state = job.state == State::running ? State::expired : State::free;
            } else if (job.state == State::completed) {
                std::string_view text(job.result);
                for (size_t pos = 0; pos < text.size();) {
                    auto begin = pos;
                    for (unsigned i = 0; i < 120 && pos < text.size(); ++i)
                        pos = next(text, pos);
                    send(job.id, text.substr(begin, pos - begin));
                }
                remember(job.id);
                job.state = State::free;
            }
        }
    }
};
} // namespace stackchan::live

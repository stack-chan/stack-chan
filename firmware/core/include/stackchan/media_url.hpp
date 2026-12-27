#pragma once
#include <stddef.h>

namespace stackchan::media {
struct Url {
    static constexpr size_t capacity = 2048;
    char bytes[capacity]{};
    size_t size{};

    bool resolve(const char* reference, const char* base = nullptr, bool redirect = false);
};

// The feed resumes this resolver between guest timer events. Its inputs and
// output must remain valid until the result is ready or invalid.
class UrlResolution {
  public:
    // NOLINTNEXTLINE(performance-enum-size) - Preserve the verified COM12 binary.
    enum class Result { pending, ready, invalid };

    void start(Url& output, const char* reference, const char* base = nullptr, bool redirect = false) {
        output_ = &output;
        output.size = 0;
        output.bytes[0] = 0;
        cursor_ = scan_ = reference;
        base_ = base;
        redirect_ = redirect;
        firstComponent_ = true;
        colon_ = false;
        phase_ = reference ? Phase::reference : Phase::invalid;
    }

    Result advance() {
        for (unsigned i = 0; i < 64 && phase_ != Phase::ready && phase_ != Phase::invalid; ++i)
            step();
        return phase_ == Phase::ready     ? Result::ready
               : phase_ == Phase::invalid ? Result::invalid
                                          : Result::pending;
    }

  private:
    // NOLINTNEXTLINE(performance-enum-size) - Preserve the verified COM12 binary.
    enum class Phase { reference, authority, basePath, baseQuery, path, segment, pop, copy, ready, invalid };
    Phase phase_ = Phase::invalid, afterCopy_{};
    Url* output_{};
    const char *cursor_{}, *scan_{}, *tail_{}, *base_{}, *path_{}, *directory_{}, *copy_{}, *copyEnd_{};
    size_t origin_{};
    bool redirect_{}, newAuthority_{}, firstComponent_{}, colon_{};

    static size_t protocol(const char* p) {
        const char* keyword = "http";
        for (unsigned i = 0; i < 4; ++i)
            if (!p[i] || (p[i] | 32) != keyword[i])
                return 0;
        if (p[4] == ':')
            return 5;
        return (p[4] | 32) == 's' && p[5] == ':' ? 6 : 0;
    }

    static unsigned dotSegment(const char* p, size_t length) {
        unsigned dots = 0;
        while (length && dots < 2) {
            if (*p == '.') {
                ++p;
                --length;
            } else if (length >= 3 && p[0] == '%' && p[1] == '2' && (p[2] | 32) == 'e') {
                p += 3;
                length -= 3;
            } else
                return 0;
            ++dots;
        }
        return length ? 0 : dots;
    }

    bool append(char c) {
        auto& out = *output_;
        if (out.size == Url::capacity - 1) {
            phase_ = Phase::invalid;
            return false;
        }
        out.bytes[out.size++] = c;
        out.bytes[out.size] = 0;
        return true;
    }

    void copy(const char* first, const char* last, Phase after) {
        copy_ = first;
        copyEnd_ = last;
        afterCopy_ = after;
        phase_ = Phase::copy;
    }

    void startAuthority() {
        auto explicitScheme = protocol(cursor_);
        auto baseScheme = base_ ? protocol(base_) : 0;
        if (!explicitScheme && (!baseScheme || base_[baseScheme] != '/' || base_[baseScheme + 1] != '/')) {
            phase_ = Phase::invalid;
            return;
        }
        auto scheme = explicitScheme ? explicitScheme : baseScheme;
        if (redirect_ && baseScheme == 6 && scheme != 6) {
            phase_ = Phase::invalid;
            return;
        }
        if (explicitScheme)
            cursor_ += explicitScheme;
        else if (colon_) {
            phase_ = Phase::invalid;
            return;
        }
        newAuthority_ = tail_ - cursor_ >= 2 && cursor_[0] == '/' && cursor_[1] == '/';
        if (explicitScheme && !newAuthority_) {
            phase_ = Phase::invalid;
            return;
        }
        scan_ = newAuthority_ ? cursor_ + 2 : base_ + baseScheme + 2;
        path_ = scan_; // Authority start until we find its first delimiter.
        const char* prefix = scheme == 6 ? "https://" : "http://";
        copy(prefix, prefix + scheme + 2, Phase::authority);
    }

    void startPath() {
        phase_ = Phase::path;
        if (output_->size == origin_ && (cursor_ == tail_ || *cursor_ != '/'))
            append('/');
    }

    void step() {
        switch (phase_) {
        case Phase::reference:
            if (!*scan_ || *scan_ == '#') {
                tail_ = scan_;
                startAuthority();
            } else if (static_cast<unsigned char>(*scan_) <= 32 || *scan_ == '\\') {
                phase_ = Phase::invalid;
            } else {
                if (*scan_ == '/' || *scan_ == '?')
                    firstComponent_ = false;
                if (firstComponent_ && *scan_ == ':')
                    colon_ = true;
                ++scan_;
            }
            break;
        case Phase::authority:
            if (!*scan_ || *scan_ == '/' || *scan_ == '?' || *scan_ == '#') {
                if (scan_ == path_) {
                    phase_ = Phase::invalid;
                    break;
                }
                origin_ = output_->size;
                if (newAuthority_)
                    cursor_ = scan_;
                if (!newAuthority_ && (cursor_ == tail_ || *cursor_ != '/')) {
                    directory_ = path_ = scan_;
                    phase_ = Phase::basePath;
                } else
                    startPath();
            } else if (*scan_ == '@' || *scan_ == '\\' || static_cast<unsigned char>(*scan_) <= 32) {
                phase_ = Phase::invalid;
            } else
                append(*scan_++);
            break;
        case Phase::basePath:
            if (!*scan_ || *scan_ == '?' || *scan_ == '#') {
                if (cursor_ == tail_ && *scan_ == '?') {
                    auto query = scan_++;
                    copy(path_, query, Phase::baseQuery);
                    path_ = query;
                } else {
                    auto end = cursor_ != tail_ && *cursor_ != '?' ? directory_ : scan_;
                    copy(path_, end, Phase::path);
                    if (end == path_ && output_->size == origin_)
                        append('/');
                }
            } else {
                if (*scan_++ == '/')
                    directory_ = scan_;
            }
            break;
        case Phase::baseQuery:
            if (!*scan_ || *scan_ == '#') {
                if (output_->size != origin_ || append('/'))
                    copy(path_, scan_, Phase::ready);
            } else
                ++scan_;
            break;
        case Phase::path:
            if (cursor_ == tail_ || *cursor_ == '?') {
                copy(cursor_, tail_, Phase::ready);
            } else {
                if (*cursor_ == '/' && !append(*cursor_++))
                    break;
                scan_ = cursor_;
                phase_ = Phase::segment;
            }
            break;
        case Phase::segment:
            if (scan_ < tail_ && *scan_ != '/' && *scan_ != '?') {
                ++scan_;
                break;
            }
            if (auto dots = dotSegment(cursor_, scan_ - cursor_)) {
                cursor_ = scan_ < tail_ && *scan_ == '/' ? scan_ + 1 : scan_;
                phase_ = Phase::path;
                if (dots == 2 && output_->size > origin_ + 1) {
                    if (output_->bytes[output_->size - 1] == '/')
                        --output_->size;
                    phase_ = Phase::pop;
                }
            } else {
                copy(cursor_, scan_, Phase::path);
                cursor_ = scan_;
            }
            break;
        case Phase::pop:
            if (output_->size > origin_ + 1 && output_->bytes[output_->size - 1] != '/') {
                --output_->size;
            } else {
                output_->bytes[output_->size] = 0;
                phase_ = Phase::path;
            }
            break;
        case Phase::copy:
            if (copy_ == copyEnd_)
                phase_ = afterCopy_;
            else
                append(*copy_++);
            break;
        case Phase::ready:
        case Phase::invalid:
            break;
        }
    }
};

inline bool Url::resolve(const char* reference, const char* base, bool redirect) {
    UrlResolution resolution;
    resolution.start(*this, reference, base, redirect);
    auto result = resolution.advance();
    while (result == UrlResolution::Result::pending)
        result = resolution.advance();
    return result == UrlResolution::Result::ready;
}

inline bool isRedirect(unsigned code) {
    return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
}
} // namespace stackchan::media

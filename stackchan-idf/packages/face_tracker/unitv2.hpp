#pragma once
#include "stackchan/json_view.hpp"
#include "stackchan/mod_abi.h"

namespace unitv2 {
class Receiver {
    enum class Role { other, root, faces, box };
    enum class Need { keyOrEnd, key, colon, valueOrEnd, value, separator };
    struct Level {
        char end;
        Role role;
        Need need;
        bool first;
    };
    Level levels_[13]{};
    unsigned depth_{}, length_{}, tokenSize_{}, present_{}, unicodeLeft_{};
    char token_[64]{};
    float numbers_[4]{};
    int field_{-1};
    bool faceKey_{}, string_{}, primitive_{}, escape_{}, longToken_{}, invalid_{}, done_{};

    static bool white(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    void append(char c) {
        if (tokenSize_ < sizeof(token_))
            token_[tokenSize_++] = c;
        else
            longToken_ = true;
    }
    void token(char c) {
        tokenSize_ = 0;
        longToken_ = false;
        append(c);
    }
    void consumed() {
        if (!depth_) {
            done_ = true;
            return;
        }
        levels_[depth_ - 1].need = Need::separator;
        levels_[depth_ - 1].first = false;
    }
    void scalar(bool isString) {
        if (!depth_) {
            invalid_ = true;
            return;
        }
        auto &parent = levels_[depth_ - 1];
        if (parent.need == Need::key || parent.need == Need::keyOrEnd) {
            if (!isString) {
                invalid_ = true;
                return;
            }
            faceKey_ = !longToken_ && tokenSize_ == 6 && token_[1] == 'f' && token_[2] == 'a' &&
                       token_[3] == 'c' && token_[4] == 'e';
            field_ = -1;
            if (parent.role == Role::box && tokenSize_ == 3)
                for (int i = 0; i < 4; ++i)
                    if (token_[1] == "xywh"[i])
                        field_ = i;
            parent.need = Need::colon;
            return;
        }
        if (parent.need != Need::value && parent.need != Need::valueOrEnd) {
            invalid_ = true;
            return;
        }
        if (!isString) {
            auto value = stackchan::JsonView::parse(token_, tokenSize_);
            if (longToken_ || !value.valid()) {
                invalid_ = true;
                return;
            }
            if (parent.role == Role::box && field_ >= 0 && value.number(numbers_[field_]))
                present_ |= 1u << field_;
        }
        consumed();
    }
    void consume(char c) {
        if (white(c))
            return;
        if (done_) {
            invalid_ = true;
            return;
        }
        if (depth_) {
            auto &p = levels_[depth_ - 1];
            if (p.need == Need::value && p.role == Role::root && faceKey_)
                present_ = 0;
            if (p.need == Need::value && p.role == Role::box && field_ >= 0)
                present_ &= ~(1u << field_);
            if (c == p.end && (p.need == Need::separator || p.need == Need::keyOrEnd ||
                               p.need == Need::valueOrEnd)) {
                --depth_;
                consumed();
                return;
            }
            if (p.need == Need::separator) {
                if (c != ',')
                    invalid_ = true;
                p.need = p.end == '}' ? Need::key : Need::value;
                return;
            }
            if (p.need == Need::colon) {
                if (c != ':')
                    invalid_ = true;
                p.need = Need::value;
                return;
            }
            if (p.need == Need::key || p.need == Need::keyOrEnd) {
                if (c != '"') {
                    invalid_ = true;
                    return;
                }
            }
        }
        if (c == '"') {
            string_ = true;
            escape_ = false;
            unicodeLeft_ = 0;
            token(c);
            return;
        }
        if (c == '{' || c == '[') {
            if (depth_ == 13) {
                invalid_ = true;
                return;
            }
            Role role = Role::other;
            if (!depth_ && c == '{')
                role = Role::root;
            if (depth_) {
                auto &p = levels_[depth_ - 1];
                if (p.role == Role::root && faceKey_ && c == '[') {
                    role = Role::faces;
                    present_ = 0;
                }
                if (p.role == Role::faces && p.first && c == '{')
                    role = Role::box;
            }
            levels_[depth_++] = {c == '{' ? '}' : ']', role,
                                 c == '{' ? Need::keyOrEnd : Need::valueOrEnd, true};
            return;
        }
        primitive_ = true;
        token(c);
    }

  public:
    void clear() {
        depth_ = length_ = present_ = tokenSize_ = 0;
        string_ = primitive_ = escape_ = invalid_ = done_ = longToken_ = faceKey_ = false;
        field_ = -1;
    }
    template <class F> void finish(F &&found) {
        if (!invalid_ && done_ && present_ == 15 && numbers_[2] > 0 && numbers_[3] > 0) {
            sc_point target{.8f, .8f * ((320 - (numbers_[0] + numbers_[2] / 2)) / 320),
                            (numbers_[1] + numbers_[3] / 2) / 480};
            if (__builtin_isfinite(target.y) && __builtin_isfinite(target.z))
                found(target);
        }
        clear();
    }
    template <class F> void feed(char c, F &&found) {
        if (c == '|' && (!string_ || length_ > 4096)) {
            finish(found);
            return;
        }
        if (++length_ > 4096) {
            invalid_ = true;
            return;
        }
        if (string_) {
            append(c);
            if (unicodeLeft_) {
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                    invalid_ = true;
                --unicodeLeft_;
            } else if (escape_) {
                if (c == 'u')
                    unicodeLeft_ = 4;
                else if (c != '"' && c != '\\' && c != '/' && c != 'b' && c != 'f' && c != 'n' &&
                         c != 'r' && c != 't')
                    invalid_ = true;
                escape_ = false;
            } else if (c == '\\')
                escape_ = true;
            else if (c == '"') {
                string_ = false;
                if (!invalid_)
                    scalar(true);
            } else if (static_cast<unsigned char>(c) < 32)
                invalid_ = true;
            return;
        }
        if (invalid_)
            return;
        if (primitive_) {
            if (c != ',' && c != ']' && c != '}' && !white(c)) {
                append(c);
                return;
            }
            primitive_ = false;
            scalar(false);
            if (invalid_)
                return;
        }
        consume(c);
    }
};
} // namespace unitv2

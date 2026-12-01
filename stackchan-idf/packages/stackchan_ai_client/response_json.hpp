#pragma once
#include <stackchan/json_view.hpp>
#include <stackchan/mod.hpp>

namespace hub {
// An incremental JSON cursor. A visit borrows the original response bytes;
// skipped fields and agent lists need no token allocations or intermediate copies.
class ResponseJson {
  public:
    using Text = stackchan::Text;
    enum class Result : uint8_t { more, done, invalid };

  private:
    enum class Expect : uint8_t { value, keyOrEnd, key, colon, valueOrEnd, commaOrEnd, done };
    struct Frame {
        Expect expect{};
        Text key{};
        uint32_t start{};
        char close{};
    } frames_[14]{};
    enum class Lex : uint8_t { none, string, literal, number };
    enum class Number : uint8_t {
        sign,
        zero,
        whole,
        point,
        fraction,
        exponent,
        exponentSign,
        exponentDigits
    };
    Text input_;
    unsigned pos_{}, depth_{}, start_{}, unicode_{};
    Lex lex_{};
    Number number_{};
    bool escape_{};
    const char* literal_{};

    static bool space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    bool numberChar(char c) {
        if (digit(c)) {
            if (number_ == Number::zero)
                return false;
            if (number_ == Number::sign)
                number_ = c == '0' ? Number::zero : Number::whole;
            else if (number_ == Number::point)
                number_ = Number::fraction;
            else if (number_ == Number::exponent || number_ == Number::exponentSign)
                number_ = Number::exponentDigits;
            return true;
        }
        if (c == '.' && (number_ == Number::zero || number_ == Number::whole))
            number_ = Number::point;
        else if ((c == 'e' || c == 'E') &&
                 (number_ == Number::zero || number_ == Number::whole || number_ == Number::fraction))
            number_ = Number::exponent;
        else if ((c == '+' || c == '-') && number_ == Number::exponent)
            number_ = Number::exponentSign;
        else
            return false;
        return true;
    }
    bool numberComplete() const {
        return number_ == Number::zero || number_ == Number::whole || number_ == Number::fraction ||
               number_ == Number::exponentDigits;
    }
    bool stringChar(char c) {
        if (unicode_) {
            if (!digit(c) && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F'))
                return false;
            --unicode_;
        } else if (escape_) {
            escape_ = false;
            if (c == 'u')
                unicode_ = 4;
            else if (c != '"' && c != '\\' && c != '/' && c != 'b' && c != 'f' && c != 'n' && c != 'r' &&
                     c != 't')
                return false;
        } else if (c == '\\')
            escape_ = true;
        else if (c == '"')
            lex_ = Lex::none;
        else if (static_cast<unsigned char>(c) < 32)
            return false;
        return true;
    }
    template <typename Visit> void complete(unsigned start, Visit& visit) {
        auto& parent = frames_[depth_];
        Text raw{input_.data + start, pos_ - start};
        if (parent.expect == Expect::key || parent.expect == Expect::keyOrEnd) {
            parent.key = raw;
            parent.expect = Expect::colon;
        } else {
            visit(depth_, parent.key, raw);
            parent.expect = depth_ ? Expect::commaOrEnd : Expect::done;
        }
    }

  public:
    static bool named(Text key, const char* name) {
        // The longest field we select has 25 ASCII characters. A JSON \uXXXX
        // escape can expand each character sixfold.
        return key.size <= 152 && stackchan::JsonView::parse(key.data, key.size).identifierEquals(name);
    }
    bool array(unsigned depth) const { return frames_[depth].close == ']'; }
    Text key(unsigned depth) const { return frames_[depth].key; }
    void begin(Text input) {
        input_ = input;
        pos_ = depth_ = unicode_ = 0;
        escape_ = false;
        lex_ = Lex::none;
        frames_[0] = {};
    }
    template <typename Visit> Result advance(Visit visit) {
        unsigned limit = pos_ + 96;
        while (pos_ < input_.size && pos_ < limit) {
            char c = input_.data[pos_++];
            if (lex_ != Lex::none) {
                if (lex_ == Lex::string) {
                    if (!stringChar(c))
                        return Result::invalid;
                } else if (lex_ == Lex::literal) {
                    if (c != *literal_++)
                        return Result::invalid;
                    if (!*literal_)
                        lex_ = Lex::none;
                } else if (!numberChar(c)) {
                    if (!numberComplete())
                        return Result::invalid;
                    --pos_;
                    lex_ = Lex::none;
                }
                if (lex_ == Lex::none) {
                    complete(start_, visit);
                    return Result::more;
                }
                continue;
            }
            if (space(c))
                continue;
            auto& frame = frames_[depth_];
            if (depth_ && c == frame.close &&
                (frame.expect == Expect::commaOrEnd || frame.expect == Expect::valueOrEnd ||
                 frame.expect == Expect::keyOrEnd)) {
                unsigned start = frame.start;
                --depth_;
                complete(start, visit);
                return Result::more;
            }
            if (frame.expect == Expect::commaOrEnd && c == ',') {
                frame.expect = frame.close == ']' ? Expect::value : Expect::key;
                continue;
            }
            if (frame.expect == Expect::colon && c == ':') {
                frame.expect = Expect::value;
                continue;
            }
            bool value = frame.expect == Expect::value || frame.expect == Expect::valueOrEnd;
            if (value && depth_ > 12)
                return Result::invalid;
            if (!value && !((frame.expect == Expect::key || frame.expect == Expect::keyOrEnd) && c == '"'))
                return Result::invalid;
            start_ = pos_ - 1;
            if (c == '{' || c == '[') {
                if (depth_ >= 13)
                    return Result::invalid;
                frames_[++depth_] = {
                    c == '{' ? Expect::keyOrEnd : Expect::valueOrEnd, {}, start_, c == '{' ? '}' : ']'};
            } else if (c == '"')
                lex_ = Lex::string;
            else if (c == 't' || c == 'f' || c == 'n') {
                literal_ = c == 't' ? "rue" : c == 'f' ? "alse" : "ull";
                lex_ = Lex::literal;
            } else if (c == '-' || digit(c)) {
                number_ = c == '-' ? Number::sign : c == '0' ? Number::zero : Number::whole;
                lex_ = Lex::number;
            } else
                return Result::invalid;
        }
        if (pos_ < input_.size)
            return Result::more;
        if (lex_ == Lex::number && numberComplete()) {
            lex_ = Lex::none;
            complete(start_, visit);
        }
        return !depth_ && frames_[0].expect == Expect::done && lex_ == Lex::none ? Result::done
                                                                                 : Result::invalid;
    }
};
} // namespace hub

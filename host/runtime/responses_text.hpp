#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/json_view.hpp"
#include "../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../stackchan-idf/sdk/include/stackchan/responses_abi.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace stackchan::responses {
using S = std::string_view;
inline S raw(JsonView v) {
    return v.valid() ? S(v.data(), v.size()) : S{};
}
inline JsonView parse(S s) {
    return JsonView::parse(s.data(), s.size());
}
inline bool string(JsonView v) {
    return raw(v).starts_with('"');
}
inline bool array(JsonView v) {
    return raw(v).starts_with('[');
}
inline unsigned units(S s) {
    unsigned result = 0;
    for (uint8_t c : s)
        if ((c & 192) != 128)
            result += c >= 240 ? 2 : 1;
    return result;
}
inline void utf8(std::string& out, unsigned code) {
    if (code < 128) {
        out.push_back(char(code));
        return;
    }
    if (code >= 65536) {
        out.push_back(char(240 | (code >> 18)));
        out.push_back(char(128 | ((code >> 12) & 63)));
    } else if (code >= 2048)
        out.push_back(char(224 | (code >> 12)));
    else
        out.push_back(char(192 | (code >> 6)));
    if (code >= 2048)
        out.push_back(char(128 | ((code >> 6) & 63)));
    out.push_back(char(128 | (code & 63)));
}
inline bool decode(S token, std::string& value) {
    value.clear();
    if (token.size() < 2 || token.front() != '"' || token.back() != '"')
        return false;
    auto hex = [&](size_t& i, unsigned& code) {
        if (i + 4 >= token.size())
            return false;
        auto start = token.data() + i;
        auto result = std::from_chars(start, start + 4, code, 16);
        i += 4;
        return result.ec == std::errc{} && result.ptr == start + 4;
    };
    for (size_t i = 1; i + 1 < token.size();) {
        char c = token[i++];
        if (c != '\\') {
            value += c;
            continue;
        }
        if (i + 1 >= token.size())
            return false;
        c = token[i++];
        switch (c) {
        case 'n':
            value += '\n';
            break;
        case 't':
            value += '\t';
            break;
        case 'r':
            value += '\r';
            break;
        case 'b':
            value += '\b';
            break;
        case 'f':
            value += '\f';
            break;
        case 'u': {
            unsigned n = 0;
            if (!hex(i, n))
                return false;
            if (n >= 0xd800 && n <= 0xdbff) {
                unsigned lo = 0;
                if (i + 2 >= token.size() || token.substr(i, 2) != "\\u")
                    return false;
                i += 2;
                if (!hex(i, lo) || lo < 0xdc00 || lo > 0xdfff)
                    return false;
                n = 0x10000 + ((n - 0xd800) << 10) + lo - 0xdc00;
            }
            if (n >= 0xdc00 && n <= 0xdfff)
                return false;
            utf8(value, n);
            break;
        }
        default:
            value += c;
            break;
        }
    }
    return true;
}
inline void quote(std::string& out, S value) {
    constexpr char digits[] = "0123456789abcdef";
    out += '"';
    for (uint8_t c : value)
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (c < 32) {
                out += "\\u00";
                out += digits[c >> 4];
                out += digits[c & 15];
            } else
                out += char(c);
        }
    out += '"';
}
inline void number(std::string& out, S token) {
    std::string copy(token);
    double value = std::strtod(copy.c_str(), nullptr);
    if (!std::isfinite(value)) {
        out += "null";
        return;
    }
    if (value == 0) {
        out += '0';
        return;
    }
    if (value < 0) {
        out += '-';
        value = -value;
    }
    char buf[48]{};
    auto converted = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::scientific);
    if (converted.ec != std::errc{}) {
        out += copy;
        return;
    }
    S scientific(buf, converted.ptr - buf);
    const auto e = scientific.find('e');
    auto digits = std::string(scientific.substr(0, e));
    if (digits.size() > 1)
        digits.erase(1, 1);
    int exponent = std::atoi(buf + e + 1);
    if (exponent >= 21 || exponent < -6) {
        out += digits.front();
        if (digits.size() > 1) {
            out += '.';
            out += digits.substr(1);
        }
        out += 'e';
        if (exponent >= 0)
            out += '+';
        out += std::to_string(exponent);
    } else if (exponent < 0) {
        out += "0.";
        out.append(-exponent - 1, '0');
        out += digits;
    } else {
        size_t dot = size_t(exponent + 1);
        if (dot >= digits.size()) {
            out += digits;
            out.append(dot - digits.size(), '0');
        } else {
            out += digits.substr(0, dot);
            out += '.';
            out += digits.substr(dot);
        }
    }
}
inline std::string compact(S json) {
    std::string result, value;
    for (size_t i = 0; i < json.size();) {
        auto begin = i;
        char c = json[i++];
        if (c == '"') {
            while (i < json.size()) {
                auto ch = json[i++];
                if (ch == '\\')
                    ++i;
                else if (ch == '"')
                    break;
            }
            auto token = json.substr(begin, i - begin);
            if (decode(token, value))
                quote(result, value);
            else
                result += token;
        } else if ((c >= '0' && c <= '9') || c == '-') {
            while (i < json.size() && std::strchr("0123456789+-.eE", json[i]))
                ++i;
            number(result, json.substr(begin, i - begin));
        } else if (c != ' ' && c != '\r' && c != '\n' && c != '\t')
            result += c;
    }
    return result;
}
inline std::string user(S input) {
    std::string s = R"({"type":"message","role":"user","content":[{"type":"input_text","text":)";
    quote(s, input);
    return s + "}]}";
}
inline bool next(JsonView list, unsigned index, JsonView& item) {
    item = list.at(index);
    return item.valid();
}
using Fields = std::array<S, 6>;
inline int prepare(const Fields& f, std::string& body) {
    const auto [model, endpoint, instructions, input, history, unused] = f;
    if (model.empty() || units(input) > 4096)
        return SC_INVALID;
    std::string provider(endpoint);
    provider += '#';
    provider += model;
    body = "{\"model\":";
    quote(body, model);
    body += ",\"stream\":true,\"store\":false,\"instructions\":";
    quote(body, instructions);
    body += ",\"tools\":[],\"max_output_tokens\":1024,\"input\":[";
    auto turns = parse(history);
    if (!array(turns))
        return SC_INVALID;
    JsonView turn, item;
    for (unsigned i = 0; next(turns, i, turn); ++i) {
        if (!array(turn))
            return SC_INVALID;
        for (unsigned j = 0; next(turn, j, item); ++j) {
            if (item.field("type").equals("\"provider_item\"")) {
                std::string name;
                if (!decode(raw(item.field("provider")), name) || name != provider)
                    return SC_UNAVAILABLE;
                item = item.field("value");
                if (!item.valid())
                    return SC_INVALID;
            }
            body += raw(item);
            body += ',';
        }
    }
    body += user(input);
    body += "]}";
    return body.size() <= 65536 ? SC_OK : SC_LIMIT;
}
inline int event(S block, std::string& data, std::vector<std::string>& phases) {
    bool sawData = false;
    for (size_t i = 0; i < block.size();) {
        size_t end = block.find('\n', i);
        if (end == S::npos)
            end = block.size();
        auto line = block.substr(i, end - i);
        i = end + 1;
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (!line.starts_with("data:"))
            continue;
        line.remove_prefix(5);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
            line.remove_prefix(1);
        if (sawData)
            data += '\n';
        sawData = true;
        data += line;
    }
    if (data.empty() || data == "[DONE]")
        return 0;
    auto object = parse(data);
    if (!object.valid() || object.equals("null"))
        return SC_IO;
    data = compact(data);
    object = parse(data);
    auto type = object.field("type");
    if (type.equals("\"response.output_item.added\"") || type.equals("\"response.output_item.updated\"") ||
        type.equals("\"response.output_item.done\"")) {
        auto item = object.field("item");
        std::string id;
        if (decode(raw(item.field("id")), id)) {
            auto it = std::find(phases.begin(), phases.end(), id);
            if (type.equals("\"response.output_item.done\"")) {
                if (it != phases.end())
                    phases.erase(it);
            } else if (item.field("type").equals("\"message\"") &&
                       (item.field("phase").equals("\"commentary\"") ||
                        item.field("phase").equals("\"final_answer\"")) &&
                       it == phases.end()) {
                if (phases.size() == 64)
                    return SC_LIMIT;
                phases.emplace_back(std::move(id));
            }
        }
    }
    if (type.equals("\"response.failed\"") || type.equals("\"error\""))
        return SC_IO;
    if (type.equals("\"response.output_text.delta\"") ||
        type.equals("\"response.function_call_arguments.delta\""))
        return string(object.field("item_id")) && string(object.field("delta")) ? 0 : SC_IO;
    return type.equals("\"response.completed\"") || type.equals("\"response.incomplete\"") ? 1 : 0;
}
template <class Read> int receive(uint8_t* out, uint32_t capacity, Read read) {
    if (capacity != SC_TEXT_EVENT_BYTES)
        return SC_INVALID;
    struct Chunk {
        sc_http_read header;
        uint8_t data[1024];
    } chunk;
    std::string block, terminal;
    std::vector<std::string> phases;
    size_t line = 0;
    for (;;) {
        int status = read(reinterpret_cast<uint8_t*>(&chunk), sizeof(chunk));
        if (status != SC_OK)
            return status;
        if (!chunk.header.count || chunk.header.count > sizeof(chunk.data))
            return SC_IO;
        for (uint32_t i = 0; i < chunk.header.count; ++i) {
            if (block.size() == SC_TEXT_EVENT_BYTES)
                return SC_LIMIT;
            char c = char(chunk.data[i]);
            block += c;
            if (c != '\n')
                continue;
            size_t width = block.size() - line;
            bool empty = width == 1 || (width == 2 && block[line] == '\r');
            line = block.size();
            if (!empty)
                continue;
            std::string payload;
            status = event(block, payload, phases);
            block.clear();
            line = 0;
            if (status < 0)
                return status;
            if (status == 1)
                terminal = std::move(payload);
        }
        if (!terminal.empty()) {
            if (terminal.size() > capacity)
                return SC_LIMIT;
            std::memcpy(out, terminal.data(), terminal.size());
            return int(terminal.size());
        }
    }
}
inline int outputs(JsonView response, S provider, std::string& appended, std::string& answer) {
    auto status = response.field("status"), output = response.field("output");
    bool incomplete = status.equals("\"incomplete\"");
    if (!string(response.field("id")) || !array(output) || (!incomplete && !status.equals("\"completed\"")))
        return SC_IO;
    JsonView item, part;
    std::string extra, replies, calls;
    for (unsigned i = 0; next(output, i, item); ++i) {
        auto type = item.field("type"), id = item.field("id");
        if (!string(type) || !string(id))
            return SC_IO;
        const bool message = type.equals("\"message\"");
        if (message) {
            auto contents = item.field("content");
            if (!array(contents) || !item.field("role").equals("\"assistant\""))
                return SC_IO;
            for (unsigned j = 0; next(contents, j, part); ++j) {
                auto kind = part.field("type");
                auto text = kind.equals("\"output_text\"") ? part.field("text")
                            : kind.equals("\"refusal\"")   ? part.field("refusal")
                                                           : JsonView{};
                std::string decoded;
                if (!decode(raw(text), decoded))
                    return SC_IO;
                if (!item.field("phase").equals("\"commentary\""))
                    replies += decoded;
            }
        }
        bool call = type.equals("\"function_call\"");
        if (call) {
            auto callId = item.field("call_id");
            if (!string(callId) || !string(item.field("arguments")) || !string(item.field("name")))
                return SC_IO;
            calls += R"(,{"type":"function_call_output","call_id":)";
            calls += compact(raw(callId));
            calls += R"(,"output":"{\"status\":\"not_executed\"}"})";
        }
        if (incomplete && !message)
            continue;
        extra += ',';
        if (message || call)
            extra += compact(raw(item));
        else {
            extra += R"({"type":"provider_item","provider":)";
            quote(extra, provider);
            extra += R"(,"id":)";
            extra += compact(raw(id));
            extra += R"(,"value":)";
            extra += compact(raw(item));
            extra += '}';
        }
    }
    appended += extra;
    if (!incomplete)
        appended += calls;
    answer = std::move(replies);
    return incomplete || !calls.empty() ? SC_IO : SC_OK;
}
inline int finish(const Fields& f, int transport, std::string& history, std::string& answer) {
    const auto [model, endpoint, instructions, input, previous, terminal] = f;
    if (units(input) > 4096)
        return SC_INVALID;
    auto turns = parse(previous);
    if (!array(turns))
        return SC_INVALID;
    std::vector<std::string> rows;
    JsonView t;
    for (unsigned i = 0; next(turns, i, t); ++i) {
        if (!array(t) || i >= 8)
            return SC_INVALID;
        rows.emplace_back(raw(t));
    }
    std::string row = "[" + user(input);
    int rc = transport;
    if (rc == SC_OK) {
        std::string provider(endpoint);
        provider += '#';
        provider += model;
        rc = outputs(parse(terminal).field("response"), provider, row, answer);
    }
    row += ']';
    rows.emplace_back(std::move(row));
    unsigned size = 1;
    for (auto& r : rows)
        size += 1 + units(r);
    size = std::max(size, 2u);
    size_t first = 0;
    while (first < rows.size() && (rows.size() - first > 8 || size > 16384))
        size -= 1 + units(rows[first++]);
    history += '[';
    for (size_t i = first; i < rows.size(); ++i) {
        if (i > first)
            history += ',';
        history += rows[i];
    }
    history += ']';
    return rc;
}
inline int32_t transform(uint32_t op, uint8_t* data, uint32_t size) {
    if (size < sizeof(sc_text_parts) || size > sizeof(sc_text_parts) + SC_TEXT_PACKET_BYTES)
        return SC_INVALID;
    sc_text_parts h;
    std::memcpy(&h, data, sizeof(h));
    const auto cap = size - sizeof(h);
    auto bytes = reinterpret_cast<char*>(data + sizeof(h));
    Fields parts{};
    size_t offset = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (h.sizes[i] > cap - offset)
            return SC_INVALID;
        parts[i] = {bytes + offset, h.sizes[i]};
        offset += h.sizes[i];
    }
    std::string first, second;
    int code = SC_INVALID;
    if (op == SC_TEXT_PREPARE)
        code = prepare(parts, first);
    else if (op == SC_TEXT_FINISH)
        code = finish(parts, h.status, first, second);
    else
        return SC_INVALID;
    if (first.size() + second.size() > cap)
        return SC_LIMIT;
    h = {};
    h.status = code;
    h.sizes[0] = uint32_t(first.size());
    h.sizes[1] = uint32_t(second.size());
    std::memcpy(data, &h, sizeof(h));
    std::memcpy(bytes, first.data(), first.size());
    std::memcpy(bytes + first.size(), second.data(), second.size());
    return SC_OK;
}
} // namespace stackchan::responses

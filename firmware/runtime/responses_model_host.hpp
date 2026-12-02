#pragma once
#include "responses_text_host.hpp"

namespace stackchan::responses {
inline int encodeModel(uint8_t* data, uint32_t size) {
    if (!data || size < 4 || size > 65540)
        return SC_INVALID;
    uint32_t length{};
    std::memcpy(&length, data, 4);
    if (length > size - 4)
        return SC_INVALID;
    std::string body;
    body.reserve(length);
    auto* p = data + 4;
    while (length) {
        sc_model_chunk header{};
        if (length < sizeof(header))
            return SC_INVALID;
        std::memcpy(&header, p, sizeof(header));
        p += sizeof(header);
        length -= sizeof(header);
        if (header.size > length)
            return SC_INVALID;
        S value(reinterpret_cast<char*>(p), header.size);
        switch (header.kind) {
        case SC_MODEL_LITERAL:
            body += value;
            break;
        case SC_MODEL_QUOTED:
            quote(body, value);
            break;
        case SC_MODEL_UINT64: {
            uint64_t number{};
            if (header.size != sizeof(number))
                return SC_INVALID;
            std::memcpy(&number, p, sizeof(number));
            body += std::to_string(number);
            break;
        }
        case SC_MODEL_TOOL:
        case SC_MODEL_USER_TEXT:
        case SC_MODEL_ASSISTANT_TEXT:
        case SC_MODEL_FUNCTION_CALL:
        case SC_MODEL_FUNCTION_OUTPUT: {
            S fields[4];
            unsigned count = header.kind == SC_MODEL_USER_TEXT         ? 1
                             : header.kind == SC_MODEL_ASSISTANT_TEXT  ? 3
                             : header.kind == SC_MODEL_FUNCTION_OUTPUT ? 2
                                                                       : 4;
            for (unsigned i = 0; i < count; ++i) {
                uint32_t length{};
                if (value.size() < 4)
                    return SC_INVALID;
                std::memcpy(&length, value.data(), 4);
                value.remove_prefix(4);
                if (length > value.size())
                    return SC_INVALID;
                fields[i] = value.substr(0, length);
                value.remove_prefix(length);
            }
            if (!value.empty())
                return SC_INVALID;
            if (header.kind == SC_MODEL_USER_TEXT) {
                body += R"({"type":"message","role":"user","content":[{"type":"input_text","text":)";
                quote(body, fields[0]);
                body += "}]";
            } else if (header.kind == SC_MODEL_ASSISTANT_TEXT) {
                body += R"({"type":"message","role":"assistant")";
                if (!fields[0].empty()) {
                    body += R"(,"id":)";
                    quote(body, fields[0]);
                }
                if (!fields[1].empty()) {
                    if (fields[1] != "commentary" && fields[1] != "final_answer")
                        return SC_INVALID;
                    body += R"(,"phase":)";
                    quote(body, fields[1]);
                }
                body += R"(,"content":[{"type":"output_text","text":)";
                quote(body, fields[2]);
                body += "}]";
            } else if (header.kind == SC_MODEL_FUNCTION_OUTPUT) {
                body += R"({"type":"function_call_output","call_id":)";
                quote(body, fields[0]);
                body += R"(,"output":)";
                quote(body, fields[1]);
            } else if (header.kind == SC_MODEL_FUNCTION_CALL) {
                body += R"({"type":"function_call","id":)";
                quote(body, fields[0]);
                body += R"(,"call_id":)";
                quote(body, fields[1]);
                body += R"(,"name":)";
                quote(body, fields[2]);
                body += R"(,"arguments":)";
                quote(body, fields[3]);
            } else {
                if (!parse(fields[2]).valid())
                    return SC_INVALID;
                body += R"({"type":"function","name":)";
                quote(body, fields[0]);
                body += R"(,"description":)";
                quote(body, fields[1]);
                body += R"(,"parameters":)";
                body += fields[2];
                if (!fields[3].empty()) {
                    if (fields[3] != "true" && fields[3] != "false")
                        return SC_INVALID;
                    body += R"(,"strict":)";
                    body += fields[3];
                }
            }
            body += '}';
            break;
        }
        case SC_MODEL_JSON_SEQUENCE: {
            if (value.empty() || !parse(std::string("[") + std::string(value) + "]").valid())
                return SC_INVALID;
            body += value;
            break;
        }
        case SC_MODEL_JSON:
            if (!parse(value).valid())
                return SC_INVALID;
            body += value;
            break;
        case SC_MODEL_BASE64: {
            constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for (uint32_t i = 0; i < header.size; i += 3) {
                const auto n = header.size - i;
                uint32_t v = uint32_t(p[i]) << 16;
                if (n > 1)
                    v |= uint32_t(p[i + 1]) << 8;
                if (n > 2)
                    v |= p[i + 2];
                body += digits[v >> 18];
                body += digits[(v >> 12) & 63];
                body += n > 1 ? digits[(v >> 6) & 63] : '=';
                body += n > 2 ? digits[v & 63] : '=';
            }
            break;
        }
        default:
            return SC_INVALID;
        }
        if (body.size() > size - 4)
            return SC_LIMIT;
        p += header.size;
        length -= header.size;
    }
    if (!parse(body).valid())
        return SC_INVALID;
    std::memcpy(data + 4, body.data(), body.size());
    return int(body.size());
}
inline int decodeModel(uint8_t* data, uint32_t size) {
    if (!data || size != 4 + SC_TEXT_EVENT_BYTES)
        return SC_INVALID;
    uint32_t n{};
    std::memcpy(&n, data, 4);
    if (n > size - 4)
        return SC_INVALID;
    auto response = parse({reinterpret_cast<char*>(data + 4), n}).field("response");
    const auto status = response.field("status");
    bool complete = status.equals("\"completed\"");
    if (!complete && !status.equals("\"incomplete\""))
        return SC_IO;
    std::string wire;
    auto word = [&](uint32_t value) { wire.append(reinterpret_cast<const char*>(&value), 4); };
    auto text = [&](S value) {
        word(uint32_t(value.size()));
        wire.append(value);
    };
    auto field = [&](JsonView v) {
        std::string decoded;
        if (!decode(raw(v), decoded))
            return false;
        text(decoded);
        return true;
    };
    auto patch = [&](size_t offset, uint32_t count) { std::memcpy(wire.data() + offset, &count, 4); };
    auto usage = response.field("usage");
    int in{}, out{};
    bool metered = usage.field("input_tokens").integer(in) && usage.field("output_tokens").integer(out) &&
                   in >= 0 && out >= 0;
    word(complete);
    word(metered);
    word(uint32_t(in));
    word(uint32_t(out));
    if (!field(response.field("id")))
        return SC_IO;
    uint32_t count = 0, total = 0;
    auto position = wire.size();
    word(0);
    bool valid = response.field("output").elements([&](JsonView item) {
        if (++count > 32)
            return false;
        auto kind = item.field("type"), id = item.field("id");
        if (!string(kind))
            return false;
        if (kind.equals("\"message\"")) {
            word(0);
            if (!field(id) || !item.field("role").equals("\"assistant\""))
                return false;
            auto phase = item.field("phase");
            word(phase.equals("\"commentary\"") ? 1 : phase.equals("\"final_answer\"") ? 2 : 0);
            auto at = wire.size();
            word(0);
            uint32_t parts = 0;
            bool ok = item.field("content").elements([&](JsonView part) {
                if (++total > 64)
                    return false;
                ++parts;
                auto pt = part.field("type");
                if (pt.equals("\"output_text\"")) {
                    word(0);
                    return field(part.field("text"));
                }
                if (pt.equals("\"refusal\"")) {
                    word(1);
                    return field(part.field("refusal"));
                }
                return false;
            });
            patch(at, parts);
            return ok;
        }
        if (kind.equals("\"function_call\"")) {
            word(1);
            return field(id) && field(item.field("call_id")) && field(item.field("name")) &&
                   field(item.field("arguments"));
        }
        word(2);
        if (!field(id))
            return false;
        text(raw(item));
        return true;
    });
    if (!valid)
        return SC_IO;
    patch(position, count);
    if (wire.size() > size - 4)
        return SC_LIMIT;
    std::memcpy(data + 4, wire.data(), wire.size());
    return int(wire.size());
}
} // namespace stackchan::responses

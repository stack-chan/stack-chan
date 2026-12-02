#pragma once
#include "model_writer.hpp"
#include "openai_http.hpp"
#include "stackchan/json_view.hpp"

namespace stackchan::voice::responses {
inline bool same(Text a, Text b) {
    return a.size == b.size && (!a.size || a.data == b.data || !__builtin_memcmp(a.data, b.data, a.size));
}
template <class W> void number(W& out, uint32_t value) {
    char digits[10];
    unsigned pos = sizeof(digits);
    do {
        digits[--pos] = char('0' + value % 10);
        value /= 10;
    } while (value);
    out.append({digits + pos, uint32_t(sizeof(digits)) - pos});
}
template <class W> void base64(W& out, Bytes bytes) {
    constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (uint32_t i = 0; i < bytes.size; i += 3) {
        const auto n = bytes.size - i;
        uint32_t bits = uint32_t(bytes.data[i]) << 16;
        if (n > 1)
            bits |= uint32_t(bytes.data[i + 1]) << 8;
        if (n > 2)
            bits |= bytes.data[i + 2];
        char four[]{digits[bits >> 18], digits[bits >> 12 & 63], n > 1 ? digits[bits >> 6 & 63] : '=',
                    n > 2 ? digits[bits & 63] : '='};
        out.append({four, 4});
    }
}
template <unsigned N> void base64(ModelWriter<N>& out, Bytes bytes) {
    out.image(bytes);
}
template <class W> bool rawJson(W& out, Text text) {
    if (!JsonView::parse(text.data, text.size).valid())
        return false;
    out.append(text);
    return true;
}
template <unsigned N> bool rawJson(ModelWriter<N>& out, Text text) {
    return out.json(text);
}
template <class W> bool inputPart(W& out, const InputContent& p) {
    if (p.type == InputContent::Type::text) {
        out.append(R"({"type":"input_text","text":)");
        out.quote(p.text);
    } else {
        out.append(R"({"type":"input_image","image_url":)");
        if (p.type == InputContent::Type::imageUrl)
            out.quote(p.text);
        else {
            if (p.type != InputContent::Type::jpeg && p.type != InputContent::Type::png)
                return false;
            if (!p.image.data || !p.image.size)
                return false;
            out.append(p.type == InputContent::Type::jpeg ? Text("\"data:image/jpeg;base64,")
                                                          : Text("\"data:image/png;base64,"));
            base64(out, p.image);
            out.byte('"');
        }
        if (p.detail != ImageDetail::automatic) {
            out.append(R"(,"detail":)");
            out.quote(p.detail == ImageDetail::high ? Text("high") : Text("low"));
        }
    }
    out.byte('}');
    return true;
}
template <class W> bool genericItem(W& out, const InputItem& i, Text provider) {
    switch (i.type) {
    case InputItem::Type::inputMessage: {
        const auto& m = i.input;
        out.append(R"({"type":"message","role":)");
        out.quote(m.role == Role::user     ? Text("user")
                  : m.role == Role::system ? Text("system")
                                           : Text("developer"));
        out.append(R"(,"content":[)");
        for (uint32_t j = 0; j < m.content.size; ++j) {
            if (j)
                out.byte(',');
            if (!inputPart(out, m.content.data[j]))
                return false;
        }
        out.append("]}");
        return true;
    }
    case InputItem::Type::outputMessage: {
        const auto& m = i.output;
        out.append(R"({"type":"message","role":"assistant")");
        if (m.id.size) {
            out.append(R"(,"id":)");
            out.quote(m.id);
        }
        if (m.phase != Phase::unspecified) {
            out.append(R"(,"phase":)");
            out.quote(m.phase == Phase::commentary ? Text("commentary") : Text("final_answer"));
        }
        out.append(R"(,"content":[)");
        for (uint32_t j = 0; j < m.content.size; ++j) {
            if (j)
                out.byte(',');
            const auto& part = m.content.data[j];
            out.append(part.type == OutputContent::Type::refusal ? Text(R"({"type":"refusal","refusal":)")
                                                                 : Text(R"({"type":"output_text","text":)"));
            out.quote(part.text);
            out.byte('}');
        }
        out.append("]}");
        return true;
    }
    case InputItem::Type::functionCall:
        out.append(R"({"type":"function_call","id":)");
        out.quote(i.call.id);
        out.append(R"(,"call_id":)");
        out.quote(i.call.callId);
        out.append(R"(,"name":)");
        out.quote(i.call.name);
        out.append(R"(,"arguments":)");
        out.quote(i.call.arguments);
        break;
    case InputItem::Type::functionOutput:
        out.append(R"({"type":"function_call_output","call_id":)");
        out.quote(i.functionOutput.callId);
        out.append(R"(,"output":)");
        out.quote(i.functionOutput.output);
        break;
    case InputItem::Type::providerItem:
        return !i.provider.sequence && same(i.provider.provider, provider) &&
               rawJson(out, i.provider.valueJson);
    }
    out.byte('}');
    return true;
}
template <class W> bool item(W& out, const InputItem& i, Text provider) {
    return genericItem(out, i, provider);
}
template <unsigned N> bool item(ModelWriter<N>& out, const InputItem& i, Text provider) {
    if (i.type == InputItem::Type::providerItem && i.provider.sequence)
        return same(i.provider.provider, provider) && out.sequence(i.provider.valueJson);
    if (i.type == InputItem::Type::functionCall)
        return out.fields(SC_MODEL_FUNCTION_CALL, {i.call.id, i.call.callId, i.call.name, i.call.arguments});
    if (i.type == InputItem::Type::functionOutput)
        return out.fields(SC_MODEL_FUNCTION_OUTPUT, {i.functionOutput.callId, i.functionOutput.output});
    return genericItem(out, i, provider);
}
template <class W> bool definition(W& out, const FunctionDefinition& def) {
    out.append(R"({"type":"function","name":)");
    out.quote(def.name);
    out.append(R"(,"description":)");
    out.quote(def.description);
    out.append(R"(,"parameters":)");
    if (!rawJson(out, def.parametersJson))
        return false;
    if (def.strict != FunctionDefinition::Strict::unspecified)
        out.append(def.strict == FunctionDefinition::Strict::yes ? Text(R"(,"strict":true)")
                                                                 : Text(R"(,"strict":false)"));
    out.byte('}');
    return true;
}
template <unsigned N> bool definition(ModelWriter<N>& out, const FunctionDefinition& def) {
    Text strict = def.strict == FunctionDefinition::Strict::yes  ? Text("true")
                  : def.strict == FunctionDefinition::Strict::no ? Text("false")
                                                                 : Text{};
    return out.fields(SC_MODEL_TOOL, {def.name, def.description, def.parametersJson, strict});
}
template <class W> bool textItem(W& out, const InputItem& i, Text provider) {
    return item(out, i, provider);
}
template <unsigned N> bool textItem(ModelWriter<N>& out, const InputItem& i, Text provider) {
    if (i.type == InputItem::Type::inputMessage && i.input.role == Role::user && i.input.content.size == 1 &&
        i.input.content.data[0].type == InputContent::Type::text)
        return out.fields(SC_MODEL_USER_TEXT, {i.input.content.data[0].text});
    if (i.type == InputItem::Type::outputMessage && i.output.content.size == 1 &&
        i.output.content.data[0].type == OutputContent::Type::outputText) {
        Text phase = i.output.phase == Phase::unspecified  ? Text{}
                     : i.output.phase == Phase::commentary ? Text("commentary")
                                                           : Text("final_answer");
        return out.fields(SC_MODEL_ASSISTANT_TEXT, {i.output.id, phase, i.output.content.data[0].text});
    }
    return item(out, i, provider);
}
template <class W>
bool prepare(W& out, const ResponseRequest& request, Text model, Text provider, bool compactText = false) {
    out.clear();
    out.append(R"({"model":)");
    out.quote(model);
    out.append(R"(,"stream":true,"store":false,"max_output_tokens":)");
    number(out, request.maxOutputTokens ? request.maxOutputTokens : 1024);
    if (request.instructions.size) {
        out.append(R"(,"instructions":)");
        out.quote(request.instructions);
    }
    if (request.tools.size) {
        out.append(R"(,"tools":[)");
        for (uint32_t j = 0; j < request.tools.size; ++j) {
            const auto& def = request.tools.data[j];
            if (j)
                out.byte(',');
            if (!definition(out, def))
                return false;
        }
        out.byte(']');
    }
    if (request.toolChoice != ResponseRequest::ToolChoice::automatic) {
        out.append(R"(,"tool_choice":)");
        out.quote(request.toolChoice == ResponseRequest::ToolChoice::none ? Text("none") : Text("required"));
    }
    out.append(R"(,"input":[)");
    for (uint32_t j = 0; j < request.input.size; ++j) {
        if (j)
            out.byte(',');
        if (!(compactText ? textItem(out, request.input.data[j], provider)
                          : item(out, request.input.data[j], provider)))
            return false;
    }
    out.append("]}");
    return out.good();
}
} // namespace stackchan::voice::responses

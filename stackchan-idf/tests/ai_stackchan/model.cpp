#include "../../../host/runtime/responses_model_host.hpp"
#include "stackchan/responses_model.hpp"
#include <cassert>
#include <cstring>
#include <string>

using namespace stackchan;
using namespace stackchan::voice;
static std::string request, event;
static unsigned opens, closes;
extern "C" int32_t stackchan_call(uint32_t op, void* data, uint32_t size) {
    if (op == SC_MODEL_ENCODE)
        return stackchan::responses::encodeModel(static_cast<uint8_t*>(data), size);
    if (op == SC_MODEL_DECODE)
        return stackchan::responses::decodeModel(static_cast<uint8_t*>(data), size);
    if (op == SC_HTTP_OPEN) {
        auto& p = *static_cast<sc_http_open*>(data);
        auto start = reinterpret_cast<const char*>(&p + 1);
        auto body = start + p.url_size + p.content_type_size + p.authorization_size;
        assert(std::string(start, p.url_size) == "https://api.openai.com/v1/responses");
        request.assign(body, p.body_size);
        assert(size == sizeof(p) + unsigned(body - start) + p.body_size);
        p.status = 200;
        ++opens;
    } else if (op == SC_TEXT_RECEIVE) {
        assert(size >= event.size());
        std::memcpy(data, event.data(), event.size());
        return event.size();
    } else {
        assert(op == SC_HTTP_CLOSE);
        ++closes;
    }
    return SC_OK;
}
int main() {
    stackchan::voice::responses::ModelWriter<64> values;
    for (uint64_t input : {uint64_t{0}, UINT64_MAX}) {
        values.clear();
        values.number(input);
        auto encoded = values.finish();
        assert(encoded.size && std::string(encoded.data, encoded.size) == std::to_string(input));
    }
    struct {
        uint32_t length;
        sc_model_chunk chunk;
        uint8_t payload[4];
    } shortNumber{12, {SC_MODEL_UINT64, 4}, {}};
    assert(stackchan_call(SC_MODEL_ENCODE, &shortNumber, sizeof(shortNumber)) == SC_INVALID);
    ResponsesModel::Workspace workspace;
    ResponsesModel model("fixture", "example-model", workspace);
    FunctionDefinition tool{"observe", "look", "{\"type\":\"object\"}"};
    uint8_t jpeg[]{0xff, 0xd8, 0xff, 0xd9};
    InputContent parts[]{{InputContent::Type::text, "what?"},
                         {InputContent::Type::jpeg, {}, {jpeg, 4}, 176, 144}};
    InputItem in = InputMessage{Role::user, {parts, 2}};
    event =
        R"({"type":"response.completed","response":{"id":"r1","status":"completed","output":[{"type":"function_call","id":"f","call_id":"c","name":"observe","arguments":"{\"question\":\"what?\"}"}]}})";
    auto got = model.createResponse({{}, {&in, 1}, {&tool, 1}}, {});
    assert(got.isOk() && got.value().output.size == 1);
    auto json = JsonView::parse(request.data(), request.size());
    assert(json.field("input")
               .at(0)
               .field("content")
               .at(1)
               .field("image_url")
               .equals("\"data:image/jpeg;base64,/9j/2Q==\""));
    assert(json.field("tools").at(0).field("name").equals("\"observe\""));
    auto call = got.value().output.data[0].call;
    assert(std::string(call.arguments.data, call.arguments.size) == "{\"question\":\"what?\"}");
    event =
        R"({"response":{"id":"r2","status":"completed","usage":{"input_tokens":9,"output_tokens":2},"output":[{"type":"message","id":"m","role":"assistant","phase":"final_answer","content":[{"type":"refusal","refusal":"\u30ed\u30dc"}]}]}})";
    got = model.createResponse({{}, {&in, 1}, {}, ResponseRequest::ToolChoice::none}, {});
    assert(got.isOk() && got.value().usage->inputTokens == 9);
    auto text = got.value().output.data[0].message.content.data[0].text;
    assert(std::string(text.data, text.size) == "ロボ");
    event = "{}";
    assert(model.createResponse({{}, {&in, 1}, {}}, {}).isErr());
    assert(opens == 3 && closes == 3);
}

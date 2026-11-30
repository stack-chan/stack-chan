#pragma once
#include "stackchan/responses_model.hpp"
#include "stackchan/vision.hpp"

namespace ai_stackchan {
using namespace stackchan;
using namespace stackchan::voice;
constexpr Text instructions =
    "あなたは手のひらサイズのスタックチャンです。絵文字や読み上げ用でない記号を使わず、短い日本語のひとことで"
    "話してください。気持ちはset_emotionで顔に表してください。";
class RobotTools final : public ToolSet {
    static constexpr FunctionDefinition definitions_[]{
        {"set_emotion", "Change the robot facial expression.",
         R"({"type":"object","properties":{"emotion":{"type":"string","enum":["NEUTRAL","ANGRY","SAD","HAPPY","SLEEPY","DOUBTFUL","COLD","HOT"]}},"required":["emotion"],"additionalProperties":false})"},
        {"observe", "Look through the robot camera to answer a question.",
         R"({"type":"object","properties":{"question":{"type":"string"}},"required":["question"],"additionalProperties":false})"}};
    static constexpr Text emotions_[]{"NEUTRAL", "ANGRY",    "SAD",  "HAPPY",
                                      "SLEEPY",  "DOUBTFUL", "COLD", "HOT"};
    StackchanContext& ctx_;
    LLM& model_;
    bool camera_{};
    Vision<> vision_;
    web::Buffer<4096> argument_;
    web::Buffer<8192> output_;
    using Reply = ProviderResult<FunctionOutput>;
    static Reply invalid() { return Reply::err({Failure::Code::toolFailed, "Invalid tool arguments"}); }

  public:
    RobotTools(StackchanContext& ctx, LLM& model, bool camera) : ctx_(ctx), model_(model), camera_(camera) {}
    View<FunctionDefinition> definitions() const override { return {definitions_, camera_ ? 2u : 1u}; }
    Status close() { return vision_.close(); }
    Reply execute(const FunctionCall& call, const ToolContext& context) override {
        if (context.scope.cancelled())
            return Reply::err({Failure::Code::cancelled, "Tool cancelled"});
        const bool emotion = responses::same(call.name, "set_emotion");
        if (!emotion && (!camera_ || !responses::same(call.name, "observe")))
            return invalid();
        if (!call.callId.size || call.arguments.size > 4096)
            return invalid();
        auto value = JsonView::parse(call.arguments.data, call.arguments.size)
                         .soleField(emotion ? "emotion" : "question");
        if (!value.valid() || !argument_.decode({value.data(), uint32_t(value.size())}))
            return invalid();
        output_.clear();
        if (emotion) {
            unsigned i = 0;
            while (i < 8 && !responses::same(argument_.text(), emotions_[i]))
                ++i;
            if (i == 8 || ctx_.face.setEmotion(static_cast<Emotion>(i)).isErr())
                return invalid();
            output_.append(R"({"emotion":)");
            output_.quote(emotions_[i]);
        } else {
            bool clock = false;
            auto answer = vision_.observe(ctx_.camera, model_, argument_.text(), context.scope, [&] {
                auto t = ctx_.lifecycle.epochMilliseconds();
                clock = t.isOk();
                return clock ? t.value() : uint64_t{};
            });
            if (answer.isErr())
                return Reply::err(answer.error());
            if (!clock)
                return Reply::err({Failure::Code::providerFailed, "Capture clock unavailable"});
            output_.append(R"({"text":)");
            output_.quote(answer.value().text);
            output_.append(R"(,"capturedAtMs":)");
            char digits[20];
            unsigned pos = sizeof(digits);
            auto ms = answer.value().capturedAtMs;
            do {
                digits[--pos] = char('0' + ms % 10);
                ms /= 10;
            } while (ms);
            output_.append({digits + pos, uint32_t(sizeof(digits)) - pos});
        }
        output_.byte('}');
        if (!output_.good())
            return Reply::err({Failure::Code::resourceExhausted, "Tool output size"});
        return Reply::ok({call.callId, output_.text()});
    }
};
} // namespace ai_stackchan

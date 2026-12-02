#pragma once
#include "agent_text.hpp"

namespace stackchan::voice {
struct Observation {
    Text text;
    uint64_t capturedAtMs;
};
template <unsigned MaxImage = 32768, unsigned MaxText = 4096> class Vision {
    Camera::Frame held_{};
    Camera::Frame::Chunk<2048> chunk_{};
    uint8_t image_[MaxImage ? MaxImage : 1];
    char text_[MaxText];
    bool busy_{};
    using Reply = ProviderResult<Observation>;
    static Reply fail(Failure::Code code, Text text) { return Reply::err({code, text}); }

    Reply describe(LLM& model, Text question, Scope scope, uint64_t capturedAtMs, uint8_t* image,
                   unsigned capacity) {
        const auto& f = held_.info;
        if (!f.length || f.length > capacity)
            return fail(Failure::Code::resourceExhausted, "Camera image size");
        if (f.options.format != SC_CAMERA_JPEG)
            return fail(Failure::Code::unsupportedCapability, "Expected JPEG camera format");
        for (unsigned offset = 0; offset != f.length;) {
            if (scope.cancelled())
                return fail(Failure::Code::cancelled, "Observation cancelled");
            auto bytes = held_.read(offset, chunk_);
            if (bytes.isErr() || !bytes.value().size || bytes.value().size > f.length - offset)
                return fail(Failure::Code::providerFailed, "Camera frame read failed");
            detail::copy(image + offset, bytes.value().data, bytes.value().size);
            offset += bytes.value().size;
        }
        InputContent parts[]{
            {InputContent::Type::text, question},
            {InputContent::Type::jpeg, {}, {image, f.length}, f.options.width, f.options.height}};
        InputItem request = InputMessage{Role::user, {parts, 2}};
        if (scope.cancelled())
            return fail(Failure::Code::cancelled, "Observation cancelled");
        auto response = model.createResponse({{}, {&request, 1}, {}}, {scope, {}});
        if (scope.cancelled())
            return fail(Failure::Code::cancelled, "Observation cancelled");
        if (response.isErr())
            return Reply::err(response.error());
        if (response.value().status != ModelResponse::Status::completed)
            return fail(Failure::Code::providerFailed, "Incomplete observation");
        auto description = outputText(response.value(), text_, sizeof(text_));
        return description.isErr() ? Reply::err(description.error())
                                   : Reply::ok({description.value(), capturedAtMs});
    }

  public:
    Status close() { return held_.close(); }
    template <class Clock>
    Reply observe(const Camera& camera, LLM& model, Text question, Scope scope, Clock nowMs) {
        return observe(camera, model, question, scope, nowMs, image_, MaxImage);
    }
    template <class Clock>
    Reply observe(const Camera& camera, LLM& model, Text question, Scope scope, Clock nowMs, uint8_t* image,
                  unsigned capacity) {
        if (scope.cancelled())
            return fail(Failure::Code::cancelled, "Observation cancelled");
        if (!model.capabilities().image)
            return fail(Failure::Code::unsupportedCapability, "Model does not accept images");
        if (busy_ || close().isErr())
            return fail(Failure::Code::deviceBusy, "Camera frame busy");
        busy_ = true;
        auto frame = camera.capture({176, 144, SC_CAMERA_JPEG});
        if (frame.isErr()) {
            busy_ = false;
            return fail(frame.error() == SC_BUSY ? Failure::Code::deviceBusy : Failure::Code::providerFailed,
                        "Camera capture failed");
        }
        held_ = frame.value();
        auto answer = describe(model, question, scope, nowMs(), image, capacity);
        auto released = close();
        busy_ = false;
        if (released.isErr())
            return fail(Failure::Code::deviceBusy, "Camera frame release failed");
        return answer;
    }
};
} // namespace stackchan::voice

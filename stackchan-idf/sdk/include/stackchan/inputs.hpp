#pragma once

namespace stackchan {
using InputEvent = sc_input_event;
using InputListener = void (*)(const InputEvent&);

struct InputChannel {
    unsigned source;
    InputListener listener{};
    Status setListening(bool enabled) const {
        return detail::write(SC_INPUT_LISTEN, sc_input_command{source, enabled});
    }
    Status onEvent(InputListener next) {
        auto status = setListening(next != nullptr);
        if (status.isOk()) listener = next;
        return status;
    }
    Result<bool> available() const {
        return detail::read<sc_input_caps>(SC_INPUT_CAPS).map([&](sc_input_caps caps) {
            return (caps.sources & source) != 0;
        });
    }
};
struct SensorInput : InputChannel {
    Status start() const { return detail::write(SC_INPUT_RUN, sc_input_command{source,1}); }
    Status stop() const { return detail::write(SC_INPUT_RUN, sc_input_command{source,0}); }
    Status close() { return stop().andThen([&](Unit) { return onEvent(nullptr); }); }
};
struct ButtonInput : InputChannel {
    sc_button_name name;
    Result<bool> available() const {
        return detail::read<sc_input_caps>(SC_INPUT_CAPS).map([&](sc_input_caps caps) {
            return (caps.buttons & (1u << name)) != 0;
        });
    }
    Status onEvent(InputListener next) {
        auto present = available();
        if (present.isErr() || !present.value()) return Status::err(present.isErr() ? present.error() : SC_UNAVAILABLE);
        return InputChannel::onEvent(next);
    }
};
struct TouchPanelInput : SensorInput {
    struct Options {
        uint32_t intervalMs = UINT32_MAX, channels = UINT32_MAX;
        uint32_t sensitivityType = UINT32_MAX, sensitivityLevel = UINT32_MAX;
    };
    InputListener listeners[4]{};
    sc_panel_config settings{50,3,0,3};
    Result<sc_panel_sample> sample() const { return detail::read<sc_panel_sample>(SC_INPUT_PANEL_SAMPLE); }
    Status configure(Options options) {
        auto config = settings;
        if (options.intervalMs != UINT32_MAX) config.interval_ms = options.intervalMs;
        if (options.channels != UINT32_MAX) config.channels = options.channels;
        if (options.sensitivityType != UINT32_MAX) config.sensitivity_type = options.sensitivityType;
        if (options.sensitivityLevel != UINT32_MAX) config.sensitivity_level = options.sensitivityLevel;
        auto status = detail::write(SC_INPUT_CONFIGURE_PANEL, config);
        if (status.isOk()) settings = config;
        return status;
    }
    bool otherListeners() const {
        for (auto entry : listeners) if (entry) return true;
        return false;
    }
    Status onEvent(InputListener next) {
        auto result = setListening(next || otherListeners());
        if (result.isOk()) listener = next;
        return result;
    }
    Status subscribe(InputListener fn) {
        if (!fn) return Status::err(SC_INVALID);
        for (auto entry : listeners) if (entry == fn) return Status::ok({});
        for (auto& entry : listeners) if (!entry) {
            auto result = setListening(true);
            if (result.isOk()) entry = fn;
            return result;
        }
        return Status::err(SC_LIMIT);
    }
    Status unsubscribe(InputListener fn) {
        for (auto& entry : listeners) if (entry == fn) entry = nullptr;
        return setListening(listener || otherListeners());
    }
    Status close() {
        for (auto& entry : listeners) entry = nullptr;
        return stop().andThen([&](Unit) { return onEvent(nullptr); });
    }
    void notify(const InputEvent& event) const {
        InputListener snapshot[5]{listener,listeners[0],listeners[1],listeners[2],listeners[3]};
        for (auto fn : snapshot) if (fn) fn(event);
    }
};
struct Inputs {
    struct Buttons {
        ButtonInput a{{SC_BUTTON},SC_BUTTON_A}, b{{SC_BUTTON},SC_BUTTON_B};
        ButtonInput c{{SC_BUTTON},SC_BUTTON_C}, power{{SC_BUTTON},SC_BUTTON_POWER};
    } button;
    TouchPanelInput touchPanel{{{SC_TOUCH_PANEL}}};
    SensorInput imu{{SC_IMU}};
    Status dispatch() {
        for (unsigned i = 0; i < 32; ++i) {
            auto result = detail::read<InputEvent>(SC_INPUT_NEXT);
            if (result.isErr()) return Status::err(result.error());
            auto event = result.value();
            if (!event.kind) break;
            if (event.kind == SC_TOUCH_PANEL) touchPanel.notify(event);
            if (event.kind == SC_IMU && imu.listener) imu.listener(event);
            if (event.kind == SC_BUTTON) {
                const ButtonInput* buttons[]{&button.a,&button.b,&button.c,&button.power};
                if (event.code < 4 && buttons[event.code]->listener) buttons[event.code]->listener(event);
            }
        }
        return Status::ok({});
    }
};
}

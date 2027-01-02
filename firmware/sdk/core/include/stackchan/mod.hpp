#pragma once

#include "stackchan/audio_channel_abi.h"
#include "stackchan/balloon_abi.h"
#include "stackchan/dnssd_abi.h"
#include "stackchan/drawer_abi.h"
#include "stackchan/effect_abi.h"
#include "stackchan/http_auth_abi.h"
#include "stackchan/mod_abi.h"
#include "stackchan/remote_session_abi.h"
#include "stackchan/widget_abi.h"
#include <stddef.h>

extern "C" __attribute__((import_module("stackchan"), import_name("call")))
int32_t stackchan_call(uint32_t operation, void* bytes, uint32_t size);

namespace stackchan {
struct Unit {};
namespace detail {
template<class E> struct ResultState {
    bool ok;
    E error;
    constexpr bool isOk() const { return ok; }
    static constexpr ResultState success() { return {true,{}}; }
    static constexpr ResultState failure(E e) { return {false,e}; }
};
template<> struct ResultState<sc_status> {
    sc_status error;
    constexpr bool isOk() const { return error == SC_OK; }
    static constexpr ResultState success() { return {SC_OK}; }
    static constexpr ResultState failure(sc_status e) { return {e}; }
};
}

template<class T, class E = sc_status> class Result {
    using State = detail::ResultState<E>;
    State state_;
    T value_;
    constexpr Result(State state, T value) : state_(state), value_(static_cast<T&&>(value)) {}

  public:
    using Error = E;
    static constexpr Result ok(T value) { return {State::success(), static_cast<T&&>(value)}; }
    static constexpr Result err(E error) { return {State::failure(error), T{}}; }
    constexpr bool isOk() const { return state_.isOk(); }
    constexpr bool isErr() const { return !isOk(); }
    constexpr E error() const { return state_.error; }
    constexpr T value() const& { return value_; }
    constexpr T value() && { return static_cast<T&&>(value_); }

  private:
    template <class Fn, class V>
    static constexpr auto next(Fn& fn, V&& value, int) -> decltype(fn(static_cast<V&&>(value))) {
        return fn(static_cast<V&&>(value));
    }
    template <class Fn, class V> static constexpr auto next(Fn& fn, V&&, long) -> decltype(fn()) {
        return fn();
    }

  public:
    template <class Fn> constexpr auto andThen(Fn fn) const& -> decltype(next(fn, value_, 0)) {
        using Next = decltype(next(fn, value_, 0));
        return isOk() ? next(fn, value_, 0) : Next::err(error());
    }
    template <class Fn> constexpr auto andThen(Fn fn) && -> decltype(next(fn, static_cast<T&&>(value_), 0)) {
        using Next = decltype(next(fn, static_cast<T&&>(value_), 0));
        return isOk() ? next(fn, static_cast<T&&>(value_), 0) : Next::err(error());
    }
    template<class Fn> auto map(Fn fn) const -> Result<decltype(fn(value_)), E> {
        using Next = Result<decltype(fn(value_)), E>;
        return isOk() ? Next::ok(fn(value_)) : Next::err(error());
    }
    template<class OnOk, class OnError> decltype(auto) match(OnOk ok, OnError err) const {
        if (isOk()) return ok(value_);
        return err(error());
    }
    template<class Fn> auto mapErr(Fn fn) const -> Result<T, decltype(fn(state_.error))> {
        using Next = Result<T, decltype(fn(state_.error))>;
        return isOk() ? Next::ok(value_) : Next::err(fn(error()));
    }
};
template<class T, class OnMissing>
auto ensure(T* value, OnMissing missing) -> Result<T*, decltype(missing())> {
    using Checked = Result<T*, decltype(missing())>;
    return value ? Checked::ok(value) : Checked::err(missing());
}
using Status = Result<Unit>;
struct Bytes { const uint8_t* data; uint32_t size; };
struct Text {
    const char* data = nullptr;
    uint32_t size = 0;
    constexpr Text() = default;
    constexpr Text(const char* data, uint32_t size) : data(data), size(size) {}
    template<size_t N> constexpr Text(const char (&literal)[N]) : data(literal), size(N - 1) {}
};

namespace detail {
#ifdef __wasm__
__attribute__((target("bulk-memory")))
#endif
inline void copy(void* destination, const void* source, uint32_t count) {
    if (count) __builtin_memcpy(destination, source, count);
}
inline Status call(uint32_t op, void* data = nullptr, uint32_t size = 0) {
    auto code = static_cast<sc_status>(stackchan_call(op, data, size));
    return code == SC_OK ? Status::ok({}) : Status::err(code);
}
template <class T> Status write(uint32_t op, T value) {
    return call(op, &value, sizeof(T));
}
template <class T> Result<T> read(uint32_t op) {
    T value{};
    return call(op, &value, sizeof(T)).map([&](Unit) { return value; });
}
inline Status text(uint32_t op, Text value) {
    return call(op, const_cast<char*>(value.data), value.size);
}
}

// A successful setup keeps its scope until MOD shutdown. Failed setup releases
// earlier acquisitions in reverse order. Cleanup callbacks run on the MOD worker.
template<size_t Capacity> class ModScope {
    static_assert(Capacity > 0);
    enum class State { open, closing, closed };
    struct Entry { void (*close)(void*); void* resource; };
    Entry entries_[Capacity]{};
    size_t count_ = 0;
    State state_ = State::open;

    sc_status canAcquire(const void* slot) const {
        if (state_ != State::open)
            return SC_UNAVAILABLE;
        for (size_t i = 0; i < count_; ++i)
            if (entries_[i].resource == slot)
                return SC_BUSY;
        return count_ == Capacity ? SC_LIMIT : SC_OK;
    }
    template <class T, class Open, class Cleanup, class MapError>
    auto acquireValue(T& slot, Open open, Cleanup cleanup, MapError mapError)
        -> Result<Unit, typename decltype(open())::Error> {
        using Acquired = Result<Unit, typename decltype(open())::Error>;
        auto available = canAcquire(&slot);
        if (available != SC_OK)
            return Acquired::err(mapError(available));
        auto opened = open();
        if (opened.isErr())
            return Acquired::err(opened.error());
        T resource = static_cast<decltype(opened)&&>(opened).value();
        available = canAcquire(&slot);
        if (available != SC_OK) {
            cleanup(&resource);
            return Acquired::err(mapError(available));
        }
        slot = static_cast<T&&>(resource);
        entries_[count_++] = {cleanup, &slot};
        return Acquired::ok({});
    }

public:
    constexpr ModScope() = default;
    ModScope(const ModScope&) = delete;
    ModScope& operator=(const ModScope&) = delete;
    Status own(void (*cleanup)(void*), void* resource = nullptr) {
        if (!cleanup) return Status::err(SC_INVALID);
        if (state_ == State::closed) {
            cleanup(resource);
            return Status::ok({});
        }
        if (count_ == Capacity) return Status::err(SC_LIMIT);
        entries_[count_++] = {cleanup, resource};
        return Status::ok({});
    }
    template<class Open, class MapError>
    auto acquire(Open open, void (*cleanup)(void*), MapError mapError) -> decltype(open()) {
        using Opened = decltype(open());
        if (!cleanup) return Opened::err(mapError(SC_INVALID));
        if (state_ != State::open) return Opened::err(mapError(SC_UNAVAILABLE));
        auto opened = open();
        if (opened.isErr()) return opened;
        auto registered = state_ == State::open ? own(cleanup, opened.value()) : Status::err(SC_UNAVAILABLE);
        if (registered.isErr()) {
            cleanup(opened.value());
            return Opened::err(mapError(registered.error()));
        }
        return opened;
    }
    template<class Open> auto acquire(Open open, void (*cleanup)(void*)) -> decltype(open()) {
        return acquire(open, cleanup, [](sc_status cause) { return cause; });
    }
    // The slot must remain at a stable address until its scope is closed.
    template <class T, class Open, class MapError = sc_status (*)(sc_status)>
    auto acquire(
        T& slot, Open open, MapError mapError = +[](sc_status cause) { return cause; })
        -> decltype(slot.close(), slot = open().value(),
                    Result<Unit, typename decltype(open())::Error>::ok({})) {
        return acquireValue(slot, open, +[](void* p) { static_cast<T*>(p)->close(); }, mapError);
    }
    template <auto Cleanup, class T, class Open, class MapError = sc_status (*)(sc_status)>
    auto acquire(
        T& slot, Open open, MapError mapError = +[](sc_status cause) { return cause; })
        -> decltype((slot.*Cleanup)(), slot = open().value(),
                    Result<Unit, typename decltype(open())::Error>::ok({})) {
        return acquireValue(slot, open, +[](void* p) { (static_cast<T*>(p)->*Cleanup)(); }, mapError);
    }
    void close() {
        if (state_ != State::open) return;
        state_ = State::closing;
        while (count_) {
            auto entry = entries_[--count_];
            entry.close(entry.resource);
        }
        state_ = State::closed;
    }
};
template<size_t N, class Run>
auto withResourceScope(ModScope<N>& scope, Run run) -> decltype(run(scope)) {
    auto result = run(scope);
    if (result.isErr()) scope.close();
    return result;
}
// The native launcher links against host types with the same names and different layouts.
// An inline namespace preserves SDK source names while giving these types distinct identities.
inline namespace mod_sdk {
enum class Emotion : uint32_t { neutral, angry, sad, happy, sleepy, doubtful, cold, hot };
enum class Eye : uint32_t { left, right };
enum class Theme : uint8_t { primary, secondary };
enum class NetworkState : uint32_t { connecting, connected, skipped, failed };
}
using DrawerButton = sc_drawer_button;
using DrawerItem = sc_drawer_item;
using DrawerOption = sc_drawer_option;
template <size_t N> struct DrawerChoices {
    DrawerItem item;
    DrawerOption options[N];
};
using MiniAppDefinition = sc_mini_app;
using MiniAppView = sc_mini_app_view;
template<size_t N> struct MiniAppCanvas {
    static_assert(N > 0 && N <= 128);
    sc_mini_canvas header{};
    sc_mini_draw commands[N]{};

    void clear(uint16_t handle, uint16_t background) { header = {handle, 0, background, 0}; }
    Status rect(int16_t x, int16_t y, uint16_t width, uint16_t height, uint16_t color, uint8_t opacity = 255) {
        if (header.count >= N) return Status::err(SC_LIMIT);
        commands[header.count++] = {SC_MINI_RECT, opacity, x, y, width, height, color};
        return Status::ok({});
    }
    Status label(int16_t x,int16_t y,Text text,uint16_t color,unsigned scale=1) {
        if(scale!=1 && scale!=2) return Status::err(SC_INVALID);
        if(text.size>N-header.count) return Status::err(SC_LIMIT);
        for(unsigned i=0;i<text.size;++i) if(text.data[i]<32 || text.data[i]>126) return Status::err(SC_INVALID);
        for(unsigned i=0;i<text.size;++i) {
            if(text.data[i]!=' ') commands[header.count++]={SC_MINI_GLYPH,uint8_t(text.data[i]),x,y,uint16_t(14*scale),uint16_t(14*scale),color};
            x+=8*scale;
        }
        return Status::ok({});
    }
    Status sprite(uint8_t slot, int16_t x, int16_t y, uint16_t width, uint16_t height) {
        if (header.count >= N) return Status::err(SC_LIMIT);
        commands[header.count++] = {SC_MINI_SPRITE, slot, x, y, width, height, 0};
        return Status::ok({});
    }
};
template<size_t W, size_t H> struct MiniAppSprite {
    static_assert(W > 0 && H > 0 && W <= 64 && H <= 64);
    sc_mini_sprite header;
    uint16_t pixels[W * H];
};
}
#include "main_screen.hpp"
namespace stackchan {
struct MiniApps {
    Result<MainScreenHandle> openWidgets(uint16_t app, MainScreen screen) const {
        return app ? detail::openMain(screen, app) : Result<MainScreenHandle>::err(SC_INVALID);
    }
    static constexpr uint16_t width = 320, height = 196;
    Status registerApp(const MiniAppDefinition& definition) const {
        return detail::write(SC_MINI_APP_REGISTER, definition);
    }
    Status unregisterApp(Text id) const { return detail::text(SC_MINI_APP_UNREGISTER, id); }
    Status setView(const MiniAppView& view) const { return detail::write(SC_MINI_APP_SET_VIEW, view); }
    Status openLauncher() const {
        auto result=detail::call(SC_MINI_APP_LAUNCHER);
        if (result.isOk()) detail::reconcileMain();
        return result;
    }
    Status close() const { return detail::call(SC_MINI_APP_CLOSE); }
    template<size_t N> Status present(const MiniAppCanvas<N>& frame) const {
        if (frame.header.count > N) return Status::err(SC_LIMIT);
        return detail::call(SC_MINI_APP_CANVAS, const_cast<MiniAppCanvas<N>*>(&frame),
                            sizeof(frame.header) + frame.header.count * sizeof(sc_mini_draw));
    }
    template<size_t W, size_t H> Status setSprite(const MiniAppSprite<W,H>& sprite) const {
        if (sprite.header.width != W || sprite.header.height != H) return Status::err(SC_INVALID);
        return detail::call(SC_MINI_APP_SPRITE, const_cast<MiniAppSprite<W,H>*>(&sprite), sizeof(sprite));
    }
    Status scheduleFrame(uint16_t handle, uint32_t delayMs) const {
        return detail::write(SC_MINI_APP_SCHEDULE_FRAME, sc_mini_frame_timer{handle, delayMs});
    }
};
enum class BalloonTail : uint8_t { automatic, topLeft, topRight, bottomLeft, bottomRight };
struct ShowBalloonOptions {
    int16_t left = SC_BALLOON_AUTO, right = SC_BALLOON_AUTO, top = SC_BALLOON_AUTO, bottom = SC_BALLOON_AUTO;
    int16_t width = SC_BALLOON_AUTO, height = SC_BALLOON_AUTO;
    BalloonTail tail = BalloonTail::automatic;
};
template<size_t N> struct AvatarBytecode {
    char name[40];
    uint8_t bytes[N];
};
template<size_t N> struct ImageAvatarPack { char name[40]; uint8_t bytes[N]; };
using FaceMotion = void (*)(uint32_t tickMillis, sc_face_motion_pose& pose);
namespace detail {
inline FaceMotion faceMotions[8]{};
inline unsigned faceMotionCount{};
inline Status runFaceMotions() {
    auto tick=read<sc_face_motion_tick>(SC_FACE_MOTION_READ);
    if (tick.isErr()) return Status::err(tick.error());
    auto state=tick.value();
    for (unsigned i=0;i<faceMotionCount;++i) faceMotions[i](state.interval_ms,state.pose);
    return write(SC_FACE_MOTION_APPLY,state.pose);
}
}
struct UI {
    Result<uint32_t> addFaceButton(sc_face_button button) const {
        button.token = 0;
        return detail::call(SC_FACE_BUTTON_ADD, &button, sizeof(button)).map([&](Unit) {
            return button.token;
        });
    }
    Status removeFaceButton(uint32_t token) const { return detail::write(SC_FACE_BUTTON_REMOVE, token); }
    Result<TimelineHandle> createTimeline(int32_t initial) const {
        return detail::createTimeline(initial, 0);
    }
    Result<MainScreenHandle> setMain(MainScreen screen) const { return detail::openMain(screen); }
    Status showFace() const {
        if (detail::closingMain) return MainScreenHandle{detail::closingMain}.close();
        auto result=detail::call(SC_MAIN_SHOW_FACE);
        if (result.isOk()) detail::reconcileMain();
        return result;
    }
    Status showBalloon(Text text, ShowBalloonOptions options = {}) const;
    Status showBalloonLines(const Text* lines, uint32_t count, ShowBalloonOptions options = {}) const;
    template<size_t N> Status showBalloonLines(const Text (&lines)[N], ShowBalloonOptions options = {}) const {
        return showBalloonLines(lines, N, options);
    }
    Status hideBalloon() const { return detail::call(SC_BALLOON_HIDE); }
    Status setFaceMotions(const FaceMotion* motions, unsigned count, uint32_t intervalMs) const {
        if (count>8 || (count && (!motions || !intervalMs))) return Status::err(SC_INVALID);
        for (unsigned i=0;i<count;++i) if (!motions[i]) return Status::err(SC_INVALID);
        auto result=detail::write(SC_FACE_MOTION_INTERVAL,count ? intervalMs : 0);
        if (result.isOk()) {
            for (unsigned i=0;i<count;++i) detail::faceMotions[i]=motions[i];
            detail::faceMotionCount=count;
        }
        return result;
    }
    template<size_t N> Status setFaceMotions(const FaceMotion (&motions)[N],uint32_t intervalMs=33) const {
        return setFaceMotions(motions,N,intervalMs);
    }
    template<size_t N> Status registerFace(const ImageAvatarPack<N>& pack) const {
        return detail::call(SC_IMAGE_AVATAR_REGISTER, const_cast<ImageAvatarPack<N>*>(&pack), sizeof(pack));
    }
    template<size_t N> Status registerFace(const AvatarBytecode<N>& avatar) const {
        return detail::call(SC_AVDS_REGISTER, const_cast<AvatarBytecode<N>*>(&avatar), sizeof(avatar));
    }
    Status unregisterFace(Text name) const { return detail::text(SC_AVATAR_UNREGISTER, name); }
    MiniApps miniApps;
    Status setDrawerButtons(const DrawerButton* buttons, uint32_t count) const;
    template<size_t N> Status setDrawerButtons(const DrawerButton (&buttons)[N]) const {
        return setDrawerButtons(buttons,N);
    }
    Status addDrawerButton(const DrawerButton& button) const;
    Status addDrawerItem(const DrawerItem& item) const {
        return detail::call(SC_DRAWER_ITEM_ADD, const_cast<DrawerItem*>(&item), sizeof(item));
    }
    template <size_t N> Status addDrawerItem(const DrawerChoices<N>& choices) const {
        static_assert(N <= SC_DRAWER_OPTION_LIMIT);
        if (choices.item.count != N)
            return Status::err(SC_INVALID);
        return detail::call(SC_DRAWER_ITEM_ADD, const_cast<DrawerChoices<N>*>(&choices), sizeof(choices));
    }
    Status setDrawerButtonState(Text key, bool active) const;
    Status removeDrawerButton(Text key) const;
    Status openDrawer() const;
    Status closeDrawer() const;
    Status setHandAnimation(Text name) const { return detail::text(SC_HAND, name); }
    Status setFace(Text design) const { return detail::text(SC_FACE_DESIGN, design); }
    Status setFaceMotionEnabled(bool enabled) const { return detail::write(SC_FACE_MOTION, uint32_t(enabled)); }
    Result<bool> faceMotionEnabled() const {
        return detail::read<uint32_t>(SC_FACE_MOTION_ENABLED).map([](uint32_t enabled) {
            return enabled != 0;
        });
    }
    Status playHandProp(Text name) const { return detail::text(SC_PROP, name); }
    Status addEffect(Text name) const { return detail::text(SC_EFFECT, name); }
    Status addEffect(Text name, sc_effect_rect bounds) const {
        sc_placed_effect effect{bounds, {}};
        if (!name.data || !name.size || name.size >= sizeof(effect.name))
            return Status::err(SC_INVALID);
        for (uint32_t i = 0; i < name.size; ++i) {
            if (!name.data[i])
                return Status::err(SC_INVALID);
            effect.name[i] = name.data[i];
        }
        return detail::write(SC_EFFECT_IN_RECT, effect);
    }
    Status removeEffect() const { return detail::text(SC_EFFECT, {}); }
    Status beginFrameWindow() const {
        return detail::write(SC_FRAME_WINDOW, sc_frame_window{1,0,0,0,0,0});
    }
    Result<sc_frame_window> endFrameWindow() const {
        return detail::read<sc_frame_window>(SC_FRAME_WINDOW);
    }
    Result<uint32_t> renderedFrames() const { return detail::read<uint32_t>(SC_RENDERED_FRAMES); }
};
struct Face {
    Status setGaze(Eye eye, float x, float y) const {
        return detail::write(SC_FACE_GAZE, sc_gaze{static_cast<uint32_t>(eye), x, y});
    }
    Status setEmotion(Emotion value) const { return detail::write(SC_EMOTION, static_cast<uint32_t>(value)); }
    Status setEyeOpen(Eye eye, float open) const { return detail::write(SC_EYE, sc_eye{static_cast<uint32_t>(eye), open}); }
    Status setMouthOpen(float open) const { return detail::write(SC_MOUTH, open); }
    Status setColor(Theme theme, uint8_t r, uint8_t g, uint8_t b) const {
        return detail::write(SC_COLOR, sc_color{static_cast<uint8_t>(theme), r, g, b});
    }
};
struct Motion {
    Status beginPoseSensing() const { return detail::call(SC_MOTION_SENSE); }
    Result<sc_pose> getPose() const { return detail::read<sc_pose>(SC_MOTION_GET_POSE); }
    Status lookAt(sc_point target) const { return detail::write(SC_MOTION_LOOK_AT,target); }
    Status lookAway() const { return detail::call(SC_MOTION_LOOK_AWAY); }
    Status setTorque(bool on) const { return detail::write(SC_TORQUE, uint32_t(on)); }
    Status setPose(sc_pose pose) const { return detail::write(SC_POSE, pose); }
};
struct Led {
    bool known = true;
    Result<bool> available() const {
        if (!known) return Result<bool>::ok(false);
        return detail::read<uint32_t>(SC_LIGHT_PRESENT).map([](uint32_t n) { return n != 0; });
    }
    Status on(uint8_t r, uint8_t g, uint8_t b, uint32_t ms=0, int32_t i=0, int32_t n=12) const {
        return send(SC_LIGHT_ON, {r,g,b,0,ms,i,n});
    }
    Status off(int32_t i=0, int32_t n=12) const { return send(SC_LIGHT_OFF, {0,0,0,0,0,i,n}); }
    Status blink(uint8_t r, uint8_t g, uint8_t b, uint32_t ms, int32_t i=0, int32_t n=12) const {
        return send(SC_LIGHT_BLINK, {r,g,b,0,ms,i,n});
    }
    Status rainbow(int32_t i=0, int32_t n=12) const { return send(SC_LIGHT_RAINBOW, {0,0,0,0,0,i,n}); }
private:
    Status send(sc_operation op, sc_light value) const {
        return known ? detail::write(op, value) : Status::err(SC_UNAVAILABLE);
    }
};
struct Lighting {
    struct Leds {
        Led head;
        Led operator[](Text name) const {
            return {name.data && name.size == 4 && name.data[0] == 'h' && name.data[1] == 'e' &&
                    name.data[2] == 'a' && name.data[3] == 'd'};
        }
    } led;
    Status lightOn(uint8_t r, uint8_t g, uint8_t b, uint32_t ms=0, int32_t i=0, int32_t n=12) const {
        return led.head.on(r,g,b,ms,i,n);
    }
    Status lightOff(int32_t i=0, int32_t n=12) const { return led.head.off(i,n); }
    Status lightBlink(uint8_t r, uint8_t g, uint8_t b, uint32_t ms, int32_t i=0, int32_t n=12) const {
        return led.head.blink(r,g,b,ms,i,n);
    }
    Status lightRainbow(int32_t i=0, int32_t n=12) const { return led.head.rainbow(i,n); }
    Status lightOn(Text name, uint8_t r, uint8_t g, uint8_t b, uint32_t ms=0, int32_t i=0, int32_t n=12) const {
        return led[name].on(r,g,b,ms,i,n);
    }
    Status lightOff(Text name, int32_t i=0, int32_t n=12) const { return led[name].off(i,n); }
    Status lightBlink(Text name, uint8_t r, uint8_t g, uint8_t b, uint32_t ms, int32_t i=0, int32_t n=12) const {
        return led[name].blink(r,g,b,ms,i,n);
    }
    Status lightRainbow(Text name, int32_t i=0, int32_t n=12) const { return led[name].rainbow(i,n); }
};
struct Power {
    Result<uint32_t> readBatteryLevel() const { return detail::read<uint32_t>(SC_BATTERY_LEVEL); }
};

namespace voice {
template<size_t N> struct MonoPcm {
    uint32_t sampleRate;
    int16_t samples[N];
};
inline namespace mod_sdk {
struct AudioRuntime {
    Result<sc_voice_timing> timing() const { return detail::read<sc_voice_timing>(SC_VOICE_TIMING); }
    Result<sc_audio_stats> playbackStats() const { return detail::read<sc_audio_stats>(SC_AUDIO_STATS); }
    Status acquire(sc_budget budget) const { return detail::write(SC_AUDIO_ACQUIRE, budget); }
    Status setInputEnabled(bool enabled) const { return detail::write(SC_AUDIO_INPUT, uint32_t(enabled)); }
    Status setVolume(float gain) const { return detail::write(SC_AUDIO_VOLUME, gain); }
    Status abortPlayback() const { return detail::call(SC_AUDIO_ABORT); }
    Status drainPlayback() const { return detail::call(SC_AUDIO_DRAIN); }
    Status release() const { return detail::call(SC_AUDIO_RELEASE); }
};
struct Microphone {
    AudioRuntime runtime;
    template<size_t N> Status read(MonoPcm<N>& pcm) const {
        return detail::call(SC_AUDIO_READ, &pcm, sizeof(uint32_t) + N * sizeof(int16_t));
    }
};
struct Speaker {
    AudioRuntime runtime;
    // The first four bytes are writable scratch, followed by mono s16le PCM.
    // Network receive buffers may supply an unaligned subspan.
    Status writePacked(uint32_t sampleRate, uint8_t* frame, uint32_t frameBytes) const {
        if (!frame || frameBytes < sizeof(sc_pcm) || (frameBytes & 1) ||
            sampleRate < 8000 || sampleRate > 48000) return Status::err(SC_INVALID);
        if (frameBytes > sizeof(sc_pcm) + 24000) return Status::err(SC_LIMIT);
        if (frameBytes == sizeof(sc_pcm)) return Status::ok({});
        __builtin_memcpy(frame,&sampleRate,sizeof(sampleRate));
        return detail::call(SC_AUDIO_WRITE,frame,frameBytes);
    }
    template<size_t N> Status write(const MonoPcm<N>& pcm, size_t count = N) const {
        if (count > N) return Status::err(SC_INVALID);
        if (!count) return Status::ok({});
        return detail::call(SC_AUDIO_WRITE, const_cast<MonoPcm<N>*>(&pcm), sizeof(uint32_t) + count * sizeof(int16_t));
    }
};
}
}
enum class AudioChannel : uint8_t { media = SC_AUDIO_MEDIA, speech = SC_AUDIO_SPEECH, sfx = SC_AUDIO_SFX };
enum class SpeechEndReason : uint8_t {
    completed = SC_AUDIO_COMPLETED,
    cancelled = SC_AUDIO_CANCELLED,
    failed = SC_AUDIO_FAILED
};
struct SpeechEnded {
    uint32_t id;
    SpeechEndReason reason;
    sc_status status;
};
struct SfxTone {
    uint32_t frequencyHz, durationMs;
};

class AudioLease {
    uint32_t id_{};
    constexpr explicit AudioLease(uint32_t id) : id_(id) {}

  public:
    constexpr AudioLease() = default;
    static Result<AudioLease> open(AudioChannel channel) {
        sc_audio_lease request{static_cast<uint32_t>(channel), 0};
        return detail::call(SC_AUDIO_LEASE_OPEN, &request, sizeof(request)).map([&](Unit) {
            return AudioLease(request.id);
        });
    }
    Status close() {
        if (!id_)
            return Status::ok({});
        const auto token = id_;
        id_ = 0;
        return detail::write(SC_AUDIO_LEASE_CLOSE, token);
    }
    Status abort() const { return detail::write(SC_AUDIO_LEASE_ABORT, id_); }
    // Start returns an operation ID, not a playback result. SpeechEnded reports the terminal result.
    Result<uint32_t> startSay(Text text) const {
        if (!text.data || !text.size)
            return Result<uint32_t>::err(SC_INVALID);
        if (text.size > SC_AUDIO_SAY_MAX_BYTES)
            return Result<uint32_t>::err(SC_LIMIT);
        struct {
            uint32_t id;
            char text[SC_AUDIO_SAY_MAX_BYTES];
        } request;
        request.id = id_;
        detail::copy(request.text, text.data, text.size);
        return detail::call(SC_AUDIO_START_SAY, &request, sizeof(request.id) + text.size).map([&](Unit) {
            return request.id;
        });
    }
    Result<uint32_t> playSfx(SfxTone tone) const {
        sc_audio_sfx request{id_, tone.frequencyHz, tone.durationMs};
        return detail::call(SC_AUDIO_PLAY_SFX, &request, sizeof(request)).map([&](Unit) {
            return request.id;
        });
    }
    Status startMedia(sc_budget budget) const {
        return detail::write(SC_AUDIO_MEDIA_START,
                             sc_audio_media_start{id_, budget.milliseconds, budget.bytes});
    }
    Result<bool> mediaPaused() const {
        sc_audio_media_state_read request{id_, 0};
        return detail::call(SC_AUDIO_MEDIA_STATE, &request, sizeof(request)).map([&](Unit) {
            return request.state == SC_AUDIO_MEDIA_PAUSED;
        });
    }
    Status setMediaGain(float gain) const {
        return detail::write(SC_AUDIO_MEDIA_GAIN, sc_audio_media_gain{id_, gain});
    }
};
inline namespace mod_sdk {
struct ConversationCapability {
    Status say(Text text) const { return detail::text(SC_SAY, text); }
};
struct RemoteConversationSession {
    Status activate() const { return detail::call(SC_REMOTE_ACTIVATE); }
    Status deactivate() const { return detail::call(SC_REMOTE_DEACTIVATE); }
    Result<sc_remote_status> requestStart() const { return detail::read<sc_remote_status>(SC_REMOTE_START); }
    Result<sc_remote_status> requestStop() const { return detail::read<sc_remote_status>(SC_REMOTE_STOP); }
    Result<sc_remote_status> status() const { return detail::read<sc_remote_status>(SC_REMOTE_STATUS); }
};
struct Conversation : ConversationCapability {
    RemoteConversationSession remoteSession;
};
struct Audio : ConversationCapability {
    voice::Microphone microphone;
    voice::Speaker speaker;
    Result<AudioLease> acquire(AudioChannel channel) const { return AudioLease::open(channel); }
};
}

// Each caller supplies storage large enough for its request. The host owns one
// active response until close; neither the request nor the read buffer escapes.
struct Http {
    enum class Channel : uint8_t { primary, secondary };
    Channel channel = Channel::primary;
    enum class Method : uint8_t { get, post, remove };
    enum class Credential : uint16_t { authorization, elevenLabsKey = SC_HTTP_AUTH_ELEVENLABS, humeKey = SC_HTTP_AUTH_HUME };
    enum class Timeout : uint16_t { perOperation, total45Seconds = SC_HTTP_DEADLINE_45S };
    template<size_t N> struct Request { sc_http_open header; uint8_t data[N]; };
    template<size_t N> struct Chunk { sc_http_read header; uint8_t data[N]; };

    template <size_t N>
    Result<int32_t> open(Request<N>& request, Method method, Text url, Text contentType = {},
                         Text authorization = {}, Bytes body = {},
                         Timeout timeout = Timeout::perOperation, Credential credential=Credential::authorization) const {
        uint64_t size = uint64_t(url.size) + contentType.size + authorization.size + body.size;
        if (size > N) return Result<int32_t>::err(SC_LIMIT);
        request.header = {uint32_t(method) | uint32_t(timeout) | uint32_t(credential),
                          url.size,
                          contentType.size,
                          authorization.size,
                          body.size,
                          0};
        uint32_t offset = 0;
        auto append = [&](const void* data, uint32_t count) {
            detail::copy(request.data + offset, data, count);
            offset += count;
        };
        append(url.data, url.size);
        append(contentType.data, contentType.size);
        append(authorization.data, authorization.size);
        append(body.data, body.size);
        return detail::call(channel == Channel::primary ? SC_HTTP_OPEN : SC_HTTP_SECONDARY_OPEN, &request,
                            sizeof(request.header) + offset)
            .map([&](Unit) { return request.header.status; });
    }

    template<size_t N> Result<Bytes> read(Chunk<N>& chunk) const {
        static_assert(N > 0 && N <= 8192);
        return detail::call(channel == Channel::primary ? SC_HTTP_READ : SC_HTTP_SECONDARY_READ, &chunk,
                            sizeof(chunk.header) + N)
            .andThen([&](Unit) {
                if (chunk.header.count > N)
                    return Result<Bytes>::err(SC_IO);
                return Result<Bytes>::ok({chunk.data, chunk.header.count});
            });
    }
    template<size_t N> static Result<uint32_t> crc32(Chunk<N>& chunk, uint32_t count, uint32_t seed = 0) {
        if (count > N) return Result<uint32_t>::err(SC_INVALID);
        chunk.header.count = seed;
        return detail::call(SC_CRC32, &chunk, sizeof(chunk.header) + count)
            .map([&](Unit) { return chunk.header.count; });
    }
    Status close() const {
        return detail::call(channel == Channel::primary ? SC_HTTP_CLOSE : SC_HTTP_SECONDARY_CLOSE);
    }
};
} // namespace stackchan
#include "beacon.hpp"
#include "dnssd.hpp"
#include "local_peer.hpp"
namespace stackchan {
inline namespace mod_sdk {
struct Connectivity {
    Beacon beacon;
    DnsSd dnssd;
    LocalPeer localPeer;
    Http http;
    Result<NetworkState> wait(uint32_t timeoutMs) const {
        auto result = detail::call(SC_NETWORK_WAIT, &timeoutMs, sizeof(timeoutMs));
        return result.map([&](Unit) { return static_cast<NetworkState>(timeoutMs); });
    }
    Result<NetworkState> network() const { return detail::read<NetworkState>(SC_NETWORK); }
};
}
struct Lifecycle {
    Result<uint64_t> epochMilliseconds() const { return detail::read<uint64_t>(SC_EPOCH_MILLISECONDS); }
    Status schedule(uint32_t delayMs) const { return detail::write(SC_SCHEDULE, delayMs); }
    Status cancelTimer() const { return schedule(0); }
    Status close() const { return detail::call(SC_REQUEST_CLOSE); }
};

struct Camera {
    using Options = sc_camera_options;
    struct Frame {
        sc_camera_frame info{};
        template <size_t N> struct Chunk { sc_camera_read header; uint8_t bytes[N]; };
        template <size_t N> Result<Bytes> read(uint32_t offset, Chunk<N>& out) const {
            static_assert(N > 0 && N <= 8192);
            out.header = {info.token, offset, N};
            return detail::call(SC_CAMERA_READ, &out, sizeof(out.header) + N)
                .andThen([&](Unit) { return out.header.length <= N
                    ? Result<Bytes>::ok({out.bytes, out.header.length}) : Result<Bytes>::err(SC_IO); });
        }
        Status close() {
            if (!info.token) return Status::ok({});
            auto status = detail::write(SC_CAMERA_RELEASE_FRAME, info.token);
            if (status.isOk()) info.token = 0;
            return status;
        }
    };
    Result<bool> available() const { return detail::read<uint32_t>(SC_CAMERA_AVAILABLE).map([](uint32_t n){return n != 0;}); }
    Status start(Options options = {}) const { return detail::write(SC_CAMERA_START, options); }
    Result<Frame> capture(Options options = {}) const {
        Frame frame{{options, 0, 0}};
        return detail::call(SC_CAMERA_CAPTURE, &frame.info, sizeof(frame.info)).map([&](Unit){ return frame; });
    }
    Status stop() const { return detail::call(SC_CAMERA_STOP); }
    Status close() const { return stop(); }
};

} // namespace stackchan
#include "i18n.hpp"
#include "inputs.hpp"
#include "scene_event.hpp"
namespace stackchan {
inline namespace mod_sdk {
struct StackchanContext {
    Inputs input;
    I18n i18n;
    Status showBalloon(Text text, ShowBalloonOptions options = {}) const { return ui.showBalloon(text, options); }
    Status hideBalloon() const { return ui.hideBalloon(); }
    Camera camera;
    UI ui;
    Face face;
    Audio audio;
    Conversation conversation;
    Motion motion;
    Lighting lighting;
    Power power;
    Connectivity connectivity;
    Lifecycle lifecycle;
};
}
struct Mod {
    Status (*onLaunch)();
    Status (*onContextCreated)(StackchanContext&);
    Status (*onTouchEnded)(StackchanContext&);
    Status (*onClose)(StackchanContext&);
    Status (*onDrawerAction)(StackchanContext&, uint16_t) = nullptr;
    Status (*onTimer)(StackchanContext&) = nullptr;
    Status (*onMiniAppCreate)(StackchanContext&, uint16_t) = nullptr;
    Status (*onMiniAppDispose)(StackchanContext&, uint16_t) = nullptr;
    Status (*onMiniAppTouch)(StackchanContext&, uint16_t x, uint16_t y) = nullptr;
    Status (*onMiniAppFrame)(StackchanContext&, uint16_t) = nullptr;
    Status (*onMiniAppTouchBegin)(StackchanContext&, uint16_t x, uint16_t y) = nullptr;
    Status (*onDrawerSelection)(StackchanContext&, uint16_t, Text) = nullptr;
    Status (*onFaceButton)(StackchanContext&, uint32_t, bool) = nullptr;
    Status (*onSpeechEnded)(StackchanContext&, SpeechEnded) = nullptr;
    Status (*onSceneEvent)(StackchanContext&, SceneEvent) = nullptr;
};
inline sc_status dispatch(Mod mod, uint32_t event) {
    static StackchanContext ctx;
    if (event == SC_AUDIO_ENDED) {
        if (!mod.onSpeechEnded)
            return SC_OK;
        return detail::read<sc_audio_end>(SC_AUDIO_END_READ)
            .andThen([&](sc_audio_end ended) {
                return mod.onSpeechEnded(ctx, {ended.id, static_cast<SpeechEndReason>(ended.reason),
                                               static_cast<sc_status>(ended.status)});
            })
            .error();
    }
    if (event == SC_SCENE_EVENT_BASE) {
        if (!mod.onSceneEvent)
            return SC_OK;
        return detail::read<sc_scene_notice>(SC_SCENE_EVENT_READ)
            .andThen([&](sc_scene_notice notice) {
                if (!notice.id || notice.reserved ||
                    (notice.kind > SC_SCENE_REPLACED && notice.kind != SC_SCENE_SFX))
                    return Status::err(SC_IO);
                return mod.onSceneEvent(
                    ctx, {notice.id, SceneEventKind(notice.kind), notice.tag, notice.offset_ms});
            })
            .error();
    }
    if (event > SC_FACE_BUTTON_EVENT && event <= SC_FACE_BUTTON_EVENT + 2 * SC_FACE_BUTTON_TOKEN_LIMIT + 1) {
        auto value = event - SC_FACE_BUTTON_EVENT;
        return mod.onFaceButton ? mod.onFaceButton(ctx, value >> 1, value & 1).error() : SC_OK;
    }
    if (event > SC_DRAWER_SELECTION_BASE && event <= SC_DRAWER_SELECTION_BASE + SC_DRAWER_TOKEN_LIMIT) {
        if (!mod.onDrawerSelection)
            return SC_OK;
        sc_drawer_selection selection{event - SC_DRAWER_SELECTION_BASE, 0, {}};
        auto received = detail::call(SC_DRAWER_SELECTION_READ, &selection, sizeof(selection));
        if (received.isErr())
            return received.error() == SC_UNAVAILABLE ? SC_OK : received.error();
        unsigned length = 0;
        while (length < sizeof(selection.value) && selection.value[length])
            ++length;
        if (length == sizeof(selection.value))
            return SC_INVALID;
        return mod.onDrawerSelection(ctx, selection.action_id, {selection.value, length}).error();
    }
    if (event == SC_PEER_READY) { peer_detail::receive(); return SC_OK; }
    if (event == SC_INPUT_CHANGED) return ctx.input.dispatch().error();
    if (event==SC_CLOSE) detail::shutdownMain();
    if (event > SC_WIDGET_SLIDE_BASE && event <= SC_WIDGET_SLIDE_END) {
        detail::reconcileMain();
        auto screen = detail::mainScreen;
        auto id = uint16_t((event - SC_WIDGET_SLIDE_BASE) >> 8);
        auto value = event & 127;
        if (screen.handle.session && id && value <= 100 && screen.hooks.onSlide)
            screen.hooks.onSlide(screen.hooks.user, screen.handle, {screen.handle.session, id}, value,
                                 event & 128);
        return SC_OK;
    }
    const bool pixelScroll =
        event >= SC_WIDGET_PIXEL_SCROLL_ZERO - 239 && event <= SC_WIDGET_PIXEL_SCROLL_ZERO + 239;
    if (pixelScroll || (event >= SC_WIDGET_SCROLL_ZERO - 15 && event <= SC_WIDGET_SCROLL_ZERO + 15)) {
        detail::reconcileMain();
        const auto screen = detail::mainScreen;
        const auto scroll = pixelScroll ? screen.hooks.onPixelScroll : screen.hooks.onScroll;
        if (screen.handle.session && scroll)
            scroll(screen.hooks.user, screen.handle,
                   int(event) - (pixelScroll ? SC_WIDGET_PIXEL_SCROLL_ZERO : SC_WIDGET_SCROLL_ZERO));
        return SC_OK;
    }
    if ((event > SC_WIDGET_TAP_BASE && event <= SC_WIDGET_TAP_END) || event == SC_WIDGET_TIMEOUT) {
        detail::reconcileMain();
        const auto screen = detail::mainScreen;
        if (!screen.handle.session)
            return SC_OK;
        if (event == SC_WIDGET_TIMEOUT) {
            if (screen.hooks.onTimeout)
                screen.hooks.onTimeout(screen.hooks.user, screen.handle);
        } else if (screen.hooks.onTap) {
            screen.hooks.onTap(screen.hooks.user, screen.handle,
                               {screen.handle.session, uint16_t(event - SC_WIDGET_TAP_BASE)});
        }
        return SC_OK;
    }
    if (event==SC_MAIN_CHANGED || (event>=SC_MAIN_TOUCH_BASE && event<SC_MAIN_TOUCH_BASE+(320u<<8))) {
        detail::reconcileMain();
        const auto screen=detail::mainScreen;
        if (event!=SC_MAIN_CHANGED && screen.handle.session && screen.hooks.onTouch) {
            auto pos=event-SC_MAIN_TOUCH_BASE;
            screen.hooks.onTouch(screen.hooks.user,screen.handle,uint16_t(pos>>8),uint16_t(pos&255));
        }
        return SC_OK;
    }
    if (event > SC_MINI_APP_FRAME_BASE && event <= SC_MINI_APP_FRAME_BASE + UINT16_MAX)
        return mod.onMiniAppFrame ? mod.onMiniAppFrame(ctx, uint16_t(event - SC_MINI_APP_FRAME_BASE)).error() : SC_OK;
    const bool began = event >= SC_MINI_APP_TOUCH_BEGIN_BASE;
    const uint32_t touchBase = began ? SC_MINI_APP_TOUCH_BEGIN_BASE : SC_MINI_APP_TOUCH_BASE;
    if (event >= touchBase && event < touchBase + (MiniApps::width << 8)) {
        const auto x = uint16_t((event - touchBase) >> 8);
        const auto y = uint16_t(event & 255);
        if (y >= MiniApps::height) return SC_INVALID;
        auto callback = began ? mod.onMiniAppTouchBegin : mod.onMiniAppTouch;
        return callback ? callback(ctx, x, y).error() : SC_OK;
    }
    if (event > SC_MINI_APP_CREATE_BASE && event <= SC_MINI_APP_CREATE_BASE + 65535)
        return mod.onMiniAppCreate ? mod.onMiniAppCreate(ctx, uint16_t(event - SC_MINI_APP_CREATE_BASE)).error() : SC_OK;
    if (event > SC_MINI_APP_DISPOSE_BASE && event <= SC_MINI_APP_DISPOSE_BASE + 65535) {
        detail::reconcileMain();
        return mod.onMiniAppDispose ? mod.onMiniAppDispose(ctx, uint16_t(event - SC_MINI_APP_DISPOSE_BASE)).error() : SC_OK;
    }
    if (event > SC_DRAWER_ACTION_BASE && event <= SC_DRAWER_ACTION_BASE + 65535)
        return mod.onDrawerAction ? mod.onDrawerAction(ctx,uint16_t(event - SC_DRAWER_ACTION_BASE)).error() : SC_OK;
    switch (event) {
        case SC_LAUNCH: return mod.onLaunch ? mod.onLaunch().error() : SC_OK;
        case SC_CONTEXT_CREATED: return mod.onContextCreated ? mod.onContextCreated(ctx).error() : SC_OK;
        case SC_TOUCH_ENDED: return mod.onTouchEnded ? mod.onTouchEnded(ctx).error() : SC_OK;
        case SC_FACE_MOTION_TICK: return detail::runFaceMotions().error();
        case SC_TIMER: return mod.onTimer ? mod.onTimer(ctx).error() : SC_OK;
        case SC_CLOSE: return mod.onClose ? mod.onClose(ctx).error() : SC_OK;
        default: return SC_INVALID;
    }
}
}

#define STACKCHAN_MOD(definition) \
    extern "C" __attribute__((export_name("stackchan_abi_version"))) int32_t stackchan_abi_version() { return 1; } \
    extern "C" __attribute__((export_name("stackchan_event"))) int32_t stackchan_event(uint32_t event) { \
        return stackchan::dispatch(definition, event); \
    }

#include "drawer.hpp"
#include "balloon.hpp"

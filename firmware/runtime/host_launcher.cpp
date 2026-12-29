#include "host_launcher.hpp"
#include <chrono>

#define stackchan launcher_sdk
#define stackchan_call launcher_call
#define STACKCHAN_HOST_LAUNCHER
#include "../packages/default_behavior/behavior.hpp"
#include "stackchan/preference_ble.hpp"
#undef STACKCHAN_HOST_LAUNCHER
#undef stackchan_call
#undef stackchan

namespace host_launcher {
namespace {
using namespace launcher_sdk;
namespace app = default_behavior::app;
using Clock = std::chrono::steady_clock;
Call send{};
void* owner{};
Entry entry{};
bool advertising{};
Clock::time_point expires;
WidgetHandle back, connection;
constexpr Text waiting[]{"BLE 設定受付中 (5分)", "BLE setup open for 5 min", "蓝牙设置已开启 (5分钟)"};

void stopBle() {
    if (advertising)
        preferenceBle::close();
    advertising = false;
}

void refreshLanguage() {
    auto current = app::robot->i18n.locale();
    unsigned n = current.isOk() ? unsigned(current.value()) : 0;
    app::language = n < 3 ? n : 0;
}

void leaveBle(void*, MainScreenHandle view, WidgetHandle target) {
    if (target.id != back.id || view.session != back.session)
        return;
    if (entry == Entry::bleOnly) {
        app::booted = true;
        return;
    }
    entry = Entry::splash;
    refreshLanguage();
    app::checkStartup(app::splash());
}

Status setupBle() {
    auto handle = app::robot->ui.setMain(MainScreen{.onClose = [](void*) { stopBle(); }, .onTap = leaveBle});
    if (handle.isErr())
        return Status::err(handle.error());
    app::mounted = handle.value();
    auto view = app::mounted;
    if (view.screenBackground(0x1082).isErr() ||
        view.leftLabel({}, {48, 0, 260, 40}, "Web Bluetooth   STK").isErr())
        return Status::err(SC_IO);
    auto button = view.actionButton({}, {0, 0, 40, 40}, MainScreenHandle::ButtonAppearance::plain,
                                    0x2125, "back");
    auto label = view.leftLabel({}, {12, 92, 296, 32}, {});
    if (button.isErr() || label.isErr())
        return Status::err(SC_IO);
    back = button.value();
    connection = label.value();
    advertising = preferenceBle::open().isOk();
    expires = Clock::now() + std::chrono::minutes(5);
    constexpr Text unavailable[]{"BLE は利用できません", "BLE unavailable", "蓝牙不可用"};
    auto status = view.setLabel(connection, advertising ? waiting[app::language] : unavailable[app::language]);
    return status.isErr() || !advertising ? status : app::schedule(200);
}

Status pollBle() {
    if (!advertising)
        return Status::ok({});
    if (Clock::now() >= expires) {
        stopBle();
        constexpr Text timeout[]{"BLE 設定時間切れ", "BLE timeout", "蓝牙设置超时"};
        return app::mounted.setLabel(connection, timeout[app::language]);
    }
    auto state = preferenceBle::poll();
    if (state.isErr()) {
        stopBle();
        constexpr Text error[]{"BLE エラー", "BLE error", "蓝牙设置失败"};
        return app::mounted.setLabel(connection, error[app::language]);
    }
    if (state.value().changes & SC_PREF_LANGUAGE_CHANGED) {
        PreferenceBuffer<16> p;
        if (Preference::get("ui", "language", p).isOk() && p.header.kind == SC_PREF_TEXT)
            app::robot->i18n.setLocalizationLanguage(p.text());
        refreshLanguage();
    }
    constexpr Text connected[]{"BLE 接続中", "BLE connected", "蓝牙已连接"};
    auto text = state.value().connected ? connected[app::language] : waiting[app::language];
    auto status = app::mounted.setLabel(connection, text);
    return status.isErr() ? status : app::schedule(200);
}

Status begin(StackchanContext& ctx) {
    app::robot = &ctx;
    refreshLanguage();
    switch (entry) {
    case Entry::splash:
        return app::splash();
    case Entry::manager:
        return app::enterManager();
    case Entry::failure:
        return app::showFailure();
    case Entry::bleOnly:
    case Entry::ble:
        return setupBle();
    }
    return Status::err(SC_INVALID);
}

Status tick(StackchanContext& ctx) {
    return entry == Entry::ble || entry == Entry::bleOnly ? pollBle() : app::tick(ctx);
}
constexpr Mod launcher{.onLaunch = nullptr,
                       .onContextCreated = begin,
                       .onTouchEnded = nullptr,
                       .onClose = nullptr,
                       .onTimer = tick};
}

Result event(uint32_t kind) {
    if (!send || kind == SC_CLOSE || launcher_sdk::dispatch(launcher, kind) != SC_OK)
        return Result::error;
    if (app::booted)
        return app::bootReport.state == SC_BOOT_WIFI_SKIPPED ? Result::offline : Result::launch;
    if (entry == Entry::manager && app::restoreSplash)
        return Result::launch;
    return Result::running;
}

void close() {
    if (!send)
        return;
    stopBle();
    if (app::screen == app::Screen::mods)
        SdMods::close();
    if (app::robot)
        app::close(*app::robot);
    send = nullptr;
    owner = nullptr;
}

Result start(Entry mode, Call call, void* context) {
    close();
    send = call;
    owner = context;
    entry = mode;
    app::closing = false;
    app::interruptedBoot = false;
    app::recoveryManager = false;
    app::failedNetwork = false;
    app::reopenWifi = app::openSettings = app::restoreSplash = false;
    app::bootReport = {};
    return event(SC_CONTEXT_CREATED);
}
}

extern "C" int32_t launcher_call(uint32_t op, void* data, uint32_t size) {
    return host_launcher::send(host_launcher::owner, op, static_cast<uint8_t*>(data), size);
}

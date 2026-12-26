#pragma once
#include "audio_test.hpp"
#include "choices.hpp"
#include "motion.hpp"
#include "settings.hpp"
#include "stackchan/mod.hpp"
#include "stackchan/preference_ble.hpp"
#include "stackchan/preferences.hpp"
#include "startup_menu.hpp"
#include "volume_settings.hpp"
#include "wifi_settings.hpp"
#include "zone_settings.hpp"

namespace default_behavior::app {
namespace {
using namespace stackchan;
using namespace default_behavior;
// The Drawer sends 16-bit IDs; narrowing adds a mask in wasm32.
// NOLINTNEXTLINE(performance-enum-size)
enum Action : uint16_t {
    face = 1,
    emotion,
    balloon,
    speak,
    hand,
    camera,
    look,
    servo,
    led,
    tone,
    record,
    color
};
// An 8-bit tag changes the guest instructions without shrinking the deployed package.
// NOLINTNEXTLINE(performance-enum-size)
enum class Screen : int32_t {
    none,
    splash,
    mods,
    preview,
    settings,
    languages,
    volume,
    timezones,
    wifi,
    network,
    failure
};
constexpr DrawerButton buttons[3][12]{
    {
        {face, "toggleFace", "顔", ""},
        {emotion, "cycleEmotion", "表情", ""},
        {balloon, "toggleSpeech", "吹き出し", ""},
        {speak, "speakStackchan", "Speak", ""},
        {hand, "handAnimation", "手", ""},
        {camera, "cameraPreview", "カメラ", "camera"},
        {look, "toggleLookAround", "見回す", ""},
        {servo, "servoTest", "サーボ", ""},
        {led, "toggleLED", "LED", ""},
        {tone, "playTone", "音を再生", "play"},
        {record, "recordPlayback", "録音と再生", "microphone"},
        {color, "toggleColor", "配色", ""},
    },
    {
        {face, "toggleFace", "Face", ""},
        {emotion, "cycleEmotion", "Expression", ""},
        {balloon, "toggleSpeech", "Speech Bubble", ""},
        {speak, "speakStackchan", "Speak", ""},
        {hand, "handAnimation", "Hands", ""},
        {camera, "cameraPreview", "Camera", "camera"},
        {look, "toggleLookAround", "Look Around", ""},
        {servo, "servoTest", "Servo", ""},
        {led, "toggleLED", "LED", ""},
        {tone, "playTone", "Play Sound", "play"},
        {record, "recordPlayback", "Record and Play", "microphone"},
        {color, "toggleColor", "Color Scheme", ""},
    },
    {
        {face, "toggleFace", "面部", ""},
        {emotion, "cycleEmotion", "表情", ""},
        {balloon, "toggleSpeech", "气泡", ""},
        {speak, "speakStackchan", "Speak", ""},
        {hand, "handAnimation", "手部", ""},
        {camera, "cameraPreview", "摄像头", "camera"},
        {look, "toggleLookAround", "环顾四周", ""},
        {servo, "servoTest", "舵机", ""},
        {led, "toggleLED", "LED", ""},
        {tone, "playTone", "播放声音", "play"},
        {record, "recordPlayback", "录音并播放", "microphone"},
        {color, "toggleColor", "配色", ""},
    },
};

StackchanContext* robot;
using Scheduler = Status (*)(uint32_t);
Scheduler scheduler{};
Status schedule(uint32_t delay) { return scheduler ? scheduler(delay) : robot->lifecycle.schedule(delay); }

Screen screen;
bool servingPreferences;
void stopServingPreferences() {
    if (servingPreferences)
        preferenceBle::close();
    servingPreferences = false;
}
unsigned language;
MainScreenHandle mounted;
SettingsRows settingsRows;
VolumeSettings volumeSettings;
ZoneSettings zones;
WifiSettings wifiSettings;
bool reopenWifi{};

AudioTest audio;
Reactions motion;
uint32_t now{}, hideAt{}, previewAt{};
unsigned faceIndex{}, emotionIndex{}, handIndex{}, colorIndex{};
bool openSettings{}, restoreSplash{}, openMods{};
StartupMenu startup;
BootWifi bootWifi{};
sc_boot_wifi_status bootReport{};
bool choiceButtons{};
bool interruptedBoot{};
bool failedNetwork{}, restartRequested{}, recoveryManager{};
uint32_t recoveryView{};
bool speechVisible, lighting, booted, closing, switching;
void setPair(unsigned mode) {
    colorIndex = mode;
    uint8_t p = mode ? 0 : 255, q = 255 - p;
    robot->face.setColor(Theme::primary, p, p, p);
    robot->face.setColor(Theme::secondary, q, q, q);
}
void apply(Action action, unsigned i) {
    switch (action) {
    case face:
        if (robot->ui.setFace(faceOptions[i].value).isOk())
            faceIndex = i;
        break;
    case emotion:
        emotionIndex = i;
        motion.select(*robot, static_cast<Emotion>(emotionOptions[i].value.data[0] - '0'));
        break;
    case hand:
        if (robot->ui.setHandAnimation(i ? handOptions[i].value : Text{}).isOk())
            handIndex = i;
        break;
    case color:
        setPair(i);
        break;
    default:
        break;
    }
}
Status addButton(const DrawerButton& b) {
    auto& ui = robot->ui;
    switch (b.action_id) {
    case face:
        return registerChoices(ui, b, faceOptions, language, faceIndex);
    case emotion:
        return registerChoices(ui, b, emotionOptions, language, emotionIndex);
    case hand:
        return registerChoices(ui, b, handOptions, language, handIndex);
    case color:
        return registerChoices(ui, b, colorOptions, language, colorIndex, SC_DRAWER_SWATCH);
    case balloon:
    case look:
    case led:
        return ui.addDrawerItem(DrawerItem{b, SC_DRAWER_TOGGLE, false, 0, {}});
    default:
        return ui.addDrawerButton(b);
    }
}
template <size_t N> void selectOption(Action action, Text value, const ChoiceOption (&options)[N]) {
    for (unsigned i = 0; i < N; ++i) {
        if (value.size == options[i].value.size &&
            !__builtin_memcmp(value.data, options[i].value.data, value.size)) {
            apply(action, i);
            return;
        }
    }
}
Status selection(StackchanContext&, uint16_t action, Text value) {
    if (booted) {
        switch (action) {
        case face:
            selectOption(face, value, faceOptions);
            break;
        case emotion:
            selectOption(emotion, value, emotionOptions);
            break;
        case hand:
            selectOption(hand, value, handOptions);
            break;
        case color:
            selectOption(color, value, colorOptions);
            break;
        }
    }
    return Status::ok({});
}
Status beginBoot();
Status splash();
Status checkStartup(Status);
void releaseChoice() {
    recoveryView = 0;
    if (choiceButtons && robot) {
        robot->input.button.a.onEvent(nullptr);
        robot->input.button.c.onEvent(nullptr);
    }
    choiceButtons = false;
}
void closed(void*) {
    auto previous = screen;
    screen = Screen::none;
    mounted = {};
    previewAt = 0;
    if (previous == Screen::volume && robot)
        volumeSettings.close(*robot);
    if (closing || switching || !robot)
        return;
    if (previous == Screen::failure) {
        robot->input.button.power.onEvent(nullptr);
        interruptedBoot = true;
        robot->lifecycle.cancelTimer();
        return;
    }
    if (previous == Screen::network) {
        interruptedBoot = true;
        releaseChoice();
        bootWifi.close();
        robot->lifecycle.cancelTimer();
        return;
    }

    if (previous == Screen::mods) {
        SdMods::close();
        if (recoveryManager) {
            recoveryManager = false;
            interruptedBoot = true;
            robot->lifecycle.cancelTimer();
            return;
        }
        restoreSplash = !booted;
        schedule(booted ? 20 : 1);
    } else if (previous == Screen::wifi) {
        if (wifiSettings.back() == WifiSettings::Action::remount)
            reopenWifi = true;
        else
            openSettings = true;
        schedule(1);
    } else if (previous == Screen::languages || previous == Screen::volume || previous == Screen::timezones) {
        openSettings = true;
        schedule(1);
    } else if (previous == Screen::settings) {
        stopServingPreferences();
        restoreSplash = true;
        schedule(1);
    }
}
void touchScreen(void*, MainScreenHandle handle, uint16_t, uint16_t y);
void settingsTap(void*, MainScreenHandle, WidgetHandle);
void startupTap(void*, MainScreenHandle, WidgetHandle);
Status managerPage();
void drawStartup(void*, MainScreenHandle view) {
    if (view.session != mounted.session)
        return;
    auto result = screen == Screen::failure   ? startup.failure(view, failedNetwork)
                  : screen == Screen::network ? startup.network(view, bootReport)
                  : screen == Screen::splash  ? startup.splash(view)
                                              : startup.manager(view);
    if (result.isOk())
        return;
    if (screen == Screen::mods && startup.page == StartupMenu::Page::installing) {
        startup.reset(result.error() == SC_IO ? StartupMenu::Page::writeFailed : StartupMenu::Page::rejected);
        managerPage();
    } else if (screen == Screen::mods && startup.page == StartupMenu::Page::list) {
        startup.reset(StartupMenu::Page::cardError);
        managerPage();
    } else if (screen == Screen::network || screen == Screen::splash)
        checkStartup(result);
    else
        view.close();
}
void drawSettings(void*, MainScreenHandle view) {
    if (view.session != mounted.session)
        return;
    Status result = Status::ok({});
    if (screen == Screen::volume && settingsRows.next >= SettingsHeader::steps) {
        constexpr unsigned complete = SettingsHeader::steps + 5;
        if (settingsRows.next == complete) {
            volumeSettings.timeout(*robot, view);
            return;
        }
        result = volumeSettings.build(*robot, view, settingsRows.next++ - SettingsHeader::steps);
        if (result.isOk() && settingsRows.next < complete)
            result = view.schedule(1);
    } else {
        result = settingsRows.draw(view, robot->i18n, screen == Screen::languages, language,
                                   screen == Screen::volume);
    }
    if (result.isErr())
        view.close();
}
Status show(Screen next, Text text) {
    switching = true;
    MainScreen hooks{text, nullptr, nullptr, nullptr, closed, touchScreen};
    if (next == Screen::settings || next == Screen::languages || next == Screen::volume) {
        hooks.onTap = settingsTap;
        hooks.onTimeout = drawSettings;
    }
    if (next == Screen::splash || next == Screen::mods || next == Screen::network ||
        next == Screen::failure) {
        hooks.onTap = startupTap;
        hooks.onTimeout = drawStartup;
        if (next == Screen::mods || next == Screen::network)
            hooks.onPixelScroll = [](void*, MainScreenHandle view, int pixels) {
                if (view.session != mounted.session)
                    return;
                if (screen == Screen::network)
                    startup.scrollHost(view, pixels);
                else
                    startup.scroll(view, pixels);
            };
    }
    if (next == Screen::wifi) {
        hooks.onTap = settingsTap;
        hooks.onTimeout = [](void*, MainScreenHandle view) {
            if (view.session == mounted.session && wifiSettings.tick(view, robot->i18n).isErr())
                view.close();
        };
        hooks.onPixelScroll = [](void*, MainScreenHandle view, int pixels) {
            if (view.session == mounted.session) {
                wifiSettings.scroll(pixels);
                view.schedule(1);
            }
        };
    }
    if (next == Screen::timezones) {
        hooks.onTap = settingsTap;
        hooks.onPixelScroll = [](void*, MainScreenHandle v, int pixels) {
            if (v.session == mounted.session)
                zones.scroll(v, pixels);
        };
        hooks.onTimeout = [](void*, MainScreenHandle v) {
            if (v.session == mounted.session && zones.draw(v, robot->i18n).isErr())
                v.close();
        };
    }
    if (next == Screen::volume) {
        settingsRows.next = 0;
        settingsRows.back = {};
        hooks.onSlide = [](void*, MainScreenHandle view, WidgetHandle slider, unsigned percent,
                           bool released) { volumeSettings.slide(*robot, view, slider, percent, released); };
    }
    auto h = robot->ui.setMain(hooks);
    switching = false;
    if (h.isErr())
        return Status::err(h.error());
    mounted = h.value();
    screen = next;
    return Status::ok({});
}
void dismiss() {
    if (mounted.session) {
        switching = true;
        mounted.close();
        switching = false;
    }
    screen = Screen::none;
    mounted = {};
    previewAt = 0;
}
Status settings(bool languages) {
    auto view = show(languages ? Screen::languages : Screen::settings, {});
    if (view.isErr())
        return view;
    settingsRows.next = 0;
    settingsRows.back = {};
    settingsRows.wifiRow = {};
    settingsRows.volumeRow = {};
    settingsRows.languageRow = {};
    for (auto& choice : settingsRows.choices)
        choice = {};
    return mounted.schedule(1);
}
Status wifiPage() {
    auto r = show(Screen::wifi, {});
    if (r.isErr()) {
        wifiSettings.close();
        return r;
    }
    wifiSettings.mount();
    return mounted.schedule(1);
}
void settingsTap(void*, MainScreenHandle view, WidgetHandle tapped) {
    if (view.session != mounted.session)
        return;
    if (screen == Screen::timezones) {
        zones.tap(view, robot->i18n, tapped);
        return;
    }
    if (screen == Screen::settings && tapped.id == settingsRows.zoneRow.id) {
        if (show(Screen::timezones, {}).isOk() && zones.open(mounted).isErr())
            mounted.close();
        return;
    }

    if (screen == Screen::wifi) {
        switch (wifiSettings.tapped(view, tapped)) {
        case WifiSettings::Action::remount:
            wifiPage();
            break;
        case WifiSettings::Action::exit:
            settings(false);
            break;
        case WifiSettings::Action::boot:
            dismiss();
            schedule(1);
            break;
        case WifiSettings::Action::stay:
            break;
        }
    } else if (screen == Screen::settings && tapped.id == settingsRows.wifiRow.id) {
        if (wifiSettings.open())
            wifiPage();
    } else if (tapped.id == settingsRows.back.id) {
        view.close();
    } else if (screen == Screen::settings && tapped.id == settingsRows.volumeRow.id) {
        if (show(Screen::volume, {}).isOk())
            mounted.schedule(1);
    } else if (screen == Screen::settings && tapped.id == settingsRows.languageRow.id) {
        settings(true);
    } else if (screen == Screen::languages) {
        constexpr Text codes[]{"ja", "en", "zh-CN"};
        for (unsigned i = 0; i < 3; ++i) {
            if (tapped.id != settingsRows.choices[i].id || i == language)
                continue;
            PreferenceBuffer<8> buffer;
            if (Preference::setText("ui", "language", codes[i], buffer).isErr())
                return;
            if (robot->i18n.setLocalizationLanguage(codes[i]).isErr())
                return;
            language = i;
            settings(true);
            return;
        }
    }
}
Status splash() {
    interruptedBoot = false;
    startup.reset(StartupMenu::Page::splash);
    auto result = show(Screen::splash, {});
    if (result.isOk())
        result = startup.firstSplash(mounted);
    return result.isErr() ? result : schedule(3000);
}
Status managerPage() {
    auto result = show(Screen::mods, {});
    return result.isErr() ? result : mounted.schedule(1);
}
Status enterManager() {
    if (!booted)
        robot->lifecycle.cancelTimer();
    startup.refresh();
    auto result = managerPage();
    return booted && result.isOk() ? schedule(20) : result;
}
void restartStartup(MainScreenHandle view) {
    if (restartRequested)
        return;
    restartRequested = true;
    if (restartFrom(view).isErr())
        restartRequested = false;
}
void failurePower(const InputEvent& e) {
    if (!robot || closing || screen != Screen::failure || restartRequested || e.kind != SC_BUTTON ||
        e.code != SC_BUTTON_POWER || !e.pressed)
        return;
    auto current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != mounted.session)
        return;
    startup.refresh();
    if (managerPage().isOk()) {
        recoveryManager = true;
        robot->input.button.power.onEvent(nullptr);
    }
}
void startupTap(void*, MainScreenHandle view, WidgetHandle target) {
    if (view.session != mounted.session || !target.id)
        return;
    using Page = StartupMenu::Page;
    if (screen == Screen::failure) {
        if (target.id == startup.right.id)
            restartStartup(view);
        return;
    }
    if (screen == Screen::network) {
        if (view.session != recoveryView || !bootWifi.id)
            return;
        if (target.id != startup.left.id && target.id != startup.right.id)
            return;
        auto choice = target.id == startup.left.id ? bootWifi.retry() : bootWifi.offline();
        if (choice.isOk()) {
            releaseChoice();
            schedule(1);
        }
        return;
    }
    if (screen == Screen::splash) {
        if (target.id == startup.left.id)
            enterManager();
        if (target.id == startup.right.id) {
            openSettings = true;
            schedule(1);
        }
        return;
    }
    if (screen != Screen::mods || startup.page == Page::installing)
        return;
    if (target.id == startup.back.id) {
        if (startup.page == Page::confirm || startup.page == Page::rejected ||
            startup.page == Page::writeFailed) {
            startup.refresh();
            managerPage();
        } else if (recoveryManager)
            restartStartup(view);
        else
            view.close();
        return;
    }
    if (startup.page == Page::list) {
        auto row = startup.selectedRow(target);
        if (row >= 0) {
            if (startup.select(unsigned(row)).isErr())
                startup.reset(Page::cardError);
            managerPage();
        }
    } else if (startup.page == Page::confirm) {
        if (target.id == startup.left.id)
            startup.refresh();
        else if (target.id == startup.right.id)
            startup.reset(Page::installing);
        else
            return;
        managerPage();
    } else if (target.id == startup.right.id) {
        if (startup.page == Page::rejected)
            startup.reset(Page::confirm);
        else
            startup.refresh();
        managerPage();
    }
}
MainCanvas<15> previewCanvas{0,
                             {{1, 15, 0, 0},
                              {
                                  {SC_MINI_RECT, 255, 60, 16, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 108, 16, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 156, 16, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 204, 16, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 252, 16, 8, 48, 0},
                                  {SC_MINI_RECT, 255, 60, 64, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 108, 64, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 156, 64, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 204, 64, 48, 48, 0},
                                  {SC_MINI_RECT, 255, 252, 64, 8, 48, 0},
                                  {SC_MINI_RECT, 255, 60, 112, 48, 24, 0},
                                  {SC_MINI_RECT, 255, 108, 112, 48, 24, 0},
                                  {SC_MINI_RECT, 255, 156, 112, 48, 24, 0},
                                  {SC_MINI_RECT, 255, 204, 112, 48, 24, 0},
                                  {SC_MINI_RECT, 255, 252, 112, 8, 24, 0},
                              }}};
Camera::Frame previewFrame;
unsigned previewCell;
bool previewReady;
void releasePreview() {
    if (previewFrame.info.token) {
        previewFrame.close();
        robot->camera.stop();
    }
}
Status cameraPreview() {
    robot->ui.closeDrawer();
    releasePreview();
    auto image = robot->camera.capture({160, 120, SC_RGB565_LE});
    if (image.isErr()) {
        robot->camera.stop();
        robot->ui.showBalloon("camera unavailable");
        hideAt = now + 1200;
    } else {
        previewFrame = image.value();
        previewCell = 0;
    }
    return Status::ok({});
}
void captureNext() {
    if (previewReady) {
        previewReady = false;
        if (show(Screen::preview, {}).isOk() && mounted.present(previewCanvas).isOk())
            previewAt = now + 5000;
        else
            dismiss();
        return;
    }
    if (!previewFrame.info.token)
        return;
    if (previewCell == 15) {
        releasePreview();
        previewReady = true;
        return;
    }
    auto& cell = previewCanvas.canvas.commands[previewCell];
    const unsigned row = cell.y - 16 + cell.height / 2;
    const unsigned col = ((cell.x - 60) * 2 + cell.width) * 160 / 400;
    Camera::Frame::Chunk<2> sample{};
    auto bytes = previewFrame.read(2 * (160 * row + col), sample);
    if (bytes.isErr() || bytes.value().size != 2) {
        releasePreview();
        robot->ui.showBalloon("camera error");
        hideAt = now + 1200;
        return;
    }
    cell.color = sample.bytes[0] | (uint16_t(sample.bytes[1]) << 8);
    ++previewCell;
}
Status action(StackchanContext& ctx, uint16_t id) {
    if (!booted)
        return Status::ok({});
    switch (id) {
    case balloon:
        speechVisible = !speechVisible;
        ctx.ui.setDrawerButtonState("toggleSpeech", speechVisible);
        hideAt = 0;
        return speechVisible ? ctx.ui.showBalloon("Hello from Stack-chan") : ctx.ui.hideBalloon();
    case speak:
        ctx.ui.closeDrawer();
        ctx.audio.say("こんにちわ。すたっくちゃんです。");
        break;
    case camera:
        return cameraPreview();
    case look:
        motion.toggleFollow(ctx);
        ctx.ui.setDrawerButtonState("toggleLookAround", motion.following());
        hideAt = now + 1000;
        break;
    case servo:
        motion.servo(ctx, now);
        ctx.ui.setDrawerButtonState("toggleLookAround", motion.following());
        break;
    case led:
        if (lighting ? ctx.lighting.lightOff().isOk() : ctx.lighting.lightRainbow().isOk())
            lighting = !lighting;
        ctx.ui.setDrawerButtonState("toggleLED", lighting);
        break;
    case tone:
    case record:
        audio.start(ctx, id == record);
        hideAt = audio.busy() ? 0 : now + 1200;
        break;
    default:
        return Status::err(SC_INVALID);
    }
    return Status::ok({});
}
unsigned buttonBits{};
InputEvent panelEvents[4]{};
unsigned panelRead{}, panelWrite{};
void input(const InputEvent& e) {
    if (!robot || !booted)
        return;
    if (e.kind == SC_IMU)
        motion.imu(*robot, e.code, now);
    else if (e.kind == SC_TOUCH_PANEL && panelWrite - panelRead < 4)
        panelEvents[(panelWrite++) % 4] = e;
    else if (e.kind == SC_BUTTON && e.pressed && e.code == SC_BUTTON_POWER && screen == Screen::none)
        openMods = true;
    else if (e.kind == SC_BUTTON && e.pressed && e.code <= SC_BUTTON_C)
        buttonBits |= (1u << e.code);
}
unsigned initStep;
void recoveryButton(const InputEvent& e) {
    if (!robot || screen != Screen::network || !recoveryView || recoveryView != mounted.session ||
        e.kind != SC_BUTTON || !e.pressed || int32_t(e.ticks - bootReport.observed_ms) <= 0)
        return;
    if (e.code == SC_BUTTON_A || e.code == SC_BUTTON_C) {
        auto result = e.code == SC_BUTTON_A ? bootWifi.retry() : bootWifi.offline();
        if (result.isOk()) {
            releaseChoice();
            schedule(1);
        }
    }
}
Status networkBoot() {
    if (interruptedBoot)
        return Status::ok({});
    if (!bootWifi.id) {
        auto open = BootWifi::open();
        if (open.isErr())
            return open.error() == SC_UNAVAILABLE || open.error() == SC_INVALID ? beginBoot()
                                                                                : Status::err(open.error());
        bootWifi = open.value();
    }
    sc_boot_wifi_status update{};
    auto result = bootWifi.poll(update);
    if (result.isErr())
        return result;
    if (update.state == SC_BOOT_WIFI_ONLINE || update.state == SC_BOOT_WIFI_SKIPPED) {
        releaseChoice();
        bootWifi.close();
        return beginBoot();
    }
    if (screen != Screen::network || update.state != bootReport.state ||
        update.attempt != bootReport.attempt) {
        releaseChoice();
        bootReport = update;
        startup.reset(StartupMenu::Page::splash);
        result = show(Screen::network, {});
        if (result.isOk())
            result = mounted.schedule(1);
        if (result.isErr()) {
            bootWifi.close();
            return result;
        }
        if (update.state == SC_BOOT_WIFI_CHOICE) {
            recoveryView = mounted.session;
            choiceButtons = true;
            robot->input.button.a.onEvent(recoveryButton);
            robot->input.button.c.onEvent(recoveryButton);
        }
    }
    return schedule(100);
}
Status beginBoot() {
    stopServingPreferences();
    if (booted)
        return Status::ok({});
    dismiss();
    booted = true;
    PreferenceBuffer<48> pref;
    if (Preference::get("ui", "type", pref).isOk() && pref.header.kind == SC_PREF_TEXT)
        selectOption(face, pref.text(), faceOptions);
    auto cameraOK = robot->camera.available(), headOK = robot->lighting.led.head.available();
    for (const auto& b : buttons[language]) {
        if (b.action_id == camera && (cameraOK.isErr() || !cameraOK.value()))
            continue;
        if (b.action_id == led && (headOK.isErr() || !headOK.value()))
            continue;
        auto added = addButton(b);
        if (added.isErr())
            return added;
    }
    initStep = 2;
    return schedule(1);
}
Status initialize() {
    auto& inputs = robot->input;
    switch (initStep++) {
    case 2:
        robot->ui.setHandAnimation({});
        break;
    case 3:
        if (inputs.imu.start().isOk())
            inputs.imu.onEvent(input);
        break;
    case 4:
        inputs.touchPanel.subscribe(input);
        break;
    case 5:
        inputs.button.a.onEvent(input);
        break;
    case 6:
        inputs.button.b.onEvent(input);
        break;
    case 7:
        inputs.button.c.onEvent(input);
        inputs.button.power.onEvent(input);
        initStep = 0;
        break;
    }
    return schedule(initStep ? 1 : 20);
}
void touchScreen(void*, MainScreenHandle, uint16_t, uint16_t) {
    if (screen == Screen::preview)
        dismiss();
}
Status context(StackchanContext& ctx) {
    robot = &ctx;
    auto locale = robot->i18n.locale();
    unsigned n = locale.isOk() ? unsigned(locale.value()) : 0;
    language = n < 3 ? n : 0;
    return splash();
}

void processPanel(StackchanContext& ctx) {
    if (panelRead != panelWrite)
        motion.panel(ctx, panelEvents[(panelRead++) % 4], now);
}
void processButtons(StackchanContext& ctx) {
    if (buttonBits & 1) {
        buttonBits &= ~1u;
        action(ctx, look);
    } else if (buttonBits & 2) {
        buttonBits &= ~2u;
        action(ctx, servo);
    } else if (buttonBits & 4) {
        buttonBits &= ~4u;
        setPair(1 - colorIndex);
        addButton(buttons[language][color - 1]);
    }
}
void processMessages(StackchanContext& ctx) {
    if (hideAt && int32_t(now - hideAt) >= 0) {
        hideAt = 0;
        ctx.ui.hideBalloon();
    }
    if (previewAt && int32_t(now - previewAt) >= 0)
        dismiss();
    motion.feedback(ctx);
    audio.feedback(ctx);
}
void processCamera(StackchanContext&) {
    captureNext();
}
void processMotion(StackchanContext& ctx) {
    if (!motion.preparePet(ctx, now))
        motion.tick(ctx, now);
}
void processAudio(StackchanContext& ctx) {
    if (audio.tick(ctx))
        hideAt = now + 1200;
}
using Task = void (*)(StackchanContext&);
constexpr Task tasks[]{processPanel,  processButtons, processMessages,
                       processCamera, processMotion,  processAudio};

Status checkStartup(Status result) {
    if (result.isOk() || !robot || interruptedBoot || closing)
        return result;
    const auto generation = mounted.session;
    auto current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != generation)
        return Status::ok({});
    failedNetwork = !booted;
    releaseChoice();
    bootWifi.close();
    robot->lifecycle.cancelTimer();
    if (booted) {
        robot->ui.setDrawerButtons(nullptr, 0);
        robot->input.touchPanel.unsubscribe(input);
        robot->input.imu.close();
        robot->input.button.a.onEvent(nullptr);
        robot->input.button.b.onEvent(nullptr);
        robot->input.button.c.onEvent(nullptr);
        robot->input.button.power.onEvent(nullptr);
        initStep = 0;
    }
    current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != generation)
        return Status::ok({});
    startup.reset(StartupMenu::Page::splash);
    restartRequested = false;
    auto page = show(Screen::failure, {});
    if (page.isOk())
        robot->input.button.power.onEvent(failurePower);
    return page.isErr() ? page : mounted.schedule(1);
}
Status tick(StackchanContext& ctx) {
    if (interruptedBoot || screen == Screen::failure || recoveryManager)
        return Status::ok({});
    if (openMods) {
        openMods = false;
        return enterManager();
    }
    if (screen == Screen::mods && !booted)
        return Status::ok({});
    if (reopenWifi) {
        reopenWifi = false;
        auto page = wifiPage();
        if (page.isErr())
            return page;
    } else if (openSettings) {
        openSettings = false;
        auto page = settings(false);
        if (page.isErr())
            return page;
        if (!servingPreferences)
            servingPreferences = preferenceBle::open().isOk();
    } else if (restoreSplash) {
        restoreSplash = false;
        return checkStartup(splash());
    }
    if (!booted) {
        if (screen != Screen::settings && screen != Screen::languages && screen != Screen::volume &&
            screen != Screen::timezones && screen != Screen::wifi)
            return checkStartup(networkBoot());
        if (!servingPreferences)
            return Status::ok({});
        auto update = preferenceBle::poll();
        if (update.isErr()) {
            stopServingPreferences();
            return Status::ok({});
        }
        auto flags = update.value().changes;
        if (flags & SC_PREF_LANGUAGE_CHANGED) {
            PreferenceBuffer<32> pref;
            if (Preference::get("ui", "language", pref).isOk() && pref.header.kind == SC_PREF_TEXT &&
                ctx.i18n.setLocalizationLanguage(pref.text()).isOk()) {
                auto locale = ctx.i18n.locale();
                if (locale.isOk())
                    language = unsigned(locale.value());
            }
        }
        if ((flags & SC_PREF_LANGUAGE_CHANGED) && (screen == Screen::settings || screen == Screen::languages))
            settings(screen == Screen::languages);
        else if ((flags & (SC_PREF_LANGUAGE_CHANGED | SC_PREF_VOLUME_CHANGED)) && screen == Screen::volume) {
            if (show(Screen::volume, {}).isOk())
                mounted.schedule(1);
        } else if ((flags & (SC_PREF_LANGUAGE_CHANGED | SC_PREF_TIMEZONE_CHANGED)) && screen == Screen::timezones) {
            if (show(Screen::timezones, {}).isOk())
                zones.open(mounted);
        } else if ((flags & SC_PREF_LANGUAGE_CHANGED) && screen == Screen::wifi)
            wifiPage();
        return schedule(50);
    }
    if (initStep)
        return checkStartup(initialize());
    now += 20;
    for (auto process : tasks)
        process(ctx);
    return schedule(20);
}
Status close(StackchanContext& ctx) {
    closing = true;
    if (screen == Screen::failure)
        ctx.input.button.power.onEvent(nullptr);
    releaseChoice();
    bootWifi.close();
    stopServingPreferences();
    wifiSettings.close();
    releasePreview();
    ctx.lifecycle.cancelTimer();
    dismiss();
    if (booted) {
        ctx.input.touchPanel.unsubscribe(input);
        ctx.input.imu.close();
        audio.close(ctx);
        motion.close(ctx);
        if (lighting)
            ctx.lighting.lightOff();
        ctx.ui.hideBalloon();
        ctx.ui.removeEffect();
    }
    robot = nullptr;
    booted = false;
    return Status::ok({});
}
constexpr Mod behavior{.onLaunch = nullptr,
                       .onContextCreated = context,
                       .onTouchEnded = nullptr,
                       .onClose = close,
                       .onDrawerAction = action,
                       .onTimer = tick,
                       .onDrawerSelection = selection};
} // namespace
}

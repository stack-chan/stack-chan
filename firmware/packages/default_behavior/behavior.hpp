#pragma once
#include "audio_test.hpp"
#include "choices.hpp"
#include "motion.hpp"
#include "stackchan/mod.hpp"
#include "stackchan/preferences.hpp"
#include "stackchan/startup/ui.hpp"

namespace default_behavior::app {
namespace {
using namespace stackchan;
using namespace default_behavior;
using namespace stackchan::startup_ui;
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

AudioTest audio;
Reactions motion;
uint32_t now{}, hideAt{}, previewAt{};
unsigned faceIndex{}, emotionIndex{}, handIndex{}, colorIndex{};
bool speechVisible, lighting, openMods;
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
void touchScreen(void*, MainScreenHandle, uint16_t, uint16_t) {
    if (screen == Screen::preview)
        dismiss();
}
void captureNext() {
    if (previewReady) {
        previewReady = false;
        if (show(Screen::preview, {}, touchScreen).isOk() && mounted.present(previewCanvas).isOk())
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
Status startDrawer() {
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
Status context(StackchanContext& ctx) {
    attach(ctx, Owner::mod);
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
    if (screen == Screen::preview && previewAt && int32_t(now - previewAt) >= 0)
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

void rollbackDrawer() {
    robot->ui.setDrawerButtons(nullptr, 0);
    robot->input.touchPanel.unsubscribe(input);
    robot->input.imu.close();
    robot->input.button.a.onEvent(nullptr);
    robot->input.button.b.onEvent(nullptr);
    robot->input.button.c.onEvent(nullptr);
    robot->input.button.power.onEvent(nullptr);
    initStep = 0;
}

Status tick(StackchanContext& ctx) {
    if (!booted) {
        auto result = startup_ui::tick();
        if (result.isErr() || !booted)
            return result;
        return checkStartup(startDrawer(), rollbackDrawer);
    }
    if (interruptedBoot || screen == Screen::failure || recoveryManager)
        return Status::ok({});
    if (openMods) {
        openMods = false;
        return enterManager();
    }
    if (initStep)
        return checkStartup(initialize(), rollbackDrawer);
    now += 20;
    for (auto process : tasks)
        process(ctx);
    return schedule(20);
}
Status close(StackchanContext& ctx) {
    releasePreview();
    const bool started = booted;
    startup_ui::close(ctx);
    if (started) {
        ctx.input.touchPanel.unsubscribe(input);
        ctx.input.imu.close();
        audio.close(ctx);
        motion.close(ctx);
        if (lighting)
            ctx.lighting.lightOff();
        ctx.ui.hideBalloon();
        ctx.ui.removeEffect();
    }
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

#include "stackchan/context.hpp"
#include "stackchan/expression.hpp"
#include "stackchan/cores3_audio.hpp"
#include "stackchan/mod_host.hpp"
#include "stackchan_mod_installed.hpp"
#include "stackchan/drawer_model.hpp"
#include <freertos/queue.h>
#include <board/board.hpp>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <cmath>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

using namespace stackchan;
esp_err_t stackchan_start_network(std::atomic<NetworkState>&);
Mod<StackchanContext> stackchan_selected_mod();

namespace {
ExpressionState scene;
std::atomic<NetworkState> network{NetworkState::connecting};

// A strip is small enough for internal RAM, independent of PSRAM or DMA availability.
constexpr int width = 320, height = 240, rows = 30;
std::array<uint16_t, width * rows> pixels;
QueueHandle_t inputs;
expression::DrawerModel drawer;

class BlinkMotion {
    uint32_t phaseStart_{};
    uint32_t duration_ = 400 + esp_random() % 4601;
    bool blinking_{};
public:
    float sample(uint32_t ms) {
        if (ms - phaseStart_ >= duration_) {
            blinking_ = !blinking_;
            phaseStart_ = ms;
            duration_ = blinking_ ? 200 + esp_random() % 201 : 400 + esp_random() % 4601;
        }
        if (!blinking_) return 1.f;
        const float phase = float(ms - phaseStart_) / duration_;
        const float reopen = (phase - .25f) / .75f;
        return .2f + .8f * (phase < .25f ? 1.f - phase * 4.f : reopen * reopen);
    }
};

#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
struct PlaybackRenderTrace {
    unsigned frames{}, breathChanges{}, blinkFrames{}, mouthChanges{}, handFrames{};
    int64_t firstUs{}, lastUs{}, maxGapUs{};
    int lastOffset{}, lastMouth{};
    void presented(bool playing, int offset, float eyelid, float mouth, bool hand) {
        if (playing) {
            const auto now = esp_timer_get_time();
            if (!frames) firstUs = now;
            else maxGapUs = std::max(maxGapUs, now - lastUs);
            lastUs = now;
            const int mouthPixels = std::lround(mouth * 50);
            breathChanges += frames && offset != lastOffset;
            blinkFrames += eyelid < .9f;
            mouthChanges += frames && mouthPixels != lastMouth;
            handFrames += hand;
            lastOffset = offset;
            lastMouth = mouthPixels;
            ++frames;
        } else if (frames) {
            ESP_LOGI("voice-render", "overlap frames=%u span_us=%lld max_gap_us=%lld breath_changes=%u blink_frames=%u mouth_changes=%u hand_frames=%u",
                frames, lastUs - firstUs, maxGapUs, breathChanges, blinkFrames, mouthChanges, handFrames);
            *this = {};
        }
    }
};
#endif

void renderTask(void* data) {
    auto& display = static_cast<board::Board*>(data)->display();
    display.setSwapBytes(true);
    auto wake = xTaskGetTickCount();
    bool pressed = false;
    int lastX = 0, lastY = 0;
    BlinkMotion blink;
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    PlaybackRenderTrace trace;
#endif
    for (;;) {
        int x, y;
        bool down = display.getTouch(&x, &y) != 0;
        if (down) {
            lastX = x;
            lastY = y;
            if (pressed) drawer.touchMove(x,y);
            else drawer.touchBegin(x,y);
        } else if (pressed) {
            auto touch = drawer.touchEnd(lastX,lastY);
            if (!touch.consumed || touch.actionId) {
                uint32_t event = touch.consumed ? SC_DRAWER_ACTION_BASE + touch.actionId : SC_TOUCH_ENDED;
                xQueueSend(inputs, &event, 0);
            }
        }
        pressed = down;
        auto frame = scene.snapshot();
        auto menu = drawer.snapshot();
        auto ms = ExpressionState::nowMs();
        const auto playback = voice::coreS3Audio().playbackStats();
        const float eyelid = blink.sample(ms);
        const float mouth = std::max(frame.mouth, playback.active ?
            std::min(1.f, playback.outputLevelQ15 / 4096.f) : 0.f);
        expression::FaceMotion motion{};
        motion.breathOffset = std::lround(6.f * std::sin(float(ms % 6000) * (6.2831853f / 6000.f)));
        display.startWrite();
        for (int y=0; y<height; y+=rows) {
            pixels.fill(frame.secondary);
            expression::Surface surface{pixels.data(),width,rows,width,0,y};
            expression::Palette palette{frame.primary,frame.secondary};
            expression::drawFace(surface, frame.emotion, frame.leftEye * eyelid, frame.rightEye * eyelid,
                                 mouth, palette, motion);
            expression::drawHandAnimation(surface,frame.hand.key(),ms-frame.hand.startMs,palette);
            expression::drawHandProp(surface,frame.prop.key(),ms-frame.prop.startMs,palette);
            expression::drawEmoticon(surface,frame.effect.key(),ms-frame.effect.startMs);
            expression::drawDrawer(surface,menu);
            display.pushImage(0, y, width, rows, pixels.data());
        }
        display.endWrite();
        voice::coreS3Audio().framePresented();
        scene.framePresented();
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
        trace.presented(playback.active && ModHttpStream::receivingBody(),
                        motion.breathOffset, eyelid, mouth, frame.hand.key() == "clap");
#endif
        if (!xTaskDelayUntil(&wake, pdMS_TO_TICKS(40))) {
            vTaskDelay(1);
            wake = xTaskGetTickCount();
        }
    }
}
}

void stackchan_mod_start(board::Board& board) {
    inputs = xQueueCreate(16, sizeof(uint32_t));
    if (!inputs) { ESP_LOGE("stackchan", "Input queue allocation failed"); return; }
    constexpr BaseType_t renderCore = portNUM_PROCESSORS > 1 ? 1 : 0;
    if (xTaskCreatePinnedToCore(renderTask, "stackchan-render", 10240, &board, 2, nullptr, renderCore) != pdPASS) {
        ESP_LOGE("stackchan", "Display task creation failed");
        return;
    }
    auto error = stackchan_start_network(network);
    if (error != ESP_OK) {
        network = NetworkState::failed;
        ESP_LOGE("stackchan", "Wi-Fi initialization: %s", esp_err_to_name(error));
    }
    auto& audio = voice::coreS3Audio();
    auto hardware = robot_io::open(board);
    static StackchanContext context{scene, scene, {{audio}, {audio}}, {network}, {}, hardware.motion, hardware.lighting};
    context.drawer = &drawer;
    static ModHost<StackchanContext> host(context);
    static InstalledMod installed(context);
    auto selected = installed.start();
    ESP_LOGI("stackchan", "Starting %s MOD", selected == mod_loader::Installed::loaded ? "installed" : "built-in");
    if (selected != mod_loader::Installed::loaded) {
        auto result = host.launch(stackchan_selected_mod());
        if (result.isErr()) ESP_LOGE("stackchan", "Built-in MOD failed (%d)", int(result.error()));
    }
    for (;;) {
        uint32_t event;
        installed.fireTimer();
        const auto delay = installed.timerDelayMs();
        const TickType_t wait = delay ? std::max<TickType_t>(1, pdMS_TO_TICKS(*delay)) : portMAX_DELAY;
        if (xQueueReceive(inputs, &event, wait) != pdTRUE) continue;
        if (selected == mod_loader::Installed::loaded) installed.touchEnded(event);
        else if (context.input.touch.onTouchEnded) context.input.touch.onTouchEnded();
    }
}

#include "stackchan/live_host.hpp"
#include "../../sdk/include/stackchan/live_abi.h"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "stackchan/live_conversation.hpp"
#include "stackchan/live_duplex.hpp"
#include "stackchan/live_opus.hpp"
#include "stackchan/live_subscription.hpp"
#include "xiaozhi_codec.hpp"
#include <algorithm>
#include <atomic>
#include <cJSON.h>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <media_lib_adapter.h>
#include <memory>
#include <mutex>
#include <new>
#include <nvs.h>
#include <string>

namespace stackchan::live {
namespace {
std::atomic<uint32_t> phase{SC_LIVE_IDLE}, level{};
std::atomic<int> wanted{-1};
std::atomic<bool> muted{}, stop{}, running{};
std::mutex eventLock;
Subscription* events{};
void discardSubscription() {
    std::lock_guard lock(eventLock);
    if (events) {
        events->~Subscription();
        heap_caps_free(events);
        events = nullptr;
    }
}
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
const char* field(cJSON* object, const char* name) {
    auto value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    return value ? value : "";
}
bool valid(const sc_live_options& options) {
    auto bounded = [](const auto& s) { return s[0] && memchr(s, 0, sizeof(s)); };
    return bounded(options.model) && bounded(options.backend_model) && bounded(options.voice) &&
           memchr(options.instructions, 0, sizeof(options.instructions)) && options.volume_percent <= 100;
}
std::string body(const sc_live_options& settings) {
    Json session(cJSON_CreateObject(), cJSON_Delete);
    if (!session)
        return {};
    if (events && !events->addTriggers(session.get()))
        return {};
    auto* audio = cJSON_AddObjectToObject(session.get(), "audio");
    auto* output = audio ? cJSON_AddObjectToObject(audio, "output") : nullptr;
    auto* delegation = cJSON_AddObjectToObject(session.get(), "delegation");
    auto* responses = delegation ? cJSON_AddObjectToObject(delegation, "responses") : nullptr;
    if (!output || !responses || !cJSON_AddStringToObject(session.get(), "model", settings.model) ||
        !cJSON_AddStringToObject(session.get(), "instructions", settings.instructions) ||
        !cJSON_AddStringToObject(output, "voice", settings.voice) ||
        !cJSON_AddStringToObject(delegation, "type", "responses") ||
        !cJSON_AddStringToObject(responses, "model", settings.backend_model) ||
        !cJSON_AddBoolToObject(session.get(), "store", false))
        return {};
    std::unique_ptr<char, decltype(&cJSON_free)> serialized(cJSON_PrintUnformatted(session.get()),
                                                            cJSON_free);
    return serialized ? serialized.get() : "";
}
bool networkReady() {
    auto* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip{};
    return sta && esp_netif_get_ip_info(sta, &ip) == ESP_OK && ip.ip.addr;
}
bool mediaReady() {
    static bool installed{};
    if (!installed)
        installed = media_lib_add_default_adapter() == ESP_OK;
    return installed;
}
void watermark(unsigned stage) {
#ifdef STACKCHAN_LIVE_FIXTURE_URL
    ESP_LOGI("live-session", "stage=%u stack=%u heap_ok=%u", stage,
             unsigned(uxTaskGetStackHighWaterMark(nullptr)), unsigned(heap_caps_check_integrity_all(false)));
#else
    (void)stage;
#endif
}
#ifndef STACKCHAN_LIVE_FIXTURE_URL
std::string credential() {
    nvs_handle_t space;
    if (nvs_open("ai", NVS_READONLY, &space) != ESP_OK)
        return {};
    char value[512]{};
    size_t count = sizeof(value);
    auto status = nvs_get_str(space, "token", value, &count);
    nvs_close(space);
    return status == ESP_OK && value[strspn(value, " \t\r\n")] ? value : "";
}
#endif
class Call final : public Events {
  public:
    explicit Call(const sc_live_options& o) : settings(o), peer(http, *this) {}
    uint32_t run() {
#ifdef STACKCHAN_LIVE_FIXTURE_URL
        const char* endpoint = STACKCHAN_LIVE_FIXTURE_URL;
        std::string key;
#else
        const char* endpoint = "https://api.openai.com/v1/live/sessions";
        auto key = credential();
        if (key.empty())
            return SC_LIVE_CONFIGURATION;
#endif
        const auto networkDeadline = esp_timer_get_time() + 30000000;
        while (!stop && !networkReady() && esp_timer_get_time() < networkDeadline)
            vTaskDelay(pdMS_TO_TICKS(25));
        if (stop)
            return SC_LIVE_IDLE;
        auto session = body(settings);
        if (!networkReady() || session.empty()) {
            ESP_LOGW("live-session", "startup network=%u options=%u", unsigned(networkReady()),
                     unsigned(!session.empty()));
            return SC_LIVE_FAILED;
        }
        if (!mediaReady() || !duplex.reserve(settings.volume_percent)) {
            ESP_LOGW("live-session", "duplex unavailable");
            return SC_LIVE_FAILED;
        }
        auto usePower = esp_wifi_get_ps(&priorPower) == ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
        const auto deadline = esp_timer_get_time() + 60000000;
        int code = peer.open(endpoint, std::move(key), std::move(session));
        watermark(1);
        ESP_LOGI("live-session", "peer=%d", code);
        while (!code && !stop && !failed && !ended && duplex.healthy()) {
            if (esp_timer_get_time() > deadline && !started) {
                failed = true;
                break;
            }
            code = peer.poll();
            if (!stop && !code && !mediaStarted && !peer.sessionId().empty()) {
                if (!duplex.start() || (code = codec.open()) != 0) {
                    ESP_LOGW("live-session", "media_start=%d internal=%u", code,
                             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
                    failed = true;
                    break;
                }
                mediaStarted = true;
            }
            if (code || !started) {
                vTaskDelay(1);
                continue;
            }
            code = command();
            int16_t pcm[320];
            if (!code && duplex.read(pcm)) {
                unsigned n{};
                if (!pts)
                    watermark(4);
                code = codec.encode(pcm, packet, sizeof(packet), n);
                if (!pts)
                    watermark(5);
                if (!code && n)
                    code = peer.sendOpus(pts, packet, n);
                pts += 20;
            }
            level = duplex.referenceLevel();
            vTaskDelay(1);
        }
        failed = failed || code || !duplex.healthy();
        phase = SC_LIVE_CLOSING;
        watermark(6);
        duplex.mute(true);
        mediaStarted = false;
        codec.close();
        duplex.close();
        if (stop && started && !failed && !ended) {
            const auto until = esp_timer_get_time() + 15000000;
            code = peer.sendEvent(R"({"type":"session.close"})");
            while (!code && !ended && !failed && esp_timer_get_time() < until) {
                code = peer.poll();
                vTaskDelay(1);
            }
        }
        if (ended)
            peer.remoteFinalized();
        auto result = peer.close();
        if (code)
            ESP_LOGW("live-session", "signaling=%u", unsigned(peer.signalStatus()));
        ESP_LOGI("live-session", "capture=%u output=%u peak=%u code=%d http=%d", unsigned(pts / 20),
                 unsigned(rendered), unsigned(peak), code, peer.httpStatus());
        if (usePower)
            esp_wifi_set_ps(priorPower);
        return failed || (result != SignalStatus::ok && !ended) ? SC_LIVE_FAILED : SC_LIVE_IDLE;
    }

  private:
    int command() {
        int target = wanted.load();
        if (target < 0)
            return 0;
        if (pendingUntil)
            return esp_timer_get_time() >= pendingUntil ? ESP_PEER_ERR_FAIL : 0;
        duplex.mute(true);
        snprintf(id, sizeof(id), "mute_%lu", static_cast<unsigned long>(++sequence));
        char message[104];
        snprintf(message, sizeof(message), R"({"type":"session.input_audio.%s","event_id":"%s"})",
                 target ? "mute" : "unmute", id);
        pendingUntil = esp_timer_get_time() + 5000000;
        return peer.sendEvent(message);
    }
    int offer(std::string_view) override {
        ESP_LOGI("live-session", "offer");
        return 0;
    }
    int opus(uint32_t, const uint8_t* p, int n) override {
        if (stop || ended || failed || !mediaStarted)
            return 0;
        unsigned samples{};
        if (!rendered)
            watermark(2);
        auto result = codec.decode(p, n, decoded, 5760, samples);
        if (!rendered)
            watermark(3);
        if (result || !duplex.write(decoded, samples)) {
            failed = true;
            return ESP_PEER_ERR_FAIL;
        }
        rendered += samples;
        peak = std::max<uint32_t>(peak, duplex.referenceLevel());
        return 0;
    }
    int message(std::string_view bytes) override {
        if (bytes.size() > 131072 || bytes.find('\0') != bytes.npos) {
            failed = true;
            return ESP_PEER_ERR_BAD_DATA;
        }
        Json event(cJSON_ParseWithLength(bytes.data(), bytes.size()), cJSON_Delete);
        std::string_view type = field(event.get(), "type");
        if (!stop && events && !type.empty()) {
            std::lock_guard lock(eventLock);
            events->offer(event.get(), type.data());
        }
        if (type == "session.started" && !stop) {
            started =
                peer.sessionId() == field(cJSON_GetObjectItemCaseSensitive(event.get(), "session"), "id");
            if (!started)
                failed = true;
            else {
                phase = SC_LIVE_CONNECTED;
                ESP_LOGI("live-session", "connected");
            }
        } else if (type == "session.closed") {
            ended = true;
        } else if (type.empty() || type == "error") {
            failed = true;
        } else if (!stop && pendingUntil && !strcmp(field(event.get(), "client_event_id"), id) &&
                   type == (wanted ? "session.input_audio.muted" : "session.input_audio.unmuted")) {
            bool value = wanted.load() != 0;
            duplex.mute(value);
            muted = value;
            ESP_LOGI("live-session", "mute=%u", unsigned(value));
            pendingUntil = 0;
            wanted = -1;
        }
        return failed ? ESP_PEER_ERR_FAIL : 0;
    }
    void state(esp_peer_state_t value) override {
        ESP_LOGI("live-session", "peer_state=%d", int(value));
        if (!stop && !ended &&
            (value == ESP_PEER_STATE_DISCONNECTED || value == ESP_PEER_STATE_CONNECT_FAILED ||
             value == ESP_PEER_STATE_DATA_CHANNEL_CLOSED ||
             value == ESP_PEER_STATE_DATA_CHANNEL_DISCONNECTED))
            failed = true;
    }
    sc_live_options settings;
    HttpsPost http;
    Duplex duplex;
    Opus codec;
    Conversation peer;
    int16_t decoded[5760]{};
    uint8_t packet[1500]{};
    wifi_ps_type_t priorPower{};
    int64_t pendingUntil{};
    char id[32]{};
    uint32_t sequence{}, pts{}, rendered{}, peak{};
    bool started{}, ended{}, failed{}, mediaStarted{};
};
void task(void* arg) {
    auto* call = static_cast<Call*>(arg);
    auto end = call->run();
    call->~Call();
    heap_caps_free(call);
    discardSubscription();
    level = 0;
    muted = false;
    wanted = -1;
    phase = end;
    ESP_LOGI("live-session", "ended state=%u", unsigned(end));
    running = false;
    vTaskDelete(nullptr);
}
} // namespace
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op >= SC_OPUS_OPEN && op <= SC_OPUS_CLOSE)
        return xiaozhiCodec(op, data, size, mediaReady);
    if (op == SC_LIVE_CONFIGURED && size == sizeof(uint32_t) && data) {
#ifdef STACKCHAN_LIVE_FIXTURE_URL
        const uint32_t configured = 1;
#else
        const uint32_t configured = !credential().empty();
#endif
        memcpy(data, &configured, sizeof(configured));
        return SC_OK;
    }
    if (op == SC_LIVE_STATUS && size == sizeof(sc_live_status) && data) {
        sc_live_status value{phase.load(), level.load(), muted.load(), wanted.load() >= 0};
        memcpy(data, &value, sizeof(value));
        return SC_OK;
    }
    if (op == SC_LIVE_NEXT_EVENT && size == sizeof(sc_live_event) && data) {
        std::lock_guard lock(eventLock);
        if (!events)
            return SC_UNAVAILABLE;
        return events->next(data) ? SC_OK : SC_LIMIT;
    }
    if (((op == SC_LIVE_OPEN && size == sizeof(sc_live_options)) ||
         (op == SC_LIVE_OPEN_SUBSCRIBED && size == sizeof(sc_live_subscribed_options))) &&
        data) {
        sc_live_options settings{};
        memcpy(&settings, data, sizeof(settings));
        if (!valid(settings))
            return SC_INVALID;
        if (running.exchange(true))
            return SC_BUSY;
        if (op == SC_LIVE_OPEN_SUBSCRIBED) {
            auto* storage = heap_caps_malloc(sizeof(Subscription), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
            if (!storage) {
                running = false;
                return SC_LIMIT;
            }
            auto* subscription = new (storage) Subscription;
            if (!subscription->configure(data + offsetof(sc_live_subscribed_options, subscription))) {
                subscription->~Subscription();
                heap_caps_free(storage);
                running = false;
                return SC_INVALID;
            }
            std::lock_guard lock(eventLock);
            events = subscription;
        }
        auto* memory = heap_caps_malloc(sizeof(Call), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        stop = false;
        phase = SC_LIVE_CONNECTING;
        if (memory) {
            auto* call = new (memory) Call(settings);
            if (xTaskCreatePinnedToCore(task, "live-peer", 12 * 1024, call, 8, nullptr, 1) == pdPASS)
                return SC_OK;
            call->~Call();
            heap_caps_free(memory);
        }
        phase = SC_LIVE_FAILED;
        discardSubscription();
        ESP_LOGW("live-session", "worker_unavailable=%u",
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        running = false;
        return SC_LIMIT;
    }
    if (op == SC_LIVE_CLOSE && !size) {
        if (running) {
            stop = true;
            phase = SC_LIVE_CLOSING;
        }
        return SC_OK;
    }
    if (op == SC_LIVE_MUTE && size == sizeof(uint32_t) && data) {
        uint32_t value;
        memcpy(&value, data, sizeof(value));
        if (value > 1)
            return SC_INVALID;
        int expected = -1;
        if (phase != SC_LIVE_CONNECTED || !wanted.compare_exchange_strong(expected, int(value)))
            return SC_BUSY;
        return SC_OK;
    }
    return SC_INVALID;
}
void releaseHost() {
    releaseXiaozhiCodec();
    stop = true;
    while (running.load())
        vTaskDelay(1);
    phase = SC_LIVE_IDLE;
}
} // namespace stackchan::live

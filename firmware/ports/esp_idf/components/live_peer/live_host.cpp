#include "stackchan/live_host.hpp"
#include "stackchan/live_exchange.hpp"
#include "stackchan/live_abi.h"
#include "stackchan/live_conversation.hpp"
#include "stackchan/live_delegations.hpp"
#include "stackchan/live_duplex.hpp"
#include "stackchan/live_opus.hpp"
#include "stackchan/opus_host.hpp"
#include "stackchan/live_subscription.hpp"
#include "stackchan/live_playback.hpp"
#include "stackchan/mod_abi.h"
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
#include <freertos/idf_additions.h>
#include <freertos/message_buffer.h>
#include <freertos/task.h>
#include <media_lib_adapter.h>
#include <memory>
#include <mutex>
#include <new>
#include <nvs.h>
#include <string>

namespace stackchan::live {
namespace {
std::atomic<uint32_t> phase{SC_LIVE_IDLE}, level{}, captureMeter{};
std::atomic<int> wanted{-1};
std::atomic<bool> muted{}, stop{}, running{};
ModOpus<Opus> modOpus;
std::mutex eventLock;
Subscription* events{};
Exchange* exchange{};
Delegations* delegates{};
bool draining{};
void freeEvents() {
    if (events) {
        events->~Subscription();
        heap_caps_free(events);
        events = nullptr;
    }
    draining = false;
}
void discardSubscription(bool workerExit = false) {
    std::lock_guard lock(eventLock);
    draining = workerExit && exchange && events && events->pending();
    if (exchange) {
        exchange->~Exchange();
        heap_caps_free(exchange);
        exchange = nullptr;
    }
    if (delegates) {
        delegates->~Delegations();
        heap_caps_free(delegates);
        delegates = nullptr;
    }
    if (!draining)
        freeEvents();
}
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
const char* field(cJSON* object, const char* name) {
    auto value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    return value ? value : "";
}
bool valid(const sc_live_options& options, uint32_t mode) {
    auto bounded = [](const auto& s) { return s[0] && memchr(s, 0, sizeof(s)); };
    return bounded(options.model) && (mode != SC_DELEGATE_HOSTED || bounded(options.backend_model)) &&
           bounded(options.voice) && memchr(options.instructions, 0, sizeof(options.instructions)) &&
           options.volume_percent <= 100;
}
std::string body(const sc_live_options& settings, uint32_t mode) {
    Json session(cJSON_CreateObject(), cJSON_Delete);
    if (!session)
        return {};
    if (events && !events->addTriggers(session.get()))
        return {};
    auto* audio = cJSON_AddObjectToObject(session.get(), "audio");
    auto* output = audio ? cJSON_AddObjectToObject(audio, "output") : nullptr;
    if (mode == SC_DELEGATE_HOSTED) {
        auto* delegation = cJSON_AddObjectToObject(session.get(), "delegation");
        auto* responses = delegation ? cJSON_AddObjectToObject(delegation, "responses") : nullptr;
        if (!responses || !cJSON_AddStringToObject(delegation, "type", "responses") ||
            !cJSON_AddStringToObject(responses, "model", settings.backend_model))
            return {};
    } else if (mode == SC_DELEGATE_CLIENT) {
        auto* delegation = cJSON_AddObjectToObject(session.get(), "delegation");
        if (!delegation || !cJSON_AddStringToObject(delegation, "type", "client"))
            return {};
    }
    if (!output || !cJSON_AddStringToObject(session.get(), "model", settings.model) ||
        !cJSON_AddStringToObject(session.get(), "instructions", settings.instructions) ||
        !cJSON_AddStringToObject(output, "voice", settings.voice) ||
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
    Call(const sc_live_route_options& o, ChannelLabel label)
        : options(o), peer(http, *this, label), runtimeEvents(label == ChannelLabel::events) {}
    uint32_t run() {
#ifdef STACKCHAN_LIVE_FIXTURE_URL
        const char* endpoint = STACKCHAN_LIVE_FIXTURE_URL;
        std::string key;
#else
        const char* endpoint = "https://api.openai.com/v1/live/sessions";
        std::string key;
        if (!exchange) {
            key = options.api_key[0] ? std::string(options.api_key) : credential();
            if (key.empty())
                return SC_LIVE_CONFIGURATION;
        }
#endif
        const auto networkDeadline = esp_timer_get_time() + 30000000;
        while (!stop && !networkReady() && esp_timer_get_time() < networkDeadline)
            vTaskDelay(pdMS_TO_TICKS(25));
        if (stop)
            return SC_LIVE_IDLE;
        auto session = exchange ? std::string{} : body(options.session, options.delegation);
        if (!networkReady() || (!exchange && session.empty())) {
            ESP_LOGW("live-session", "startup network=%u options=%u", unsigned(networkReady()),
                     unsigned(!session.empty()));
            return SC_LIVE_FAILED;
        }
        bool waitingForAnswer = exchange && exchange->deferAudio;
        auto reserve = [&] {
            return duplex.reserve(options.session.volume_percent, options.budget_ms, options.budget_bytes);
        };
        if (!mediaReady() || (!waitingForAnswer && !reserve())) {
            ESP_LOGW("live-session", "duplex unavailable");
            return SC_LIVE_FAILED;
        }
        auto usePower = esp_wifi_get_ps(&priorPower) == ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
        const auto deadline = esp_timer_get_time() + 60000000;
        int code = exchange ? peer.openPeer() : peer.open(endpoint, std::move(key), std::move(session));
        watermark(1);
        ESP_LOGI("live-session", "peer=%d", code);
        unsigned burst = 0;
        auto audioHealthy = [&] { return waitingForAnswer || duplex.healthy(); };
        auto streaming = [&] { return !code && !stop && !failed && !ended && !playbackFailed && audioHealthy(); };
        while (streaming()) {
            if (esp_timer_get_time() > deadline && !started) {
                failed = true;
                break;
            }
            code = peer.poll();
            if (!streaming())
                break;
            if (exchange && !mediaStarted) {
                const sc_live_answer* answer;
                {
                    std::lock_guard lock(eventLock);
                    answer = exchange->takeAnswer();
                }
                if (!answer) {
                    vTaskDelay(1);
                    continue;
                }
                if (waitingForAnswer) {
                    if (stop)
                        break;
                    waitingForAnswer = false;
                    if (!reserve()) {
                        failed = true;
                        break;
                    }
                }
                sessionId = answer->session_id;
                code = peer.acceptAnswer(answer->sdp);
                if (code)
                    break;
            }
            if (!mediaStarted && (exchange || !peer.sessionId().empty())) {
                if (!duplex.start() || (code = codec.open()) != 0 || !startPlayback()) {
                    ESP_LOGW("live-session", "media_start=%d internal=%u", code,
                             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
                    failed = true;
                    break;
                }
                mediaStarted = true;
            }
            if (raw() && peer.channelReady()) {
                int capture;
                {
                    std::lock_guard lock(eventLock);
                    exchange->channelOpened();
                    capture = exchange->takeCapture();
                }
                if (capture >= 0 && !stop) {
                    muted = capture != 0;
                    duplex.mute(muted.load());
                    duplex.beginCapture();
                    started = true;
                    phase = SC_LIVE_CONNECTED;
                }
                if (!started && (code = flushChannel()) != 0)
                    break;
            }
            if (!started) {
                vTaskDelay(1);
                continue;
            }
            code = command();
            int16_t pcm[960];
            const bool captured = !code && duplex.read(pcm);
            if (captured) {
                captureMeter = muted ? 0 : captureLevel(pcm);
                unsigned n{};
                if (!pts)
                    watermark(4);
                code = codec.encode(pcm, packet, sizeof(packet), n);
                if (!pts)
                    watermark(5);
                if (!streaming())
                    break;
                if (n)
                    code = peer.sendOpus(pts, packet, n);
                pts += 60;
            }
            level = duplex.referenceLevel();
            // A tick costs 10 ms on CoreS3. Poll immediately after sending a 60 ms frame.
            if (!captured || ++burst == 4) {
                burst = 0;
                vTaskDelay(1);
            }
        }
        phase = SC_LIVE_CLOSING;
        duplex.mute(true);
        stopPlayback(ended && !code && !failed && !stop);
        failed = failed || playbackFailed;
        ESP_LOGI("live-session", "exit peer=%d failed=%u audio=%u stopped=%u ended=%u",
                 code, unsigned(failed), unsigned(audioHealthy()), unsigned(stop.load()), unsigned(ended));
        failed = failed || code || !audioHealthy();
        watermark(6);
        codec.close();
        duplex.close();
        if (raw() && !code && peer.channelReady()) {
            code = flushChannel();
            failed = failed || code;
        }
        if (!raw() && stop && started && !failed && !ended) {
            const auto until = esp_timer_get_time() + 15000000;
            code = peer.sendEvent(R"({"type":"session.close"})");
            while (!code && !ended && !failed && esp_timer_get_time() < until) {
                code = peer.poll();
                vTaskDelay(1);
            }
        }
        if (ended && !exchange)
            peer.remoteFinalized();
        auto result = peer.close();
        if (code)
            ESP_LOGW("live-session", "signaling=%u", unsigned(peer.signalStatus()));
        ESP_LOGI("live-session", "capture=%u output=%u peak=%u code=%d http=%d", unsigned(pts / 60),
                 unsigned(rendered), unsigned(peak), code, peer.httpStatus());
        if (usePower)
            esp_wifi_set_ps(priorPower);
        return failed || (result != SignalStatus::ok && !ended) ? SC_LIVE_FAILED : SC_LIVE_IDLE;
    }

  private:
    void enqueue(std::string_view delegation, std::string_view content) {
        if (!delegates->enqueue(delegation, content))
            failed = true;
    }
    int flushComments() {
        if (!delegates)
            return 0;
        std::pair<std::string, std::string> comment;
        {
            std::lock_guard lock(eventLock);
            delegates->dispatch(esp_timer_get_time(),
                                [this](const auto& id, auto text) { enqueue(id, text); });
            if (!delegates->pop(comment))
                return 0;
        }
        Json payload(cJSON_CreateObject(), cJSON_Delete);
        char eventId[32];
        snprintf(eventId, sizeof(eventId), "result_%lu", static_cast<unsigned long>(++sequence));
        if (!payload || !cJSON_AddStringToObject(payload.get(), "type", "session.commentary.append") ||
            !cJSON_AddStringToObject(payload.get(), "event_id", eventId) ||
            !cJSON_AddStringToObject(payload.get(), "delegation_id", comment.first.c_str()) ||
            !cJSON_AddStringToObject(payload.get(), "content", comment.second.c_str()))
            return ESP_PEER_ERR_FAIL;
        std::unique_ptr<char, decltype(&cJSON_free)> json(cJSON_PrintUnformatted(payload.get()), cJSON_free);
        return json ? peer.sendEvent(json.get()) : ESP_PEER_ERR_FAIL;
    }
    bool raw() const { return exchange && exchange->raw; }
    int flushChannel() {
        for (;;) {
            const char* message;
            {
                std::lock_guard lock(eventLock);
                message = exchange->pending();
            }
            if (!message)
                return 0;
            if (auto error = peer.sendEvent(message))
                return error;
            std::lock_guard lock(eventLock);
            exchange->sent();
        }
    }
    int command() {
        if (auto error = flushComments())
            return error;
        int target = wanted.load();
        if (raw()) {
            if (target > 0)
                duplex.mute(true);
            if (auto error = flushChannel())
                return error;
            if (target >= 0) {
                duplex.mute(target != 0);
                muted = target != 0;
                wanted = -1;
            }
            return 0;
        }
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
    int offer(std::string_view sdp) override {
        std::lock_guard lock(eventLock);
        return !exchange || exchange->publish(sdp) ? 0 : ESP_PEER_ERR_BAD_DATA;
    }
    bool startPlayback() {
        incoming = xMessageBufferCreateStatic(sizeof(queueStorage), queueStorage, &queueControl);
        if (!incoming)
            return false;
        return xTaskCreatePinnedToCoreWithCaps(
                   [](void* raw) {
                       static_cast<Call*>(raw)->playbackLoop();
                       vTaskSuspend(nullptr);
                   },
                   "live-playback", 6144, this, 8, &playbackTask, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    }
    void stopPlayback(bool drain) {
        mediaStarted = false;
        if (playbackTask) {
            const auto deadline = esp_timer_get_time() + 1500000;
            playbackState = drain ? Playback::drain : Playback::stop;
            while (eTaskGetState(playbackTask) != eSuspended) {
                if (stop || esp_timer_get_time() >= deadline)
                    playbackState = Playback::stop;
                vTaskDelay(1);
            }
            vTaskDeleteWithCaps(playbackTask);
        }
        if (incoming) {
            const auto pending = sizeof(queueStorage) - 1 - xMessageBufferSpacesAvailable(incoming);
            ESP_LOGI("live-session", "playback dropped=%u partial=%u pending_bytes=%u",
                     dropped, partial, unsigned(pending));
            vMessageBufferDelete(incoming);
        }
    }
    int opus(uint32_t, const uint8_t* p, int n) override {
        if (stop || ended || failed || !mediaStarted)
            return 0;
        if (xMessageBufferSend(incoming, p, size_t(n), 0) != size_t(n))
            ++dropped;
        else if (runtimeEvents)
            turns.queued();
        return 0;
    }
    void playbackLoop() {
        while (playbackState != Playback::stop && duplex.healthy()) {
            const size_t n = xMessageBufferReceive(incoming, encoded, sizeof(encoded), pdMS_TO_TICKS(10));
            if (runtimeEvents) {
                if (turns.needsFlush())
                    duplex.interruptPlayback();
                if (n) {
                    turns.received();
                    if (turns.discarded())
                        continue;
                }
            }
            if (!n) {
                if (playbackState == Playback::drain && xMessageBufferIsEmpty(incoming) && duplex.playbackEmpty())
                    break;
                continue;
            }
            unsigned samples{};
            if (!rendered)
                watermark(2);
            const int result = codec.decode(encoded, n, decoded, 1920, samples);
            if (!rendered)
                watermark(3);
            if (result) {
                ESP_LOGW("live-session", "playback decoder=%d", result);
                playbackFailed = true;
                return;
            }
            size_t offset = 0;
            while (offset < samples && playbackState != Playback::stop && duplex.healthy()) {
                if (runtimeEvents && turns.discarded())
                    break;
                const size_t sent = duplex.writeSome(decoded + offset, samples - offset);
                offset += sent;
                rendered += sent;
                if (sent && offset < samples)
                    ++partial;
                peak = std::max<uint32_t>(peak, duplex.referenceLevel());
            }
        }
    }
    int message(std::string_view bytes) override {
        if (bytes.size() > 131072 || bytes.find('\0') != bytes.npos) {
            failed = true;
            return ESP_PEER_ERR_BAD_DATA;
        }
        Json event(cJSON_ParseWithLength(bytes.data(), bytes.size()), cJSON_Delete);
        std::string_view type = field(event.get(), "type");
        if (raw()) {
            std::lock_guard lock(eventLock);
            if (started && events && !type.empty())
                events->offer(event.get(), type.data());
            if (stop)
                return 0;
            if (runtimeEvents && interrupted(event.get()))
                turns.interrupt();
            if (!exchange->receive(bytes)) {
                failed = true;
                return ESP_PEER_ERR_BAD_DATA;
            }
            return 0;
        }
        if (!stop && delegates && started) {
            const auto number = [&](const char* key) {
                return cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(event.get(), key));
            };
            std::lock_guard lock(eventLock);
            if (type == "session.input_transcript.delta" || type == "session.output_transcript.delta") {
                auto* delta = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event.get(), "delta"));
                if (!delta || !delegates->fragment(type == "session.output_transcript.delta",
                                                   number("start_ms"), number("end_ms"), delta))
                    ESP_LOGW("live-session", "invalid transcript fragment");
            } else if (type == "session.delegation.created") {
                auto* item = cJSON_GetObjectItemCaseSensitive(event.get(), "delegation");
                if (!strcmp(field(item, "target"), "client"))
                    delegates->request(field(item, "id"), number("offset_ms"), esp_timer_get_time(),
                                       [this](auto id, auto text) { enqueue(id, text); });
            }
        }
        if ((!stop || exchange) && events && !type.empty()) {
            std::lock_guard lock(eventLock);
            events->offer(event.get(), type.data());
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
            if (type == "decision.event")
                ESP_LOGI("live-session", "decision=1");
#endif
        }
        if (type == "session.started" && !stop) {
            started =
                (exchange ? sessionId : peer.sessionId()) == field(cJSON_GetObjectItemCaseSensitive(event.get(), "session"), "id");
            if (!started)
                failed = true;
            else {
                duplex.beginCapture();
                phase = SC_LIVE_CONNECTED;
                ESP_LOGI("live-session", "connected");
            }
        } else if (type == "session.closed") {
            ended = true;
        } else if (type.empty() || type == "error") {
            ESP_LOGW("live-session", "server_error=%u", unsigned(type == "error"));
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
    std::string sessionId;
    sc_live_route_options options;
    HttpsPost http;
    Duplex duplex;
    Opus codec;
    Conversation peer;
    const bool runtimeEvents;
    PlaybackTurns turns;
    StaticMessageBuffer_t queueControl{};
    MessageBufferHandle_t incoming{};
    TaskHandle_t playbackTask{};
    enum class Playback { running, drain, stop };
    std::atomic<Playback> playbackState{Playback::running};
    std::atomic<bool> playbackFailed{};
    uint8_t queueStorage[16 * 1024], encoded[sizeof(queueStorage)];
    unsigned dropped{}, partial{};
    int16_t decoded[1920]{};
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
    discardSubscription(true);
    level = 0;
    captureMeter = 0;
    muted = false;
    wanted = -1;
    phase = end;
    ESP_LOGI("live-session", "ended state=%u", unsigned(end));
    running = false;
    vTaskDelete(nullptr);
}
} // namespace
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op >= SC_OPUS_OPEN && op <= SC_OPUS_CLOSE) {
        if (op == SC_OPUS_OPEN && running)
            return SC_BUSY;
        return modOpus.request(op, data, size);
    }
    if (op == SC_LIVE_CONFIGURED && size == sizeof(uint32_t) && data) {
#ifdef STACKCHAN_LIVE_FIXTURE_URL
        const uint32_t configured = 1;
#else
        const uint32_t configured = !credential().empty();
#endif
        memcpy(data, &configured, sizeof(configured));
        return SC_OK;
    }
    if (op == SC_LIVE_INPUT_LEVEL) {
        if (!data || size != sizeof(uint32_t))
            return SC_INVALID;
        const bool recording = phase == SC_LIVE_CONNECTED && !muted && wanted < 0 && !stop;
        const uint32_t value = recording ? captureMeter.load() : 0;
        memcpy(data, &value, sizeof(value));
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
        auto status = events->next(data) ? SC_OK : SC_LIMIT;
        if (draining && !events->pending())
            freeEvents();
        return status;
    }
    if (op == SC_LIVE_DELEGATE && data) {
        std::lock_guard lock(eventLock);
        if (!delegates || phase != SC_LIVE_CONNECTED || stop)
            return SC_UNAVAILABLE;
        if (size == sizeof(sc_live_delegation_input)) {
            delegates->take(data);
            return SC_OK;
        }
        if (size == sizeof(sc_live_delegation_context)) {
            uint32_t format{};
            memcpy(&format, data, sizeof(format));
            return delegates->context(data, format) ? SC_OK : SC_INVALID;
        }
        if (size == sizeof(sc_live_delegation_reply)) {
            uint32_t header[2]{};
            memcpy(header, data, sizeof(header));
            auto* text = reinterpret_cast<const char*>(data + sizeof(header));
            if (header[1] > sizeof(sc_live_delegation_reply::text) || memchr(text, 0, header[1]))
                return SC_INVALID;
            return delegates->submit(header[0], {text, header[1]}) ? SC_OK : SC_INVALID;
        }
        return SC_INVALID;
    }
    if (op >= SC_LIVE_OFFER && op <= SC_LIVE_READY) {
        std::lock_guard lock(eventLock);
        if (!exchange || stop)
            return SC_UNAVAILABLE;
        return exchange->request(op, data, size);
    }
    const bool external = op == SC_LIVE_OPEN_PEER && size == sizeof(sc_live_peer_options);
    if ((external || (op == SC_LIVE_OPEN_ROUTED && size == sizeof(sc_live_route_options)) ||
         (op == SC_LIVE_OPEN && size == sizeof(sc_live_options)) ||
         (op == SC_LIVE_OPEN_SUBSCRIBED && size == sizeof(sc_live_subscribed_options))) &&
        data) {
        sc_live_route_options settings{{}, SC_DELEGATE_HOSTED, 1000, 128 * 1024, {}};
        uint32_t rawChannel{};
        if (external) {
            memcpy(&rawChannel, data + offsetof(sc_live_peer_options, raw_channel), sizeof(rawChannel));
            if (rawChannel > SC_LIVE_RAW_PRECONNECT)
                return SC_INVALID;
            settings.session.volume_percent = 10;
        } else if (op == SC_LIVE_OPEN_ROUTED) {
            memcpy(&settings, data, sizeof(settings));
            if (settings.delegation > SC_DELEGATE_CLIENT || !settings.budget_ms ||
                settings.budget_ms > 2000 || !settings.budget_bytes || settings.budget_bytes > 128 * 1024 ||
                !settings.api_key[0] || !memchr(settings.api_key, 0, sizeof(settings.api_key)))
                return SC_INVALID;
        } else {
            memcpy(&settings.session, data, sizeof(settings.session));
        }
        if (!external && !valid(settings.session, settings.delegation))
            return SC_INVALID;
        if (modOpus.active() || running.exchange(true))
            return SC_BUSY;
        discardSubscription();
        if (settings.delegation == SC_DELEGATE_CLIENT) {
            auto* storage = heap_caps_malloc(sizeof(Delegations), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
            if (!storage) {
                running = false;
                return SC_LIMIT;
            }
            std::lock_guard lock(eventLock);
            delegates = new (storage) Delegations;
        }
        const bool subscribed = external && data[offsetof(sc_live_subscription, types)];
        if (op == SC_LIVE_OPEN_SUBSCRIBED || subscribed) {
            auto* storage = heap_caps_malloc(sizeof(Subscription), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
            if (!storage) {
                running = false;
                return SC_LIMIT;
            }
            auto* subscription = new (storage) Subscription;
            if (!subscription->configure(external ? data : data + offsetof(sc_live_subscribed_options, subscription))) {
                subscription->~Subscription();
                heap_caps_free(storage);
                running = false;
                return SC_INVALID;
            }
            std::lock_guard lock(eventLock);
            events = subscription;
        }
        if (external) {
            auto* storage = heap_caps_malloc(sizeof(Exchange), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
            if (!storage) {
                discardSubscription();
                running = false;
                return SC_LIMIT;
            }
            std::lock_guard lock(eventLock);
            exchange = new (storage) Exchange(rawChannel);
        }
        auto* memory = heap_caps_malloc(sizeof(Call), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        stop = false;
        phase = SC_LIVE_CONNECTING;
        if (memory) {
            auto label = rawChannel == 2 ? ChannelLabel::events : ChannelLabel::openai;
            auto* call = new (memory) Call(settings, label);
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
    modOpus.close();
    stop = true;
    while (running.load())
        vTaskDelay(1);
    discardSubscription();
    phase = SC_LIVE_IDLE;
}
} // namespace stackchan::live

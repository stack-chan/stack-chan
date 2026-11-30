#include "stackchan_artwork.hpp"
#include "../sdk/include/stackchan/media_url.hpp"
#include "stackchan/drawer_model.hpp"
#include "thumbnail.hpp"
#include <atomic>
#include <cstring>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <memory>
#include <mutex>
#include <new>
#include <strings.h>
namespace stackchan::thumbnail {
namespace {
struct Job {
    uint32_t id{}, state{SC_ARTWORK_LOADING};
    std::atomic_bool cancelled{};
    int64_t deadline{};
    media::Url url;
    std::unique_ptr<Image> image;
    bool expired() const { return cancelled.load() || esp_timer_get_time() >= deadline; }
};
std::mutex lock;
std::unique_ptr<Job> current;
uint32_t nextId = 1;
struct Transfer {
    Job& job;
    esp_http_client_handle_t client{};
    char location[media::Url::capacity]{}, type[80]{}, encoding[40]{};
    bool invalid{};
    int64_t contentLength{};
    unsigned received{};
    explicit Transfer(Job& job) : job(job) {}
    ~Transfer() {
        if (client)
            esp_http_client_cleanup(client);
    }
    static esp_err_t header(esp_http_client_event_t* event) {
        if (event->event_id != HTTP_EVENT_ON_HEADER || !event->header_key || !event->header_value)
            return ESP_OK;
        auto& self = *static_cast<Transfer*>(event->user_data);
        auto capture = [&](auto& buffer) {
            auto n = std::strlen(event->header_value);
            if (n >= sizeof(buffer))
                self.invalid = true;
            else
                std::memcpy(buffer, event->header_value, n + 1);
        };
        if (!strcasecmp(event->header_key, "Location"))
            capture(self.location);
        if (!strcasecmp(event->header_key, "Content-Type"))
            capture(self.type);
        if (!strcasecmp(event->header_key, "Content-Encoding"))
            capture(self.encoding);
        return ESP_OK;
    }
    bool open() {
        if (client) {
            esp_http_client_cleanup(client);
            client = nullptr;
        }
        location[0] = type[0] = encoding[0] = 0;
        invalid = false;
        received = 0;
        esp_http_client_config_t cfg{};
        cfg.url = job.url.bytes;
        cfg.timeout_ms = 5000;
        cfg.buffer_size = 4096;
        cfg.buffer_size_tx = 1024;
        cfg.disable_auto_redirect = true;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.event_handler = header;
        cfg.user_data = this;
        client = esp_http_client_init(&cfg);
        if (!client || esp_http_client_set_header(client, "Accept-Encoding", "identity") != ESP_OK ||
            esp_http_client_set_header(client, "Connection", "close") != ESP_OK ||
            esp_http_client_open(client, 0) != ESP_OK)
            return false;
        contentLength = esp_http_client_fetch_headers(client);
        return !invalid && contentLength >= 0;
    }
    bool accepts() {
        if (contentLength > 2 * 1024 * 1024 || (*encoding && strcasecmp(encoding, "identity")))
            return false;
        auto* end = std::strchr(type, ';');
        if (!end)
            end = type + std::strlen(type);
        while (end > type && end[-1] == ' ')
            --end;
        *end = 0;
        return !*type || !strcasecmp(type, "image/jpeg") || !strcasecmp(type, "image/jpg") ||
               !strcasecmp(type, "application/octet-stream") || !strcasecmp(type, "binary/octet-stream");
    }
    static int read(void* context, uint8_t* out, unsigned count) {
        auto& self = *static_cast<Transfer*>(context);
        if (self.job.expired())
            return -1;
        int n = esp_http_client_read(self.client, reinterpret_cast<char*>(out), count);
        if (n < 0 || (!n && (!esp_http_client_is_complete_data_received(self.client) ||
                             (self.contentLength && self.received != self.contentLength))))
            return -1;
        self.received += n;
        return n;
    }
};
bool download(Job& job) {
    std::unique_ptr<Transfer> io(new (std::nothrow) Transfer(job));
    std::unique_ptr<media::Url> redirected(new (std::nothrow) media::Url);
    if (!io || !redirected)
        return false;
    for (unsigned hop = 0; hop <= 5; ++hop) {
        if (job.expired() || !io->open())
            return false;
        int status = esp_http_client_get_status_code(io->client);
        if (media::isRedirect(status)) {
            if (hop == 5 || !*io->location || !redirected->resolve(io->location, job.url.bytes, true))
                return false;
            job.url = *redirected;
            continue;
        }
        if (status != 200 || !io->accepts())
            return false;
        job.image.reset(new (std::nothrow) Image);
        return job.image && decode({io.get(), Transfer::read,
                                    [](void* p) { return static_cast<Transfer*>(p)->job.expired(); }},
                                   *job.image);
    }
    return false;
}
void worker(void* data) {
    auto* job = static_cast<Job*>(data);
    bool ready = download(*job);
    {
        std::lock_guard guard(lock);
        if (job->cancelled.load())
            current.reset();
        else {
            if (!ready)
                job->image.reset();
            job->state = ready ? SC_ARTWORK_READY : SC_ARTWORK_FAILED;
        }
    }
    vTaskDelete(nullptr);
}
void retire() {
    if (!current)
        return;
    if (current->state == SC_ARTWORK_LOADING)
        current->cancelled = true;
    else
        current.reset();
}
} // namespace
void close() {
    std::lock_guard guard(lock);
    retire();
}
int32_t call(uint32_t op, uint8_t* data, uint32_t size, expression::DrawerModel* model) {
    std::lock_guard guard(lock);
    uint32_t id{};
    if (!data || size < sizeof(id))
        return SC_INVALID;
    std::memcpy(&id, data, sizeof(id));
    if (op == SC_ARTWORK_START) {
        if (id || size <= sizeof(id) || size >= sizeof(id) + media::Url::capacity)
            return SC_INVALID;
        if (current)
            return SC_BUSY;
        if (!nextId)
            return SC_LIMIT;
        std::unique_ptr<Job> job(new (std::nothrow) Job);
        if (!job)
            return SC_LIMIT;
        const auto count = size - sizeof(id);
        auto* url = reinterpret_cast<const char*>(data + sizeof(id));
        if (std::memchr(url, 0, count))
            return SC_INVALID;
        std::unique_ptr<char[]> terminated(new (std::nothrow) char[count + 1]);
        if (!terminated)
            return SC_LIMIT;
        std::memcpy(terminated.get(), url, count);
        terminated[count] = 0;
        if (!job->url.resolve(terminated.get()))
            return SC_INVALID;
        job->id = nextId++;
        job->deadline = esp_timer_get_time() + 60000000;
        current = std::move(job);
        if (xTaskCreate(worker, "podcast-art", 8192, current.get(), tskIDLE_PRIORITY + 1, nullptr) !=
            pdPASS) {
            current.reset();
            return SC_LIMIT;
        }
        std::memcpy(data, &current->id, sizeof(id));
        return SC_OK;
    }
    if (!current || current->id != id || current->cancelled)
        return SC_INVALID;
    if (op == SC_ARTWORK_CANCEL && size == sizeof(id)) {
        retire();
        return SC_OK;
    }
    if (op == SC_ARTWORK_POLL && size == sizeof(sc_artwork_state)) {
        sc_artwork_state state{id, current->state};
        std::memcpy(data, &state, sizeof(state));
        return SC_OK;
    }
    if (op == SC_ARTWORK_ATTACH && size == sizeof(sc_artwork_attach) && model &&
        current->state == SC_ARTWORK_READY && current->image) {
        sc_artwork_attach request;
        std::memcpy(&request, data, sizeof(request));
        return !request.reserved && model->setThumbnail(request.session, request.node, *current->image)
                   ? SC_OK
                   : SC_INVALID;
    }
    return SC_INVALID;
}
} // namespace stackchan::thumbnail

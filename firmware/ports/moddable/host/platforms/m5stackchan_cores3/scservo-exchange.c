#include "xsmc.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include "hal/uart_hal.h"
#include "soc/uart_struct.h"
#ifdef SC_SERVO_EXCHANGE_BENCH
#include <stdio.h>
static int firstByteUs;
#endif

#define ACK_TIMEOUT_US 3000
#define BUS_TURNAROUND_US 300

// While a sequence owns UART1, the JS serial callback must leave the FIFO
// untouched. The Moddable ISR only signals readiness for normal RX traffic.
static int exchange(int id, int raw, int ms)
{
    if ((id != 1 && id != 2) || raw < 0 || raw > 1023 || ms < 1 || ms > 65535)
        return -2;

    uint8_t packet[] = { 255, 255, id, 7, 3, 42, raw >> 8, raw, ms >> 8, ms, 0 };
    for (int i = 2; i < 10; i++) packet[10] += packet[i];
    packet[10] = ~packet[10];
    if (uart_ll_get_rxfifo_len(&UART1) || uart_ll_get_txfifo_len(&UART1) < sizeof(packet))
        return -2;

    uart_ll_write_txfifo(&UART1, packet, sizeof(packet));
    const int64_t deadline = esp_timer_get_time() + ACK_TIMEOUT_US;
    uint8_t reply[6] = { 0 };
    // A higher-priority audio task can preempt us. Check bytes already received
    // before declaring timeout, but bound work even under continuous line noise.
    for (unsigned n = 0; n < 128; n++) {
        while (!uart_ll_get_rxfifo_len(&UART1)) {
            if (esp_timer_get_time() >= deadline && !uart_ll_get_rxfifo_len(&UART1))
                return n ? -3 : -1;
        }
#ifdef SC_SERVO_EXCHANGE_BENCH
        if (!n) firstByteUs = (int)(esp_timer_get_time() - deadline + ACK_TIMEOUT_US);
#endif
        for (int i = 0; i < 5; i++) reply[i] = reply[i + 1];
        uart_ll_read_rxfifo(&UART1, &reply[5], 1);
        if (reply[0] == 255 && reply[1] == 255 && reply[2] == id && reply[3] == 2 &&
            (uint8_t)(id + 2 + reply[4] + reply[5]) == 255)
            return reply[4];
    }
    return -3;
}

static int writePosition(int id, int raw, int ms)
{
#ifdef SC_SERVO_EXCHANGE_BENCH
    firstByteUs = -1;
    int64_t start = esp_timer_get_time();
#endif
    int result = exchange(id, raw, ms);
#ifdef SC_SERVO_EXCHANGE_BENCH
    printf("[rx] servo=%d raw=%d ms=%d status=%d start_us=%d first_us=%d elapsed_us=%d\n",
           id, raw, ms, result, (int)start, firstByteUs, (int)(esp_timer_get_time() - start));
#endif
    return result;
}

enum { MAX_STEPS = 16, MOVE_MS = 150 };

static int writeStepAxis(int id, int raw)
{
    int result = writePosition(id, raw, MOVE_MS);
    if (result != -1 && result != -3) return result;

    // Only absolute positions are safe to repeat. Keep the bus reserved
    // through the same late-reply window as the JS command queue.
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
    uart_ll_rxfifo_rst(&UART1);
    return writePosition(id, raw, MOVE_MS);
}

typedef struct {
    uint16_t at, pan, tilt;
} Step;

static Step steps[MAX_STEPS];
static int64_t started;
static int count, nextStep, failure;
static bool active;
static SemaphoreHandle_t gate;
static TaskHandle_t worker;

// Called with the bus gate held, first by start(), then by the worker.
static void sendNextStep(void)
{
    const Step *step = &steps[nextStep];
    const bool pan = !nextStep || step->pan != steps[nextStep - 1].pan;
    const bool tilt = !nextStep || step->tilt != steps[nextStep - 1].tilt;
    int result = pan ? writeStepAxis(1, step->pan) : 0;
    if (!result && tilt) {
        if (pan) esp_rom_delay_us(BUS_TURNAROUND_US);
        result = writeStepAxis(2, step->tilt);
    }
    failure = result > 0 ? -5 : result;
    nextStep++;
}

// No JS pointers survive start().
// Cancellation takes the same mutex as a write, never the inter-step delay.
static void runSequence(void *unused)
{
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        xSemaphoreTake(gate, portMAX_DELAY);
        if (active && !failure && nextStep < count) {
            const Step *step = &steps[nextStep];
            int64_t left = started + step->at * 1000LL - esp_timer_get_time();
            if (left > 0) {
                wait = pdMS_TO_TICKS((left + 999) / 1000);
                if (!wait) wait = 1;
            } else {
                sendNextStep();
                wait = 0;
            }
        }
        xSemaphoreGive(gate);
        if (wait) ulTaskNotifyTake(pdTRUE, wait);
    }
}

static bool prepareWorker(void)
{
    if (!gate) gate = xSemaphoreCreateMutex();
    if (!gate) return false;
    if (worker) return true;
    return xTaskCreatePinnedToCore(runSequence, "scservo", 4096, NULL, 14, &worker, 1) == pdPASS;
}

void xs_scservo_start(xsMachine *the)
{
    void *data;
    xsUnsignedValue size;
    xsmcGetBufferReadable(xsArg(0), &data, &size);
    xsmcSetInteger(xsResult, -2);
    if (size < 2 * sizeof(Step) || size > sizeof(steps) || size % sizeof(Step)) return;
    if (!prepareWorker()) return;
    xSemaphoreTake(gate, portMAX_DELAY);
    if (!active) {
        memcpy(steps, data, size);
        count = size / sizeof(Step);
        for (int i = 0; i < count; ++i) {
            const Step *s = &steps[i];
            if (s->pan > 1023 || s->tilt > 1023 || s->at > 10000 ||
                (i ? s->at < steps[i - 1].at + MOVE_MS : s->at != 0))
                goto out;
        }
        nextStep = failure = 0;
        started = esp_timer_get_time();
        // The Scene can report "playing" only once the initial pose was
        // acknowledged. On error there is no active worker to cancel.
        sendNextStep();
        if (failure) {
            xsmcSetInteger(xsResult, failure);
            goto out;
        }
        active = true;
        xTaskNotifyGive(worker);
        xsmcSetInteger(xsResult, 0);
    }
out:
    xSemaphoreGive(gate);
}

static int stopSequence(bool cancel)
{
    if (!gate) return -4;
    xSemaphoreTake(gate, portMAX_DELAY);
    int result = !active ? -4 : failure ? failure : (cancel || nextStep == count) ? 0 : -4;
    active = false;
    xSemaphoreGive(gate);
    return result;
}

void xs_scservo_cancel(xsMachine *the)
{
    xsmcSetInteger(xsResult, stopSequence(true));
}

void xs_scservo_finish(xsMachine *the)
{
    xsmcSetInteger(xsResult, stopSequence(false));
}

void xs_scservo_exchange(xsMachine *the)
{
    int id = xsmcToInteger(xsArg(0));
    int raw = xsmcToInteger(xsArg(1));
    int ms = xsmcToInteger(xsArg(2));
    int result = active ? -2 : writePosition(id, raw, ms);
    xsmcSetInteger(xsResult, result);
}

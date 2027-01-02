#pragma once
#include "FreeRTOS.h"
using TaskHandle_t = void*;
BaseType_t xTaskCreate(void (*entry)(void*), const char*, uint32_t, void*, unsigned, TaskHandle_t*);
BaseType_t xTaskCreatePinnedToCore(void (*entry)(void*), const char*, uint32_t, void*, unsigned, TaskHandle_t*, BaseType_t);
void vTaskDelete(TaskHandle_t);
void vTaskDelay(TickType_t);
void xTaskNotifyGive(TaskHandle_t);
uint32_t ulTaskNotifyTake(BaseType_t, TickType_t);

#pragma once
int xTaskCreate(void (*run)(void*), const char*, unsigned, void*, unsigned, void*);
inline void vTaskDelete(void*) {
}
